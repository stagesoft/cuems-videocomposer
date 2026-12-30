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

// A disk that a test can stop or make fail, for the tests of PacketReserve and
// of the decoders that read through it (1amfwm7q13a).

#ifndef VIDEOCOMPOSER_TEST_RESERVETESTDISK_H
#define VIDEOCOMPOSER_TEST_RESERVETESTDISK_H

#include "../input/PacketReserve.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <dirent.h>
#include <mutex>
#include <thread>

namespace videocomposer {
namespace reservetest {

using Clock = std::chrono::steady_clock;

inline double msSince(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

template <typename F>
bool waitFor(F f, int ms = 10000) {
    const auto t = Clock::now();
    while (!f()) {
        if (msSince(t) > ms) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

inline int openFiles() {
    int n = 0;
    if (DIR* d = opendir("/proc/self/fd")) {
        while (readdir(d)) ++n;
        closedir(d);
    }
    return n;
}

// The disk: can be stopped, or made to fail.
struct Disk {
    std::mutex m;
    std::condition_variable cv;
    bool stopped = false;
    std::atomic<int> reads{0}, seeks{0}, waiting{0}, waitingSeek{0};
    std::atomic<bool> failing{false};

    void stop(bool s) {
        { std::lock_guard<std::mutex> l(m); stopped = s; }
        cv.notify_all();
    }
    void pass(std::atomic<int>& w) {
        std::unique_lock<std::mutex> l(m);
        ++w;
        cv.wait(l, [this] { return !stopped; });
        --w;
    }
    PacketReserve::Io io() {
        return {[this](AVFormatContext* c, AVPacket* p) {
                    ++reads;
                    pass(waiting);
                    return failing ? AVERROR(EIO) : av_read_frame(c, p);
                },
                [this](AVFormatContext* c, int s, int64_t t, int f) {
                    ++seeks;
                    pass(waitingSeek);
                    return av_seek_frame(c, s, t, f);
                }};
    }
};

} // namespace reservetest
} // namespace videocomposer

#endif // VIDEOCOMPOSER_TEST_RESERVETESTDISK_H
