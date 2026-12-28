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

#ifndef VIDEOCOMPOSER_VIDEOFILEINPUT_H
#define VIDEOCOMPOSER_VIDEOFILEINPUT_H

#include "InputSource.h"
#include "HardwareDecoder.h"
#include "AsyncDecodeQueue.h"
#include "DiskReserveLog.h"
#include "PacketReserve.h"
#include "RecoveryPolicy.h"
#include "../guard/HangGuard.h"
#include "../video/GPUTextureFrameBuffer.h"
#include <cuems_mediadecoder/MediaFileReader.h>
#include <cuems_mediadecoder/VideoDecoder.h>
#include <string>
#include <memory>
#include <optional>
#include <cstdint>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <deque>
#include <sys/stat.h>

extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libavutil/hwcontext.h>
}

namespace videocomposer {

// Forward declarations
#ifdef HAVE_VAAPI_INTEROP
class VaapiInterop;
class DisplayBackend;
#endif

/**
 * VideoFileInput - FFmpeg-based video file input source
 * 
 * Implements InputSource interface for reading video files using FFmpeg/libav.
 * This is the only input source implementation for now, but the architecture
 * is ready for future implementations (live video, streaming, etc.).
 */
class VideoFileInput : public InputSource {
public:
    VideoFileInput();
    virtual ~VideoFileInput();

    enum class HardwareDecodePreference {
        AUTO,
        SOFTWARE_ONLY,
        VAAPI,
        CUDA
    };

    // InputSource interface
    bool open(const std::string& source) override;
    void close() override;
    bool isReady() const override;
    bool readFrame(int64_t frameNumber, FrameBuffer& buffer) override;
    bool seek(int64_t frameNumber) override;
    void resetSeekState() override;
    FrameInfo getFrameInfo() const override;
    bool getFrameRateRational(int64_t& num, int64_t& den) const override {
        if (rateNum_ <= 0 || rateDen_ <= 0) return false;
        num = rateNum_;
        den = rateDen_;
        return true;
    }
    int64_t realFrames(const char** rule = nullptr) const override {
        if (streamFrames_ >= 0) {
            if (rule) *rule = "stream";
            return streamFrames_;
        }
        if (rule) *rule = "index";
        return frameCount_ > 0 ? frameCount_ : -1;
    }
    int64_t getCurrentFrame() const override;
    // 869feynrj X1: on the hardware (async queue) path a miss holds the old
    // texture and still reports success; this is the frame really transferred.
    int64_t deliveredFrame(int64_t requested) const override {
        return useHardwareDecoding_ ? lastTransferredFrame_ : requested;
    }
    CodecType detectCodec() const override;
    bool supportsDirectGPUTexture() const override;
    DecodeBackend getOptimalBackend() const override;

    // Hardware decoding support
    /**
     * Read a frame directly to GPU texture (for hardware-decoded frames)
     * @param frameNumber Frame number to read
     * @param textureBuffer GPUTextureFrameBuffer to store the decoded texture
     * @return true on success, false on failure
     */
    bool readFrameToTexture(int64_t frameNumber, GPUTextureFrameBuffer& textureBuffer);

    // Additional methods specific to video files
    void setIgnoreStartOffset(bool ignore) { ignoreStartOffset_ = ignore; }
    bool getIgnoreStartOffset() const { return ignoreStartOffset_; }

    void setNoIndex(bool noIndex) { noIndex_ = noIndex; }
    bool getNoIndex() const { return noIndex_; }

    // Index path helpers (used by cuems-videoindexer CLI)
    static std::string getIndexPath(const std::string& videoPath);
    static bool isCacheValid(const std::string& videoPath);

    void setHardwareDecodePreference(HardwareDecodePreference preference) { hwPreference_ = preference; }

    /**
     * Enable/disable seamless loop pre-buffering in the async decode queue.
     * Call this when the cue's loop mode changes (e.g. engine sends /loop 1).
     * @param loop       true when the video is set to loop
     * @param totalFrames total frame count of the loaded video
     */
    void setLoopMode(bool loop, int64_t totalFrames);

    /**
     * How a software decode reads ahead from the disk. Without a call,
     * PacketReserve::defaultOptions(). Set it before open().
     */
    void setReserveOptions(const PacketReserve::Options& o) { reserveOptions_ = o; }

    PacketReserve::Stats reserveStatsForTesting() const { return reserve_.stats(); }

#ifdef HAVE_VAAPI_INTEROP
    /**
     * Set DisplayBackend for creating per-instance VAAPI interop
     * @param displayBackend DisplayBackend instance with VAAPI support
     */
    void setDisplayBackend(DisplayBackend* displayBackend);

