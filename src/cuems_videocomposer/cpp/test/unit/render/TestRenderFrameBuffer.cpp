/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// GPUTextureFrameBuffer: what it allocates and uploads (read back from the textures), who deletes them, and
// what it refuses.
#include "RenderFixture.h"

#include <utility>

using namespace videocomposer;
using namespace videocomposer::unit;
using namespace videocomposer::unit::render;

namespace {

constexpr GLenum kDxt1 = 0x83F0;
constexpr GLenum kDxt5 = 0x83F3;

struct Level {
    GLint width = 0, height = 0, format = 0;
};

Level levelOf(GLuint texture) {
    Level level;
    glBindTexture(GL_TEXTURE_2D, texture);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &level.width);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &level.height);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &level.format);
    glBindTexture(GL_TEXTURE_2D, 0);
    return level;
}

std::vector<uint8_t> texels(GLuint texture, GLenum format, int channels) {
    const Level level = levelOf(texture);
    std::vector<uint8_t> data(static_cast<size_t>(level.width) * level.height * channels);
    glBindTexture(GL_TEXTURE_2D, texture);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glGetTexImage(GL_TEXTURE_2D, 0, format, GL_UNSIGNED_BYTE, data.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    return data;
}

std::vector<uint8_t> ramp(size_t size, uint8_t start = 0) {
    std::vector<uint8_t> data(size);
    for (size_t i = 0; i < size; ++i) data[i] = static_cast<uint8_t>(start + i);
    return data;
}

bool clean() {
    const GLenum error = glGetError();
    drainGlErrors();
    return error == GL_NO_ERROR;
}

FrameInfo info8x4() { return frameInfo(8, 4, PixelFormat::RGBA32); }

}  // namespace

UNIT_TEST(render_framebuffer_new_one_is_empty) {
    RENDER_REQUIRE_GL();
    GPUTextureFrameBuffer buffer;
    TEST_ASSERT(!buffer.isValid());
    TEST_ASSERT(!buffer.isGPUTexture());
    TEST_ASSERT(!buffer.isHAPTexture());
    TEST_ASSERT(buffer.getTextureId() == 0);
    TEST_ASSERT(buffer.getNumPlanes() == 1);
    TEST_ASSERT(buffer.getPlaneType() == TexturePlaneType::SINGLE);
    TEST_ASSERT(buffer.getHapVariant() == HapVariant::NONE);
    const std::vector<uint8_t> data = ramp(128);
    TEST_ASSERT(!buffer.uploadUncompressedData(data.data(), data.size(), 8, 4, GL_RGBA8));
    TEST_ASSERT(!buffer.uploadCompressedData(data.data(), data.size(), 8, 4, kDxt5));
    TEST_ASSERT(!buffer.uploadMultiPlaneData(data.data(), data.data(), data.data(), 8, 4, 4));
    TEST_ASSERT(!buffer.uploadHapQAlphaData(data.data(), 64, data.data(), 32, 8, 8));
    return true;
}

UNIT_TEST(render_framebuffer_uncompressed_upload_holds_the_pixels) {
    RENDER_REQUIRE_GL();
    drainGlErrors();
    GPUTextureFrameBuffer buffer;
    TEST_ASSERT(buffer.allocate(info8x4(), GL_RGBA8));
    TEST_ASSERT(buffer.isValid() && !buffer.isHAPTexture());
    TEST_ASSERT(buffer.getTextureFormat() == GL_RGBA8);
    TEST_ASSERT(buffer.info().width == 8 && buffer.info().height == 4);
    const Level level = levelOf(buffer.getTextureId());
    TEST_ASSERT(level.width == 8 && level.height == 4 && level.format == GL_RGBA8);

    const std::vector<uint8_t> first = ramp(128), second = ramp(128, 100);
    TEST_ASSERT(buffer.uploadUncompressedData(first.data(), first.size(), 8, 4, GL_RGBA8));
    TEST_ASSERT(texels(buffer.getTextureId(), GL_RGBA, 4) == first);
    TEST_ASSERT(buffer.uploadUncompressedData(second.data(), second.size(), 8, 4, GL_RGBA8));
    TEST_ASSERT(texels(buffer.getTextureId(), GL_RGBA, 4) == second);

    const std::vector<uint8_t> bigger = ramp(16 * 8 * 4, 7);
    TEST_ASSERT(buffer.uploadUncompressedData(bigger.data(), bigger.size(), 16, 8, GL_RGBA8));
    TEST_ASSERT(levelOf(buffer.getTextureId()).width == 16);
    TEST_ASSERT(texels(buffer.getTextureId(), GL_RGBA, 4) == bigger);
    TEST_ASSERT(clean());
    return true;
}

