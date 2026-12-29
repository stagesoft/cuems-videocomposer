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

// The disk reserve inside the two decoders that read ahead, its journal lines
// and its flag (1amfwm7q13a, plan cuems-RELATIONS
// Plans/2026-12-28-vc-disk-reserve-1amfwm7q13a.md, step 2). PacketReserve by
// itself is in TestPacketReserve.cpp.

#include "TestFramework.h"
#include "ReserveTestDisk.h"
#include "../config/ConfigurationManager.h"
#include "../input/AsyncDecodeQueue.h"
#include "../input/AsyncHapDecoder.h"
#include "../input/DiskReserveLog.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

extern "C" {
#include <libavutil/adler32.h>
}

using namespace videocomposer;
using namespace videocomposer::test;
using namespace videocomposer::reservetest;

namespace {

constexpr int64_t FRAMES = 120;   // 2 s at 60 fps

struct Clips {
    std::string dir;
    Clips() {
        if (std::system("ffmpeg -version >/dev/null 2>&1") != 0) return;
        char tmpl[] = "/tmp/vc-diskreserve-XXXXXX";
        if (const char* d = mkdtemp(tmpl)) dir = d;
        const std::string in = "ffmpeg -nostdin -hide_banner -loglevel error -y -f lavfi -i testsrc2=s=160x88:r=60:d=2 ";
        if (std::system((in + "-c:v mpeg4 -g 30 -bf 2 -q:v 5 " + dir + "/gop.mp4").c_str()) != 0) { dir.clear(); return; }
        for (const char* c : {"-c:v hap #/hap.mov", "-c:v hap -frames:v 4 #/hap4.mov", "-c:v hap -frames:v 10 #/hap10.mov"}) {
            std::string cmd = in + c;
            cmd.replace(cmd.find('#'), 1, dir);
            if (std::system(cmd.c_str()) != 0) { dir.clear(); return; }
        }
    }
    ~Clips() { if (!dir.empty()) (void)!std::system(("rm -rf " + dir).c_str()); }
    static const Clips& get() { static Clips c; return c; }
};
#define NEED_CLIPS() \
    if (Clips::get().dir.empty()) { std::cout << "(skipped: no ffmpeg) "; return true; }

struct Shown {
    int64_t number = -1;
    uint32_t sum = 0;
    bool operator==(const Shown& o) const { return number == o.number && sum == o.sum; }
};

// The two decoders behind one face.
struct Queue {
    static constexpr const char* name = "AsyncDecodeQueue";
    AsyncDecodeQueue d;
    bool open() { return d.open(Clips::get().dir + "/gop.mp4"); }
    void loop() { d.setLoopMode(true, FRAMES); }
    Shown frame(int64_t n, int waitMs) {
        Shown s;
        if (AVFrame* f = d.getFrame(n, s.number, waitMs)) {
            for (int y = 0; y < f->height; ++y) s.sum = av_adler32_update(s.sum, f->data[0] + y * f->linesize[0], f->width);
        }
        return s;
    }
    int errors() const { return d.consecutiveErrors(); }
};
struct Hap {
    static constexpr const char* name = "AsyncHapDecoder";
    AsyncHapDecoder d;
    bool open(const char* clip = "/hap.mov") { return d.open(Clips::get().dir + clip); }
    void loop() { d.setLoopMode(true); }
    Shown frame(int64_t n, int waitMs) {
        Shown s;
        if (const HapDecodedFrame* f = d.getFrame(n, waitMs)) {
            s.number = f->frameNumber;
            s.sum = av_adler32_update(0, f->textures[0].data.data(), f->textures[0].data.size());
        }
        return s;
    }
    int errors() const { return 0; }
};

PacketReserve::Options reserve(double seconds, const std::shared_ptr<Disk>& disk) {
    PacketReserve::Options o;
    o.seconds = seconds;
    // the reserve's thread may outlive the test: it keeps the disk alive
    const PacketReserve::Io io = disk->io();
    o.io.read = [disk, io](AVFormatContext* c, AVPacket* p) { return io.read(c, p); };
    o.io.seek = [disk, io](AVFormatContext* c, int s, int64_t t, int f) { return io.seek(c, s, t, f); };
    return o;
}

template <typename Decoder>
bool playsTheSame() {
    std::vector<Shown> shown[2];
    for (int on : {0, 1}) {
        auto disk = std::make_shared<Disk>();
        Decoder d;
        d.d.setReserveOptions(reserve(on ? 3.0 : 0.0, disk));
        TEST_ASSERT(d.open());
        d.loop();
        std::vector<int64_t> ask;
        for (int pass = 0; pass < 3; ++pass) for (int64_t n = 0; n < FRAMES; ++n) ask.push_back(n);
        for (int64_t n = 0; n < 20; ++n) ask.push_back(n);
        for (int64_t n = 90; n < 110; ++n) ask.push_back(n);   // forward, over a keyframe
        for (int64_t n = 40; n < 70; ++n) ask.push_back(n);    // back
        for (int64_t n : ask) {
            shown[on].push_back(d.frame(n, 3000));
            if (shown[on].back().number != n) {
                std::cerr << Decoder::name << ", reserve " << on << ": asked for " << n << ", got " << shown[on].back().number << "\n";
                return false;
            }
        }
        TEST_ASSERT_EQ(d.errors(), 0);
    }
    TEST_ASSERT(shown[0] == shown[1]);
    return true;
}

// 2.5 s of a looped 2 s clip with the disk stopped: over the end and into the
// next pass. The same without a reserve sticks at once. With a period shorter
// than the clip the target wraps before the end of the file.
template <typename Decoder>
bool playsOnWithTheDiskStopped(int64_t period) {
    for (int on : {1, 0}) {
        auto disk = std::make_shared<Disk>();
        Decoder d;
        d.d.setReserveOptions(reserve(on ? 3.0 : 0.0, disk));
        TEST_ASSERT(d.open());
        d.loop();
        TEST_ASSERT_EQ(d.frame(0, 3000).number, 0);
        if (on) TEST_ASSERT(waitFor([&] { return d.d.reserveStatsForTesting().idle; }));
        disk->stop(true);
        int64_t late = -1;
        for (int64_t i = 1; i <= 150 && late < 0; ++i) {
            if (d.frame(i % period, on ? 1000 : 50).number != i % period) late = i;
        }
        if (on && late >= 0) std::cerr << Decoder::name << ": frame " << late << " did not come\n";
        disk->stop(false);
        TEST_ASSERT(on ? late < 0 : (late > 0 && late < 30));
        TEST_ASSERT_EQ(d.errors(), 0);
    }
    return true;
}

// AC2 d): 1 and 20 frames on, and over keyframes, with the disk stopped.
template <typename Decoder>
bool skipsWithTheDiskStopped() {
    auto disk = std::make_shared<Disk>();
    Decoder d;
    d.d.setReserveOptions(reserve(3.0, disk));
    TEST_ASSERT(d.open());
    TEST_ASSERT_EQ(d.frame(0, 3000).number, 0);
    TEST_ASSERT(waitFor([&] { return d.d.reserveStatsForTesting().idle; }));
    disk->stop(true);
    const int seeks = disk->seeks;
    bool all = true;
    for (int64_t n : {2, 22, 42, 95, 97}) all = all && d.frame(n, 1000).number == n;
    const int seeksNow = disk->seeks;
    disk->stop(false);
    TEST_ASSERT(all);
    TEST_ASSERT_EQ(seeksNow, seeks);
    return true;
}

// AC2 e): close() while the decoder waits for the disk, in a read and in a seek.
template <typename Decoder>
bool closeDoesNotWait() {
    TEST_ASSERT(PacketReserve::waitForClosedFiles(5000));
    const int files = openFiles();
    for (bool inSeek : {false, true}) {
        double fastest = 1e9;   // of five: without the load of the machine
        for (int round = 0; round < 5; ++round) {
            auto disk = std::make_shared<Disk>();
            Decoder d;
            // so little in hand that no target further on is there
            auto o = reserve(0.1, disk);
            TEST_ASSERT((d.d.setReserveOptions(o), d.open()));
            TEST_ASSERT_EQ(d.frame(0, 3000).number, 0);
            // The decoder has its 8 frames and the reserve is full: neither reads.
            TEST_ASSERT(waitFor([&] { return d.d.getQueueSize() >= 8 && d.d.reserveStatsForTesting().idle; }));
            disk->stop(true);
            if (inSeek) {
                d.d.seek(90);
                TEST_ASSERT(waitFor([&] { return disk->waitingSeek > 0; }));
            } else {
                // use up what is in hand; then the decoder is inside readPacket()
                for (int64_t n = 1; d.frame(n, 100).number == n; ++n) {}
                TEST_ASSERT(waitFor([&] { return disk->waiting > 0 && d.d.reserveStatsForTesting().packets == 0; }));
            }
            const auto t = Clock::now();
            d.d.close();
            fastest = std::min(fastest, msSince(t));
            TEST_ASSERT_EQ(d.errors(), 0);                       // leaving is not a decode error
            TEST_ASSERT(!PacketReserve::waitForClosedFiles(5));  // the file waits for the disk, not the decoder
            disk->stop(false);
            TEST_ASSERT(PacketReserve::waitForClosedFiles(5000));
            TEST_ASSERT_EQ(openFiles(), files);
        }
        if (fastest >= 5) std::cerr << Decoder::name << ": close took " << fastest << " ms, in a seek: " << inSeek << "\n";
        TEST_ASSERT(fastest < 5);
    }
    return true;
}

} // namespace

