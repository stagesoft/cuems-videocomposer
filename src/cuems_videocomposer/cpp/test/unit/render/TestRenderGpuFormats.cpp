/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileContributor: Ion Reguera <ion@stagelab.coop>
 */
// The texture formats a frame can arrive in, drawn through the GPU path and checked on the output pixels:
// RGBA, HAP (DXT1), HAP Alpha (DXT5), HAP Q (YCoCg), HAP Q Alpha, NV12 and planar YUV 4:2:0.
#include "RenderFixture.h"

#include "../../../layer/LayerPlayback.h"

#include <array>

using namespace videocomposer;
using namespace videocomposer::unit;
using namespace videocomposer::unit::render;

namespace {

constexpr GLenum kDxt1 = 0x83F0;  // GL_COMPRESSED_RGB_S3TC_DXT1_EXT
constexpr GLenum kDxt5 = 0x83F3;  // GL_COMPRESSED_RGBA_S3TC_DXT5_EXT
constexpr int kSize = 16;

uint16_t rgb565(int r5, int g6, int b5) { return static_cast<uint16_t>((r5 << 11) | (g6 << 5) | b5); }

// One colour over the whole texture, 4x4 blocks.
std::vector<uint8_t> dxt1(uint16_t colour) {
    const uint8_t lo = colour & 0xff, hi = colour >> 8;
    std::vector<uint8_t> data;
    for (int i = 0; i < (kSize / 4) * (kSize / 4); ++i) data.insert(data.end(), {lo, hi, lo, hi, 0, 0, 0, 0});
    return data;
}
std::vector<uint8_t> rgtc1(uint8_t value) {
    std::vector<uint8_t> data;
    for (int i = 0; i < (kSize / 4) * (kSize / 4); ++i) data.insert(data.end(), {value, value, 0, 0, 0, 0, 0, 0});
    return data;
}
std::vector<uint8_t> dxt5(uint16_t colour, uint8_t alpha) {
    const uint8_t lo = colour & 0xff, hi = colour >> 8;
    std::vector<uint8_t> data;
    for (int i = 0; i < (kSize / 4) * (kSize / 4); ++i) {
        data.insert(data.end(), {alpha, alpha, 0, 0, 0, 0, 0, 0, lo, hi, lo, hi, 0, 0, 0, 0});
    }
    return data;
}

bool compressed(GPUTextureFrameBuffer& out, const std::vector<uint8_t>& data, GLenum format, HapVariant variant) {
    if (!out.allocate(frameInfo(kSize, kSize, PixelFormat::RGBA32), format, true)) return false;
    out.setHapVariant(variant);
    return out.uploadCompressedData(data.data(), data.size(), kSize, kSize, format);
}

// HAP Q as uncompressed texels: R = Co, G = Cg, B = scale, A = Y.
bool hapQ(GPUTextureFrameBuffer& out, Rgba ycocg) {
    if (!gpuPicture(out, kSize, kSize, [ycocg](int, int) { return ycocg; }, true)) return false;
    out.setHapVariant(HapVariant::HAP_Q);
    return true;
}

FrameInfo yuvInfo(bool fullRange) {
    FrameInfo info = frameInfo(kSize, kSize);
    info.fullRange = fullRange;
    return info;
}
bool nv12(GPUTextureFrameBuffer& out, const std::vector<uint8_t>& luma, uint8_t u, uint8_t v, bool fullRange = false) {
    std::vector<uint8_t> chroma;
    for (int i = 0; i < (kSize / 2) * (kSize / 2); ++i) chroma.insert(chroma.end(), {u, v});
    return out.allocateMultiPlane(yuvInfo(fullRange), TexturePlaneType::YUV_NV12) &&
           out.uploadMultiPlaneData(luma.data(), chroma.data(), nullptr, kSize, kSize, 0);
}
bool yuv420(GPUTextureFrameBuffer& out, const std::vector<uint8_t>& luma, uint8_t u, uint8_t v,
            bool fullRange = false) {
    const std::vector<uint8_t> us(kSize * kSize / 4, u), vs(kSize * kSize / 4, v);
    return out.allocateMultiPlane(yuvInfo(fullRange), TexturePlaneType::YUV_420P) &&
           out.uploadMultiPlaneData(luma.data(), us.data(), vs.data(), kSize, kSize / 2, kSize / 2);
}
std::vector<uint8_t> flat(uint8_t y) { return std::vector<uint8_t>(kSize * kSize, y); }

// Draws over a blue output.
std::array<uint8_t, 4> overBlue(Rig& rig, const GPUTextureFrameBuffer& frame, const LayerProperties& props) {
    rig.target.clear(0.0f, 0.0f, 1.0f, 1.0f);
    rig.renderer.setViewport(0, 0, rig.target.width(), rig.target.height());
    rig.renderer.renderLayerFromGPU(frame, props, frame.info());
    drainGlErrors();
    return rig.at(16, 16);
}

std::array<uint8_t, 4> drawn(Rig& rig, const GPUTextureFrameBuffer& frame,
                             const LayerProperties& props = visibleProps()) {
    rig.drawGpu(frame, props);
    return rig.at(16, 16);
}

}  // namespace