UNIT_TEST(render_framebuffer_upload_skips_the_row_padding) {
    RENDER_REQUIRE_GL();
    GPUTextureFrameBuffer buffer;
    TEST_ASSERT(buffer.allocate(info8x4(), GL_RGBA8));
    std::vector<uint8_t> padded(48 * 4, 0xEE), tight;
    for (int y = 0; y < 4; ++y) {
        const std::vector<uint8_t> row = ramp(32, static_cast<uint8_t>(y * 40));
        std::copy(row.begin(), row.end(), padded.begin() + y * 48);
        tight.insert(tight.end(), row.begin(), row.end());
    }
    for (int twice = 0; twice < 2; ++twice) {
        TEST_ASSERT(buffer.uploadUncompressedData(padded.data(), padded.size(), 8, 4, GL_RGBA8, 48));
        TEST_ASSERT(texels(buffer.getTextureId(), GL_RGBA, 4) == tight);
    }
    // the row length must not stay set for the next upload
    TEST_ASSERT(buffer.uploadUncompressedData(tight.data(), tight.size(), 8, 4, GL_RGBA8, 32));
    TEST_ASSERT(texels(buffer.getTextureId(), GL_RGBA, 4) == tight);
    return true;
}

UNIT_TEST(render_framebuffer_refuses_bad_uploads_and_allocations) {
    RENDER_REQUIRE_GL();
    drainGlErrors();
    const std::vector<uint8_t> data = ramp(128);
    GPUTextureFrameBuffer buffer;
    TEST_ASSERT(buffer.allocate(info8x4(), GL_RGBA8));
    TEST_ASSERT(!buffer.uploadUncompressedData(nullptr, 128, 8, 4, GL_RGBA8));
    TEST_ASSERT(!buffer.uploadUncompressedData(data.data(), 0, 8, 4, GL_RGBA8));
    TEST_ASSERT(!buffer.uploadUncompressedData(data.data(), 128, -8, 4, GL_RGBA8));
    TEST_ASSERT(!buffer.uploadUncompressedData(data.data(), 128, -8, 4, GL_RGBA8, 64));
    TEST_ASSERT(!buffer.uploadCompressedData(nullptr, 64, 8, 8, kDxt5));
    TEST_ASSERT(!buffer.uploadCompressedData(data.data(), 0, 8, 8, kDxt5));
    TEST_ASSERT(!buffer.uploadCompressedData(data.data(), 5, 8, 8, kDxt5));  // not the size of 8x8 DXT5
    TEST_ASSERT(clean());

    FrameInfo negative = info8x4();
    negative.width = -1;
    GPUTextureFrameBuffer bad;
    TEST_ASSERT(!bad.allocate(negative, GL_RGBA8));
    TEST_ASSERT(!bad.isValid());
    TEST_ASSERT(!bad.allocate(info8x4(), 0x1234));  // no such format
    TEST_ASSERT(!bad.isValid());
    TEST_ASSERT(!bad.allocateMultiPlane(negative, TexturePlaneType::YUV_NV12));
    TEST_ASSERT(!bad.isValid());
    TEST_ASSERT(!bad.allocateMultiPlane(info8x4(), TexturePlaneType::HAP_Q_ALPHA));  // has its own call
    TEST_ASSERT(!bad.isValid());
    drainGlErrors();
    return true;
}