REGISTER_TEST(DiskReserve_QueuePlaysTheSame) { NEED_CLIPS(); return playsTheSame<Queue>(); }
REGISTER_TEST(DiskReserve_HapPlaysTheSame) { NEED_CLIPS(); return playsTheSame<Hap>(); }
REGISTER_TEST(DiskReserve_QueuePlaysOnWithTheDiskStopped) { NEED_CLIPS(); return playsOnWithTheDiskStopped<Queue>(FRAMES) && playsOnWithTheDiskStopped<Queue>(FRAMES - 30); }
REGISTER_TEST(DiskReserve_HapPlaysOnWithTheDiskStopped) { NEED_CLIPS(); return playsOnWithTheDiskStopped<Hap>(FRAMES) && playsOnWithTheDiskStopped<Hap>(FRAMES - 30); }

REGISTER_TEST(DiskReserve_QueueSkipsWithTheDiskStopped) { NEED_CLIPS(); return skipsWithTheDiskStopped<Queue>(); }
REGISTER_TEST(DiskReserve_HapSkipsWithTheDiskStopped) { NEED_CLIPS(); return skipsWithTheDiskStopped<Hap>(); }

// The start of the next pass is decoded while the last frames are on screen,
// so frame 0 is there at the wrap without any wait. Before 1amfwm7q13a the
// decoder threw those frames away as stale and lost one frame at every wrap.
REGISTER_TEST(DiskReserve_HapWrapIsReady) {
    NEED_CLIPS();
    for (double seconds : {0.0, 3.0}) {
        for (auto [clip, frames] : {std::pair<const char*, int64_t>{"/hap.mov", FRAMES}, {"/hap10.mov", 10}, {"/hap4.mov", 4}}) {
            Hap h;
            h.d.setReserveOptions(reserve(seconds, std::make_shared<Disk>()));
            TEST_ASSERT(h.open(clip));
            h.loop();
            for (int pass = 0; pass < 5; ++pass) {
                for (int64_t n = 0; n < frames; ++n) {
                    // at the wrap no wait at all
                    const int64_t got = h.frame(n, n == 0 && pass ? 0 : 3000).number;
                    if (got != n) std::cerr << clip << ", reserve " << seconds << ", pass " << pass << ": asked for " << n << ", got " << got << "\n";
                    TEST_ASSERT_EQ(got, n);
                }
                TEST_ASSERT(waitFor([&] { return h.d.hasFrame(0) && h.d.hasFrame(std::min<int64_t>(frames - 1, 4)); }));
            }
            // and the last frame is still what is shown until the target wraps
            TEST_ASSERT_EQ(h.frame(frames - 1, 0).number, frames - 1);
        }
    }
    return true;
}
REGISTER_TEST(DiskReserve_QueueCloseDoesNotWait) { NEED_CLIPS(); return closeDoesNotWait<Queue>(); }
REGISTER_TEST(DiskReserve_HapCloseDoesNotWait) { NEED_CLIPS(); return closeDoesNotWait<Hap>(); }

