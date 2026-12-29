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

#include "PacketReserve.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include <pthread.h>
#include <unistd.h>

namespace videocomposer {

namespace {

struct PacketDeleter {
    void operator()(AVPacket* p) const { av_packet_free(&p); }
};
using PacketPtr = std::unique_ptr<AVPacket, PacketDeleter>;

/// What a packet costs besides its data: AVPacket, buffer reference, side data.
constexpr size_t PACKET_OVERHEAD = 512;

/// A shorter wait is not a pause of the disk.
constexpr double COUNTED_WAIT_MS = 20.0;

struct Item {
    enum class Kind { Packet, End, Error };
    Kind kind = Kind::Packet;
    PacketPtr packet;
    int error = 0;
    bool first = false;       ///< the first packet of a pass that began at the start of the file
    int64_t pass = 0;
    double seconds = 0.0;
    size_t bytes = 0;

    bool isPacket() const { return kind == Kind::Packet; }
    bool isKey() const { return isPacket() && (packet->flags & AV_PKT_FLAG_KEY); }
    int64_t time() const { return packet->pts != AV_NOPTS_VALUE ? packet->pts : packet->dts; }
};

/// Where a packet is: enough to find it again after a seek. Not its DTS: with
/// Matroska libavformat makes it up, and makes up another one after a seek.
struct Mark {
    bool valid = false;
    int64_t pass = 0;
    int64_t time = AV_NOPTS_VALUE;
    int64_t pos = -1;

    static Mark of(const Item& i) { return Mark{true, i.pass, i.time(), i.packet->pos}; }
    bool isAt(int64_t t, int64_t p) const { return time != AV_NOPTS_VALUE ? t == time : (pos >= 0 && p == pos); }
};

/// How far before the cut each further attempt looks, when a seek landed after it.
constexpr double STEP_BACK_S[] = {0.0, 1.0, 4.0, 16.0, 64.0};
constexpr int STEP_BACK_COUNT = sizeof(STEP_BACK_S) / sizeof(STEP_BACK_S[0]);

size_t defaultTotalLimit() {
    const long pages = sysconf(_SC_PHYS_PAGES);
    const long page = sysconf(_SC_PAGESIZE);
    if (pages <= 0 || page <= 0) return size_t(256) << 20;
    return static_cast<size_t>(pages) * static_cast<size_t>(page) / 16;
}

} // namespace

struct PacketReserve::Core {
    // ---- set in open(), then only read ----
    AVFormatContext* ctx = nullptr;   ///< the reserve's thread only, once it runs
    int stream = -1;
    AVRational timeBase{1, 1};
    double frameSeconds = 0.04;       ///< for packets that do not say how long they last
    std::function<void()> closeFile;
    Options opt;
    bool threaded = false;
    bool noThread = false;   // wanted one, got none; set before anybody else sees the core

    // ---- under mutex ----
    mutable std::mutex mutex;
    std::condition_variable forReader;
    std::condition_variable forUser;
    std::deque<Item> items;
    double seconds = 0.0;
    size_t bytes = 0;
    size_t packets = 0;
    size_t part = 0;                  ///< bytes this file may hold now
    double fullSeconds = 0.0;         ///< see Stats
    int waits = 0;
    double lastWaitMs = 0.0;
    bool loop = false;
    bool aborted = false;
    bool closing = false;
    bool waiting = false;             ///< the thread has nothing to do

    bool seekWanted = false;
    int64_t seekTime = 0;
    int seekFlags = 0;
    int seekStream = -1;
    int seekResult = 0;

    // Where the reading is.
    bool ended = false;               ///< the end mark was the last thing read
    bool errorInHand = false;
    bool passHasPackets = false;
    bool nextIsFirst = true;
    int64_t pass = 0;
    Mark lastKeyOut;                  ///< the last keyframe that left the queue at its front

    // Packets were dropped from the end: cutAfter is the last one kept.
    bool cut = false;
    Mark cutKey, cutAfter;
    int cutAttempt = 0;
    bool skipping = false;            ///< the seek is done, looking for cutAfter