UNIT_TEST(render_framebuffer_compressed_upload_reuses_and_replaces_storage) {
    RENDER_REQUIRE_GL();
    drainGlErrors();
    GPUTextureFrameBuffer buffer;
    TEST_ASSERT(buffer.allocate(frameInfo(8, 8, PixelFormat::RGBA32), kDxt1, true));
    TEST_ASSERT(buffer.isHAPTexture());
    const std::vector<uint8_t> red = {0, 0xF8, 0, 0xF8, 0, 0, 0, 0}, green = {0xE0, 7, 0xE0, 7, 0, 0, 0, 0};
    std::vector<uint8_t> frame;
    for (int i = 0; i < 4; ++i) frame.insert(frame.end(), red.begin(), red.end());
    TEST_ASSERT(buffer.uploadCompressedData(frame.data(), frame.size(), 8, 8, kDxt1));
    TEST_ASSERT(texels(buffer.getTextureId(), GL_RGBA, 4)[0] == 255);
    frame.clear();
    for (int i = 0; i < 4; ++i) frame.insert(frame.end(), green.begin(), green.end());
    TEST_ASSERT(buffer.uploadCompressedData(frame.data(), frame.size(), 8, 8, kDxt1));
    auto pixels = texels(buffer.getTextureId(), GL_RGBA, 4);
    TEST_ASSERT(pixels[0] == 0 && pixels[1] == 255);
    TEST_ASSERT(!buffer.uploadCompressedData(frame.data(), 9, 8, 8, kDxt1));  // wrong size for the same storage
    TEST_ASSERT(buffer.uploadCompressedData(frame.data(), 8, 4, 4, kDxt1));    // a smaller picture
    TEST_ASSERT(levelOf(buffer.getTextureId()).width == 4);
    TEST_ASSERT(clean());
    return true;
}

UNIT_TEST(render_framebuffer_owner_deletes_and_views_do_not) {
    RENDER_REQUIRE_GL();
    GLuint id = 0;
    {
        GPUTextureFrameBuffer owner;
        TEST_ASSERT(owner.allocate(info8x4(), GL_RGBA8));
        id = owner.getTextureId();
        {
            GPUTextureFrameBuffer view(owner);
            GPUTextureFrameBuffer assigned;
            assigned = owner;
            TEST_ASSERT(view.getTextureId() == id && assigned.getTextureId() == id);
            TEST_ASSERT(view.info().width == 8 && view.getTextureFormat() == GL_RGBA8);
            view.release();
            TEST_ASSERT(!view.isValid());
            TEST_ASSERT(glIsTexture(id));
        }
        TEST_ASSERT(glIsTexture(id));
        GPUTextureFrameBuffer& self = owner;
        owner = self;
        owner = std::move(self);
        TEST_ASSERT(owner.getTextureId() == id && glIsTexture(id));
    }
    TEST_ASSERT(!glIsTexture(id));
    return true;
}

UNIT_TEST(render_framebuffer_move_passes_ownership_on) {
    RENDER_REQUIRE_GL();
    GLuint moved = 0, replaced = 0;
    {
        GPUTextureFrameBuffer first;
        TEST_ASSERT(first.allocate(info8x4(), GL_RGBA8));
        moved = first.getTextureId();
        GPUTextureFrameBuffer second(std::move(first));
        TEST_ASSERT(!first.isValid() && second.getTextureId() == moved);

        GPUTextureFrameBuffer third;
        TEST_ASSERT(third.allocate(info8x4(), GL_RGBA8));
        replaced = third.getTextureId();
        third = std::move(second);
        TEST_ASSERT(!second.isValid() && third.getTextureId() == moved);
        TEST_ASSERT(!glIsTexture(replaced));
        TEST_ASSERT(glIsTexture(moved));
    }
    TEST_ASSERT(!glIsTexture(moved));
    return true;
}

UNIT_TEST(render_framebuffer_copying_over_an_owner_frees_its_texture) {
    RENDER_REQUIRE_GL();
    GPUTextureFrameBuffer keep, overwritten;
    TEST_ASSERT(keep.allocate(info8x4(), GL_RGBA8));
    TEST_ASSERT(overwritten.allocate(info8x4(), GL_RGBA8));
    const GLuint old = overwritten.getTextureId();
    overwritten = keep;
    TEST_ASSERT(!glIsTexture(old));
    TEST_ASSERT(overwritten.getTextureId() == keep.getTextureId());
    return true;
}

UNIT_TEST(render_framebuffer_allocating_again_frees_the_previous_textures) {
    RENDER_REQUIRE_GL();
    GPUTextureFrameBuffer buffer;
    TEST_ASSERT(buffer.allocateMultiPlane(info8x4(), TexturePlaneType::YUV_420P));
    const GLuint planes[3] = {buffer.getTextureId(0), buffer.getTextureId(1), buffer.getTextureId(2)};
    TEST_ASSERT(buffer.allocate(info8x4(), GL_RGBA8));
    for (GLuint plane : planes) TEST_ASSERT(plane == buffer.getTextureId() || !glIsTexture(plane));
    TEST_ASSERT(buffer.getNumPlanes() == 1 && buffer.getPlaneType() == TexturePlaneType::SINGLE);
    buffer.release();
    TEST_ASSERT(!buffer.isValid() && buffer.getTextureFormat() == 0);
    return true;
}

