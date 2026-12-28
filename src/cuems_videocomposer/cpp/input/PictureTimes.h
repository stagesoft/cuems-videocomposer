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


#ifndef VIDEOCOMPOSER_PICTURETIMES_H
#define VIDEOCOMPOSER_PICTURETIMES_H

#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

extern "C" {
#include <libavformat/avformat.h>
}

namespace videocomposer {
namespace picturetimes {

/** The layer's number for a time, counted from `first`, at the nominal rate. */
inline int64_t numberOf(int64_t time, int64_t first, AVRational timeBase, double rate) {
    return static_cast<int64_t>(std::floor((time - first) * av_q2d(timeBase) * rate + 0.5));
}

/** A constant file has its n-th picture at number n; one of variable rate does not (1amfwm7qc44). Times in ascending order. */
inline bool constant(const std::vector<int64_t>& times, AVRational timeBase, double rate) {
    for (size_t i = 0; i < times.size(); ++i) {
        if (numberOf(times[i], times[0], timeBase, rate) != static_cast<int64_t>(i)) return false;
    }
    return true;
}

/**
 * The time of every picture as the container lists them, for a codec without
 * reordering. MP4 and MOV have the whole list in memory at open. Empty when it
 * is not whole (a fragmented file) or the container is another one: the list of
 * an MKV has some pictures only, and the others would look like holes.
 */
inline std::vector<int64_t> listed(const AVFormatContext* file, int stream) {
    std::vector<int64_t> times;
    if (!file || !file->iformat || !std::strstr(file->iformat->name, "mov")) return times;
    AVStream* s = file->streams[stream];
    const int n = avformat_index_get_entries_count(s);
    for (int i = 0; i < n; ++i) {
        const AVIndexEntry* e = avformat_index_get_entry(s, i);
        if (!e || e->timestamp == AV_NOPTS_VALUE || (!times.empty() && e->timestamp <= times.back())) return {};
        times.push_back(e->timestamp);
    }
    const bool everySample = s->nb_frames > 0 && n >= s->nb_frames;
    const bool toTheEnd = s->duration > 0 && !times.empty() && times.back() - times.front() >= s->duration * 0.9;   // edit list
    if (times.size() < 2 || !(everySample || toTheEnd)) times.clear();
    return times;
}

} // namespace picturetimes
} // namespace videocomposer

#endif // VIDEOCOMPOSER_PICTURETIMES_H
