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

#ifndef VIDEOCOMPOSER_ASYNCDECODEQUEUE_H
#define VIDEOCOMPOSER_ASYNCDECODEQUEUE_H

#include "../video/FrameBuffer.h"
#include "../video/GPUTextureFrameBuffer.h"
#include "../hwdec/ExportedSurface.h"
#include "DiskReserveLog.h"
#include "KeyframeIndex.h"
#include "PacketReserve.h"
#include <string>
#include <memory>
#include <optional>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <chrono>
#include <deque>
#include <functional>
#include <unordered_map>
#include <sys/types.h>

extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libavutil/hwcontext.h>
}

namespace videocomposer {

// Forward declarations
class DisplayBackend;
class VaapiInterop;

/**
 * AsyncDecodeQueue - Threaded frame decoder with pre-buffering
 * 
 * This class implements mpv-style async decoding:
 * - Decode thread runs independently, filling a frame queue
 * - Main thread requests frames by number, gets them from queue instantly
 * - Pre-buffers ahead of current playback position
 * - Handles seeking by flushing queue and restarting
 * 
 * For VAAPI hardware decode:
 * - Decode thread creates AVFrames with VAAPI surfaces
 * - Main thread does vaSyncSurface + EGL import (fast)
 * - This decouples slow GPU decode from display timing
 */
class AsyncDecodeQueue {
public:
    AsyncDecodeQueue();
    ~AsyncDecodeQueue();

    /**
     * Why the last open() attempt failed.
     *
     * open() returns a bare bool, which left every failure site
     * indistinguishable to the caller - it could not tell "this file is not
     * demuxable" (nothing to fall back to) from "the codec would not open"
     * (software decode is worth a try). The failure ladder in
     * VideoFileInput::open() branches on this.
     *
     * NOTE there is deliberately no ENOMEM/pool-exhaustion value: the VAAPI
     * surface pool is allocated lazily at first decode (ff_get_format), never
     * at avcodec_open2, so pool exhaustion cannot surface here. It appears on
     * the decode thread and is handled by recovery.
     */
    enum class OpenFailure {
        NONE,            // no failure recorded
        DEMUX,           // container would not open / no stream info
        NO_STREAM,       // no video stream in the container
        DECODER_LOOKUP,  // no decoder for this codec id
        CODEC_OPEN,      // avcodec_open2 refused
        INTERNAL         // allocation / parameter-copy failure
    };

    /** Classified reason for the last failed open(). */
    OpenFailure lastOpenFailure() const { return lastOpenFailure_.load(); }

    /**
     * Whether the decode thread is still producing frames.
     *
     * A dead queue used to be indistinguishable from a slow one: the error
     * paths in decodeNextFrame() returned false silently, the thread retried
     * forever, and the renderer just kept showing the last frame. False here
     * means consecutive hard decode errors have passed the threshold and the
     * queue needs reopening.
     */
    bool isHealthy() const { return consecutiveErrors_.load() < DECODE_ERROR_THRESHOLD; }

    /** Consecutive hard decode errors (reset by any successfully decoded frame). */
    int consecutiveErrors() const { return consecutiveErrors_.load(); }

    /**
     * Frames successfully decoded since the last open().
     *
     * Monotonic within one open; open() resets it. That reset is what makes it
     * usable as recovery's decay evidence without any extra bookkeeping: at the
     * start of an episode this already reads "good frames since the reopen that
     * ended the previous episode". See RecoveryPolicy.h.
     */
    long long framesDecoded() const { return framesDecoded_.load(); }

    /**
     * Stop this queue's decode-error logging (the counters keep counting).
     *
     * Set once, by the recovery worker, when a layer is declared permanently
     * failed. Without it the dead queue keeps erroring at its retry cadence and
     * the rate limiter below faithfully emits an ERROR every 5 s for as long as
     * the show runs - roughly 17k journal lines a day per failed layer, all
     * uploaded to the controller, burying the one line that matters.
     *
     * Logging only: consecutiveErrors_ and F1's decodeErrorObserved() census
     * keep counting, so a death record after a declaration is still truthful.
     *
     * Atomic because the decode thread reads it with no join relationship to
     * the writer - unlike the worker's own episode state, whose safety comes
     * from stopRecoveryWorker() joining.
     */
    void quiesceErrorLog() { errorLogQuiesced_ = true; }

