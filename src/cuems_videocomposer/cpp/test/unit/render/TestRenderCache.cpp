/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// The renderer's per-layer textures, its GL objects over its life, CPU frame formats and GL error hygiene.
#include "RenderFixture.h"

#include <cstdlib>
#include <iostream>
#include <sstream>

using namespace videocomposer;
using namespace videocomposer::unit;
using namespace videocomposer::unit::render;

namespace {

struct Objects {
    int textures = 0, buffers = 0, arrays = 0, programs = 0, framebuffers = 0;
    bool operator==(const Objects& o) const {
        return textures == o.textures && buffers == o.buffers && arrays == o.arrays && programs == o.programs &&
               framebuffers == o.framebuffers;
    }
};

Objects alive() {
    Objects n;
    for (GLuint id = 1; id < 4096; ++id) {
        n.textures += glIsTexture(id) ? 1 : 0;
        n.buffers += glIsBuffer(id) ? 1 : 0;
        n.arrays += glIsVertexArray(id) ? 1 : 0;
        n.programs += glIsProgram(id) ? 1 : 0;
        n.framebuffers += glIsFramebuffer(id) ? 1 : 0;
    }
    return n;
}

}  // namespace

UNIT_TEST(render_cleanup_releases_every_gl_object) {
    RENDER_REQUIRE_GL();
    Target target(32, 32);
    Still still(solid(32, 32, kRed));
    const Objects before = alive();
    {
        OpenGLRenderer renderer;
        target.bind();
        TEST_ASSERT(renderer.init());
        TEST_ASSERT(renderer.init());  // a second call changes nothing
        const Objects initialised = alive();
        TEST_ASSERT(initialised.programs > before.programs);
        renderer.setViewport(0, 0, 32, 32);
        renderer.masterProperties().colorAdjust.brightness = 0.1f;
        renderer.compositeLayers({still.get()});
        TEST_ASSERT(alive().textures > initialised.textures);
        renderer.cleanup();
        TEST_ASSERT(alive() == before);
        target.bind();
        TEST_ASSERT(renderer.init());  // usable again
        renderer.setViewport(0, 0, 32, 32);
        renderer.masterProperties().colorAdjust.reset();
        target.clear(0, 0, 0, 1);
        TEST_ASSERT(renderer.renderLayer(still.get()));
        TEST_ASSERT(nearRgb(target.pixel(16, 16), 255, 0, 0));
    }
    TEST_ASSERT(alive() == before);  // the destructor cleans up too
    drainGlErrors();
    return true;
}

UNIT_TEST(render_layers_of_one_size_keep_their_own_picture) {
    RENDER_RIG(rig, 64, 32);
    Still left(solid(32, 32, kRed), 1), right(solid(32, 32, kGreen), 2);
    left.props().x = -16;
    right.props().x = 16;
    for (int frame = 0; frame < 3; ++frame) {
        rig.draw({left.get(), right.get()});
        TEST_ASSERT(rig.shows(16, 16, kRed));
        TEST_ASSERT(rig.shows(48, 16, kGreen));
    }
    return true;
}

UNIT_TEST(render_each_new_frame_reaches_the_output_at_once) {
    RENDER_RIG(rig, 32, 32);
    Still still(solid(32, 32, kRed));
    rig.draw(still);
    TEST_ASSERT(rig.shows(16, 16, kRed));
    const int textures = alive().textures;
    still.next(solid(32, 32, kGreen));
    rig.draw(still);
    TEST_ASSERT(rig.shows(16, 16, kGreen));
    still.next(solid(32, 32, kBlue));
    rig.draw(still);
    TEST_ASSERT(rig.shows(16, 16, kBlue));
    TEST_ASSERT(alive().textures == textures);  // one texture, refilled
    return true;
}

UNIT_TEST(render_a_new_media_size_replaces_the_texture_after_the_swap) {
    RENDER_RIG(rig, 32, 32);
    Still still(solid(32, 32, kRed));
    rig.draw(still);
    const int textures = alive().textures;
    still.next(solid(64, 64, kGreen));
    rig.draw(still);
    TEST_ASSERT(rig.shows(16, 16, kGreen));
    TEST_ASSERT(alive().textures == textures + 1);  // the old one waits for the swap
    rig.renderer.cleanupDeferredTextures();
    TEST_ASSERT(alive().textures == textures);
    still.next(solid(64, 32, kBlue));  // only the height differs
    rig.draw(still);
    TEST_ASSERT(rig.shows(16, 16, kBlue));
    rig.renderer.cleanupDeferredTextures();
    TEST_ASSERT(alive().textures == textures);
    return true;
}

UNIT_TEST(render_removed_layers_lose_their_textures) {
    RENDER_RIG(rig, 32, 32);
    const Objects idle = alive();
    Still first(solid(32, 32, kRed), 1), second(solid(32, 32, kGreen), 2);
    rig.draw({first.get(), second.get()});
    TEST_ASSERT(alive().textures == idle.textures + 2);
    TEST_ASSERT(alive().buffers == idle.buffers + 2);
    rig.draw({second.get()});
    rig.renderer.cleanupDeferredTextures();
    TEST_ASSERT(alive().textures == idle.textures + 1);
    TEST_ASSERT(alive().buffers == idle.buffers + 1);
    rig.draw(std::vector<const VideoLayer*>{});
    rig.renderer.cleanupDeferredTextures();
    TEST_ASSERT(alive() == idle);
    return true;
}