UNIT_TEST(render_gpu_rgba_frame_lands_like_a_cpu_frame) {
    RENDER_RIG(rig, 64, 64);
    GPUTextureFrameBuffer frame;
    TEST_ASSERT(gpuPicture(frame, 64, 64, [](int x, int y) {
        if (y < 32) return x < 32 ? kRed : kGreen;
        return x < 32 ? kBlue : kWhite;
    }));
    TEST_ASSERT(rig.drawGpu(frame, visibleProps()));
    TEST_ASSERT(rig.shows(8, 8, kRed));
    TEST_ASSERT(rig.shows(56, 8, kGreen));
    TEST_ASSERT(rig.shows(8, 56, kBlue));
    TEST_ASSERT(rig.shows(56, 56, kWhite));
    LayerProperties small = visibleProps();
    small.scaleX = small.scaleY = 0.25f;
    small.x = 16;
    TEST_ASSERT(rig.drawGpu(frame, small));
    TEST_ASSERT(rig.shows(45, 29, kRed));
    TEST_ASSERT(rig.shows(22, 29, kBlack));
    return true;
}

UNIT_TEST(render_gpu_frame_is_refused_when_hidden_or_empty) {
    RENDER_RIG(rig, 32, 32);
    GPUTextureFrameBuffer empty;
    TEST_ASSERT(!rig.drawGpu(empty, visibleProps()));
    TEST_ASSERT(rig.shows(16, 16, kBlack));
    GPUTextureFrameBuffer frame;
    TEST_ASSERT(gpuPicture(frame, kSize, kSize, [](int, int) { return kRed; }));
    LayerProperties hidden;
    TEST_ASSERT(!rig.drawGpu(frame, hidden));
    TEST_ASSERT(rig.shows(16, 16, kBlack));
    return true;
}

// A layer whose current frame is a texture (here the second user of a shared decoder) is drawn from it.
UNIT_TEST(render_layer_holding_a_gpu_frame_is_drawn) {
    RENDER_RIG(rig, 32, 32);
    GPUTextureFrameBuffer frame;
    TEST_ASSERT(gpuPicture(frame, kSize, kSize, [](int, int) { return kGreen; }));
    auto source = std::make_shared<StillSource>(solid(kSize, kSize, kRed));
    source->setCachedFrame(0, frame);
    VideoLayer layer;
    layer.setLayerId(4);
    layer.playback().setInputSource(std::static_pointer_cast<InputSource>(source), true, false);
    layer.setSyncSource(std::unique_ptr<SyncSource>(new FrameClock()));
    layer.playback().setMtcFollow(true);
    layer.properties().visible = true;
    layer.update();
    TEST_ASSERT(layer.isFrameOnGPU());
    rig.draw(std::vector<const VideoLayer*>{&layer});
    TEST_ASSERT(rig.shows(16, 16, kGreen));
    return true;
}

UNIT_TEST(render_gpu_opacity_and_blend) {
    RENDER_RIG(rig, 32, 32);
    GPUTextureFrameBuffer frame;
    TEST_ASSERT(gpuPicture(frame, kSize, kSize, [](int, int) { return kRed; }));
    LayerProperties props = visibleProps();
    props.opacity = 0.5f;
    TEST_ASSERT(nearRgb(overBlue(rig, frame, props), 128, 0, 128));
    props.opacity = 1.0f;
    props.blendMode = LayerProperties::OVERLAY;
    TEST_ASSERT(nearRgb(overBlue(rig, frame, props), 255, 0, 255));
    return true;
}

UNIT_TEST(render_hap_dxt1_frame) {
    RENDER_RIG(rig, 32, 32);
    GPUTextureFrameBuffer frame;
    TEST_ASSERT(compressed(frame, dxt1(rgb565(31, 0, 0)), kDxt1, HapVariant::HAP));
    TEST_ASSERT(nearRgb(drawn(rig, frame), 255, 0, 0));
    LayerProperties props = visibleProps();
    props.colorAdjust.brightness = -0.5f;
    TEST_ASSERT(nearRgb(drawn(rig, frame, props), 128, 0, 0));
    return true;
}