    /**
     * Check if zero-copy VAAPI decoding is available
     */
    bool hasVaapiZeroCopy() const;
#endif

    /**
     * Index-only mode: open the file to build/refresh its .idx and nothing else.
     *
     * Suppresses creation of the async decode queue, which exists to feed a
     * renderer - the indexer has no layers and no display. The hardware device
     * is still initialized, so indexFrames() keeps its Pass-2 short-circuit and
     * the .idx bytes are unchanged.
     *
     * NOTE with no queue there is no decode path at all, so getOptimalBackend()
     * still answers GPU_HARDWARE while nothing can actually render. That is moot
     * in the indexer, which never asks.
     */
    void setIndexOnly(bool indexOnly) { indexOnly_ = indexOnly; }
    bool getIndexOnly() const { return indexOnly_; }

    /**
     * Prime a software decode at load (1amfwm7hk6j): decode frame 0 once, on
     * the loader's worker right after open(), and keep it (frame_, swsCtx_,
     * currentFrame_ = 0). The first follow poll on the render thread then takes
     * readFrame()'s same-frame early return (one colour conversion) instead of
     * seek + decoder pipeline fill + scaler setup, and frames 1, 2, ... are
     * sequential. Only for a software decode (codecCtx_ open, no async decode
     * queue, not index-only); hardware, HAP and NDI never get here.
     *
     * Failure: one WARNING naming the file, and the decode state is reset
     * (currentFrame_ = -1, lastDecodedPTS_/lastDecodedFrameNo_, codec flushed),
     * because seek() has already set currentFrame_ and the next readFrame(0)
     * would otherwise skip its seek and read on from where the failed decode
     * left the stream. The load still succeeds; the first poll decodes as before.
     */
    enum class PrimeResult { NotTried, NotApplicable, Primed, Failed };
    PrimeResult primeSoftwareDecode();
    PrimeResult lastPrimeResult() const { return primeResult_; }

    // Demuxer seeks made by seek()/readFrame() since open() (index passes not
    // counted). Observability for the prime's tests.
    int64_t demuxSeekCount() const { return demuxSeeks_; }

#ifdef CUEMS_VC_TESTING
    // The time of the picture that readFrame() gave last, in the stream's time base.
    int64_t shownPtsForTesting() const { return lastDecodedPTS_; }

    // Test seam: the next primeSoftwareDecode() (any instance) runs its decode
    // and then reports it failed, leaving the state a real failure leaves.
    static void failNextPrimeForTesting();
#endif

    // Decode-path health (see InputSource::Health)
    Health getHealth() const override;
    std::string getHealthReason() const override;

    // Hang guard: classified once in open(), when width/height/framerate are
    // known and before any decode session exists.
    bool isFourKClass() const override { return classification_.isFourKClass(); }
    const Classification& guardClassification() const { return classification_; }

private:
    /**
     * What the hang guard makes of this file, and whether that has been
     * counted.
     *
     * The count is taken once in open(), after the metadata is read, and
     * dropped once in close() - which the destructor also runs, so a source
     * that is cancelled mid-project-switch or discarded after a failed
     * hardware open still gives its count back. `classificationCounted_`
     * makes the pair idempotent: close() is reachable more than once, and a
     * counter that could be decremented twice would eventually go negative
     * and silence the advisory for the rest of the process's life.
     */
    Classification classification_;
    bool classificationCounted_ = false;
    bool countedAsFourK_ = false;

    struct FrameIndex {
        int64_t pkt_pts;
        int64_t pkt_pos;
        int64_t frame_pts;
        int64_t frame_pos;
        int64_t timestamp;
        int64_t seekpts;
        int64_t seekpos;
        uint8_t key;
    };

    bool initializeFFmpeg();
    bool openCodec();

    /**
     * Initialize the hardware DEVICE (not a codec).
     *
     * Was openHardwareCodec(): it opened a second, synchronous decoder on the
     * same file, with a VAAPI surface pool of its own, alongside the async
     * queue's. Only the device context survives - it is what the queue decodes
     * against and what the EGL interop shares.
     *
     * @return true when a usable hardware device was created
     */
    bool initializeHardwareDevice();

    /**
     * Release everything initializeHardwareDevice() created and fall back to
     * software. Without this the software tier would run with a live VAAPI
     * device still attached and re-allocate frames on top of its own.
     */
    void teardownHardwareDevice();