    /** Raw AVERROR behind the most recent hard decode error, or 0. */
    int lastDecodeAVError() const { return lastDecodeAVError_.load(); }

    /**
     * Consecutive hard decode errors tolerated before the queue reports
     * unhealthy.
     *
     * Sized from the fault taxonomy measured on the FP530 (Maxtang, Picasso
     * VCN 1.0, 2048 MB carve-out), phase F2 step 0b, 2026-08-26:
     *
     *   - Stream corruption (in-place, length-preserving) surfaces as
     *     AVERROR_INVALIDDATA (-1094995529) at avcodec_send_packet, and ONLY
     *     there. It interleaves with good frames, so a partially damaged
     *     stream never accumulates a long run - which is the intent: it is
     *     still playing, and must not be "recovered".
     *   - VAAPI pool exhaustion produces NO decode error at all. Driven to
     *     12 concurrent 4K layers, VRAM pinned at ~1985/2048 MB and amdgpu
     *     spilled to GTT (2.9 GB) rather than failing an allocation: no
     *     ENOMEM, no EXTERNAL, no silent get_format downgrade to software
     *     (all 12 layers stayed on the hardware path). Pool pressure escalates
     *     straight to the ring hang, which Mesa answers with exit(1) - the
     *     process dies, so no counter can ever observe it.
     *
     * So this threshold governs stream-data faults only. A genuinely dead
     * queue errors continuously, and the decode thread's 10 ms retry wait puts
     * 50 errors at roughly half a second - fast enough to rescue, far above
     * the transient runs a damaged-but-playing stream produces.
     *
     * Crossing it starts a recovery *episode*, not an open-ended retry loop:
     * RecoveryPolicy bounds a fault run to RECOVERY_EPISODE_CAP episodes and
     * then declares the layer permanently failed, because the alternative -
     * a damaged file limping forever on ~1 Hz VAAPI context rebuilds - is the
     * allocation-burst pattern of the ring hang this whole program is about.
     * See cpp/input/RecoveryPolicy.h.
     */
    static constexpr int DECODE_ERROR_THRESHOLD = 50;

    /** Raw AVERROR behind the last failed open(), or 0 if not applicable. */
    int lastOpenAVError() const { return lastOpenAVError_.load(); }

    /** Maximum frames buffered in the queue. */
    static constexpr size_t MAX_QUEUE_SIZE = 8;

    /** Extra VAAPI surfaces requested in normal operation (MAX_QUEUE_SIZE + 3). */
    static constexpr int EXTRA_HW_FRAMES_FULL = 11;

    /**
     * Fill depth floor, and open()'s clamp minimum.
     *
     * Not a free parameter: the trim window below keeps frames from
     * current - 2 upward, so a queue allowed to fill only 1-3 frames deep
     * locks into a permanent miss - it can never hold the frame the renderer
     * is about to ask for, and burns the full getFrame() wait every vsync.
     * 4 is the smallest depth that clears that window.
     *
     * (It used to double as the fill depth of a reduced-pool recovery reopen.
     * That ladder is gone - see RecoveryPolicy.h and the note on
     * EXTRA_HW_FRAMES_FULL above; this is now purely open()'s floor.)
     */
    static constexpr size_t FILL_DEPTH_REDUCED = 4;

    /**
     * Open video file and start decode thread
     * @param filename Path to video file
     * @param hwDeviceCtx Hardware device context (for VAAPI, can be nullptr for software)
     * @param extraHwFrames Extra VAAPI surfaces to request (EXTRA_HW_FRAMES_FULL
     *                      - recovery reopens use the full pool too)
     * @param fillDepth How many frames the decode thread may buffer ahead
     *                  (MAX_QUEUE_SIZE). Clamped to
     *                  [FILL_DEPTH_REDUCED, MAX_QUEUE_SIZE].
     * @return true on success
     */
    bool open(const std::string& filename, AVBufferRef* hwDeviceCtx = nullptr,
              int extraHwFrames = EXTRA_HW_FRAMES_FULL,
              size_t fillDepth = MAX_QUEUE_SIZE);

