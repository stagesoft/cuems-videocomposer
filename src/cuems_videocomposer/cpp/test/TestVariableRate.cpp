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

// A video of variable rate is shown by time (1amfwm7qc44, plan cuems-RELATIONS
// Plans/2026-12-28-vc-variable-rate-1amfwm7qc44.md, AC1): for each number, the
// last picture of the file whose time has come. A picture that is ahead and one
// that stayed too long are both wrong.

#include "TestFramework.h"
#include "../input/AsyncDecodeQueue.h"
#include "../input/PictureTimes.h"
#include "../input/VideoFileInput.h"
#include "../video/FrameBuffer.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <map>
#include <string>
#include <thread>
#include <vector>

extern "C" {
#include <libavutil/adler32.h>
}

using namespace videocomposer;
using namespace videocomposer::test;

namespace {

// 5 s at 25 fps, with 5 s of sound, so a hole at the end is part of the file.
struct Pattern { const char* name; const char* filter; };
const Pattern PATTERNS[] = {
    {"constant", "null"},
    {"left", "select='lt(mod(n,10),6)'"},             // 4 of 10 left out
    {"lost", "select='not(eq(n,57))'"},             // one lost
    {"jitter", "settb=1/1000,setpts='PTS+mod(N*7,5)*3'"},   // up to 12 ms late
    {"close", "settb=1/1000,setpts='PTS+mod(N,2)*25'"},    // two pictures for one number, none for the next
    {"hole", "select='not(between(n,20,109))'"},
    {"end", "select='lt(n,90)'"},
    {"third", "select='lt(n,20)+not(mod(n,3))'"},               // every picture before a hole
    {"tail", "select='not(between(n,20,121))'"},                  // three pictures after it, the first a keyframe
    {"late", "select='gte(n,12)'"},                               // starts at 0.48 s
};
struct Format { const char* name; const char* codec; };
// A file with many small time steps has a high nominal rate, so these two are
// slow: in some formats only. And a constant file with open groups, read by
// software, is wrong at each keyframe since before this change (1amfwm7qc44, notes).
bool wanted(const Pattern& p, const Format& f) {
    const std::string pattern = p.name, format = f.name;
    if (pattern == "jitter" || pattern == "close") return format == "h264.mkv" || format == "prores.mov";
    if (format == "start.ts") return pattern == "constant";
    if (pattern == "late") return format == "h264.mp4";
    if (pattern == "tail" || format == "few.mp4") return pattern == "tail" && format == "few.mp4";
    return format != "open.mp4" || pattern == "left" || pattern == "hole";
}
const Format FORMATS[] = {
    {"h264.mp4", "libx264 -g 30 -bf 2 -sc_threshold 0"},
    {"h264.mkv", "libx264 -g 30 -bf 2 -sc_threshold 0"},
    {"distant.mp4", "libx264 -g 250 -bf 3 -sc_threshold 0"},
    {"mpeg4.mp4", "mpeg4 -g 30 -bf 2 -flags +cgop -sc_threshold 1000000000 -q:v 5"},
    {"open.mp4", "mpeg4 -g 30 -bf 2 -sc_threshold 1000000000 -q:v 5"},   // pictures shown before a keyframe, stored after it
    {"intra.mp4", "libx264 -g 1"},
    {"prores.mov", "prores_ks -profile:v 3"},
    {"few.mp4", "libx264 -g 20 -bf 2 -sc_threshold 0"},
    {"start.ts", "mpeg2video -g 12 -bf 2 -q:v 5"},                // MPEG-TS starts at 1.4 s
};

struct Clips {
    bool encoders = false;
    std::string dir;
    std::vector<std::string> names;
    Clips() {
        // Without them the tests are skipped; with them, clips that cannot be made are a failure.
        if (std::system("test $(ffmpeg -hide_banner -encoders 2>/dev/null | grep -cE ' (libx264|prores_ks|mpeg4) ') -ge 3") != 0) return;
        encoders = true;
        char tmpl[] = "/tmp/vc-variable-XXXXXX";
        if (const char* d = mkdtemp(tmpl)) dir = d;
        std::string all = "cd " + dir + " || exit 1; ";
        for (const auto& f : FORMATS) {
            // One process for each format, all at once.
            std::vector<Pattern> patterns;
            for (const auto& p : PATTERNS) if (wanted(p, f)) patterns.push_back(p);
            std::string make = "ffmpeg -nostdin -hide_banner -loglevel error -y -threads 1 -f lavfi -i testsrc2=s=160x88:r=25:d=5 "
                               "-f lavfi -i sine=d=5 -filter_complex_threads 1 -filter_complex '[0:v]split=" + std::to_string(patterns.size());
            for (const auto& p : patterns) make += std::string("[s") + p.name + "]";
            for (const auto& p : patterns) {
                std::string quoted = p.filter;
                for (size_t at = 0; (at = quoted.find('\'', at)) != std::string::npos; at += 4) quoted.replace(at, 1, "'\\''");
                make += std::string(";[s") + p.name + "]" + quoted + "[" + p.name + "]";
            }
            make += "'";
            for (const auto& p : patterns) {
                const std::string name = std::string(p.name) + "-" + f.name;
                make += std::string(" -map '[") + p.name + "]' -map 1:a -vsync passthrough " +
                        (std::string(p.filter).find("settb") == 0 ? "-enc_time_base 1:1000 " : "") + "-c:v " + f.codec + " -c:a pcm_s16le " +
                        (std::string(f.name).find("mp4") != std::string::npos ? "-c:a aac " : "") + name;
                names.push_back(name);
            }
            all += "{ " + make + " || touch failed; } & ";
        }
        all += "wait; test ! -e failed";
        if (std::system(all.c_str()) != 0) { (void)!std::system(("rm -rf " + dir).c_str()); dir.clear(); }
    }
    ~Clips() { if (!dir.empty()) (void)!std::system(("rm -rf " + dir).c_str()); }
    static const Clips& get() { static Clips c; return c; }
};
#define NEED_CLIPS() \
    if (!Clips::get().encoders) { std::cout << "(skipped: no ffmpeg, prores_ks or libx264) "; return true; } \
    TEST_ASSERT_FALSE(Clips::get().dir.empty())

// What the file has, read packet by packet: the truth for the tests.
struct Truth {
    std::vector<int64_t> pts;   // ascending
    AVRational timeBase{1, 1};
    double rate = 0;
    int64_t total = 0;
    explicit Truth(const std::string& path) {
        AVFormatContext* f = nullptr;
        if (avformat_open_input(&f, path.c_str(), nullptr, nullptr) < 0) return;
        avformat_find_stream_info(f, nullptr);
        const int v = av_find_best_stream(f, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        timeBase = f->streams[v]->time_base;
        rate = av_q2d(f->streams[v]->r_frame_rate);
        total = static_cast<int64_t>(f->duration / 1e6 * rate);
        AVPacket* p = av_packet_alloc();
        while (av_read_frame(f, p) >= 0) {
            if (p->stream_index == v) pts.push_back(p->pts);
            av_packet_unref(p);
        }
        av_packet_free(&p);
        avformat_close_input(&f);
        std::sort(pts.begin(), pts.end());
    }
    int64_t numberOf(int64_t t) const { return picturetimes::numberOf(t, 0, timeBase, rate); }
    /// The picture of a number. When two share it, the later one.
    int64_t at(int64_t number) const {
        int64_t right = pts[0];
        for (int64_t t : pts) {
            if (numberOf(t) > number) break;
            right = t;
        }
        return right;
    }
    bool constant() const { return picturetimes::constant(pts, timeBase, rate); }
};

// Straight, three loops, jumps into and out of the holes, every second number.
// FFmpeg can give a file with small time steps a nominal rate of 16000: there
// the numbers go on by many at a time, as they do on a screen.
struct Run { const char* name; bool loop; std::vector<int64_t> ask; };
int64_t stepOf(const Truth& t) { return std::max<int64_t>(1, static_cast<int64_t>(t.rate / 100)); }
std::vector<Run> runs(const Truth& truth) {
    const int64_t total = truth.total, step = stepOf(truth), unit = std::max<int64_t>(1, total / 125);   // 40 ms
    std::vector<Run> r{{"straight", false, {}}, {"3 loops", true, {}}, {"jumps", false, {}}, {"every second", false, {}}};
    for (int64_t n = 0; n < total; n += step) r[0].ask.push_back(n);
    for (int pass = 0; pass < 3; ++pass) r[1].ask.insert(r[1].ask.end(), r[0].ask.begin(), r[0].ask.end());
    for (int64_t start : {50, 5, 100, 27, 108, 0, 118, 59, 44, 94, 29, 89})
        for (int64_t n = start * unit; n < std::min(total, (start + 14) * unit); n += step) r[2].ask.push_back(n);
    for (int64_t n = 0; n < total; n += 2 * step) r[3].ask.push_back(n);
    return r;
}

// `check(clip)` for every clip, on a few threads.
template <typename F> bool everyClip(F check) {
    std::vector<std::string> names;
    for (const auto& n : Clips::get().names) if (n.find(".ts") == std::string::npos) names.push_back(n);   // has its own test
    std::atomic<size_t> next{0};
    std::atomic<bool> ok{true};
    std::vector<std::thread> threads;
    for (int i = 0; i < 4; ++i) threads.emplace_back([&] {
        for (size_t c; (c = next++) < names.size();) if (!check(names[c])) ok = false;
    });
    for (auto& t : threads) t.join();
    return ok;
}

} // namespace

REGISTER_TEST(VariableRate_TheListOfTheContainer) {
    NEED_CLIPS();
    for (const auto& name : Clips::get().names) {
        const std::string path = Clips::get().dir + "/" + name;
        const Truth truth(path);
        TEST_ASSERT(truth.pts.size() > 20);
        for (const char* p : {"constant", "end"}) if (name.find(p) == 0) TEST_ASSERT(truth.constant());
        for (const char* p : {"left", "lost", "hole", "third", "tail"}) if (name.find(p) == 0) TEST_ASSERT_FALSE(truth.constant());
        AVFormatContext* f = nullptr;
        TEST_ASSERT(avformat_open_input(&f, path.c_str(), nullptr, nullptr) >= 0);
        avformat_find_stream_info(f, nullptr);
        const auto listed = picturetimes::listed(f, av_find_best_stream(f, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0));
        avformat_close_input(&f);
        if (name.find("mkv") != std::string::npos) TEST_ASSERT(listed.empty());
        if (name.find("intra") != std::string::npos || name.find("prores") != std::string::npos) TEST_ASSERT(listed == truth.pts);
    }
    return true;
}

// The hardware path's queue. Here it decodes by software, the rest is the same.
REGISTER_TEST(VariableRate_TheQueueShowsByTime) {
    NEED_CLIPS();
    return everyClip([](const std::string& name) {
        const std::string path = Clips::get().dir + "/" + name;
        const Truth truth(path);
        AsyncDecodeQueue q;
        if (!q.open(path)) return false;
        for (const Run& run : runs(truth)) {
            q.setLoopMode(run.loop, truth.total);   // the total also without the loop, as the layer does
            const int seeks = q.seeksForTesting();
            int jumps = 1;
            q.seek(run.ask[0]);
            int64_t before = -2, sinceJump = 0;
            for (int64_t n : run.ask) {
                sinceJump = n == before + stepOf(truth) ? sinceJump + 1 : 0;
                if (sinceJump == 0 && before >= 0 && !run.loop) ++jumps;
                before = n;
                // A jump to just before a keyframe lands on that keyframe: a
                // constant file has nothing for the numbers up to it, as always.
                const bool mayMiss = truth.constant() && !run.loop && sinceJump < 3;
                int64_t got = -1;
                AVFrame* f = nullptr;
                for (int i = 0; i < (mayMiss ? 8 : 100) && got != n; ++i) f = q.getFrame(n, got, 25);
                if (mayMiss && got != n) continue;
                const int64_t shown = f && got == n ? f->best_effort_timestamp : -1;
                if (truth.numberOf(shown) != truth.numberOf(truth.at(n))) {
                    std::cerr << name << ", " << run.name << ": number " << n << " gave " << shown << ", not " << truth.at(n) << "\n";
                    return false;
                }
                // The start of the next pass is in the queue before the wrap.
                if (run.loop && n == run.ask.back()) {
                    for (int i = 0; i < 1000 && !q.hasFrame(truth.total); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(2));
                }
            }
            // No seek but the ones asked for, and one that was still on its way
            // when the run began. A jump into a hole can take two steps back.
            const int made = q.seeksForTesting() - seeks;
            const bool jumping = run.name == std::string("jumps");
            const int most = !jumping ? 2 : truth.constant() ? jumps + 1 : 3 * jumps;
            if (made > most) {
                std::cerr << name << ", " << run.name << ": number of seeks " << made << ", not " << most << "\n";
                return false;
            }
        }
        q.close();
        if (q.variableForTesting() == truth.constant()) {   // a jump is not a hole
            std::cerr << name << ": number of holes: the queue takes it for " << (truth.constant() ? "variable" : "constant") << "\n";
            return false;
        }
        return true;
    });
}

namespace {
bool shows(AsyncDecodeQueue& q, const Truth& truth, int64_t n, int64_t* shown = nullptr) {
    int64_t got = -1;
    AVFrame* f = nullptr;
    for (int i = 0; i < 100 && got != n; ++i) f = q.getFrame(n, got, 25);
    if (shown) *shown = f ? f->best_effort_timestamp : -1;
    return f && got == n && f->best_effort_timestamp == truth.at(n);
}
} // namespace

// The end was reached without the loop, and then the loop was switched on: the
// last picture does not answer for the next pass.
REGISTER_TEST(VariableRate_TheQueueLoopsAfterTheEnd) {
    NEED_CLIPS();
    const std::string path = Clips::get().dir + "/end-h264.mp4";
    const Truth truth(path);
    AsyncDecodeQueue q;
    TEST_ASSERT(q.open(path));
    const int seeks = q.seeksForTesting();
    for (int64_t n = 0; n < truth.total; ++n) TEST_ASSERT(shows(q, truth, n));
    TEST_ASSERT(shows(q, truth, truth.total + 50));   // without a loop it stays
    TEST_ASSERT_EQ(q.seeksForTesting(), seeks);
    q.setLoopMode(true, truth.total);
    for (int i = 0; i < 1000 && q.getNewestFrame() < truth.total; ++i) {
        q.setTargetFrame(truth.total - 1);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    TEST_ASSERT(q.getNewestFrame() >= truth.total);
    for (int64_t n = 0; n < 20; ++n) TEST_ASSERT(shows(q, truth, n));
    return true;
}

// Played to the end without a loop, and then an earlier number is asked for
// before the seek: the last picture is not the one of that number.
REGISTER_TEST(VariableRate_TheLastPictureIsNotAnEarlierOne) {
    NEED_CLIPS();
    for (const char* name : {"/constant-h264.mp4", "/end-h264.mp4", "/hole-h264.mp4"}) {
        const std::string path = Clips::get().dir + name;
        const Truth truth(path);
        AsyncDecodeQueue q;
        TEST_ASSERT(q.open(path));
        q.setLoopMode(false, truth.total);
        for (int64_t n = 0; n < truth.total; ++n) TEST_ASSERT(shows(q, truth, n));
        TEST_ASSERT(shows(q, truth, truth.total + 50));   // the end is in, it stays
        for (int64_t n : {0, 40}) {
            TEST_ASSERT_FALSE(q.hasFrame(n));
            int64_t got = -1;
            AVFrame* f = q.getFrame(n, got, 0);
            TEST_ASSERT(got != n || (f && f->best_effort_timestamp == truth.at(n)));
        }
    }
    return true;
}

// The first thing asked of a file just opened is a moment in a hole, right
// before a keyframe: that keyframe is not the answer.
REGISTER_TEST(VariableRate_TheFirstJumpIntoAHole) {
    NEED_CLIPS();
    return everyClip([](const std::string& name) {
        const std::string path = Clips::get().dir + "/" + name;
        const Truth truth(path);
        if (truth.constant() || truth.rate > 100 || name.find(".mp4") == std::string::npos) return true;
        for (int64_t n = 1; n + 1 < truth.total; ++n) {
            if (truth.at(n) != truth.at(n - 1) || truth.at(n) == truth.at(n + 1)) continue;   // the last number of a hole
            AsyncDecodeQueue q;
            if (!q.open(path)) return false;
            q.seek(n);
            int64_t shown = -1;
            if (shows(q, truth, n, &shown)) continue;
            std::cerr << name << ": number " << n << " gave " << shown << ", not " << truth.at(n) << "\n";
            return false;
        }
        return true;
    });
}

// A file that does not start at 0 s has real numbers past the end of the loop.
// The queue takes them for the next pass and is wrong there (1amfwm7qdjf); it
// must be right again soon after the wrap.
REGISTER_TEST(VariableRate_AFileThatStartsAtAnotherTime) {
    NEED_CLIPS();
    const std::string path = Clips::get().dir + "/constant-start.ts";
    const Truth truth(path);
    const int64_t first = truth.numberOf(truth.pts[0]);
    TEST_ASSERT(first > 20 && truth.numberOf(truth.pts.back()) > truth.total);
    AsyncDecodeQueue q;
    TEST_ASSERT(q.open(path));
    q.setLoopMode(true, truth.total);
    for (int pass = 0; pass < 3; ++pass) {
        for (int64_t n = 0; n < truth.total; ++n) {
            int64_t shown = -1;
            if (n < first) {
                q.getFrame(n, shown, 20);
                continue;
            }
            if (shows(q, truth, n, &shown)) continue;
            std::cerr << "pass " << pass << ": number " << n << " gave " << shown << ", not " << truth.at(n) << "\n";
            return false;
        }
    }
    return true;
}

// On the way from a keyframe to the number asked for, nothing older is given.
REGISTER_TEST(VariableRate_NothingOlderOnTheWay) {
    NEED_CLIPS();
    const std::string path = Clips::get().dir + "/constant-distant.mp4";
    const Truth truth(path);
    AsyncDecodeQueue q;
    TEST_ASSERT(q.open(path));
    TEST_ASSERT(shows(q, truth, 0));
    for (int round = 0; round < 10; ++round) {
        q.seek(100);
        // One that was just decoded can be seen before the queue is trimmed.
        int64_t got = -1;
        int older = 0, nothing = 0;
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (got != 100 && std::chrono::steady_clock::now() < end) {
            std::this_thread::sleep_for(std::chrono::microseconds(20));   // the decoder needs the lock too
            q.getFrame(100, got, 0);
            if (got == -1) ++nothing; else if (got < 98) ++older;
        }
        TEST_ASSERT_EQ(got, 100);
        TEST_ASSERT(older < nothing);
    }
    return true;
}

// Eight numbers of 16000 fps are half a millisecond: two pictures ahead, then.
REGISTER_TEST(VariableRate_TwoPicturesAheadAtAnAbsurdRate) {
    NEED_CLIPS();
    const std::string path = Clips::get().dir + "/jitter-prores.mov";
    const Truth truth(path);
    TEST_ASSERT(truth.rate > 1000);
    AsyncDecodeQueue q;
    TEST_ASSERT(q.open(path));
    TEST_ASSERT(shows(q, truth, truth.numberOf(truth.pts[10])));
    const int64_t twoAhead = truth.numberOf(truth.pts[12]);
    for (int i = 0; i < 1000 && q.getNewestFrame() < twoAhead; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    TEST_ASSERT(q.getNewestFrame() >= twoAhead);
    return true;
}

// The software path.
REGISTER_TEST(VariableRate_ReadFrameShowsByTime) {
    NEED_CLIPS();
    return everyClip([](const std::string& name) {
        if (name.find("late") == 0) return true;   // here time counts from the first picture (1amfwm7qdjf)
        const std::string path = Clips::get().dir + "/" + name;
        const Truth truth(path);
        VideoFileInput in;
        in.setHardwareDecodePreference(VideoFileInput::HardwareDecodePreference::SOFTWARE_ONLY);
        if (!in.open(path) || in.getFrameInfo().totalFrames != truth.total) {
            std::cerr << name << ": number of frames " << in.getFrameInfo().totalFrames << ", not " << truth.total << "\n";
            return false;
        }
        FrameBuffer buffer;
        std::map<int64_t, uint32_t> pictures;   // the checksum of each picture, by its time
        for (const Run& run : runs(truth)) {
            for (int64_t n : run.ask) {
                const bool read = in.readFrame(n, buffer);
                const int64_t shown = read ? in.shownPtsForTesting() : -1;
                if (truth.numberOf(shown) != truth.numberOf(truth.at(n))) {
                    std::cerr << name << ", " << run.name << ": number " << n << " gave " << shown << ", not " << truth.at(n) << "\n";
                    return false;
                }
                const uint32_t sum = av_adler32_update(1, buffer.data(), size_t(buffer.info().width) * buffer.info().height * 4);
                if (pictures.emplace(shown, sum).first->second != sum) {
                    std::cerr << name << ", " << run.name << ": number " << n << " is another picture than before\n";
                    return false;
                }
            }
        }
        return pictures.size() + 1 >= truth.pts.size() / 2;
    });
}
