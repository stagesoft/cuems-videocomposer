/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileContributor: Ion Reguera <ion@stagelab.coop>
 *
 * This file is part of cuems-videocomposer.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

// PacketReserve against plain av_read_frame / av_seek_frame (1amfwm7q13a, plan
// cuems-RELATIONS Plans/2026-12-28-vc-disk-reserve-1amfwm7q13a.md, AC1 and AC2).
// Clips are made with the ffmpeg CLI; skipped without it.

#include "TestFramework.h"
#include "ReserveTestDisk.h"
#include "../input/PacketReserve.h"
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <system_error>
#include <thread>
#include <unistd.h>
#include <vector>

extern "C" {
#include <libavutil/adler32.h>
#include <libavutil/log.h>
}

using namespace videocomposer;
using namespace videocomposer::test;
using namespace videocomposer::reservetest;

namespace {

// One directory of clips for the whole run.
class Clips {
public:
    static Clips& get() { static Clips c; return c; }
    bool ok() const { return !dir_.empty(); }
    std::string path(const std::string& name) const { return dir_ + "/" + name; }
    ~Clips() { if (!dir_.empty()) (void)!std::system(("rm -rf " + dir_).c_str()); }

private:
    std::string dir_;
    Clips() {
        av_log_set_level(AV_LOG_FATAL);
        if (std::system("ffmpeg -version >/dev/null 2>&1") != 0) return;
        char tmpl[] = "/tmp/vc-reserve-XXXXXX";
        const char* d = mkdtemp(tmpl);
        if (!d) return;
        dir_ = d;
        const std::string ff = "ffmpeg -nostdin -hide_banner -loglevel error -y ";
        const std::string v = "-f lavfi -i testsrc2=s=160x88:r=60:d=";
        const std::string a = " -f lavfi -i sine=d=10 ";
        const std::string x = " -c:v libx264 -preset veryfast -bf 3 -g 60 ";
        const std::string cmds[] = {
            ff + v + "10" + a + x + "-c:a aac " + path("h264.mp4"),
            ff + "-i " + path("h264.mp4") + " -c copy " + path("h264.mkv"),
            ff + "-i " + path("h264.mp4") + " -c copy " + path("h264.ts"),
            // sound and picture in blocks of four seconds, far from each other
            ff + "-i " + path("h264.mp4") + " -c copy -chunk_duration 4000000 " + path("apart.mp4"),
            ff + v + "1" + x + path("short.mp4"),
            ff + v + "4 -c:v prores_ks " + path("prores.mov"),
            ff + v + "4 -c:v hap " + path("hap.mov"),
        };
        for (const auto& c : cmds) {
            if (std::system(c.c_str()) != 0) std::cerr << "clip not made: " << c << "\n";
        }
    }
};

struct Pkt {
    int64_t pts, dts, pos;
    int size;
    uint32_t sum;
    bool key;
    bool same(const Pkt& o) const { return pts == o.pts && size == o.size && sum == o.sum && key == o.key; }
};
Pkt describe(const AVPacket& p) {
    return {p.pts, p.dts, p.pos, p.size, static_cast<uint32_t>(av_adler32_update(1, p.data, p.size)), (p.flags & AV_PKT_FLAG_KEY) != 0};
}

struct File {
    AVFormatContext* ctx = nullptr;
    int stream = -1;
    explicit File(const std::string& path) {
        if (avformat_open_input(&ctx, path.c_str(), nullptr, nullptr) < 0) return;
        avformat_find_stream_info(ctx, nullptr);
        stream = av_find_best_stream(ctx, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    }
    ~File() { if (ctx) avformat_close_input(&ctx); }
    bool ok() const { return ctx && stream >= 0; }
    AVFormatContext* release() { AVFormatContext* c = ctx; ctx = nullptr; return c; }
};

// Every video packet of the file, read plainly.
std::vector<Pkt> plainRead(const std::string& path) {
    std::vector<Pkt> all;
    File f(path);
    if (!f.ok()) return all;
    AVPacket* p = av_packet_alloc();
    while (av_read_frame(f.ctx, p) >= 0) {
        if (p->stream_index == f.stream) all.push_back(describe(*p));
        av_packet_unref(p);
    }
    av_packet_free(&p);
    return all;
}

struct Reserved {
    std::shared_ptr<Disk> disk = std::make_shared<Disk>();
    std::shared_ptr<std::atomic<int>> closed = std::make_shared<std::atomic<int>>(0);
    PacketReserve r;
    AVPacket* p = av_packet_alloc();
    int stream = -1;