    /**
     * Close and stop decode thread
     */
    void close();

    /**
     * Request a frame by number
     * If frame is in queue, returns immediately.
     * If not, waits up to maxWaitMs, then returns the closest EARLIER queued
     * frame, or nullptr when there is none (caller should hold its previous frame).
     * @param frameNumber Requested frame number
     * @param returnedFrame Set to the number of the frame actually returned
     *        (frameNumber on a hit, an earlier number on the fallback, -1 with
     *        nullptr). A caller that records what it shows must use this, never
     *        frameNumber (1amfwm7hk6j; the visible_at delivered-frame gate).
     * @param maxWaitMs Maximum time to wait if frame not ready (0 = no wait)
     * @return AVFrame pointer (caller must NOT free) or nullptr
     */
    AVFrame* getFrame(int64_t frameNumber, int64_t& returnedFrame, int maxWaitMs = 0);

    /**
     * The DRM PRIME export of the frame the last getFrame() returned, or null
     * (1amfwm7gq3x). It is null after a miss and for a frame the decode thread
     * did not export (the caller then exports it itself, as before). Same
     * thread and same lifetime as getFrame()'s frame: valid until the next
     * getFrame() or close(). A shared_ptr copy keeps the fds open longer.
     */
    const std::shared_ptr<const ExportedSurface>& borrowedExport() const { return borrowedExported_; }

    /**
     * Exports one decoded frame on the decode thread (1amfwm7gq3x). Called
     * outside queueMutex_, never for a frame the post-seek catch-up trims at
     * once. Returns null when the frame is not exported.
     */
    using Exporter = std::function<std::shared_ptr<const ExportedSurface>(const AVFrame*)>;

    /**
     * Export VAAPI frames on the decode thread (1amfwm7gq3x). Off by default;
     * set by the owner whose frames go to a display through EGL dma-buf
     * import (VideoFileInput), never by the indexer. Set it before open();
     * it is kept across reopens.
     *
     * When on, the queue builds the decoder's VAAPI surface pool itself in
     * get_format (same size FFmpeg would build) and exports every surface of
     * it once there, before any decode targets it, so a driver that must
     * reallocate a surface on its first export (Mesa radeonsi: interlaced to
     * progressive) does it with nothing pending. A frame on a surface without
     * that warm-up record is not exported here; the render thread exports it
     * as before.
     */
    void setDecodeThreadExport(bool on) { decodeThreadExport_ = on; }
    bool decodeThreadExport() const { return decodeThreadExport_; }

    /** The last get_format warm-up: surfaces exported, and failed exports.
     *  Zero until one ran. (Whether the driver reallocated a surface cannot be
     *  read from the export: Mesa reallocates inside it, before it exports the
     *  handle, so even the first export already returns the kept buffer.) */
    struct WarmUpStats {
        int surfaces = 0;
        int failed = 0;
        int builds = 0;   // pools built since open(); a reused pool does not count
        int reuses = 0;   // get_format calls that got the existing pool back
    };
    WarmUpStats warmUpStats() const {
        return {warmSurfaces_.load(), warmFailed_.load(), poolBuilds_.load(), poolReuses_.load()};
    }

#ifdef CUEMS_VC_TESTING
    /**
     * Test seam: every frame the decode thread keeps goes through fn, whatever
     * its pixel format, so the queue paths can be driven by software decode
     * with pipe fds standing in for DRM PRIME fds. Set it before open(); it is
     * read by the decode thread without a lock.
     */
    void setExporterForTesting(Exporter fn) { exporter_ = std::move(fn); }
#endif