UNIT_TEST(render_hap_alpha_dxt5_frame) {
    RENDER_RIG(rig, 32, 32);
    GPUTextureFrameBuffer frame;
    TEST_ASSERT(compressed(frame, dxt5(rgb565(31, 0, 0), 128), kDxt5, HapVariant::HAP_ALPHA));
    TEST_ASSERT(nearRgb(overBlue(rig, frame, visibleProps()), 128, 0, 127));
    return true;
}

// YCoCg: R = Y + Co - Cg, G = Y + Cg, B = Y - Co - Cg, with Co and Cg divided by (B * 255 / 8) + 1.
UNIT_TEST(render_hap_q_frame_is_converted_from_ycocg) {
    RENDER_RIG(rig, 32, 32);
    GPUTextureFrameBuffer unscaled;
    TEST_ASSERT(hapQ(unscaled, {203, 116, 0, 113}));
    TEST_ASSERT(nearRgb(drawn(rig, unscaled), 200, 101, 50));
    GPUTextureFrameBuffer scaled;
    TEST_ASSERT(hapQ(scaled, {188, 128, 8, 120}));
    TEST_ASSERT(nearRgb(drawn(rig, scaled), 150, 120, 90));
    return true;
}

UNIT_TEST(render_hap_q_alpha_frame_combines_both_textures) {
    RENDER_RIG(rig, 32, 32);
    GPUTextureFrameBuffer frame;
    TEST_ASSERT(frame.allocateHapQAlpha(frameInfo(kSize, kSize, PixelFormat::RGBA32)));
    const std::vector<uint8_t> colour = dxt5(rgb565(25, 28, 0), 100), alpha = rgtc1(200);
    TEST_ASSERT(frame.uploadHapQAlphaData(colour.data(), colour.size(), alpha.data(), alpha.size(), kSize, kSize));
    TEST_ASSERT(nearRgb(overBlue(rig, frame, visibleProps()), 151, 67, 84, 6));
    return true;
}

UNIT_TEST(render_hap_q_opacity_fades_once) {
    RENDER_RIG(rig, 32, 32);
    GPUTextureFrameBuffer frame;
    TEST_ASSERT(hapQ(frame, {203, 116, 0, 113}));
    LayerProperties props = visibleProps();
    props.opacity = 0.5f;
    TEST_ASSERT(nearRgb(overBlue(rig, frame, props), 100, 50, 152, 6));
    return true;
}

UNIT_TEST(render_hap_q_alpha_opacity_fades_once) {
    RENDER_RIG(rig, 32, 32);
    GPUTextureFrameBuffer frame;
    TEST_ASSERT(frame.allocateHapQAlpha(frameInfo(kSize, kSize, PixelFormat::RGBA32)));
    const std::vector<uint8_t> colour = dxt5(rgb565(25, 28, 0), 100), alpha = rgtc1(255);
    TEST_ASSERT(frame.uploadHapQAlphaData(colour.data(), colour.size(), alpha.data(), alpha.size(), kSize, kSize));
    LayerProperties props = visibleProps();
    props.opacity = 0.5f;
    TEST_ASSERT(nearRgb(overBlue(rig, frame, props), 97, 43, 146, 6));
    return true;
}

UNIT_TEST(render_hap_q_obeys_layer_colour_settings) {
    RENDER_RIG(rig, 32, 32);
    GPUTextureFrameBuffer frame;
    TEST_ASSERT(hapQ(frame, {203, 116, 0, 113}));
    LayerProperties props = visibleProps();
    props.colorAdjust.brightness = -1.0f;
    TEST_ASSERT(nearRgb(drawn(rig, frame, props), 0, 0, 0));
    return true;
}

UNIT_TEST(render_nv12_neutral_chroma_is_grey_and_follows_luma) {
    RENDER_RIG(rig, 32, 32);
    GPUTextureFrameBuffer dark, mid;
    TEST_ASSERT(nv12(dark, flat(16), 128, 128));
    TEST_ASSERT(nv12(mid, flat(128), 128, 128));
    TEST_ASSERT(nearRgb(drawn(rig, dark), 0, 0, 0));
    const auto grey = drawn(rig, mid);
    TEST_ASSERT(std::abs(grey[0] - grey[1]) <= 3 && std::abs(grey[1] - grey[2]) <= 3);
    TEST_ASSERT(grey[0] > 100 && grey[0] < 140);
    return true;
}

