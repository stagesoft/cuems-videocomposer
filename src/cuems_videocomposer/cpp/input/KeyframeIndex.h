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

#ifndef VIDEOCOMPOSER_KEYFRAMEINDEX_H
#define VIDEOCOMPOSER_KEYFRAMEINDEX_H

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

extern "C" {
#include <libavformat/avformat.h>
}

namespace videocomposer {

/**
 * KeyframeIndex - does a jump forward gain anything? (1amfwm7q13a, step 3)
 *
 * A decoder that is behind can jump, but only to the last keyframe before the
 * frame it needs. When that keyframe is behind the place it has reached, or
 * hardly ahead, the jump throws decoded frames away and loses time: on test3
 * three jumps in a row made 0.4 s of a stopped disk 1.4 s on screen.
 *
 * The positions are a copy of the container's own index, made at open: later
 * the file belongs to the PacketReserve. MP4 and MOV have the whole index at
 * open. MKV reads it at its first seek. MPEG-TS has none, and there the jump
 * is made as it always was.
 */
class KeyframeIndex {
public:
    /** How long reading the index of an MKV may take. Without one in the file FFmpeg looks for it packet by packet. */
    static constexpr int MKV_TIMEOUT_MS = 500;

    KeyframeIndex() = default;
    /** keyframes in ascending order; end: the last place the index knows; delay: see reorderDelay_. For the tests. */
    KeyframeIndex(std::vector<int64_t> keyframes, int64_t end, int delay = 0)
        : keyframes_(std::move(keyframes)), end_(end), reorderDelay_(delay) {}

    /** Copy the index of an open file, before anything else reads it. filename: a second look at an MKV. */
    static KeyframeIndex read(AVFormatContext* file, int stream, const std::string& filename, double framerate) {
        if (file->iformat && std::strstr(file->iformat->name, "matroska")) return readMkv(filename, stream, framerate);
        return copy(file->streams[stream], framerate);
    }

    /**
     * True: jump to `target`. The last keyframe before it is more than `least`
     * frames ahead of `reached`, or the index does not know. False: going on
     * decoding gets there sooner.
     */
    bool jumpGains(int64_t reached, int64_t target, int64_t least) const {
        if (end_ <= target) return true;   // no index, or it ends before the target: as before
        const auto next = std::upper_bound(keyframes_.begin(), keyframes_.end(), target - reorderDelay_);
        return next != keyframes_.begin() && *(next - 1) > reached + least;
    }

    size_t size() const { return keyframes_.size(); }

private:
    static KeyframeIndex copy(AVStream* s, double framerate) {
        KeyframeIndex k;
        const int n = avformat_index_get_entries_count(s);
        for (int i = 0; i < n; ++i) {
            const AVIndexEntry* e = avformat_index_get_entry(s, i);
            if (!e || e->timestamp == AV_NOPTS_VALUE) continue;
            const int64_t frame = static_cast<int64_t>(std::floor(e->timestamp * av_q2d(s->time_base) * framerate + 0.5));
            k.end_ = std::max(k.end_, frame);
            if (e->flags & AVINDEX_KEYFRAME) k.keyframes_.push_back(frame);
        }
        if (!std::is_sorted(k.keyframes_.begin(), k.keyframes_.end())) std::sort(k.keyframes_.begin(), k.keyframes_.end());
        k.reorderDelay_ = std::max(0, s->codecpar->video_delay);
        return k;
    }

    // The index of an MKV comes with the first seek, which could read the whole
    // file when it has only one keyframe. So it is made on a second look at the
    // file, with a time limit; the file that plays is not touched.
    static KeyframeIndex readMkv(const std::string& filename, int stream, double framerate) {
        KeyframeIndex k;
        auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(MKV_TIMEOUT_MS);
        AVFormatContext* look = avformat_alloc_context();
        if (!look) return k;
        look->interrupt_callback.opaque = &until;
        look->interrupt_callback.callback = [](void* t) {
            return std::chrono::steady_clock::now() > *static_cast<decltype(until)*>(t) ? 1 : 0;
        };
        if (avformat_open_input(&look, filename.c_str(), nullptr, nullptr) < 0) return k;   // frees look
        if (stream < static_cast<int>(look->nb_streams) &&
            av_seek_frame(look, stream, 0, AVSEEK_FLAG_BACKWARD) >= 0) {
            k = copy(look->streams[stream], framerate);
        }
        avformat_close_input(&look);
        return k;
    }

    std::vector<int64_t> keyframes_;   // frame numbers
    int64_t end_ = -1;
    // MP4 and MOV list the decode time, which is up to this many frames before
    // the frame is shown. A keyframe that may not have been shown yet at the
    // target is not counted on: the seek would land on the one before it.
    int reorderDelay_ = 0;
};

} // namespace videocomposer

#endif // VIDEOCOMPOSER_KEYFRAMEINDEX_H
