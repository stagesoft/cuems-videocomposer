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

#ifndef VIDEOCOMPOSER_PACKETRESERVE_H
#define VIDEOCOMPOSER_PACKETRESERVE_H

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>

extern "C" {
#include <libavformat/avformat.h>
}

namespace videocomposer {

/**
 * PacketReserve - seconds of compressed video in hand, so that a disk that
 * stops answering for a while is not seen on screen (1amfwm7q13a, plan
 * cuems-RELATIONS Plans/2026-12-28-vc-disk-reserve-1amfwm7q13a.md).
 *
 * It takes the place of av_read_frame() and av_seek_frame() for the video
 * stream of one open file. A thread of its own reads ahead and is the only one
 * that touches the AVFormatContext from open() on; the callers only take
 * packets from the queue, or wait.
 *
 * Threads: readPacket(), seek() and close() belong to the decoder's side, one
 * call at a time. abort(), setLoop() and stats() may come from any thread. None
 * of them frees packets while others wait: that is left to the reserve's thread.
 *
 * Only libavformat and the standard library: no logging, no compositor types.
 */
class PacketReserve {
public:
    /** The two FFmpeg calls. Tests replace them to block or to fail. */
    struct Io {
        std::function<int(AVFormatContext*, AVPacket*)> read;
        std::function<int(AVFormatContext*, int, int64_t, int)> seek;
    };

    struct Options {
        double seconds = 3.0;                      ///< 0: no thread, plain FFmpeg calls
        size_t maxBytes = size_t(128) << 20;       ///< for this file
        size_t minPackets = 8;                     ///< kept in hand whatever the limits say
        size_t maxPackets = 1000;                  ///< bounds a very short clip in a loop
        Io io;                                     ///< empty: av_read_frame / av_seek_frame
        std::function<void()> beforeThread;        ///< for tests: throws std::system_error as std::thread would
    };

    struct Stats {
        double seconds = 0.0;
        size_t bytes = 0;
        size_t packets = 0;
        size_t limitBytes = 0;                     ///< this file's part of the total, now
        bool idle = false;                         ///< nothing being read: full, at the end, or an error in hand
        double fullSeconds = 0.0;                  ///< what was in hand when it was last idle; 0 until then, and after a
                                                   ///< seek that went to the file or a wait counted below
        int waits = 0;                             ///< times it was used up and readPacket() waited for the disk
        double lastWaitMs = 0.0;                   ///< how long, the last of those times
        bool noThread = false;                     ///< a reserve was asked for, but its thread could not be created:
                                                   ///< the file is read as with seconds = 0
    };

    PacketReserve();
    ~PacketReserve();                              ///< close()
    PacketReserve(const PacketReserve&) = delete;
    PacketReserve& operator=(const PacketReserve&) = delete;

    /**
     * Take over an open file, positioned at its start. closeFile runs once,
     * when nothing uses ctx any more: on the reserve's thread, or inside
     * close() when there is no thread. False (and nothing taken) on bad input.
     */
    bool open(AVFormatContext* ctx, int videoStream, std::function<void()> closeFile, const Options& options);

    /** As av_read_frame(): 0, or < 0. AVERROR_EOF repeats until a seek. AVERROR_EXIT after abort(). */
    int readPacket(AVPacket* out);

    /** As av_seek_frame(): >= 0 on success. Served from what is in hand when the target is there. */
    int seek(int64_t timestamp, int flags, int streamIndex);

    /** At the end of the file, go on reading from its start. */
    void setLoop(bool loop);

    /** A waiting readPacket() or seek() returns AVERROR_EXIT at once, and so does every later one. */
    void abort();

    /** Never waits for the disk. The object can be opened again. */
    void close();

    bool isOpen() const { return core_ != nullptr; }
    Stats stats() const;

    /**
     * What the decoders of this process ask for (--disk-reserve). 0, no
     * reserve, until somebody sets it: cuems-videoindexer never does.
     */
    static void setDefaultSeconds(double seconds);
    static Options defaultOptions();

    /** All reserves together. 0 restores the default, 1/16 of the RAM. */
    static void setTotalLimit(size_t bytes);
    static size_t totalLimit();

    /** Wait until the threads of closed reserves have closed their files. False on timeout. */
    static bool waitForClosedFiles(int timeoutMs);

private:
    struct Core;
    std::shared_ptr<Core> core_;
};

} // namespace videocomposer

#endif // VIDEOCOMPOSER_PACKETRESERVE_H