    /**
     * How the file is read ahead (1amfwm7q13a), in place of
     * PacketReserve::defaultOptions(). Set it before open(); kept across
     * reopens. Tests use it to stop the disk.
     */
    void setReserveOptions(const PacketReserve::Options& o) { reserveOptions_ = o; }
#ifdef CUEMS_VC_TESTING
    PacketReserve::Stats reserveStatsForTesting() const { return reserve_.stats(); }
    /** Behind by more than FORWARD_JUMP_THRESHOLD: times it jumped, and times it went on decoding. Since open(). */
    std::pair<int, int> forwardJumpsForTesting() const { return {forwardJumps_.load(), decodedOn_.load()}; }
    /** Seeks of the file since open(): asked for, or made by the queue itself. A loop makes none. */
    int seeksForTesting() const { return seeks_.load(); }
    bool variableForTesting() const { return variable_; }   // with the decode thread at rest
#endif

    /**
     * Seek to a new position (flushes queue)
     * @param frameNumber Target frame number
     */
    void seek(int64_t frameNumber);

    /**
     * Check if a frame is ready in the queue
     */
    bool hasFrame(int64_t frameNumber) const;

    /**
     * Get video properties
     */
    int getWidth() const { return width_; }
    int getHeight() const { return height_; }
    double getFramerate() const { return framerate_; }
    int64_t getFrameCount() const { return frameCount_; }
    /**
     * What we ASKED the decoder for: a VAAPI device was attached at open() and
     * the codec is on the hardware whitelist.
     *
     * ⚠️ This is a statement of intent, not of fact. FFmpeg can accept all of
     * that and still decode on the CPU - a 4:2:2 8-bit clip on this hardware
     * does exactly that. For what actually happened, ask
     * softDespiteHardwareClaim(). Defect 6(b).
     */
    bool isHardwareDecoding() const { return useHardware_; }

    /**
     * True when we asked for hardware and the frames came back in software.
     *
     * Latched on the FIRST decoded frame of each open() (so a recovery reopen
     * re-arms it - a reopen can genuinely land on a different path) and read
     * from any thread. It does NOT cover a mid-stream hwaccel renegotiation
     * within one open(): FFmpeg can re-invoke get_format on a profile change
     * without reopening the decoder. That is an accepted limit, not an
     * oversight - defect 6(b) is wrong from frame 1, and CUEMS media is
     * single-file constant-format.
     */
    bool softDespiteHardwareClaim() const { return softDespiteHwClaim_.load(); }

    /**
     * The pixel format of the first decoded frame, as an int (AV_PIX_FMT_NONE
     * until one arrives). Only used to name the format in the health reason.
     */
    int firstDecodedPixFmt() const { return firstDecodedPixFmt_.load(); }

    bool isReady() const { return ready_; }

    /**
     * Set the target frame for pre-buffering
     * Decode thread will buffer frames starting from this position
     */
    void setTargetFrame(int64_t frameNumber);

    /**
     * Enable/disable seamless loop pre-buffering.
     * When enabled, the decode thread pre-buffers the start of the video
     * using virtual frame numbers (totalFrames + N) so they survive the
     * trim logic until the loop boundary is detected, at which point they
     * are converted to real frame numbers in-place (no seek required).
     * @param loop      true to enable loop pre-buffering
     * @param totalFrames total number of frames in the video (used to
     *                    generate and detect virtual frame numbers)
     */
    void setLoopMode(bool loop, int64_t totalFrames);

    /**
     * Get queue statistics for debugging
     */
    size_t getQueueSize() const;
    int64_t getOldestFrame() const;
    int64_t getNewestFrame() const;

private:
#ifdef CUEMS_VC_TESTING
    friend struct AsyncDecodeQueueTestAccess;
#endif