    /**
     * Would this codec actually open on this hardware device?
     *
     * Opens a codec context and frees it again without ever decoding. This is
     * NOT the decoder - it is the capability answer the deleted synchronous
     * codec open used to give as a side effect, and the only thing that
     * distinguishes "a decoder exists and passed every static gate" from "it
     * will actually open". Wrapper decoders (cuvid/qsv/dxva2) refuse here; the
     * static gates cannot see it.
     *
     * Costs no surfaces: the VAAPI pool is allocated lazily at first decode
     * (ff_get_format), never at avcodec_open2 - which is also why pool
     * exhaustion cannot be detected here. (Wrapper decoders do allocate at
     * open, which is precisely how they refuse.)
     *
     * Without this probe a file whose codec open would fail indexes in hardware
     * mode - skipping Pass 2 - and is only dropped to software later by the
     * failure ladder, leaving a hardware-form index on a software-decoded
     * layer.
     *
     * @return true if the codec opened (and was then closed again)
     */
    bool probeHardwareCodecOpens(const AVCodec* hwCodec,
                                 AVCodecParameters* codecParams,
                                 AVHWDeviceType hwDeviceType) const;

    /**
     * Codec parameters straight from the demuxer - valid in BOTH decode modes.
     *
     * Identity and geometry used to be read off codecCtx_, which only ever
     * worked because the hardware path kept a codec context of its own open.
     * That context is gone (F2), so codecCtx_ is null for every hardware layer
     * and codecpar is the only source that answers in both modes.
     *
     * @return codec parameters of the selected video stream, or nullptr when
     *         no file is open / no video stream was selected.
     */
    AVCodecParameters* streamCodecParams() const;
    bool indexFrames();
    bool isIntraFrameCodec() const;  // Check if codec is intra-frame only (all keyframes)
    void mapIndexToMoments();        // Variable rate: entry n of the index is the picture of moment n (1amfwm7qc44)
    void setupDirectSeekMode();      // Setup direct seek mode for intra-frame codecs
    bool seekToFrame(int64_t frameNumber);
    bool seekByTimestamp(int64_t frameNumber);

    // Software decoding reads ahead from the disk (1amfwm7q13a). Playback reads
    // and seeks go through these two; the index passes stay on mediaReader_.
    void openReserve();
    int readPacket(AVPacket* packet);
    bool seekPackets(int64_t timestamp, int flags);
    int64_t parsePTSFromFrame(AVFrame* frame);
    // `exported`: the decode thread's DRM PRIME export of hwFrame, or null to
    // export it here (1amfwm7gq3x). Must belong to hwFrame (checked by the caller).
    bool transferHardwareFrameToGPU(AVFrame* hwFrame, GPUTextureFrameBuffer& textureBuffer, bool skipSync = false,
                                    const ExportedSurface* exported = nullptr);
    void cleanup();

    // Index caching
    bool loadCachedIndex();
    void saveCachedIndex() const;

    // Media decoder module
    cuems_mediadecoder::MediaFileReader mediaReader_;
    cuems_mediadecoder::VideoDecoder videoDecoder_;

    // Closed when there is no reserve (hardware, index-only, --disk-reserve=0,
    // or the second open failed): then mediaReader_ is read, as before.
    PacketReserve reserve_;
    DiskReserveLog reserveLog_;
    std::optional<PacketReserve::Options> reserveOptions_;
    
    // FFmpeg objects (kept for compatibility and advanced operations)
    AVFormatContext* formatCtx_;  // Access via mediaReader_.getFormatContext()
    AVCodecContext* codecCtx_;   // Access via videoDecoder_.getCodecContext()
    AVFrame* frame_;
    AVFrame* frameFMT_;
    SwsContext* swsCtx_;
    int swsCtxWidth_;
    int swsCtxHeight_;
    AVPixelFormat swsCtxFormat_;   // Track source format for sws context recreation
    int videoStream_;

    // Hardware decoding
    AVBufferRef* hwDeviceCtx_;        // Hardware device context
    HardwareDecoder::Type hwDecoderType_;  // Type of hardware decoder in use
    bool useHardwareDecoding_;        // Whether hardware decoding is enabled
    HardwareDecodePreference hwPreference_;
    bool indexOnly_ = false;          // Index-only mode: no decode queue (see setIndexOnly)
    
#ifdef HAVE_VAAPI_INTEROP
    std::unique_ptr<VaapiInterop> vaapiInterop_;  // VAAPI zero-copy interop (owned per-instance)
    DisplayBackend* displayBackend_;  // DisplayBackend for initializing interop (not owned)
#endif

