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

// The disk reserve of a video decoded by software (1amfwm7q13a, plan
// cuems-RELATIONS Plans/2026-12-28-vc-disk-reserve-1amfwm7q13a.md, step 4).
// It is decoded on the render thread, so here a wait for the disk stops every
// output.

#include "TestFramework.h"
#include "ReserveTestDisk.h"
#include "../input/VideoFileInput.h"
#include "../video/FrameBuffer.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

extern "C" {
#include <libavutil/adler32.h>
}

using namespace videocomposer;
using namespace videocomposer::test;
using namespace videocomposer::reservetest;

namespace {

constexpr int64_t FRAMES = 120;   // 2 s at 60 fps; but for ProRes, a keyframe every 30

struct Clips {
    std::string dir;
    std::vector<std::string> names;
    Clips() {
        if (std::system("ffmpeg -version >/dev/null 2>&1") != 0) return;
        char tmpl[] = "/tmp/vc-softreserve-XXXXXX";
        if (const char* d = mkdtemp(tmpl)) dir = d;
        const std::string in = "ffmpeg -nostdin -hide_banner -loglevel error -y -f lavfi -i testsrc2=s=160x88:r=60:d=2 ";
        for (const char* c : {"-c:v prores_ks -profile:v 3 #prores.mov", "-c:v libx264 -g 30 -bf 2 -sc_threshold 0 #h264.mp4",
                              "-c:v libx264 -g 30 -bf 2 -sc_threshold 0 #h264.mkv"}) {
            std::string cmd = in + c;
            const auto at = cmd.find('#');
            names.push_back("/" + cmd.substr(at + 1));
            cmd.replace(at, 1, dir + "/");
            if (std::system(cmd.c_str()) != 0) { (void)!std::system(("rm -rf " + dir).c_str()); dir.clear(); return; }
        }
    }
    ~Clips() { if (!dir.empty()) (void)!std::system(("rm -rf " + dir).c_str()); }
    static const Clips& get() { static Clips c; return c; }
};
#define NEED_CLIPS() \
    if (Clips::get().dir.empty()) { std::cout << "(skipped: no ffmpeg, prores_ks or libx264) "; return true; }

PacketReserve::Options reserve(double seconds, const std::shared_ptr<Disk>& disk) {
    PacketReserve::Options o;
    o.seconds = seconds;
    // the reserve's thread may outlive the test: it keeps the disk alive
    const PacketReserve::Io io = disk->io();
    o.io.read = [disk, io](AVFormatContext* c, AVPacket* p) { return io.read(c, p); };
    o.io.seek = [disk, io](AVFormatContext* c, int s, int64_t t, int f) { return io.seek(c, s, t, f); };
    return o;
}

struct Soft {
    VideoFileInput in;
    FrameBuffer buffer;
    std::shared_ptr<Disk> disk = std::make_shared<Disk>();
    bool open(const std::string& clip, double seconds, bool noIndex = false) {
        in.setHardwareDecodePreference(VideoFileInput::HardwareDecodePreference::SOFTWARE_ONLY);
        in.setNoIndex(noIndex);
        in.setReserveOptions(reserve(seconds, disk));
        return in.open(Clips::get().dir + clip);
    }
    /// The checksum of the picture; 0 when there is none.
    uint32_t frame(int64_t n) {
        if (!in.readFrame(n, buffer)) return 0;
        return av_adler32_update(1, buffer.data(), static_cast<size_t>(buffer.info().width) * buffer.info().height * 4);
    }
    bool filled() { return waitFor([this] { return in.reserveStatsForTesting().idle; }); }
};

// readFrame() waits for the disk on this very thread: let it go on after a
// while, and remember that it was needed.
class Stopped {
public:
    Stopped(std::shared_ptr<Disk> d, int ms) : disk_(std::move(d)) {
        disk_->stop(true);
        thread_ = std::thread([this, ms] {
            const auto t = Clock::now();
            while (!done_ && msSince(t) < ms) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            needed_ = !done_;
            disk_->stop(false);
        });
    }
    ~Stopped() { finish(); }
    /// True when the frames came without the disk.
    bool finish() {
        done_ = true;
        if (thread_.joinable()) thread_.join();
        return !needed_;
    }

private:
    std::shared_ptr<Disk> disk_;
    std::atomic<bool> done_{false}, needed_{false};
    std::thread thread_;
};

/// The pictures of a clip, one after the other, without a reserve.
std::vector<uint32_t> pictures(const std::string& clip) {
    std::vector<uint32_t> p;
    Soft s;
    if (!s.open(clip, 0.0)) return p;
    for (int64_t n = 0; n < FRAMES; ++n) p.push_back(s.frame(n));
    return p;
}

} // namespace