UNIT_TEST(render_framebuffer_planes_have_the_yuv420_sizes) {
    RENDER_REQUIRE_GL();
    const FrameInfo info = frameInfo(16, 8);
    GPUTextureFrameBuffer planar, semi, single;
    TEST_ASSERT(planar.allocateMultiPlane(info, TexturePlaneType::YUV_420P));
    TEST_ASSERT(planar.getNumPlanes() == 3 && planar.getPlaneType() == TexturePlaneType::YUV_420P);
    TEST_ASSERT(semi.allocateMultiPlane(info, TexturePlaneType::YUV_NV12));
    TEST_ASSERT(semi.getNumPlanes() == 2 && semi.getPlaneType() == TexturePlaneType::YUV_NV12);
    TEST_ASSERT(single.allocateMultiPlane(info, TexturePlaneType::SINGLE));
    TEST_ASSERT(single.getNumPlanes() == 1);

    TEST_ASSERT(levelOf(planar.getTextureId(0)).width == 16 && levelOf(planar.getTextureId(0)).format == GL_R8);
    for (int plane = 1; plane < 3; ++plane) {
        const Level level = levelOf(planar.getTextureId(plane));
        TEST_ASSERT(level.width == 8 && level.height == 4 && level.format == GL_R8);
    }
    const Level uv = levelOf(semi.getTextureId(1));
    TEST_ASSERT(uv.width == 8 && uv.height == 4 && uv.format == GL_RG8);

    TEST_ASSERT(planar.getTextureId(3) == 0 && planar.getTextureId(-1) == 0);
    TEST_ASSERT(semi.getTextureId(2) == 0 && single.getTextureId(1) == 0);
    return true;
}

UNIT_TEST(render_framebuffer_multi_plane_upload_holds_each_plane) {
    RENDER_REQUIRE_GL();
    drainGlErrors();
    const FrameInfo info = frameInfo(16, 8);
    const std::vector<uint8_t> y = ramp(16 * 8), u = ramp(8 * 4, 50), v = ramp(8 * 4, 150), uv = ramp(16 * 4, 90);
    GPUTextureFrameBuffer planar, semi;
    TEST_ASSERT(planar.allocateMultiPlane(info, TexturePlaneType::YUV_420P));
    TEST_ASSERT(planar.uploadMultiPlaneData(y.data(), u.data(), v.data(), 16, 8, 8));
    TEST_ASSERT(texels(planar.getTextureId(0), GL_RED, 1) == y);
    TEST_ASSERT(texels(planar.getTextureId(1), GL_RED, 1) == u);
    TEST_ASSERT(texels(planar.getTextureId(2), GL_RED, 1) == v);
    TEST_ASSERT(semi.allocateMultiPlane(info, TexturePlaneType::YUV_NV12));
    TEST_ASSERT(semi.uploadMultiPlaneData(y.data(), uv.data(), nullptr, 16, 16, 0));
    TEST_ASSERT(texels(semi.getTextureId(0), GL_RED, 1) == y);
    TEST_ASSERT(texels(semi.getTextureId(1), GL_RG, 2) == uv);
    TEST_ASSERT(clean());
    return true;
}