    bool open(const std::string& path, PacketReserve::Options o = {}) {
        File f(path);
        if (!f.ok()) return false;
        stream = f.stream;
        o.io = disk->io();
        AVFormatContext* ctx = f.release();
        auto n = closed;
        auto d = disk;   // the thread may outlive this object
        return r.open(ctx, stream, [ctx, n, d]() mutable { avformat_close_input(&ctx); ++*n; }, o);
    }
    ~Reserved() {
        disk->stop(false);
        r.close();
        av_packet_free(&p);
    }
    int read(Pkt& out) {
        const int ret = r.readPacket(p);
        if (ret >= 0) out = describe(*p);
        av_packet_unref(p);
        return ret;
    }
    // Nothing more is being read: full, or at the end.
    bool settle() { return waitFor([this] { return r.stats().idle; }, 10000); }
};

bool sameFrom(const std::vector<Pkt>& all, size_t from, size_t count, Reserved& r) {
    for (size_t i = from; i < from + count; ++i) {
        Pkt k{};
        const int ret = r.read(k);
        if (ret < 0 || !k.same(all[i])) {
            std::cerr << "packet " << i << ": ret " << ret << " pts " << k.pts << ", wanted " << all[i].pts << "\n";
            return false;
        }
    }
    return true;
}

// The last keyframe at or before frame time ts.
size_t keyBefore(const std::vector<Pkt>& all, int64_t ts) {
    size_t k = 0;
    for (size_t i = 0; i < all.size(); ++i) if (all[i].key && all[i].pts <= ts) k = i;
    return k;
}

// Where plain av_seek_frame lands.
int plainLanding(const std::string& path, const std::vector<Pkt>& all, int64_t ts) {
    File f(path);
    AVPacket* p = av_packet_alloc();
    int at = -1;
    if (av_seek_frame(f.ctx, f.stream, ts, AVSEEK_FLAG_BACKWARD) >= 0) {
        while (av_read_frame(f.ctx, p) >= 0) {
            const bool ours = p->stream_index == f.stream;
            const Pkt k = ours ? describe(*p) : Pkt{};
            av_packet_unref(p);
            if (!ours) continue;
            for (size_t i = 0; i < all.size(); ++i) if (all[i].same(k)) at = static_cast<int>(i);
            break;
        }
    }
    av_packet_free(&p);
    return at;
}

const char* const kAll[] = {"h264.mp4", "apart.mp4", "h264.mkv", "h264.ts", "prores.mov", "hap.mov"};

#define NEED_CLIPS() \
    if (!Clips::get().ok()) { std::cout << "(skipped: no ffmpeg) "; return true; }

} // namespace

REGISTER_TEST(PacketReserve_ReadsTheSameToTheEnd) {
    NEED_CLIPS();
    for (const char* name : kAll) {
        const auto all = plainRead(Clips::get().path(name));
        TEST_ASSERT(all.size() >= 200);
        for (double seconds : {0.0, 0.2, 3.0}) {
            Reserved r;
            PacketReserve::Options o;
            o.seconds = seconds;
            TEST_ASSERT(r.open(Clips::get().path(name), o));
            Pkt k{};
            size_t n = 0;
            int ret;
            while ((ret = r.r.readPacket(r.p)) >= 0) {
                const bool ours = r.p->stream_index == r.stream;
                k = describe(*r.p);
                av_packet_unref(r.p);
                if (!ours) { TEST_ASSERT(seconds == 0.0); continue; }
                TEST_ASSERT(n < all.size());
                TEST_ASSERT(k.same(all[n]) && k.dts == all[n].dts && k.pos == all[n].pos);
                ++n;
            }
            TEST_ASSERT_EQ(ret, AVERROR_EOF);
            TEST_ASSERT_EQ(n, all.size());
            TEST_ASSERT_EQ(r.read(k), AVERROR_EOF);   // and again
        }
    }
    return true;
}

// No thread to be had (the limit of threads of the process or of the unit): the
// file reads and seeks as with seconds = 0, it says so, and it takes no part of
// the total from the others.
REGISTER_TEST(PacketReserve_WithoutItsThreadReadsPlainly) {
    NEED_CLIPS();
    const std::string path = Clips::get().path("h264.mp4");
    const auto all = plainRead(path);
    Reserved other;
    TEST_ASSERT(other.open(path));
    const size_t part = other.r.stats().limitBytes;
    PacketReserve::Options o;
    o.beforeThread = [] { throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again)); };
    Reserved r;
    TEST_ASSERT(r.open(path, o));
    TEST_ASSERT(r.r.stats().noThread);
    TEST_ASSERT(!other.r.stats().noThread);
    TEST_ASSERT_EQ(other.r.stats().limitBytes, part);
    size_t n = 0;
    int others = 0;
    while (r.r.readPacket(r.p) >= 0) {
        if (r.p->stream_index != r.stream) ++others;
        else TEST_ASSERT(n < all.size() && describe(*r.p).same(all[n++]));
        av_packet_unref(r.p);
    }
    TEST_ASSERT_EQ(n, all.size());
    TEST_ASSERT(others > 0);                    // plain FFmpeg: the sound comes too, as with 0
    TEST_ASSERT(r.r.seek(all[90].pts, AVSEEK_FLAG_BACKWARD, r.stream) >= 0);
    TEST_ASSERT_EQ(r.r.stats().packets, size_t(0));
    r.r.close();
    TEST_ASSERT_EQ(r.closed->load(), 1);        // at once, by close()
    // the next file gets its thread again
    Reserved again;
    TEST_ASSERT(again.open(path));
    TEST_ASSERT(!again.r.stats().noThread);
    TEST_ASSERT(again.settle());
    return true;
}