REGISTER_TEST(SoftwareReserve_PlaysTheSame) {
    NEED_CLIPS();
    std::vector<int64_t> ask;
    for (int pass = 0; pass < 3; ++pass) for (int64_t n = 0; n < FRAMES; ++n) ask.push_back(n);
    for (int64_t n = 0; n < FRAMES; n += 2) ask.push_back(n);      // every other frame
    for (int64_t n = 0; n < FRAMES; n += 20) ask.push_back(n);
    for (int64_t n = 25; n < 35; ++n) ask.push_back(n);            // back
    for (int64_t n = 95; n < 110; ++n) ask.push_back(n);           // on, over two keyframes
    for (int64_t n = 60; n > 50; --n) ask.push_back(n);
    for (const auto& clip : Clips::get().names) {
        const auto right = pictures(clip);
        TEST_ASSERT_EQ(right.size(), size_t(FRAMES));
        for (size_t n = 0; n < right.size(); ++n) TEST_ASSERT(right[n] != 0 && (n == 0 || right[n] != right[n - 1]));
        for (double seconds : {0.0, 0.1, 3.0}) {
            Soft s;
            TEST_ASSERT(s.open(clip, seconds));
            s.in.setLoopMode(true, FRAMES);
            for (int64_t n : ask) {
                if (s.frame(n) == right[n]) continue;
                std::cerr << clip << ", reserve " << seconds << ": the picture of frame " << n << " is not the right one\n";
                return false;
            }
            TEST_ASSERT_EQ(s.disk->reads > 0, seconds > 0.0);
        }
    }
    return true;
}

// Without an index every jump seeks by time.
REGISTER_TEST(SoftwareReserve_PlaysTheSameWithoutAnIndex) {
    NEED_CLIPS();
    for (const auto& clip : Clips::get().names) {
        std::vector<uint32_t> shown[2];
        for (int on : {0, 1}) {
            Soft s;
            TEST_ASSERT(s.open(clip, on ? 3.0 : 0.0, true));
            for (int64_t n : {0, 1, 2, 3, 40, 41, 42, 100, 101, 10, 11, 60, 0, 1}) {
                shown[on].push_back(s.frame(n));
                TEST_ASSERT(shown[on].back() != 0);
            }
        }
        TEST_ASSERT(shown[0] == shown[1]);
    }
    return true;
}

// 2.5 s of a looped 2 s clip with the disk stopped, over the end of the file,
// and with a period 0.5 s shorter than the clip. With little in hand it sticks.
REGISTER_TEST(SoftwareReserve_PlaysOnWithTheDiskStopped) {
    NEED_CLIPS();
    for (const auto& clip : Clips::get().names) {
        const auto right = pictures(clip);
        for (int64_t period : {FRAMES, FRAMES - 30}) {
            for (double seconds : {3.0, 0.1}) {
                Soft s;
                TEST_ASSERT(s.open(clip, seconds));
                s.in.setLoopMode(true, FRAMES);
                TEST_ASSERT(s.frame(0) == right[0]);
                TEST_ASSERT(s.filled());
                const int seeks = s.disk->seeks;
                Stopped stopped(s.disk, seconds > 1 ? 10000 : 200);
                bool same = true;
                for (int64_t i = 1; i <= 150; ++i) same = same && s.frame(i % period) == right[i % period];
                const int seeksNow = s.disk->seeks;   // while it is stopped: then the reserve goes on
                const bool withoutTheDisk = stopped.finish();
                TEST_ASSERT(same);
                if (withoutTheDisk != (seconds > 1)) std::cerr << clip << ", period " << period << ", reserve " << seconds << "\n";
                TEST_ASSERT_EQ(withoutTheDisk, seconds > 1);
                if (seconds > 1) TEST_ASSERT(seeksNow <= seeks + 1);   // the reserve's own, for the pass after
            }
        }
    }
    return true;
}