// Decoder frames have padded rows: the stride is longer than the picture.
UNIT_TEST(render_framebuffer_multi_plane_upload_skips_the_row_padding) {
    RENDER_REQUIRE_GL();
    const FrameInfo info = frameInfo(16, 8);
    std::vector<uint8_t> y(32 * 8, 1), u(16 * 4, 2), v(16 * 4, 3), uv(32 * 4, 4);
    for (int row = 0; row < 8; ++row) std::fill(y.begin() + row * 32, y.begin() + row * 32 + 16, 100 + row);
    for (int row = 0; row < 4; ++row) {
        std::fill(u.begin() + row * 16, u.begin() + row * 16 + 8, 120 + row);
        std::fill(v.begin() + row * 16, v.begin() + row * 16 + 8, 140 + row);
        std::fill(uv.begin() + row * 32, uv.begin() + row * 32 + 16, 160 + row);
    }
    auto rowsAre = [](const std::vector<uint8_t>& data, int rowBytes, int first) {
        for (size_t i = 0; i < data.size(); ++i) {
            if (data[i] != first + static_cast<int>(i) / rowBytes) return false;
        }
        return !data.empty();
    };
    GPUTextureFrameBuffer planar, semi;
    TEST_ASSERT(planar.allocateMultiPlane(info, TexturePlaneType::YUV_420P));
    TEST_ASSERT(planar.uploadMultiPlaneData(y.data(), u.data(), v.data(), 32, 16, 16));
    TEST_ASSERT(rowsAre(texels(planar.getTextureId(0), GL_RED, 1), 16, 100));
    TEST_ASSERT(rowsAre(texels(planar.getTextureId(1), GL_RED, 1), 8, 120));
    TEST_ASSERT(rowsAre(texels(planar.getTextureId(2), GL_RED, 1), 8, 140));
    TEST_ASSERT(semi.allocateMultiPlane(info, TexturePlaneType::YUV_NV12));
    TEST_ASSERT(semi.uploadMultiPlaneData(y.data(), uv.data(), nullptr, 32, 32, 0));
    TEST_ASSERT(rowsAre(texels(semi.getTextureId(0), GL_RED, 1), 16, 100));
    TEST_ASSERT(rowsAre(texels(semi.getTextureId(1), GL_RG, 2), 16, 160));
    return true;
}

UNIT_TEST(render_framebuffer_multi_plane_upload_needs_every_plane) {
    RENDER_REQUIRE_GL();
    const FrameInfo info = frameInfo(16, 8);
    const std::vector<uint8_t> d = ramp(16 * 8);
    GPUTextureFrameBuffer planar, semi, single;
    TEST_ASSERT(planar.allocateMultiPlane(info, TexturePlaneType::YUV_420P));
    TEST_ASSERT(semi.allocateMultiPlane(info, TexturePlaneType::YUV_NV12));
    TEST_ASSERT(single.allocate(info, GL_RGBA8));
    TEST_ASSERT(!planar.uploadMultiPlaneData(nullptr, d.data(), d.data(), 16, 8, 8));
    TEST_ASSERT(!planar.uploadMultiPlaneData(d.data(), nullptr, d.data(), 16, 8, 8));
    TEST_ASSERT(!planar.uploadMultiPlaneData(d.data(), d.data(), nullptr, 16, 8, 8));
    TEST_ASSERT(!semi.uploadMultiPlaneData(nullptr, d.data(), nullptr, 16, 16, 0));
    TEST_ASSERT(!semi.uploadMultiPlaneData(d.data(), nullptr, nullptr, 16, 16, 0));
    TEST_ASSERT(!single.uploadMultiPlaneData(d.data(), d.data(), d.data(), 16, 8, 8));
    drainGlErrors();
    return true;
}

UNIT_TEST(render_framebuffer_external_nv12_textures_are_borrowed) {
    RENDER_REQUIRE_GL();
    GLuint external[2];
    glGenTextures(2, external);
    for (GLuint id : external) glBindTexture(GL_TEXTURE_2D, id);
    glBindTexture(GL_TEXTURE_2D, 0);
    GLuint owned = 0;
    {
        GPUTextureFrameBuffer buffer;
        TEST_ASSERT(!buffer.setExternalNV12Textures(0, external[1], info8x4()));
        TEST_ASSERT(!buffer.setExternalNV12Textures(external[0], 0, info8x4()));
        TEST_ASSERT(!buffer.isValid());
        TEST_ASSERT(buffer.allocate(info8x4(), GL_RGBA8));
        owned = buffer.getTextureId();
        TEST_ASSERT(buffer.setExternalNV12Textures(external[0], external[1], info8x4()));
        TEST_ASSERT(!glIsTexture(owned));
        TEST_ASSERT(buffer.getPlaneType() == TexturePlaneType::YUV_NV12 && buffer.getNumPlanes() == 2);
        TEST_ASSERT(buffer.getTextureId(0) == external[0] && buffer.getTextureId(1) == external[1]);
        TEST_ASSERT(buffer.info().width == 8 && !buffer.isHAPTexture());
    }
    TEST_ASSERT(glIsTexture(external[0]) && glIsTexture(external[1]));
    glDeleteTextures(2, external);
    return true;
}