REGISTER_TEST(PacketReserve_SeeksLandWhereFfmpegDoes) {
    NEED_CLIPS();
    for (const char* name : kAll) {
        const std::string path = Clips::get().path(name);
        const auto all = plainRead(path);
        const bool ts = std::string(name) == "h264.ts";
        // from the start: 1.5 s on (in hand), far on, back, the start, past the end
        const size_t far = all.size() * 3 / 4;
        const int64_t past = all.back().pts + (all.back().pts - all.front().pts);
        for (int64_t target : {all[90].pts, all[far].pts, all[30].pts, all[0].pts, past}) {
            for (bool inHand : {true, false}) {
                Reserved r;
                PacketReserve::Options o;
                if (!inHand) o.seconds = 0.05, o.minPackets = 1;
                TEST_ASSERT(r.open(path, o));
                TEST_ASSERT(r.settle());
                TEST_ASSERT(r.r.seek(target, AVSEEK_FLAG_BACKWARD, r.stream) >= 0);
                Pkt k{};
                TEST_ASSERT_EQ(r.read(k), 0);
                size_t at = 0;
                while (at < all.size() && !all[at].same(k)) ++at;
                TEST_ASSERT(at < all.size());
                const size_t best = keyBefore(all, target);
                const int plain = plainLanding(path, all, target);
                if (at != best && static_cast<int>(at) != plain && !ts) {
                    std::cerr << name << " target " << target << " landed at " << at << ", keyframe " << best << ", plain " << plain << "\n";
                    return false;
                }
                TEST_ASSERT(sameFrom(all, at + 1, std::min<size_t>(100, all.size() - at - 1), r));
            }
        }
        // the first of them was in hand, so it asked nothing of the file
        Reserved r;
        TEST_ASSERT(r.open(path));
        TEST_ASSERT(r.settle());
        TEST_ASSERT(r.r.seek(all[90].pts, AVSEEK_FLAG_BACKWARD, r.stream) >= 0);
        TEST_ASSERT_EQ(r.disk->seeks.load(), 0);
    }
    return true;
}