    // Frame indexing
    FrameIndex* frameIndex_;
    int64_t frameCount_;
    int64_t lastDecodedPTS_;
    int64_t lastDecodedFrameNo_;
    int64_t newestKeyframeSent_ = AV_NOPTS_VALUE;   // to the software decoder, since the last seek
    bool scanComplete_;
    bool byteSeek_;
    bool noIndex_;
    bool variableRate_ = false;     // the file has holes, and frameIndex_ was mapped to moments
    bool repeatsPictures_ = false;  // entries of frameIndex_ that follow each other can be the same picture
    bool loggedPictureMissing_ = false;

    // Video properties
    FrameInfo frameInfo_;
    std::string currentFile_;
    bool ignoreStartOffset_;
    int64_t currentFrame_;
    int64_t lastTransferredFrame_ = -1;  // hardware path: the frame in the caller's texture (869feynrj X1)
    int64_t lastMissedFrame_ = -1;       // hardware path: last request not delivered; its retry never waits (1amfwm7jme2)
    bool loggedExportMismatch_ = false;  // 1amfwm7gq3x: an export that did not belong to its frame, once per layer
    PrimeResult primeResult_ = PrimeResult::NotTried;   // 1amfwm7hk6j
    int64_t demuxSeeks_ = 0;
#ifdef CUEMS_VC_TESTING
    bool primeFailSeam_ = false;
#endif

    // Internal state
    bool ready_;
    AVRational frameRateQ_;
    int64_t rateNum_ = 0;       // r_frame_rate (loop period, 869ejxng3)
    int64_t rateDen_ = 0;
    int64_t streamFrames_ = -1; // round(stream duration x r_frame_rate), -1 = no stream duration
    
    // Decode-path health, written by open()'s failure ladder (loader thread)
    // and by the recovery worker; read by the render thread and by a future
    // load-time health ping.
    std::atomic<Health> health_{Health::ok};
    mutable std::mutex healthReasonMutex_;
    std::string healthReason_;
    void setHealth(Health health, const std::string& reason);

    // --- decode-queue recovery -------------------------------------------
    //
    // ONE long-lived thread, parked on a condition variable, created at the
    // first successful hardware open. Not a thread per recovery: re-assigning a
    // joinable std::thread member terminates the process on the second one, and
    // spawning from the vsync loop is not free under memory pressure - which is
    // exactly the condition that triggers recovery.
    //
    // queueAccessMutex_ is the gate. The render thread try_locks it around ALL
    // queue access and holds its last texture if it cannot get it; the worker
    // holds it for the whole recovery. Without it the render thread can be
    // borrowing a frame from a queue the worker is destroying.
    // mutable: getHealth()/getHealthReason() are const and try_lock this gate to
    // refine the answer from the queue's own state (defect 6(b)). They NEVER
    // block on it - see those two functions.
    std::unique_ptr<std::thread> recoveryThread_;
    mutable std::mutex queueAccessMutex_;
    std::mutex recoveryWakeMutex_;
    std::condition_variable recoveryWakeCond_;
    std::atomic<bool> recoveryWake_{false};
    std::atomic<bool> recoveryStop_{false};
    std::atomic<bool> recoveryActive_{false};
    std::atomic<int64_t> recoveryTargetFrame_{0};

    // Loop state mirrored here so a recovery reopen can re-assert it: the
    // queue's open() deliberately clears all latched playback state.
    std::atomic<bool> loopModeActive_{false};
    std::atomic<int64_t> loopTotalFrames_{0};

    // Episode accounting for the recovery ladder: how many episodes this fault
    // run has consumed, and when the run is over. Touched ONLY by the recovery
    // worker between wake and park (stopRecoveryWorker() joins it), so it needs
    // no synchronisation of its own.
    RecoveryPolicy recoveryPolicy_;

    void startRecoveryWorker();
    void stopRecoveryWorker();
    void recoveryWorkerFunc();
    void maybeWakeRecovery(int64_t currentFrame);

    // Throttle for the "frame not in queue" warning. Per-instance, NOT static:
    // a static counter is shared by every layer in the process.
    int queueMissCount_ = 0;

    // Hardware decode frame tracking (per-instance, NOT static)
    int64_t lastDecodedHWFrame_;
    
    // NEW: Async decode queue for smooth hardware decoding
    // This provides mpv-style pre-buffering to decouple decode latency from display timing
    std::unique_ptr<AsyncDecodeQueue> asyncDecodeQueue_;
    bool useAsyncDecode_;  // Whether to use async decode (enabled for hardware decode)
};

} // namespace videocomposer

#endif // VIDEOCOMPOSER_VIDEOFILEINPUT_H