// AC2 d): 1 and 20 frames on, with the disk stopped: over keyframes in hand,
// and over one that the decoder already has.
REGISTER_TEST(SoftwareReserve_SkipsWithTheDiskStopped) {
    NEED_CLIPS();
    for (const auto& clip : Clips::get().names) {
        const auto right = pictures(clip);
        for (std::vector<int64_t> ask : {std::vector<int64_t>{2, 4, 24, 44, 64, 66, 86}, {5, 65, 95}, {27, 28, 29, 31}, {28, 48}}) {
            Soft s;
            TEST_ASSERT(s.open(clip, 3.0));
            for (int64_t n = 0; n < ask[0]; ++n) TEST_ASSERT(s.frame(n) == right[n]);
            TEST_ASSERT(s.filled());
            const int seeks = s.disk->seeks;
            Stopped stopped(s.disk, 3000);
            bool same = true;
            for (int64_t n : ask) same = same && s.frame(n) == right[n];
            const int seeksNow = s.disk->seeks;
            const bool withoutTheDisk = stopped.finish();
            if (!withoutTheDisk) std::cerr << clip << ": waited for the disk, from frame " << ask[0] << "\n";
            TEST_ASSERT(same);
            TEST_ASSERT(withoutTheDisk);
            TEST_ASSERT_EQ(seeksNow, seeks);
        }
    }
    return true;
}

// The decoder has the keyframe of the frame asked for: it decodes on. A jump
// back, and one to a keyframe that it does not have, still seek.
REGISTER_TEST(SoftwareReserve_NoSeekOverAKeyframeTheDecoderHas) {
    NEED_CLIPS();
    for (double seconds : {0.0, 3.0}) {
        Soft s;
        TEST_ASSERT(s.open("/h264.mp4", seconds));
        for (int64_t n = 0; n < 30; ++n) TEST_ASSERT(s.frame(n) != 0);
        TEST_ASSERT_EQ(s.in.demuxSeekCount(), 1);
        TEST_ASSERT(s.frame(31) != 0);
        TEST_ASSERT_EQ(s.in.demuxSeekCount(), 1);
        TEST_ASSERT(s.frame(95) != 0);
        TEST_ASSERT_EQ(s.in.demuxSeekCount(), 2);
        TEST_ASSERT(s.frame(31) != 0);
        TEST_ASSERT_EQ(s.in.demuxSeekCount(), 3);
        s.in.resetSeekState();                      // an MTC full frame asks for a seek
        TEST_ASSERT(s.frame(33) != 0);
        TEST_ASSERT_EQ(s.in.demuxSeekCount(), 4);
    }
    return true;
}

// An unload runs on the render thread.
REGISTER_TEST(SoftwareReserve_CloseDoesNotWait) {
    NEED_CLIPS();
    TEST_ASSERT(PacketReserve::waitForClosedFiles(5000));
    const int files = openFiles();
    double fastest = 1e9;   // of five: without the load of the machine
    for (int round = 0; round < 5; ++round) {
        Soft s;
        TEST_ASSERT(s.open("/prores.mov", 0.1));
        TEST_ASSERT(s.frame(0) != 0);
        TEST_ASSERT(s.filled());
        s.disk->stop(true);
        TEST_ASSERT(s.frame(1) != 0);               // room for one more: the reserve reads
        TEST_ASSERT(waitFor([&] { return s.disk->waiting > 0; }));
        const auto t = Clock::now();
        s.in.close();
        fastest = std::min(fastest, msSince(t));
        TEST_ASSERT(!PacketReserve::waitForClosedFiles(5));
        s.disk->stop(false);
        TEST_ASSERT(PacketReserve::waitForClosedFiles(5000));
        TEST_ASSERT_EQ(openFiles(), files);
        TEST_ASSERT(s.open("/h264.mp4", 3.0));      // and it opens again
        TEST_ASSERT(s.frame(40) != 0);
    }
    if (fastest >= 5) std::cerr << "close took " << fastest << " ms\n";
    TEST_ASSERT(fastest < 5);
    return true;
}

// cuems-videoindexer reads each file once, for the index, and no more.
REGISTER_TEST(SoftwareReserve_NotForTheIndexer) {
    NEED_CLIPS();
    Soft s;
    s.in.setIndexOnly(true);
    TEST_ASSERT(s.open("/h264.mp4", 3.0));
    TEST_ASSERT_EQ(s.in.reserveStatsForTesting().limitBytes, size_t(0));
    TEST_ASSERT_EQ(s.disk->reads.load(), 0);
    return true;
}
