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

// The software path converts a clip with the clip's own YUV matrix and range (1amfwm7pwet). swscale takes
// every clip as BT.601 unless told, which showed BT.709 red as 232,0,1.

#include "TestFramework.h"
#include "../input/SwsColor.h"
#include "../input/VideoFileInput.h"
#include "../video/FrameBuffer.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>
#include <unistd.h>

using namespace videocomposer;
using namespace videocomposer::test;

namespace {

using Yuv = std::array<uint8_t, 3>;

bool near3(const uint8_t* p, int r, int g, int b, int tol = 3) {
    const bool ok = std::abs(p[0] - r) <= tol && std::abs(p[1] - g) <= tol && std::abs(p[2] - b) <= tol;
    if (!ok) std::cout << "\n  got " << +p[0] << "," << +p[1] << "," << +p[2] << " wanted " << r << "," << g
                       << "," << b << " ";
    return ok;
}

// One flat 64x64 frame through swscale to RGBA, as FFmpegLiveInput does.
std::array<uint8_t, 3> converted(AVPixelFormat fmt, Yuv yuv, AVColorSpace space, AVColorRange range,
                                 const AVCodecParameters* container = nullptr) {
    AVFrame* f = av_frame_alloc();
    f->format = fmt;
    f->width = f->height = 64;
    f->colorspace = space;
    f->color_range = range;
    av_frame_get_buffer(f, 0);
    for (int p = 0; p < 3; ++p) std::memset(f->data[p], yuv[p], static_cast<size_t>(f->linesize[p]) * (p ? 32 : 64));
    SwsContext* ctx = sws_getContext(64, 64, fmt, 64, 64, AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr);
    setSwsSourceColor(ctx, *f, container);
    std::vector<uint8_t> rgba(64 * 64 * 4);
    uint8_t* dst[4] = {rgba.data(), nullptr, nullptr, nullptr};
    int stride[4] = {64 * 4, 0, 0, 0};
    sws_scale(ctx, f->data, f->linesize, 0, 64, dst, stride);
    sws_freeContext(ctx);
    av_frame_free(&f);
    const uint8_t* c = &rgba[(32 * 64 + 32) * 4];
    return {c[0], c[1], c[2]};
}

constexpr Yuv kRed709{63, 102, 240}, kRed601{81, 90, 240}, kBlue709{32, 240, 118};

}  // namespace

bool test_SwsColor_MatrixOfTheClip() {
    const auto V = AVCOL_RANGE_MPEG;
    const auto F = AV_PIX_FMT_YUV420P;
    TEST_ASSERT_TRUE(near3(converted(F, kRed709, AVCOL_SPC_BT709, V).data(), 255, 0, 0));
    TEST_ASSERT_TRUE(near3(converted(F, kBlue709, AVCOL_SPC_BT709, V).data(), 0, 0, 255));
    TEST_ASSERT_TRUE(near3(converted(F, kRed709, AVCOL_SPC_UNSPECIFIED, V).data(), 255, 0, 0));
    TEST_ASSERT_TRUE(near3(converted(F, kRed601, AVCOL_SPC_SMPTE170M, V).data(), 255, 0, 0));
    TEST_ASSERT_TRUE(near3(converted(F, kRed601, AVCOL_SPC_BT470BG, V).data(), 255, 0, 0));
    // What the frame does not say comes from the container
    AVCodecParameters* c = avcodec_parameters_alloc();
    c->color_space = AVCOL_SPC_SMPTE170M;
    const auto red = converted(F, kRed601, AVCOL_SPC_UNSPECIFIED, V, c);
    avcodec_parameters_free(&c);
    TEST_ASSERT_TRUE(near3(red.data(), 255, 0, 0));
    return true;
}

bool test_SwsColor_RangeOfTheClip() {
    const auto S = AVCOL_SPC_BT709;
    for (const uint8_t grey : {0, 8, 128, 235, 255}) {
        TEST_ASSERT_TRUE(near3(converted(AV_PIX_FMT_YUV420P, {grey, 128, 128}, S, AVCOL_RANGE_JPEG).data(), grey, grey, grey));
        TEST_ASSERT_TRUE(near3(converted(AV_PIX_FMT_YUVJ420P, {grey, 128, 128}, S, AVCOL_RANGE_UNSPECIFIED).data(), grey, grey, grey));
    }
    TEST_ASSERT_TRUE(near3(converted(AV_PIX_FMT_YUV420P, {235, 128, 128}, S, AVCOL_RANGE_MPEG).data(), 255, 255, 255));
    TEST_ASSERT_TRUE(near3(converted(AV_PIX_FMT_YUV420P, {16, 128, 128}, S, AVCOL_RANGE_UNSPECIFIED).data(), 0, 0, 0));
    return true;
}

// Real files through VideoFileInput, frame 0 and the same-frame return.
bool test_SwsColor_SoftwareClipShowsItsColors() {
    if (std::system("ffmpeg -version >/dev/null 2>&1") != 0) {
        std::cout << "SKIPPED (no ffmpeg) ";
        return true;
    }
    char tmpl[] = "/tmp/vc-swscolor-XXXXXX";
    const char* d = mkdtemp(tmpl);
    TEST_ASSERT_TRUE(d != nullptr);
    const std::string dir = d;
    struct Case { const char* tag; Yuv yuv; };
    bool ok = true;
    for (const Case& c : {Case{"bt709", kRed709}, Case{"unknown", kRed709}, Case{"smpte170m", kRed601}}) {
        const std::string raw = dir + "/in.yuv", clip = dir + "/" + c.tag + ".mkv";
        FILE* f = std::fopen(raw.c_str(), "wb");
        TEST_ASSERT_TRUE(f != nullptr);
        for (int n = 0; n < 5; ++n) {
            for (int p = 0; p < 3; ++p) {
                const std::vector<uint8_t> plane(p ? 160 * 120 : 320 * 240, c.yuv[p]);
                std::fwrite(plane.data(), 1, plane.size(), f);
            }
        }
        std::fclose(f);
        const std::string cmd = "ffmpeg -nostdin -loglevel error -y -f rawvideo -pix_fmt yuv420p -s 320x240 -r 25 -i " +
                                raw + " -c:v ffv1 -color_range tv -colorspace " + c.tag + " " + clip;
        bool good = std::system(cmd.c_str()) == 0;
        VideoFileInput in;
        in.setHardwareDecodePreference(VideoFileInput::HardwareDecodePreference::SOFTWARE_ONLY);
        FrameBuffer buf;
        good = good && in.open(clip);
        for (int pass = 0; good && pass < 2; ++pass) {
            good = in.readFrame(0, buf);
            if (!good) break;
            const uint8_t* p = buf.data() + (120 * 320 + 160) * 4;  // BGRA
            const uint8_t rgb[3] = {p[2], p[1], p[0]};
            good = near3(rgb, 255, 0, 0);
        }
        if (!good) std::cout << "(" << c.tag << ") ";
        ok = ok && good;
        in.close();
    }
    (void)std::system(("rm -rf " + dir).c_str());
    TEST_ASSERT_TRUE(ok);
    return true;
}