    // ---- the queue (mutex held) ----
    void account(const Item& i, int sign) {
        if (!i.isPacket()) return;
        seconds += sign * i.seconds;
        if (sign > 0) { bytes += i.bytes; ++packets; } else { bytes -= i.bytes; --packets; }
        if (packets == 0) seconds = 0.0;   // no drift from adding and taking away
    }
    void push(Item i) {
        account(i, +1);
        items.push_back(std::move(i));
        forUser.notify_all();
    }
    Item popFront() {
        Item i = std::move(items.front());
        items.pop_front();
        account(i, -1);
        if (i.isKey()) lastKeyOut = Mark::of(i);
        forReader.notify_one();
        return i;
    }
    /// Empties the queue. The caller frees what it gets without the mutex:
    /// it can be 128 MB, and the render thread may be waiting in setLoop().
    std::deque<Item> takeAll() {
        std::deque<Item> old;
        old.swap(items);
        seconds = fullSeconds = 0.0;
        bytes = packets = 0;
        errorInHand = false;
        return old;
    }

    bool hasRoom() const {
        if (packets < opt.minPackets) return true;
        return seconds < opt.seconds && bytes < part && packets < opt.maxPackets;
    }
    bool wantsMore() const {
        if (aborted || errorInHand) return false;
        if (ended && !(loop && passHasPackets)) return false;
        return hasRoom();
    }
    /// Over its part even without its last packet. Reading stops one packet
    /// after the limit, so a reserve that filled up normally is never cut.
    bool overPart() const {
        if (packets <= opt.minPackets) return false;
        for (auto i = items.rbegin(); i != items.rend(); ++i) {
            if (i->isPacket()) return bytes - i->bytes >= part;
        }
        return false;
    }

    /// True when packets were dropped.
    bool cutToPart(std::unique_lock<std::mutex>& lock) {
        if (!overPart()) return false;
        std::vector<Item> dropped;
        while (overPart()) {
            account(items.back(), -1);
            dropped.push_back(std::move(items.back()));
            items.pop_back();
        }
        while (items.back().kind == Item::Kind::Error) items.pop_back();
        errorInHand = false;
        skipping = false;
        pass = items.back().pass;
        nextIsFirst = false;
        passHasPackets = true;
        // An end mark as the last thing in hand is the ordinary state at the
        // end of the file: nothing to remember.
        ended = items.back().kind == Item::Kind::End;
        fullSeconds = std::min(fullSeconds, seconds);
        cut = !ended;
        if (cut) {
            cutAttempt = 0;
            cutAfter = Mark::of(items.back());
            cutKey = Mark{};
            for (auto i = items.rbegin(); i != items.rend() && i->pass == pass && i->isPacket(); ++i) {
                if (i->isKey()) { cutKey = Mark::of(*i); break; }
            }
            if (!cutKey.valid && lastKeyOut.valid && lastKeyOut.pass == pass) cutKey = lastKeyOut;
            if (!cutKey.valid) cutKey = cutAfter;
        }
        lock.unlock();
        dropped.clear();
        lock.lock();
        return true;
    }

    /// Index of the item a seek would land on, or -1 when it is not in hand.
    int findInHand(int64_t ts, int flags, int streamIndex) const {
        if (streamIndex != stream) return -1;
        if (flags & AVSEEK_FLAG_BYTE) {
            for (size_t n = 0; n < items.size(); ++n) {
                if (items[n].isKey() && items[n].packet->pos >= 0 && items[n].packet->pos == ts) return static_cast<int>(n);
            }
            return -1;
        }
        if (flags != AVSEEK_FLAG_BACKWARD) return -1;
        // The last keyframe at or before ts, once something of the same pass
        // comes after ts: only then is there no better keyframe still unread.
        int best = -1;
        int64_t bestPass = -1;
        for (size_t n = 0; n < items.size(); ++n) {
            const Item& i = items[n];
            if (i.pass != bestPass) { best = -1; bestPass = i.pass; }
            if (i.kind == Item::Kind::End) {
                if (best >= 0) return best;
                continue;
            }
            if (!i.isPacket()) return -1;
            const int64_t t = i.time();
            if (t == AV_NOPTS_VALUE) return -1;
            if (i.first && t >= ts) return static_cast<int>(n);
            if (i.isKey() && t <= ts) best = static_cast<int>(n);
            else if (t > ts && best >= 0) return best;
        }
        return -1;
    }

    // ---- the reserve's thread ----
    int fileSeek(int s, int64_t ts, int flags) {   // mutex not held
        const int ret = opt.io.seek(ctx, s, ts, flags);
        // Some demuxers leave it set, and then av_read_frame() goes on saying AVERROR_EOF.
        if (ret >= 0 && ctx->pb) ctx->pb->eof_reached = 0;
        return ret;
    }
    int64_t toStreamTime(double s) const { return static_cast<int64_t>(s / av_q2d(timeBase)); }