// Backends that call renderLayer() themselves evict once per frame.
UNIT_TEST(render_eviction_keeps_the_live_layers) {
    RENDER_RIG(rig, 32, 32);
    const Objects idle = alive();
    Still first(solid(32, 32, kRed), 1), second(solid(32, 32, kGreen), 2);
    TEST_ASSERT(rig.renderer.renderLayer(first.get()));
    TEST_ASSERT(rig.renderer.renderLayer(second.get()));
    rig.renderer.evictRemovedLayerTextures({first.get(), nullptr});
    rig.renderer.cleanupDeferredTextures();
    TEST_ASSERT(alive().textures == idle.textures + 1);
    rig.target.clear(0, 0, 0, 1);
    TEST_ASSERT(rig.renderer.renderLayer(first.get()));
    TEST_ASSERT(rig.shows(16, 16, kRed));
    drainGlErrors();
    return true;
}

UNIT_TEST(render_cpu_upload_statistics_are_logged_per_layer) {
    RENDER_REQUIRE_GL();
    if (!logCanBeCaptured()) UNIT_SKIP("the logger writes to the journal");
    std::ostringstream log;
    Target target(32, 32);
    Still still(solid(64, 32, kRed), 7);
    setenv("VIDEOCOMPOSER_CADENCE_STATS", "1", 1);
    std::streambuf* out = std::cout.rdbuf(log.rdbuf());
    {
        OpenGLRenderer renderer;
        target.bind();
        renderer.init();
        renderer.setViewport(0, 0, 32, 32);
        renderer.compositeLayers({still.get()});
        renderer.compositeLayers({still.get()});  // the same frame: not uploaded again
        renderer.compositeLayers({});             // removed: its last window is written
    }
    std::cout.rdbuf(out);
    unsetenv("VIDEOCOMPOSER_CADENCE_STATS");
    drainGlErrors();
    const std::string text = log.str();
    TEST_ASSERT(text.find("CpuUploadStats: layer=7 final size=64x32 n=1 ") != std::string::npos);
    TEST_ASSERT(text.find("direct=0") != std::string::npos);  // through the staging buffer
    return true;
}

// Nothing can be read back from the texture updateTexture() sizes: it is only checked to raise no GL error.
UNIT_TEST(render_update_texture_raises_no_error) {
    RENDER_RIG(rig, 32, 32);
    rig.renderer.updateTexture(64, 48);
    TEST_ASSERT(glGetError() == GL_NO_ERROR);
    return true;
}

UNIT_TEST(render_cpu_and_yuv_draws_raise_no_gl_error) {
    RENDER_RIG(rig, 32, 32);
    Still still(solid(32, 32, kRed));
    still.props().colorAdjust.brightness = 0.1f;
    rig.target.bind();
    drainGlErrors();
    rig.renderer.compositeLayers({still.get()});
    TEST_ASSERT(glGetError() == GL_NO_ERROR);
    GPUTextureFrameBuffer frame;
    TEST_ASSERT(frame.allocateMultiPlane(frameInfo(16, 16), TexturePlaneType::YUV_420P));
    drainGlErrors();
    TEST_ASSERT(rig.renderer.renderLayerFromGPU(frame, visibleProps(), frame.info()));
    TEST_ASSERT(glGetError() == GL_NO_ERROR);
    return true;
}

UNIT_XFAIL(render_single_plane_gpu_draw_raises_no_gl_error,
           "bindGPUTexture uses fixed-function calls, which raise GL errors on every frame in a core profile") {
    RENDER_RIG(rig, 32, 32);
    GPUTextureFrameBuffer frame;
    TEST_ASSERT(gpuPicture(frame, 16, 16, [](int, int) { return kRed; }));
    drainGlErrors();
    rig.renderer.renderLayerFromGPU(frame, visibleProps(), frame.info());
    const GLenum error = glGetError();
    drainGlErrors();
    TEST_ASSERT(error == GL_NO_ERROR);
    return true;
}

UNIT_XFAIL(render_master_colour_pass_raises_no_gl_error,
           "the master pass calls glPushMatrix/glTranslatef on a core profile: GL errors on every frame") {
    RENDER_RIG(rig, 32, 32);
    Still still(solid(32, 32, kRed));
    rig.renderer.masterProperties().colorAdjust.brightness = 0.1f;
    rig.target.bind();
    drainGlErrors();
    rig.renderer.compositeLayers({still.get()});
    const GLenum error = glGetError();
    drainGlErrors();
    TEST_ASSERT(error == GL_NO_ERROR);
    return true;
}

// V4L2 and network stream inputs (FFmpegLiveInput) deliver RGBA32 frames.
UNIT_XFAIL(render_rgba32_cpu_frames_keep_their_colours,
           "CPU frames are uploaded as BGRA whatever their format: red and blue are swapped for RGBA32 sources") {
    RENDER_RIG(rig, 32, 32);
    Still still(picture(32, 32, [](int, int) { return kRed; }, PixelFormat::RGBA32));
    rig.draw(still);
    TEST_ASSERT(rig.shows(16, 16, kRed));
    return true;
}