    // Decoded frame in queue
    struct QueuedFrame {
        int64_t frameNumber;
        // The numbers this picture answers for: from its own time to the next
        // picture of the file (1amfwm7qc44). `until` is written when that next
        // picture comes, with no seek in between; -1 = not known, and then only
        // its own number is sure. In a constant file: from == until == frameNumber.
        int64_t from = -1;
        int64_t until = -1;
        // Older than the trim window, held only because its `until` is not known
        // yet. Never given as "the closest earlier one".
        bool held = false;
        AVFrame* frame;  // Owned by this struct
        bool ready;
        // The frame's DRM PRIME export, or null (1amfwm7gq3x). It belongs to
        // `frame` and must travel with it: the deque shifts entries on insert
        // and remove_if, and both go through the move operations below.
        std::shared_ptr<const ExportedSurface> exported;

        QueuedFrame() : frameNumber(-1), frame(nullptr), ready(false) {}
        bool answers(int64_t n) const { return ready && (n == frameNumber || (n >= from && n <= until)); }
        ~QueuedFrame() {
            if (frame) {
                av_frame_free(&frame);
            }
        }
        
        // Move-only
        QueuedFrame(QueuedFrame&& other) noexcept 
            : frameNumber(other.frameNumber), from(other.from), until(other.until), held(other.held),
              frame(other.frame), ready(other.ready),
              exported(std::move(other.exported)) {
            other.frame = nullptr;
        }
        QueuedFrame& operator=(QueuedFrame&& other) noexcept {
            if (this != &other) {
                if (frame) av_frame_free(&frame);
                frameNumber = other.frameNumber;
                from = other.from;
                until = other.until;
                held = other.held;
                frame = other.frame;
                ready = other.ready;
                exported = std::move(other.exported);
                other.frame = nullptr;
            }
            return *this;
        }
        
        // No copy
        QueuedFrame(const QueuedFrame&) = delete;
        QueuedFrame& operator=(const QueuedFrame&) = delete;
    };

    // Decode thread function
    void decodeThreadFunc();
    
    // Internal decode (called from thread)
    bool decodeNextFrame();

    // Queue a decoded entry in frame order. An entry with the same number is
    // replaced, frame and export together. Takes queueMutex_.
    void insertSorted(QueuedFrame&& qf);

    // ---- Pictures by their time (1amfwm7qc44, plan cuems-RELATIONS
    // Plans/2026-12-28-vc-variable-rate-1amfwm7qc44.md) ----
    // The entry for a number, or for the same number of the next pass of a
    // loop; null when none is sure. With queueMutex_ held.
    const QueuedFrame* find(int64_t frameNumber) const;
    // The last picture of the file is in: it answers up to `until`. Takes queueMutex_.
    void closeLast(int64_t until);
    // After a seek: is the first picture too late for the number asked for?
    // Then the demuxer is one keyframe further back, and that picture is not queued.
    bool landedLate(int64_t number);
    void noteLanding(int64_t frameNumber);
    int64_t jumpThreshold() const;
    // The number of the last picture queued since the last seek, -1 = none. Under queueMutex_.
    int64_t previous_ = -1;
    // Decode thread only, from here on.
    int64_t landing_ = 0;                  // the number the last seek was for, until its first picture is out; then -1
    bool landed_ = false;                  // the first packet after that seek was read
    int64_t landedDts_ = AV_NOPTS_VALUE;   // its decode time, when it is a keyframe
    int64_t landedBefore_ = INT64_MAX;     // where landedLate() went back to; each time it must be earlier
    bool atStart_ = true;                  // that seek went to the start of the file
    bool variable_ = false;                // this file is of variable rate: from its list at open, or a hole was seen
    bool loggedHole_ = false;

    // The decode thread's export of a frame it is about to queue (1amfwm7gq3x).
    // Outside queueMutex_. Null when not exported.
    std::shared_ptr<const ExportedSurface> exportForQueue(const AVFrame* frame, int64_t frameNum);

    // Test-seam exporter (setExporterForTesting); empty in production.
    Exporter exporter_;