REGISTER_TEST(PacketReserve_ByteSeek) {
    NEED_CLIPS();
    const std::string path = Clips::get().path("h264.ts");
    const auto all = plainRead(path);
    size_t key = 1;
    while (key < all.size() && !all[key].key) ++key;
    Reserved r;
    TEST_ASSERT(r.open(path));
    TEST_ASSERT(r.settle());
    TEST_ASSERT(r.r.seek(all[key].pos, AVSEEK_FLAG_BACKWARD | AVSEEK_FLAG_BYTE, r.stream) >= 0);
    TEST_ASSERT_EQ(r.disk->seeks.load(), 0);
    return sameFrom(all, key, 100, r);
}

REGISTER_TEST(PacketReserve_ADiskPauseIsNotSeen) {
    NEED_CLIPS();
    const std::string path = Clips::get().path("h264.mp4");
    const auto all = plainRead(path);
    Reserved r;
    TEST_ASSERT(r.open(path));
    TEST_ASSERT(r.settle());
    const auto s = r.r.stats();
    TEST_ASSERT(s.seconds >= 2.99 && s.seconds < 3.1);
    r.disk->stop(true);
    const auto t = Clock::now();
    TEST_ASSERT(sameFrom(all, 0, s.packets, r));   // all that was in hand
    TEST_ASSERT(msSince(t) < 100);
    std::thread back([&r] { std::this_thread::sleep_for(std::chrono::milliseconds(200)); r.disk->stop(false); });
    const bool same = sameFrom(all, s.packets, 50, r);   // waits here, loses nothing
    const double waited = msSince(t);
    back.join();
    TEST_ASSERT(same);
    TEST_ASSERT(waited >= 190);
    return true;
}

REGISTER_TEST(PacketReserve_LoopWrapIsInHand) {
    NEED_CLIPS();
    for (const char* name : kAll) {
        const std::string path = Clips::get().path(name);
        const auto all = plainRead(path);
        for (size_t early : {size_t(0), size_t(30)}) {   // at the end, and 0.5 s before it
            Reserved r;
            TEST_ASSERT(r.open(path));
            r.r.setLoop(true);
            Pkt k{};
            for (int pass = 0; pass < 3; ++pass) {
                TEST_ASSERT(sameFrom(all, 0, all.size() - early - 60, r));
                TEST_ASSERT(r.settle());
                r.disk->stop(true);
                const int calls = r.disk->reads + r.disk->seeks;
                const auto t = Clock::now();
                TEST_ASSERT(sameFrom(all, all.size() - early - 60, 60, r));
                if (!early) {
                    TEST_ASSERT_EQ(r.read(k), AVERROR_EOF);
                    TEST_ASSERT_EQ(r.read(k), AVERROR_EOF);
                }
                TEST_ASSERT_EQ(r.r.seek(0, AVSEEK_FLAG_BACKWARD, r.stream), 0);
                Pkt first{};
                TEST_ASSERT_EQ(r.read(first), 0);
                TEST_ASSERT(first.same(all[0]));
                TEST_ASSERT(sameFrom(all, 1, 59, r));
                TEST_ASSERT(msSince(t) < 100);
                TEST_ASSERT(r.disk->reads + r.disk->seeks <= calls + 1);   // at most the one that is stuck
                r.disk->stop(false);
                TEST_ASSERT_EQ(r.r.seek(0, AVSEEK_FLAG_BACKWARD, r.stream) >= 0, true);
            }
        }
    }
    return true;
}

REGISTER_TEST(PacketReserve_LoopSwitchedOnAtTheEnd) {
    NEED_CLIPS();
    const std::string path = Clips::get().path("short.mp4");
    const auto all = plainRead(path);
    Reserved r;
    TEST_ASSERT(r.open(path));
    TEST_ASSERT(r.settle());
    TEST_ASSERT_EQ(r.r.stats().packets, all.size());   // once, and no more
    r.r.setLoop(true);
    TEST_ASSERT(waitFor([&] { return r.r.stats().packets > 2 * all.size(); }));
    Pkt k{};
    for (int pass = 0; pass < 20; ++pass) {
        TEST_ASSERT(sameFrom(all, 0, all.size(), r));
        TEST_ASSERT_EQ(r.read(k), AVERROR_EOF);
        TEST_ASSERT(r.r.seek(0, AVSEEK_FLAG_BACKWARD, r.stream) >= 0);
    }
    return true;
}