    void serveSeek(std::unique_lock<std::mutex>& lock) {
        const int64_t ts = seekTime;
        const int flags = seekFlags, s = seekStream;
        lock.unlock();
        const int ret = fileSeek(s, ts, flags);
        lock.lock();
        ++pass;
        passHasPackets = true;   // of a pass that did not begin at the start nothing can be said
        nextIsFirst = false;
        ended = skipping = cut = false;
        lastKeyOut = Mark{};
        seekResult = ret;
        seekWanted = false;
        forUser.notify_all();
    }

    /// The next pass of a loop.
    void rewindFile(std::unique_lock<std::mutex>& lock) {
        lock.unlock();
        const int ret = fileSeek(stream, 0, AVSEEK_FLAG_BACKWARD);
        lock.lock();
        if (closing || seekWanted) return;
        if (ret < 0) { pushError(ret); return; }
        ended = false;
        ++pass;
        passHasPackets = false;
        nextIsFirst = true;
    }

    /// Go back to where the reserve was cut: to a keyframe before it.
    void seekToCut(std::unique_lock<std::mutex>& lock) {
        const bool toStart = cutAttempt >= STEP_BACK_COUNT || cutKey.time == AV_NOPTS_VALUE;
        const int64_t ts = toStart ? 0 : cutKey.time - toStreamTime(STEP_BACK_S[cutAttempt]);
        lock.unlock();
        int ret = fileSeek(stream, ts, AVSEEK_FLAG_BACKWARD);
        if (ret < 0 && !toStart) ret = fileSeek(stream, 0, AVSEEK_FLAG_BACKWARD);
        lock.lock();
        if (closing || seekWanted) return;
        if (ret < 0) { pushError(ret); return; }
        cut = false;
        skipping = true;
    }

    /// While looking for the place of the cut: true when this packet is not to be kept.
    bool skip(const AVPacket& p) {
        const int64_t t = p.pts != AV_NOPTS_VALUE ? p.pts : p.dts;
        if (cutAfter.isAt(t, p.pos)) { skipping = false; return true; }
        // Keyframes come in the order of their times. One later than both marks: the place is behind us.
        const bool past = (p.flags & AV_PKT_FLAG_KEY) && t != AV_NOPTS_VALUE && cutAfter.time != AV_NOPTS_VALUE &&
                          t > std::max(cutKey.time, cutAfter.time);
        if (!past) return true;
        if (lookFurtherBack()) return true;
        skipping = false;   // not even from the start: go on from here
        return false;
    }
    bool lookFurtherBack() {
        if (cutAttempt >= STEP_BACK_COUNT) return false;
        if (cutKey.time == AV_NOPTS_VALUE) cutAttempt = STEP_BACK_COUNT; else ++cutAttempt;
        skipping = false;
        cut = true;
        return true;
    }

    void pushError(int err) {
        Item i;
        i.kind = Item::Kind::Error;
        i.error = err;
        i.pass = pass;
        errorInHand = true;
        push(std::move(i));
    }

    void readOne(std::unique_lock<std::mutex>& lock) {
        lock.unlock();
        PacketPtr p(av_packet_alloc());
        const int ret = p ? opt.io.read(ctx, p.get()) : AVERROR(ENOMEM);
        lock.lock();
        if (closing || seekWanted) return;   // it belongs to a place that nobody wants now
        if (ret == AVERROR_EOF) {
            if (skipping && lookFurtherBack()) return;
            skipping = false;
            Item i;
            i.kind = Item::Kind::End;
            i.pass = pass;
            ended = true;
            push(std::move(i));
            return;
        }
        if (ret < 0) { pushError(ret); return; }
        if (p->stream_index != stream) return;
        if (skipping && skip(*p)) return;

        Item i;
        i.pass = pass;
        i.first = nextIsFirst;
        i.seconds = p->duration > 0 ? p->duration * av_q2d(timeBase) : frameSeconds;
        i.bytes = static_cast<size_t>(std::max(p->size, 0)) + PACKET_OVERHEAD;
        i.packet = std::move(p);
        nextIsFirst = false;
        passHasPackets = true;
        push(std::move(i));
    }