    // The production decode-thread export (1amfwm7gq3x), see setDecodeThreadExport().
    bool decodeThreadExport_ = false;
    // get_format: pick the format as FFmpeg would; for VAAPI with the export
    // on, build the pool here and warm it up.
    static AVPixelFormat getFormatCallback(AVCodecContext* ctx, const AVPixelFormat* fmts);
    void buildWarmPool(AVCodecContext* ctx);
    std::shared_ptr<const ExportedSurface> exportVaapi(const AVFrame* frame);
    // Surface -> dma-buf inode after its warm-up export. Decode thread only
    // (get_format runs inside the decoder calls of that thread); cleared by
    // open() and close().
    std::unordered_map<VASurfaceID, ino_t> warmInode_;
    std::atomic<int> warmSurfaces_{0};
    std::atomic<int> warmFailed_{0};
    std::atomic<int> poolBuilds_{0};
    std::atomic<int> poolReuses_{0};
    // The pool buildWarmPool() last built, kept for the next get_format: the
    // h264 decoder asks again after every flush (h264_decode_flush clears
    // context_initialized, FFmpeg 5.1 h264dec.c:488; h264_slice.c:1125-1143),
    // i.e. at every loop EOF and every seek. Released by close().
    AVBufferRef* warmPool_ = nullptr;
    // One line per open() for each way the decode-thread export can fall back.
    bool loggedNoWarmRecord_ = false;
    bool loggedExportFailed_ = false;
    bool loggedInodeChanged_ = false;
    bool seekInternal(int64_t frameNumber);
    
    // FFmpeg objects (owned by decode thread)
    // The file while open() looks at it. Then reserve_ owns it, and every read
    // and seek goes through reserve_ (1amfwm7q13a): nothing here may touch it.
    AVFormatContext* formatCtx_;
    PacketReserve reserve_;
    DiskReserveLog reserveLog_;   // decode thread
    std::optional<PacketReserve::Options> reserveOptions_;
    AVCodecContext* codecCtx_;
    AVFrame* decodeFrame_;
    SwsContext* swsCtx_;
    int videoStream_;
    AVRational timeBase_;
    AVRational frameRateQ_;
    
    // Hardware decoding
    AVBufferRef* hwDeviceCtx_;  // Not owned, shared from VideoFileInput
    bool useHardware_;

    // Surfaces requested from the driver at the last open(), and how deep the
    // decode thread may fill. Runtime rather than compile-time because open()
    // takes both as parameters; every caller now passes the full pool.
    int extraHwFrames_ = EXTRA_HW_FRAMES_FULL;
    std::atomic<size_t> fillDepth_{MAX_QUEUE_SIZE};

    // Classified reason for the last failed open() (see OpenFailure).
    std::atomic<OpenFailure> lastOpenFailure_{OpenFailure::NONE};
    std::atomic<int> lastOpenAVError_{0};

    // Decode-thread health. Counted inside decodeNextFrame(), which returns
    // false for non-errors too (EOF, and "no frame after 100 packets"), so the
    // counter cannot live at its call site.
    std::atomic<int> consecutiveErrors_{0};
    std::atomic<int> lastDecodeAVError_{0};

    // Good frames since open(). Recovery's decay evidence - see framesDecoded().
    std::atomic<long long> framesDecoded_{0};

    // Set by quiesceErrorLog() when the layer is declared permanently failed.
    // Deliberately NOT reset by open(): after a declaration nothing reopens
    // this queue (the operator's lever is a cue reload, which builds a fresh
    // VideoFileInput and a fresh queue), so a reset here could only ever
    // un-silence a queue that must stay silent.
    std::atomic<bool> errorLogQuiesced_{false};

    // Defect 6(b): useHardware_ records what open() asked for; these record
    // what the decoder actually produced. Written once per open() by the
    // decode thread in noteDecodedFormat(), read from any thread.
    std::atomic<bool> softDespiteHwClaim_{false};
    std::atomic<int>  firstDecodedPixFmt_{AV_PIX_FMT_NONE};

    /** Count one hard decode error, logging at a bounded rate. */
    void recordDecodeError(int averr, const char* where);
    /**
     * Latch the real format of the first decoded frame of this open(), and say
     * so loudly when it disagrees with what we asked for. Decode thread only.
     */
    void noteDecodedFormat(const AVFrame* frame);