UNIT_TEST(render_nv12_chroma_planes_are_read_as_u_then_v) {
    RENDER_RIG(rig, 32, 32);
    GPUTextureFrameBuffer red, blue;
    TEST_ASSERT(nv12(red, flat(63), 102, 240));  // BT.709 red
    TEST_ASSERT(nv12(blue, flat(32), 240, 118));  // BT.709 blue
    auto p = drawn(rig, red);
    TEST_ASSERT(p[0] > 180 && p[1] < 40 && p[2] < 40);
    p = drawn(rig, blue);
    TEST_ASSERT(p[2] > 180 && p[0] < 40 && p[1] < 40);
    return true;
}

UNIT_TEST(render_yuv420p_planes_give_the_same_picture_as_nv12) {
    RENDER_RIG(rig, 32, 32);
    const uint8_t samples[3][3] = {{63, 102, 240}, {32, 240, 118}, {128, 128, 128}};
    for (const auto& s : samples) {
        GPUTextureFrameBuffer planar, semi;
        TEST_ASSERT(yuv420(planar, flat(s[0]), s[1], s[2]));
        TEST_ASSERT(nv12(semi, flat(s[0]), s[1], s[2]));
        const auto want = drawn(rig, semi);
        TEST_ASSERT(nearRgb(drawn(rig, planar), want[0], want[1], want[2], 2));
    }
    return true;
}

UNIT_TEST(render_yuv_frames_are_upright_and_take_opacity_colour_and_warp) {
    RENDER_RIG(rig, 32, 32);
    std::vector<uint8_t> luma = flat(16);
    std::fill(luma.begin(), luma.begin() + kSize * kSize / 2, 180);  // bright top half
    for (const bool planar : {false, true}) {
        GPUTextureFrameBuffer frame;
        TEST_ASSERT(planar ? yuv420(frame, luma, 128, 128) : nv12(frame, luma, 128, 128));
        LayerProperties props = visibleProps();
        TEST_ASSERT(rig.drawGpu(frame, props));
        const int bright = rig.at(16, 4)[0];
        TEST_ASSERT(bright > 140);
        TEST_ASSERT(rig.shows(16, 28, kBlack));

        props.opacity = 0.0f;
        TEST_ASSERT(rig.drawGpu(frame, props));
        TEST_ASSERT(rig.shows(16, 4, kBlack));

        props.opacity = 1.0f;
        props.colorAdjust.brightness = 1.0f;
        TEST_ASSERT(rig.drawGpu(frame, props));
        TEST_ASSERT(rig.shows(16, 28, kWhite));

        props.colorAdjust.reset();
        float offsets[8] = {0.5f, 0.5f, -0.5f, 0.5f, -0.5f, -0.5f, 0.5f, -0.5f};
        std::copy(offsets, offsets + 8, props.cornerDeform.corners);
        props.cornerDeform.enabled = true;
        TEST_ASSERT(rig.drawGpu(frame, props));
        TEST_ASSERT(rig.shows(16, 3, kBlack));
        TEST_ASSERT(rig.at(16, 12)[0] > 140);
    }
    return true;
}

UNIT_TEST(render_yuv_video_white_reaches_full_white) {
    RENDER_RIG(rig, 32, 32);
    GPUTextureFrameBuffer frame;
    TEST_ASSERT(nv12(frame, flat(235), 128, 128));
    TEST_ASSERT(nearRgb(drawn(rig, frame), 255, 255, 255));
    return true;
}

// Full range planes already use 0-255: expanding them would clip the greys below 16 and above 235.
UNIT_TEST(render_yuv_full_range_frames_are_not_expanded) {
    RENDER_RIG(rig, 32, 32);
    for (const bool planar : {false, true}) {
        const auto shows = [&](uint8_t y, uint8_t u, uint8_t v, int r, int g, int b) {
            GPUTextureFrameBuffer frame;
            if (!(planar ? yuv420(frame, flat(y), u, v, true) : nv12(frame, flat(y), u, v, true))) return false;
            return nearRgb(drawn(rig, frame), r, g, b);
        };
        for (const int grey : {0, 8, 128, 235, 255}) {
            TEST_ASSERT(shows(static_cast<uint8_t>(grey), 128, 128, grey, grey, grey));
        }
        TEST_ASSERT(shows(54, 99, 255, 254, 0, 0));    // BT.709 red
        TEST_ASSERT(shows(18, 255, 116, 0, 0, 254));   // BT.709 blue
        // The next video range frame is expanded again
        GPUTextureFrameBuffer video;
        TEST_ASSERT(planar ? yuv420(video, flat(235), 128, 128) : nv12(video, flat(235), 128, 128));
        TEST_ASSERT(nearRgb(drawn(rig, video), 255, 255, 255));
    }
    return true;
}