    void run() {
        pthread_setname_np(pthread_self(), "disk-reserve");
        std::unique_lock<std::mutex> lock(mutex);
        while (!closing) {
            if (seekWanted) { serveSeek(lock); continue; }
            if (cutToPart(lock)) continue;
            if (!wantsMore()) {
                if (!errorInHand) fullSeconds = seconds;
                waiting = true;
                forReader.wait(lock);
                waiting = false;
                continue;
            }
            if (ended) { rewindFile(lock); continue; }
            if (cut) { seekToCut(lock); continue; }
            readOne(lock);
        }
        std::deque<Item> old = takeAll();
        lock.unlock();
        old.clear();
        if (closeFile) closeFile();
        closeFile = nullptr;
    }
};

// ---- all the reserves of the process ----
namespace {

struct Registry {
    std::mutex mutex;
    std::condition_variable threadEnded;
    size_t limit = defaultTotalLimit();
    int threads = 0;
    std::atomic<double> defaultSeconds{0.0};
};
/// Never destroyed: a thread may still be waiting for the disk when the process ends.
Registry& registry() {
    static Registry* r = new Registry;
    return *r;
}

} // namespace

/// The open ones. The registry's mutex is always taken before a core's.
template <typename CorePtr>
static std::vector<CorePtr>& openCores() {
    static std::vector<CorePtr>* v = new std::vector<CorePtr>;
    return *v;
}
template <typename CorePtr>
static void shareOut() {   // registry mutex held
    auto& cores = openCores<CorePtr>();
    if (cores.empty()) return;
    const size_t part = registry().limit / cores.size();
    for (auto& c : cores) {
        std::lock_guard<std::mutex> lock(c->mutex);
        c->part = std::min(c->opt.maxBytes, part);
        c->forReader.notify_one();
    }
}

PacketReserve::PacketReserve() = default;
PacketReserve::~PacketReserve() { close(); }

bool PacketReserve::open(AVFormatContext* ctx, int videoStream, std::function<void()> closeFile, const Options& options) {
    if (core_ || !ctx || videoStream < 0 || videoStream >= static_cast<int>(ctx->nb_streams)) return false;

    auto core = std::make_shared<Core>();
    core->ctx = ctx;
    core->stream = videoStream;
    core->opt = options;
    core->opt.minPackets = std::max<size_t>(core->opt.minPackets, 1);
    if (!core->opt.io.read) core->opt.io.read = [](AVFormatContext* c, AVPacket* p) { return av_read_frame(c, p); };
    if (!core->opt.io.seek) {
        core->opt.io.seek = [](AVFormatContext* c, int s, int64_t t, int f) { return av_seek_frame(c, s, t, f); };
    }
    const AVStream* st = ctx->streams[videoStream];
    core->timeBase = st->time_base;
    if (st->avg_frame_rate.num > 0 && st->avg_frame_rate.den > 0) core->frameSeconds = 1.0 / av_q2d(st->avg_frame_rate);

    if (options.seconds > 0.0) {
        std::vector<AVDiscard> before(ctx->nb_streams);
        for (unsigned i = 0; i < ctx->nb_streams; ++i) {
            before[i] = ctx->streams[i]->discard;
            if (static_cast<int>(i) != videoStream) ctx->streams[i]->discard = AVDISCARD_ALL;
        }
        core->threaded = true;
        core->closeFile = std::move(closeFile);
        Registry& r = registry();
        std::lock_guard<std::mutex> lock(r.mutex);
        openCores<std::shared_ptr<Core>>().push_back(core);
        shareOut<std::shared_ptr<Core>>();
        ++r.threads;
        try {
            if (options.beforeThread) options.beforeThread();
            // Detached: close() must not wait for a read in progress. The thread
            // owns the core until the file is closed.
            std::thread([core]() mutable {
                core->run();
                core.reset();
                Registry& reg = registry();
                std::lock_guard<std::mutex> l(reg.mutex);
                --reg.threads;
                reg.threadEnded.notify_all();
            }).detach();
        } catch (const std::system_error&) {
            // No thread to be had: read as without a reserve. The journal says so.
            --r.threads;
            openCores<std::shared_ptr<Core>>().pop_back();
            shareOut<std::shared_ptr<Core>>();
            for (unsigned i = 0; i < ctx->nb_streams; ++i) ctx->streams[i]->discard = before[i];
            core->threaded = false;
            core->noThread = true;
        }
    } else {
        core->closeFile = std::move(closeFile);
    }
    core_ = std::move(core);
    return true;
}

int PacketReserve::readPacket(AVPacket* out) {
    if (!core_ || !out) return AVERROR(EINVAL);
    Core& c = *core_;
    if (!c.threaded) return c.opt.io.read(c.ctx, out);

    av_packet_unref(out);
    std::unique_lock<std::mutex> lock(c.mutex);
    if (c.items.empty() && !c.aborted) {
        const auto t = std::chrono::steady_clock::now();
        c.forUser.wait(lock, [&c] { return c.aborted || !c.items.empty(); });
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
        if (!c.aborted && c.fullSeconds > 0.0 && ms >= COUNTED_WAIT_MS) {
            ++c.waits;
            c.lastWaitMs = ms;
            c.fullSeconds = 0.0;   // once for each time it is used up
        }
    }
    if (c.aborted) return AVERROR_EXIT;
    // The end stays until a seek, as with av_read_frame().
    if (c.items.front().kind == Item::Kind::End) return AVERROR_EOF;
    Item i = c.popFront();
    if (i.kind == Item::Kind::Error) {
        c.errorInHand = false;
        return i.error;
    }
    av_packet_move_ref(out, i.packet.get());
    return 0;
}

int PacketReserve::seek(int64_t timestamp, int flags, int streamIndex) {
    if (!core_) return AVERROR(EINVAL);
    Core& c = *core_;
    if (!c.threaded) return c.fileSeek(streamIndex, timestamp, flags);

    std::deque<Item> old;
    std::unique_lock<std::mutex> lock(c.mutex);   // released before old is freed
    if (c.aborted) return AVERROR_EXIT;
    const int found = c.findInHand(timestamp, flags, streamIndex);
    if (found >= 0) {
        for (int n = 0; n < found; ++n) old.push_back(c.popFront());
        c.fullSeconds = std::min(c.fullSeconds, c.seconds);
        return 0;
    }
    old = c.takeAll();
    c.seekTime = timestamp;
    c.seekFlags = flags;
    c.seekStream = streamIndex;
    c.seekWanted = true;
    c.forReader.notify_one();
    lock.unlock();
    old.clear();
    lock.lock();
    c.forUser.wait(lock, [&c] { return c.aborted || !c.seekWanted; });
    return c.aborted ? AVERROR_EXIT : c.seekResult;
}

void PacketReserve::setLoop(bool loop) {
    if (!core_) return;
    std::lock_guard<std::mutex> lock(core_->mutex);
    core_->loop = loop;
    core_->forReader.notify_one();
}

void PacketReserve::abort() {
    if (!core_ || !core_->threaded) return;
    std::lock_guard<std::mutex> lock(core_->mutex);
    core_->aborted = true;
    core_->forUser.notify_all();
}

void PacketReserve::close() {
    if (!core_) return;
    std::shared_ptr<Core> core = std::move(core_);
    core_.reset();
    if (!core->threaded) {
        if (core->closeFile) core->closeFile();
        return;
    }
    {
        std::lock_guard<std::mutex> lock(registry().mutex);
        auto& cores = openCores<std::shared_ptr<Core>>();
        cores.erase(std::remove(cores.begin(), cores.end(), core), cores.end());
        shareOut<std::shared_ptr<Core>>();
    }
    // An unload runs on the render thread: the reserve's thread frees the packets.
    std::lock_guard<std::mutex> lock(core->mutex);
    core->aborted = core->closing = true;
    core->forUser.notify_all();
    core->forReader.notify_one();
}

PacketReserve::Stats PacketReserve::stats() const {
    Stats s;
    if (!core_) return s;
    std::lock_guard<std::mutex> lock(core_->mutex);
    s.seconds = core_->seconds;
    s.bytes = core_->bytes;
    s.packets = core_->packets;
    s.limitBytes = core_->part;
    s.fullSeconds = core_->fullSeconds;
    s.waits = core_->waits;
    s.lastWaitMs = core_->lastWaitMs;
    s.noThread = core_->noThread;
    // Woken but not running yet still counts as waiting, so ask what it will find.
    s.idle = core_->waiting && !core_->seekWanted && !core_->overPart() && !core_->wantsMore();
    return s;
}

void PacketReserve::setDefaultSeconds(double seconds) { registry().defaultSeconds = seconds; }

PacketReserve::Options PacketReserve::defaultOptions() {
    Options o;
    o.seconds = registry().defaultSeconds;
    return o;
}

void PacketReserve::setTotalLimit(size_t bytes) {
    std::lock_guard<std::mutex> lock(registry().mutex);
    registry().limit = bytes ? bytes : defaultTotalLimit();
    shareOut<std::shared_ptr<Core>>();
}

size_t PacketReserve::totalLimit() {
    std::lock_guard<std::mutex> lock(registry().mutex);
    return registry().limit;
}

bool PacketReserve::waitForClosedFiles(int timeoutMs) {
    Registry& r = registry();
    std::unique_lock<std::mutex> lock(r.mutex);
    return r.threadEnded.wait_for(lock, std::chrono::milliseconds(timeoutMs),
                                  [&r] { return r.threads == static_cast<int>(openCores<std::shared_ptr<Core>>().size()); });
}

} // namespace videocomposer