    // Log throttle for decode errors. The health counter resets on every
    // successfully decoded frame, so on a partially corrupt stream - errors
    // interleaved with good frames - "first error of a run" is a new run every
    // few frames. Measured on the FP530: ~22 ERROR lines in 12 s. Rate-limit
    // the log and report what was suppressed; the counter itself is untouched.
    static constexpr int DECODE_ERROR_LOG_INTERVAL_MS = 5000;
    std::chrono::steady_clock::time_point lastDecodeErrorLog_{};
    std::atomic<int> decodeErrorsSinceLog_{0};
    
    // Video properties
    int width_;
    int height_;
    double framerate_;
    int64_t frameCount_;
    bool ready_;
    std::string filename_;
    
    // Frame queue
    // If the renderer's target runs this many frames ahead of the decoder,
    // clear the queue and seek forward instead of chewing through the backlog
    // sequentially while the renderer shows stale frames. Guards against
    // CPU stalls / GPU contention. Does NOT fire at the loop boundary
    // (handled by the backward-jump path — target wraps LOW there), nor when
    // the jump would not gain more than this many frames (keyframes_).
    static constexpr int64_t FORWARD_JUMP_THRESHOLD = 15;
    KeyframeIndex keyframes_;            // written by open() before the thread starts, then read only
    std::atomic<int> forwardJumps_{0};
    std::atomic<int> decodedOn_{0};
    std::atomic<int> seeks_{0};
    std::deque<QueuedFrame> frameQueue_;
    mutable std::mutex queueMutex_;
    std::condition_variable queueCond_;
    
    // Decode thread control
    std::unique_ptr<std::thread> decodeThread_;
    std::atomic<bool> threadStop_{false};
    std::atomic<int64_t> targetFrame_{0};
    std::atomic<int64_t> lastDecodedFrame_{-1};
    std::atomic<bool> seekRequested_{false};
    std::atomic<int64_t> seekTarget_{0};
    // Post-seek catch-up goal: set to the requested target whenever the
    // worker processes a seek, cleared once lastDecodedFrame_ catches up. Set
    // too when a jump would not gain: the decoder goes on to the target.
    // While >=0, the forward-jump check is suppressed so the decoder can
    // walk from the keyframe-≤-target landing point up to the target
    // without re-triggering clear+seek on every iteration.
    // -1 means "not in post-seek catch-up window".
    std::atomic<int64_t> seekGoal_{-1};
    
    // Seamless loop pre-buffering
    // When loopMode_ is true, the decode thread uses virtual frame numbers
    // (totalFrames_ + realFrameN) for frames decoded after EOF so they are
    // not trimmed before the loop boundary conversion happens.
    std::atomic<bool> loopMode_{false};
    std::atomic<int64_t> totalFrames_{0};
    std::atomic<int64_t> virtualOffset_{0};  // Added to decoded frame numbers during pre-buffering
    std::atomic<bool> eofReached_{false};    // Set at EOF in non-loop mode; prevents decode-and-trim churn
    
    // Borrowed frame: ref-counted copy returned by getFrame().
    // Prevents use-after-free when the decode thread clears the queue
    // while the render thread is still using a frame for GPU transfer.
    // Valid until the next getFrame() call (always from the same thread).
    AVFrame* borrowedFrame_ = nullptr;
    // The export that belongs to borrowedFrame_ (1amfwm7gq3x). Set and cleared
    // only by borrowFrame(), together with it.
    std::shared_ptr<const ExportedSurface> borrowedExported_;

    // Ref the found entry's frame into borrowedFrame_, take its export into
    // borrowedExported_, and return the frame. Null (a miss) drops both.
    // Must be called while queueMutex_ is held.
    AVFrame* borrowFrame(const QueuedFrame* src);

    // Synchronization
    std::condition_variable seekCond_;
    std::mutex seekMutex_;
};

} // namespace videocomposer

#endif // VIDEOCOMPOSER_ASYNCDECODEQUEUE_H