REGISTER_TEST(DiskReserve_JournalLines) {
    using Level = DiskReserveLog::Level;
    DiskReserveLog log;
    auto now = DiskReserveLog::Clock::now();
    PacketReserve::Stats s;
    s.seconds = 1.0;
    TEST_ASSERT(log.next(s, now).level == Level::None);       // filling for the first time
    s.seconds = s.fullSeconds = 3.0;
    s.bytes = 5600000;
    s.idle = true;
    TEST_ASSERT_EQ(log.next(s, now).text, std::string("3.0 s, 5.6 MB"));
    TEST_ASSERT(log.next(s, now).level == Level::None);       // once
    s.idle = false;
    s.seconds = 1.6;
    TEST_ASSERT(log.next(s, now).level == Level::None);
    s.seconds = 1.2;
    TEST_ASSERT_EQ(log.next(s, now).text, std::string("the disk paused, 1.2 of 3.0 s left"));
    now += std::chrono::seconds(9);
    TEST_ASSERT(log.next(s, now).level == Level::None);       // at most one every 10 s
    now += std::chrono::seconds(1);
    TEST_ASSERT(log.next(s, now).level == Level::Info);
    s.seconds = s.fullSeconds = 0.0;
    s.waits = 1;
    s.lastWaitMs = 812.4;
    const auto line = log.next(s, now);
    TEST_ASSERT(line.level == Level::Warning);
    TEST_ASSERT_EQ(line.text, std::string("used up, the decoder waited 812 ms for the disk"));
    TEST_ASSERT(log.next(s, now).level == Level::None);
    // the last seconds of a clip that does not loop: less and less, and idle
    s.fullSeconds = 3.0;
    s.seconds = 1.0;
    s.idle = true;
    now += std::chrono::seconds(60);
    TEST_ASSERT(log.next(s, now).level == Level::None);
    // very little in hand even when full (many large files): no line for each dip
    s.idle = false;
    s.fullSeconds = 0.13;
    s.seconds = 0.02;
    TEST_ASSERT(log.next(s, now).level == Level::None);
    // no thread, no reserve: one line for each file, not one for each turn
    s = {};
    s.noThread = true;
    for (int file = 0; file < 2; ++file) {
        log.reset();
        const auto none = log.next(s, now);
        TEST_ASSERT(none.level == Level::Warning);
        TEST_ASSERT_EQ(none.text, std::string("none, its thread could not be created: a pause of the disk can be seen"));
        TEST_ASSERT(log.next(s, now).level == Level::None);
    }
    return true;
}

REGISTER_TEST(DiskReserve_Flag) {
    auto parse = [](std::vector<std::string> args, double& seconds) {
        args.insert(args.begin(), "cuems-videocomposer");
        std::vector<char*> argv;
        for (auto& a : args) argv.push_back(&a[0]);
        ConfigurationManager c;
        const int ret = c.parseCommandLine(static_cast<int>(argv.size()), argv.data());
        seconds = c.getDouble("disk_reserve", 3.0);
        return ret;
    };
    double s = -1;
    TEST_ASSERT(parse({}, s) == 0 && s == 3.0);
    TEST_ASSERT(parse({"--disk-reserve=0"}, s) == 0 && s == 0.0);
    TEST_ASSERT(parse({"--disk-reserve=2.5"}, s) == 0 && s == 2.5);
    TEST_ASSERT(parse({"--disk-reserve", "10"}, s) == 0 && s == 10.0);
    for (const char* bad : {"--disk-reserve", "--disk-reserve=", "--disk-reserve=11", "--disk-reserve=-1", "--disk-reserve=3s",
                            "--disk-reserve=nan", "--disk-reserve=off"}) {
        TEST_ASSERT_EQ(parse({bad}, s), 2);
    }
    return true;
}
