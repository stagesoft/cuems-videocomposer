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

// A decoder that is behind jumps only when that gains (1amfwm7q13a, plan
// cuems-RELATIONS Plans/2026-12-28-vc-disk-reserve-1amfwm7q13a.md, step 3).

#include "TestFramework.h"
#include "../input/AsyncDecodeQueue.h"
#include "../input/KeyframeIndex.h"

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

using namespace videocomposer;
using namespace videocomposer::test;

namespace {

constexpr int64_t LEAST = 15;   // FORWARD_JUMP_THRESHOLD

KeyframeIndex every(int64_t gop, int64_t frames, int delay = 0) {
    std::vector<int64_t> k;
    for (int64_t n = 0; n < frames; n += gop) k.push_back(n - delay);
    return KeyframeIndex(k, frames - 1 - delay, delay);
}

// 10 s at 60 fps, a keyframe every 60; with B-frames, but for the MPEG-TS.
struct Clips {
    std::string dir;
    Clips() {
        if (std::system("ffmpeg -version >/dev/null 2>&1") != 0) return;
        char tmpl[] = "/tmp/vc-decodejump-XXXXXX";
        if (const char* d = mkdtemp(tmpl)) dir = d;
        const std::string make = "ffmpeg -nostdin -hide_banner -loglevel error -y ", in = "-f lavfi -i testsrc2=s=160x88:r=60:d=10 ";
        const std::string cmd = "cd " + dir + " && " + make + in + "-c:v mpeg4 -g 60 -bf 2 -sc_threshold 1000000000 -q:v 5 a.mp4 && " +
            make + "-i a.mp4 -c copy a.mkv && " + make + in + "-c:v mpeg2video -g 60 -q:v 5 a.ts";
        if (std::system(cmd.c_str()) != 0) { std::system(("rm -rf " + dir).c_str()); dir.clear(); }
    }
    ~Clips() { if (!dir.empty()) (void)!std::system(("rm -rf " + dir).c_str()); }
    static const Clips& get() { static Clips c; return c; }
};
#define NEED_CLIPS() \
    if (Clips::get().dir.empty()) { std::cout << "(skipped: no ffmpeg) "; return true; }

// Frame n itself, not an earlier one.
bool reaches(AsyncDecodeQueue& q, int64_t n) {
    int64_t got = -1;
    for (int i = 0; i < 100 && got != n; ++i) q.getFrame(n, got, 50);
    return got == n;
}

// Ask for `first`, let the queue fill (it then holds first + 7), ask for `then`.
struct Jumped { bool ok = false; int jumps = -1, on = -1; };
Jumped ask(const char* clip, int64_t first, int64_t then) {
    Jumped r;
    AsyncDecodeQueue q;
    if (!q.open(Clips::get().dir + clip)) return r;
    if (!reaches(q, first)) return r;
    for (int i = 0; i < 500 && q.getQueueSize() < AsyncDecodeQueue::MAX_QUEUE_SIZE; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    const auto before = q.forwardJumpsForTesting();
    r.ok = reaches(q, then);
    const auto after = q.forwardJumpsForTesting();
    r.jumps = after.first - before.first;
    r.on = after.second - before.second;
    return r;
}

} // namespace

// The three jumps of test3, 2026-12-23 18:18, and one that does gain.
REGISTER_TEST(DecodeJump_TheThreeJumpsOfTest3) {
    const KeyframeIndex k = every(60, 486000);
    TEST_ASSERT_FALSE(k.jumpGains(314360, 314377, LEAST));   // it jumped back 20
    TEST_ASSERT_FALSE(k.jumpGains(314377, 314397, LEAST));   // back 37
    TEST_ASSERT_FALSE(k.jumpGains(314397, 314418, LEAST));   // 3 ahead
    TEST_ASSERT_TRUE(k.jumpGains(314360, 314480, LEAST));    // to 314460
    return true;
}

REGISTER_TEST(DecodeJump_AtTheEdges) {
    const KeyframeIndex k = every(60, 600);
    TEST_ASSERT_FALSE(k.jumpGains(105, 130, LEAST));   // the keyframe at 120 is 15 ahead
    TEST_ASSERT_TRUE(k.jumpGains(104, 130, LEAST));    // 16
    TEST_ASSERT_TRUE(k.jumpGains(20, 120, LEAST));     // the target is the keyframe
    // What the index does not know is decided as before: jump.
    TEST_ASSERT_TRUE(KeyframeIndex().jumpGains(100, 119, LEAST));
    TEST_ASSERT_TRUE(k.jumpGains(560, 599, LEAST));    // nothing after the target
    TEST_ASSERT_FALSE(k.jumpGains(560, 598, LEAST));
    TEST_ASSERT_TRUE(k.jumpGains(560, 900, LEAST));
    // An index of decode times: 118 is shown at 120, so 119 cannot be reached from it.
    const KeyframeIndex d = every(60, 600, 2);
    TEST_ASSERT_FALSE(d.jumpGains(90, 119, LEAST));
    TEST_ASSERT_TRUE(d.jumpGains(90, 120, LEAST));
    return true;
}

REGISTER_TEST(DecodeJump_InsideAGopItDecodesOn) {
    NEED_CLIPS();
    for (const char* clip : {"/a.mp4", "/a.mkv"}) {
        const Jumped in = ask(clip, 62, 110);    // from ~69; the keyframe before is 60
        TEST_ASSERT(in.ok);
        TEST_ASSERT_EQ(in.jumps, 0);
        TEST_ASSERT_EQ(in.on, 1);                // decided once, not at every frame
        const Jumped over = ask(clip, 5, 130);   // from ~12; the keyframe before is 120
        TEST_ASSERT(over.ok);
        TEST_ASSERT_EQ(over.jumps, 1);
        TEST_ASSERT_EQ(over.on, 0);
    }
    return true;
}

REGISTER_TEST(DecodeJump_WithoutAnIndexAsBefore) {
    NEED_CLIPS();
    AsyncDecodeQueue q;
    TEST_ASSERT(q.open(Clips::get().dir + "/a.ts"));
    for (int i = 0; i < 1000 && q.getQueueSize() < 1; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    int64_t got = -1;
    q.getFrame(500, got, 200);
    for (int i = 0; i < 500 && q.forwardJumpsForTesting().first == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    TEST_ASSERT(q.forwardJumpsForTesting().first >= 1);
    TEST_ASSERT_EQ(q.forwardJumpsForTesting().second, 0);
    return true;
}

// A goal set near the end of a pass must not hold back the jumps of the next one.
REGISTER_TEST(DecodeJump_AfterALoopWrapItCanJumpAgain) {
    NEED_CLIPS();
    AsyncDecodeQueue q;
    TEST_ASSERT(q.open(Clips::get().dir + "/a.mp4"));
    q.setLoopMode(true, 600);
    TEST_ASSERT(reaches(q, 545));
    for (int i = 0; i < 500 && q.getQueueSize() < AsyncDecodeQueue::MAX_QUEUE_SIZE; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    TEST_ASSERT(reaches(q, 590));                       // decoded on, from ~552
    TEST_ASSERT(q.forwardJumpsForTesting().second >= 1);
    for (int64_t n = 591; n < 600; ++n) TEST_ASSERT(reaches(q, n));
    for (int64_t n = 0; n < 5; ++n) TEST_ASSERT(reaches(q, n));
    const int before = q.forwardJumpsForTesting().first;
    TEST_ASSERT(reaches(q, 300));
    TEST_ASSERT_EQ(q.forwardJumpsForTesting().first, before + 1);
    return true;
}

// The second look at the file, for its index, does not move the one that plays.
REGISTER_TEST(DecodeJump_MkvPlaysFromItsStart) {
    NEED_CLIPS();
    AsyncDecodeQueue q;
    TEST_ASSERT(q.open(Clips::get().dir + "/a.mkv"));
    for (int64_t n = 0; n < 130; ++n) TEST_ASSERT(reaches(q, n));
    TEST_ASSERT_EQ(q.forwardJumpsForTesting().first, 0);
    return true;
}