REGISTER_TEST(PacketReserve_SkippedFramesAreInHand) {
    NEED_CLIPS();
    struct Case { const char* name; size_t skip; };
    for (const Case c : {Case{"prores.mov", 1}, Case{"prores.mov", 20}, Case{"hap.mov", 1}, Case{"hap.mov", 20}, Case{"h264.mp4", 70}}) {
        const std::string path = Clips::get().path(c.name);
        const auto all = plainRead(path);
        Reserved r;
        TEST_ASSERT(r.open(path));
        TEST_ASSERT(sameFrom(all, 0, 11, r));
        TEST_ASSERT(r.settle());
        r.disk->stop(true);
        const auto t = Clock::now();
        const int64_t target = all[10 + 1 + c.skip].pts;
        TEST_ASSERT_EQ(r.r.seek(target, AVSEEK_FLAG_BACKWARD, r.stream), 0);
        TEST_ASSERT(sameFrom(all, keyBefore(all, target), 20, r));
        TEST_ASSERT(msSince(t) < 100);
        TEST_ASSERT_EQ(r.disk->seeks.load(), 0);
    }
    return true;
}

REGISTER_TEST(PacketReserve_CloseNeverWaitsForTheDisk) {
    NEED_CLIPS();
    const std::string path = Clips::get().path("h264.mp4");
    const auto all = plainRead(path);
    TEST_ASSERT(PacketReserve::waitForClosedFiles(5000));
    const int files = openFiles();
    enum { Idle, Reading, Seeking, InsideSeek };
    for (int what : {Idle, Reading, Seeking, InsideSeek}) {
      // The disk is stopped for good, so any wait for it would never end. The
      // fastest of five is the cost of closing, without the load of the machine.
      double fastest = 1e9;
      for (int round = 0; round < 5; ++round) {
        auto r = std::make_unique<Reserved>();
        TEST_ASSERT(r->open(path));
        TEST_ASSERT(r->settle());
        auto disk = r->disk;
        auto closed = r->closed;
        std::atomic<int> ret{1};
        std::thread user;
        if (what == InsideSeek) {
            disk->stop(true);
            user = std::thread([&] { ret = r->r.seek(all[400].pts, AVSEEK_FLAG_BACKWARD, r->stream); });
            TEST_ASSERT(waitFor([&] { return disk->waitingSeek > 0; }));
        } else {
            disk->stop(true);
            Pkt k{};
            TEST_ASSERT_EQ(r->read(k), 0);
            TEST_ASSERT(waitFor([&] { return disk->waiting > 0; }));
            if (what == Reading) user = std::thread([&] { Pkt q{}; while ((ret = r->read(q)) >= 0) {} });
            if (what == Seeking) user = std::thread([&] { ret = r->r.seek(all[400].pts, AVSEEK_FLAG_BACKWARD, r->stream); });
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        // as the decoders do it: release the decode thread, join it, close
        const auto t = Clock::now();
        r->r.abort();
        if (user.joinable()) { user.join(); TEST_ASSERT_EQ(ret.load(), AVERROR_EXIT); }
        r->r.close();
        fastest = std::min(fastest, msSince(t));
        TEST_ASSERT_EQ(closed->load(), 0);                       // the file is still in use...
        TEST_ASSERT(!PacketReserve::waitForClosedFiles(20));
        disk->stop(false);
        TEST_ASSERT(PacketReserve::waitForClosedFiles(5000));    // ...and closed once the disk answers
        TEST_ASSERT_EQ(closed->load(), 1);
        r.reset();
        TEST_ASSERT_EQ(openFiles(), files);
      }
      if (fastest >= 5) std::cerr << "close took " << fastest << " ms, case " << what << "\n";
      TEST_ASSERT(fastest < 5);
    }
    return true;
}

REGISTER_TEST(PacketReserve_ErrorsComeInOrderAndOneAtATime) {
    NEED_CLIPS();
    const std::string path = Clips::get().path("h264.mp4");
    const auto all = plainRead(path);
    Reserved r;
    TEST_ASSERT(r.open(path));
    TEST_ASSERT(r.settle());
    const size_t good = r.r.stats().packets;
    r.disk->failing = true;
    TEST_ASSERT(sameFrom(all, 0, good, r));   // what was read before the error
    Pkt k{};
    for (int i = 0; i < 60; ++i) TEST_ASSERT_EQ(r.read(k), AVERROR(EIO));
    TEST_ASSERT(r.settle());
    const int reads = r.disk->reads;
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    TEST_ASSERT(r.disk->reads == reads);       // no busy loop
    r.disk->failing = false;
    TEST_ASSERT_EQ(r.read(k), AVERROR(EIO));   // the one in hand
    return sameFrom(all, good, 50, r);
}

REGISTER_TEST(PacketReserve_SixteenShareTheLimit) {
    NEED_CLIPS();
    for (const char* name : {"h264.mp4", "h264.mkv", "h264.ts", "short.mp4", "prores.mov"}) {
        const std::string path = Clips::get().path(name);
        const auto all = plainRead(path);
        const bool loop = std::string(name) == "short.mp4";
        // four of them fill the total
        size_t whole = 0;
        { Reserved one; TEST_ASSERT(one.open(path)); one.r.setLoop(loop); TEST_ASSERT(one.settle()); whole = one.r.stats().bytes; }
        const size_t limit = 4 * whole;
        PacketReserve::setTotalLimit(limit);
        std::vector<std::unique_ptr<Reserved>> rs;
        for (int i = 0; i < 16; ++i) {
            rs.push_back(std::make_unique<Reserved>());
            TEST_ASSERT(rs.back()->open(path));
            rs.back()->r.setLoop(loop);
            if (i < 4) TEST_ASSERT(rs.back()->settle());
        }
        size_t largest = 0, sum = 0;
        for (const auto& k : all) largest = std::max(largest, static_cast<size_t>(k.size) + 512);
        for (auto& r : rs) TEST_ASSERT(r->settle());
        for (auto& r : rs) sum += r->r.stats().bytes;
        if (sum > limit + 16 * largest) std::cerr << name << ": " << sum << " bytes in hand, limit " << limit << "\n";
        TEST_ASSERT(sum <= limit + 16 * largest);
        TEST_ASSERT(rs[0]->r.stats().packets >= 8);
        Pkt k{};
        for (int pass = 0; pass < (loop ? 5 : 1); ++pass) {   // the first was cut
            TEST_ASSERT(sameFrom(all, 0, all.size(), *rs[0]));
            TEST_ASSERT_EQ(rs[0]->read(k), AVERROR_EOF);
            if (loop) TEST_ASSERT(rs[0]->r.seek(0, AVSEEK_FLAG_BACKWARD, rs[0]->stream) >= 0);
        }
        rs.clear();
        PacketReserve::setTotalLimit(0);
    }
    return true;
}

// One is read without a stop while fifteen more open and close beside it.
REGISTER_TEST(PacketReserve_ReadWhileItIsCut) {
    NEED_CLIPS();
    for (const char* name : {"h264.mp4", "h264.ts", "short.mp4"}) {
        const std::string path = Clips::get().path(name);
        const auto all = plainRead(path);
        const bool loop = std::string(name) == "short.mp4";
        size_t whole = 0;
        { Reserved one; TEST_ASSERT(one.open(path)); one.r.setLoop(loop); TEST_ASSERT(one.settle()); whole = one.r.stats().bytes; }
        PacketReserve::setTotalLimit(2 * whole);
        Reserved r;
        TEST_ASSERT(r.open(path));
        r.r.setLoop(loop);
        TEST_ASSERT(r.settle());
        std::atomic<bool> done{false};
        std::atomic<bool> same{true};
        std::atomic<int> cuts{0}, passes{0};
        std::thread reader([&] {
            // Uncut, there is one seek for each pass and for each one read ahead; each cut
            // adds its own. On a slow machine cuts are few: go on until there were some.
            const auto t = Clock::now();
            auto enough = [&] { return passes >= (loop ? 20 : 4) && cuts >= 2 && r.disk->seeks > passes + 4; };
            for (; !enough() && same && msSince(t) < 30000; ++passes) {
                for (size_t i = 0; i < all.size() && same; i += 10) {
                    if (!sameFrom(all, i, std::min<size_t>(10, all.size() - i), r)) same = false;
                    std::this_thread::sleep_for(std::chrono::microseconds(500));
                }
                Pkt k{};
                if (same && r.read(k) != AVERROR_EOF) same = false;
                if (same && r.r.seek(0, AVSEEK_FLAG_BACKWARD, r.stream) < 0) same = false;
            }
            done = true;
        });
        bool opened = true;
        while (!done) {
            std::vector<std::unique_ptr<Reserved>> others;
            for (int i = 0; i < 15 && !done; ++i) {
                others.push_back(std::make_unique<Reserved>());
                opened = others.back()->open(path) && opened;
            }
            ++cuts;
        }
        reader.join();
        PacketReserve::setTotalLimit(0);
        TEST_ASSERT(opened);
        TEST_ASSERT(same.load());
        TEST_ASSERT(r.disk->seeks > passes + 4);
    }
    return true;
}

// Reads, seeks, wraps and cuts at random, against the list of packets of the file.
REGISTER_TEST(PacketReserve_AtRandom) {
    NEED_CLIPS();
    const char* seedText = std::getenv("VC_RESERVE_SEED");
    const unsigned seed = seedText ? static_cast<unsigned>(std::atoi(seedText)) : 1u;
    for (const char* name : {"h264.mp4", "apart.mp4", "h264.mkv", "h264.ts", "short.mp4", "prores.mov", "hap.mov"}) {
        const std::string path = Clips::get().path(name);
        const auto all = plainRead(path);
        const bool ts = std::string(name) == "h264.ts";
        std::map<int64_t, int> landing;
        std::mt19937 rng(seed);
        auto dice = [&rng](size_t n) { return static_cast<size_t>(rng() % n); };
        Reserved r;
        TEST_ASSERT(r.open(path));
        r.r.setLoop(true);
        size_t next = 0;   // the packet that must come now
        std::string log;
        auto fail = [&](const std::string& why) {
            std::cerr << name << " seed " << seed << ": " << why << "\n  last steps:" << log.substr(log.size() > 400 ? log.size() - 400 : 0) << "\n";
            PacketReserve::setTotalLimit(0);
            return false;
        };
        for (int step = 0; step < 400; ++step) {
            const size_t what = dice(10);
            if (what < 6) {
                size_t n = 1 + dice(what < 3 ? 5 : 150);
                log += " read" + std::to_string(n);
                for (; n > 0; --n) {
                    Pkt k{};
                    const int ret = r.read(k);
                    if (next == all.size()) {
                        if (ret != AVERROR_EOF) return fail("no end mark, ret " + std::to_string(ret));
                        break;
                    }
                    if (ret < 0) return fail("ret " + std::to_string(ret) + " at " + std::to_string(next));
                    if (!k.same(all[next])) return fail("wrong packet at " + std::to_string(next));
                    ++next;
                }
            } else if (what < 9) {
                const size_t frame = what == 6 ? 0 : dice(all.size());
                const int64_t t = all[frame].pts;
                log += " seek" + std::to_string(frame);
                if (r.r.seek(frame ? t : 0, AVSEEK_FLAG_BACKWARD, r.stream) < 0) return fail("seek failed");
                Pkt k{};
                if (r.read(k) < 0) return fail("nothing after a seek");
                size_t at = 0;
                while (at < all.size() && !all[at].same(k)) ++at;
                if (at == all.size()) return fail("a packet that is not in the file");
                if (!landing.count(t)) landing[t] = plainLanding(path, all, t);
                if (!ts && at != keyBefore(all, t) && static_cast<int>(at) != landing[t]) {
                    return fail("landed at " + std::to_string(at) + ", plain " + std::to_string(landing[t]));
                }
                next = at + 1;
            } else {
                const size_t b = dice(3) ? 20000 + dice(400000) : 0;
                log += " limit" + std::to_string(b);
                PacketReserve::setTotalLimit(b);
            }
        }
        PacketReserve::setTotalLimit(0);
    }
    return true;
}