UNIT_TEST(render_framebuffer_hap_q_alpha_holds_colour_and_alpha) {
    RENDER_REQUIRE_GL();
    drainGlErrors();
    GLuint colourId = 0, alphaId = 0;
    {
        GPUTextureFrameBuffer buffer;
        TEST_ASSERT(buffer.allocateHapQAlpha(frameInfo(8, 8, PixelFormat::RGBA32)));
        TEST_ASSERT(buffer.isHAPTexture() && buffer.getHapVariant() == HapVariant::HAP_Q_ALPHA);
        TEST_ASSERT(buffer.getPlaneType() == TexturePlaneType::HAP_Q_ALPHA && buffer.getNumPlanes() == 2);
        colourId = buffer.getTextureId(0);
        alphaId = buffer.getTextureId(1);
        std::vector<uint8_t> colour(64, 0), alpha;
        for (int block = 0; block < 4; ++block) alpha.insert(alpha.end(), {200, 200, 0, 0, 0, 0, 0, 0});
        TEST_ASSERT(buffer.uploadHapQAlphaData(colour.data(), colour.size(), alpha.data(), alpha.size(), 8, 8));
        TEST_ASSERT(levelOf(colourId).format == static_cast<GLint>(kDxt5));
        TEST_ASSERT(texels(alphaId, GL_RED, 1)[0] == 200);
        TEST_ASSERT(clean());

        TEST_ASSERT(!buffer.uploadHapQAlphaData(nullptr, 64, alpha.data(), 32, 8, 8));
        TEST_ASSERT(!buffer.uploadHapQAlphaData(colour.data(), 64, nullptr, 32, 8, 8));
        TEST_ASSERT(!buffer.uploadHapQAlphaData(colour.data(), 0, alpha.data(), 32, 8, 8));
        TEST_ASSERT(!buffer.uploadHapQAlphaData(colour.data(), 64, alpha.data(), 0, 8, 8));
        TEST_ASSERT(!buffer.uploadHapQAlphaData(colour.data(), 63, alpha.data(), 32, 8, 8));
        TEST_ASSERT(!buffer.uploadHapQAlphaData(colour.data(), 64, alpha.data(), 31, 8, 8));
        drainGlErrors();
    }
    TEST_ASSERT(!glIsTexture(colourId) && !glIsTexture(alphaId));
    return true;
}

UNIT_XFAIL(render_framebuffer_moved_from_one_can_be_used_again,
           "a move leaves hasStorage_ set on the source: its next HAP texture is updated in place with no storage") {
    RENDER_REQUIRE_GL();
    drainGlErrors();
    const std::vector<uint8_t> data(32, 0);
    GPUTextureFrameBuffer buffer;
    TEST_ASSERT(buffer.allocate(frameInfo(8, 8), kDxt1, true));
    TEST_ASSERT(buffer.uploadCompressedData(data.data(), data.size(), 8, 8, kDxt1));
    const GPUTextureFrameBuffer taken(std::move(buffer));
    TEST_ASSERT(buffer.allocate(frameInfo(8, 8), kDxt1, true));
    const bool uploaded = buffer.uploadCompressedData(data.data(), data.size(), 8, 8, kDxt1);
    drainGlErrors();
    TEST_ASSERT(uploaded);
    return true;
}

// A 12 pixel wide picture has 6 pixel wide chroma rows.
UNIT_XFAIL(render_framebuffer_unpadded_chroma_rows_of_any_width,
           "the plane upload leaves GL_UNPACK_ALIGNMENT at 4: tight rows whose width is no multiple of 4 are skewed") {
    RENDER_REQUIRE_GL();
    GPUTextureFrameBuffer buffer;
    TEST_ASSERT(buffer.allocateMultiPlane(frameInfo(12, 8), TexturePlaneType::YUV_420P));
    const std::vector<uint8_t> y(12 * 8, 16);
    std::vector<uint8_t> chroma(8 * 4, 0);  // 6x4 used; room for what a 4-byte aligned reader would touch
    for (int i = 0; i < 6 * 4; ++i) chroma[i] = static_cast<uint8_t>(i);
    TEST_ASSERT(buffer.uploadMultiPlaneData(y.data(), chroma.data(), chroma.data(), 12, 6, 6));
    const std::vector<uint8_t> got = texels(buffer.getTextureId(1), GL_RED, 1);
    drainGlErrors();
    TEST_ASSERT(got == std::vector<uint8_t>(chroma.begin(), chroma.begin() + 24));
    return true;
}
