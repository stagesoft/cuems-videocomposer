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

#ifndef VIDEOCOMPOSER_DISKRESERVELOG_H
#define VIDEOCOMPOSER_DISKRESERVELOG_H

#include "PacketReserve.h"
#include "../utils/Logger.h"

#include <chrono>
#include <cstdio>
#include <string>

namespace videocomposer {

/**
 * The journal lines of one PacketReserve (1amfwm7q13a): how much it holds once
 * it is full, that the disk has paused, that the pause was longer than the
 * reserve, and that there is no reserve for want of a thread. The decode thread that reads from the reserve calls tick() on every
 * turn of its loop.
 */
class DiskReserveLog {
public:
    using Clock = std::chrono::steady_clock;
    enum class Level { None, Info, Warning };
    struct Line {
        Level level = Level::None;
        std::string text;
    };

    void reset() { *this = DiskReserveLog{}; }

    /** At most one line for each call: what is left comes with the next ones. */
    Line next(const PacketReserve::Stats& s, Clock::time_point now) {
        if (s.noThread) {
            if (noThreadSaid_) return {};
            noThreadSaid_ = true;
            return {Level::Warning, "none, its thread could not be created: a pause of the disk can be seen"};
        }
        if (s.waits != waitsSaid_) {
            waitsSaid_ = s.waits;
            return {Level::Warning, format("used up, the decoder waited %.0f ms for the disk", s.lastWaitMs)};
        }
        if (s.fullSeconds <= 0.0) return {};
        if (!fullSaid_) {
            fullSaid_ = true;
            return {Level::Info, format("%.1f s, %.1f MB", s.seconds, s.bytes / 1e6)};
        }
        // Filling up again after every packet is the ordinary state, so only a
        // reserve that was worth something and has lost half of it says so.
        if (!s.idle && s.fullSeconds >= MIN_SECONDS && s.seconds < s.fullSeconds / 2 &&
            (!pauseSaid_ || now - pauseSaidAt_ >= PAUSE_LINE_EVERY)) {
            pauseSaid_ = true;
            pauseSaidAt_ = now;
            return {Level::Info, format("the disk paused, %.1f of %.1f s left", s.seconds, s.fullSeconds)};
        }
        return {};
    }

    void tick(const PacketReserve& reserve, const std::string& file) {
        const Line line = next(reserve.stats(), Clock::now());
        if (line.level == Level::Warning) LOG_WARNING << "disk reserve: " << line.text << " (" << file << ")";
        else if (line.level == Level::Info) LOG_INFO << "disk reserve: " << line.text << " (" << file << ")";
    }

private:
    static constexpr double MIN_SECONDS = 0.5;
    static constexpr std::chrono::seconds PAUSE_LINE_EVERY{10};

    template <typename... Args>
    static std::string format(const char* fmt, Args... args) {
        char text[96];
        std::snprintf(text, sizeof(text), fmt, args...);
        return text;
    }

    bool noThreadSaid_ = false;
    bool fullSaid_ = false;
    bool pauseSaid_ = false;
    Clock::time_point pauseSaidAt_{};
    int waitsSaid_ = 0;
};

} // namespace videocomposer

#endif // VIDEOCOMPOSER_DISKRESERVELOG_H
