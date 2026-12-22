/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// VirtualCanvas: the one framebuffer every layer is composited into (display/VirtualCanvas.h).
#include "canvas_support.h"

#include "../../../display/VirtualCanvas.h"

#include <cstring>

using namespace videocomposer;
using namespace canvastest;

namespace {

bool start(VirtualCanvas& canvas) {
    GLTestContext* gl = GLTestContext::get();
    return canvas.init(gl->display(), gl->context());
}

void textureSize(GLuint texture, int& width, int& height) {
    glBindTexture(GL_TEXTURE_2D, texture);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &width);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &height);
    glBindTexture(GL_TEXTURE_2D, 0);
}

GLint boundDrawFramebuffer() {
    GLint fbo = -1;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fbo);
    return fbo;
}

// Fill a rectangle of the canvas being rendered (between beginFrame and endFrame).
void fill(int x, int y, int w, int h, float r, float g, float b) {
    glEnable(GL_SCISSOR_TEST);
    glScissor(x, y, w, h);
    glClearColor(r, g, b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
}

const uint8_t* at(const std::vector<uint8_t>& buffer, int width, int x, int y) {
    return &buffer[(static_cast<size_t>(y) * width + x) * 4];
}

bool isColour(const uint8_t* p, int r, int g, int b) { return p[0] == r && p[1] == g && p[2] == b && p[3] == 255; }

}  // namespace

UNIT_TEST(canvas_virtual_configure_needs_init) {
    CANVAS_REQUIRE_GL();
    VirtualCanvas canvas;
    TEST_ASSERT(!canvas.isInitialized());
    TEST_ASSERT(!canvas.configure(64, 32));
    TEST_ASSERT_EQ(canvas.getWidth(), 0);
    TEST_ASSERT_EQ(canvas.getTexture(), 0u);
    TEST_ASSERT_EQ(canvas.getFBO(), 0u);
    TEST_ASSERT(start(canvas));
    TEST_ASSERT(canvas.isInitialized());
    TEST_ASSERT(start(canvas));  // a second init is harmless
    return true;
}

UNIT_TEST(canvas_virtual_configure_creates_and_resizes_the_framebuffer) {
    CANVAS_REQUIRE_GL();
    VirtualCanvas canvas;
    TEST_ASSERT(start(canvas));
    TEST_ASSERT(canvas.configure(64, 32));
    TEST_ASSERT_EQ(canvas.getWidth(), 64);
    TEST_ASSERT_EQ(canvas.getHeight(), 32);
    int w = 0, h = 0;
    textureSize(canvas.getTexture(), w, h);
    TEST_ASSERT_EQ(w, 64);
    TEST_ASSERT_EQ(h, 32);
    glBindFramebuffer(GL_FRAMEBUFFER, canvas.getFBO());
    TEST_ASSERT_EQ(glCheckFramebufferStatus(GL_FRAMEBUFFER), static_cast<GLenum>(GL_FRAMEBUFFER_COMPLETE));
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    // the same size again keeps the framebuffer and its picture
    canvas.beginFrame();
    fill(0, 0, 64, 32, 1.0f, 0.0f, 0.0f);
    canvas.endFrame();
    const GLuint texture = canvas.getTexture();
    TEST_ASSERT(canvas.configure(64, 32));
    TEST_ASSERT_EQ(canvas.getTexture(), texture);
    std::vector<uint8_t> pixels(64 * 32 * 4);
    TEST_ASSERT(canvas.captureFrame(pixels.data(), pixels.size()));
    TEST_ASSERT(isColour(at(pixels, 64, 10, 10), 255, 0, 0));

    TEST_ASSERT(canvas.configure(48, 80));
    TEST_ASSERT_EQ(canvas.getWidth(), 48);
    TEST_ASSERT_EQ(canvas.getHeight(), 80);
    textureSize(canvas.getTexture(), w, h);
    TEST_ASSERT_EQ(w, 48);
    TEST_ASSERT_EQ(h, 80);
    TEST_ASSERT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
    return true;
}

UNIT_TEST(canvas_virtual_configure_rejects_non_positive_sizes) {
    CANVAS_REQUIRE_GL();
    VirtualCanvas canvas;
    TEST_ASSERT(start(canvas));
    TEST_ASSERT(canvas.configure(40, 20));
    const GLuint fbo = canvas.getFBO();
    for (const auto& size : {std::pair<int, int>{0, 20}, {40, 0}, {-40, 20}, {40, -1}}) {
        TEST_ASSERT(!canvas.configure(size.first, size.second));
    }
    TEST_ASSERT_EQ(canvas.getWidth(), 40);
    TEST_ASSERT_EQ(canvas.getHeight(), 20);
    TEST_ASSERT_EQ(canvas.getFBO(), fbo);
    return true;
}

UNIT_TEST(canvas_virtual_recovers_after_a_size_the_gpu_refuses) {
    CANVAS_REQUIRE_GL();
    GLint maxTexture = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTexture);
    VirtualCanvas canvas;
    TEST_ASSERT(start(canvas));
    TEST_ASSERT(canvas.configure(40, 20));
    TEST_ASSERT(!canvas.configure(maxTexture + 1, 8));
    while (glGetError() != GL_NO_ERROR) {
    }
    TEST_ASSERT(canvas.configure(40, 20));  // the previous size is built again, not taken as "unchanged"
    TEST_ASSERT(canvas.getFBO() != 0u);
    canvas.beginFrame();
    TEST_ASSERT(canvas.isRendering());
    canvas.endFrame();
    return true;
}

UNIT_TEST(canvas_virtual_failed_configure_leaves_no_phantom_size) {
    CANVAS_REQUIRE_GL();
    GLint maxTexture = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTexture);
    VirtualCanvas canvas;
    TEST_ASSERT(start(canvas));
    TEST_ASSERT(canvas.configure(40, 20));
    TEST_ASSERT(!canvas.configure(maxTexture + 1, 8));
    while (glGetError() != GL_NO_ERROR) {
    }
    // Either the old canvas survives, or nothing reports a size.
    const bool consistent = (canvas.getFBO() != 0) == (canvas.getWidth() > 0 && canvas.getHeight() > 0);
    TEST_ASSERT(consistent);
    return true;
}

UNIT_TEST(canvas_virtual_frame_starts_black_and_covers_the_whole_canvas) {
    CANVAS_REQUIRE_GL();
    VirtualCanvas canvas;
    TEST_ASSERT(start(canvas));
    TEST_ASSERT(canvas.configure(64, 32));
    glViewport(0, 0, 1, 1);
    canvas.beginFrame();
    TEST_ASSERT(canvas.isRendering());
    TEST_ASSERT_EQ(boundDrawFramebuffer(), static_cast<GLint>(canvas.getFBO()));
    GLint viewport[4];
    glGetIntegerv(GL_VIEWPORT, viewport);
    TEST_ASSERT_EQ(viewport[0], 0);
    TEST_ASSERT_EQ(viewport[1], 0);
    TEST_ASSERT_EQ(viewport[2], 64);
    TEST_ASSERT_EQ(viewport[3], 32);
    fill(0, 0, 32, 32, 0.0f, 1.0f, 0.0f);

    canvas.beginFrame();  // while already rendering: ignored, the picture stays
    std::vector<uint8_t> pixels(64 * 32 * 4);
    TEST_ASSERT(canvas.captureFrame(pixels.data(), pixels.size()));
    TEST_ASSERT(isColour(at(pixels, 64, 5, 5), 0, 255, 0));
    TEST_ASSERT(isColour(at(pixels, 64, 60, 30), 0, 0, 0));

    canvas.endFrame();
    TEST_ASSERT(!canvas.isRendering());
    TEST_ASSERT_EQ(boundDrawFramebuffer(), 0);

    canvas.beginFrame();  // the next frame starts black again
    canvas.endFrame();
    TEST_ASSERT(canvas.captureFrame(pixels.data(), pixels.size()));
    TEST_ASSERT(isColour(at(pixels, 64, 5, 5), 0, 0, 0));
    return true;
}

UNIT_TEST(canvas_virtual_frame_calls_without_a_framebuffer_touch_nothing) {
    CANVAS_REQUIRE_GL();
    Target other(8, 8);
    other.bind();
    VirtualCanvas canvas;
    canvas.beginFrame();  // not initialised
    TEST_ASSERT(!canvas.isRendering());
    TEST_ASSERT(start(canvas));
    canvas.beginFrame();  // initialised, not configured
    TEST_ASSERT(!canvas.isRendering());
    canvas.endFrame();    // no frame open: must not unbind the caller's framebuffer
    TEST_ASSERT_EQ(boundDrawFramebuffer(), static_cast<GLint>(other.framebuffer()));
    return true;
}

UNIT_TEST(canvas_virtual_resize_and_cleanup_close_an_open_frame) {
    CANVAS_REQUIRE_GL();
    VirtualCanvas canvas;
    TEST_ASSERT(start(canvas));
    TEST_ASSERT(canvas.configure(16, 16));
    canvas.beginFrame();
    TEST_ASSERT(canvas.configure(32, 16));
    TEST_ASSERT(!canvas.isRendering());

    canvas.beginFrame();
    const GLuint texture = canvas.getTexture();
    const GLuint fbo = canvas.getFBO();
    canvas.cleanup();
    TEST_ASSERT(!canvas.isRendering());
    TEST_ASSERT(!canvas.isInitialized());
    TEST_ASSERT_EQ(canvas.getWidth(), 0);
    TEST_ASSERT_EQ(canvas.getHeight(), 0);
    TEST_ASSERT(!glIsTexture(texture));
    TEST_ASSERT(!glIsFramebuffer(fbo));
    TEST_ASSERT_EQ(boundDrawFramebuffer(), 0);
    return true;
}

UNIT_TEST(canvas_virtual_capture_region_reads_that_region) {
    CANVAS_REQUIRE_GL();
    VirtualCanvas canvas;
    TEST_ASSERT(start(canvas));
    TEST_ASSERT(canvas.configure(64, 32));
    canvas.beginFrame();
    fill(40, 20, 8, 4, 0.0f, 0.0f, 1.0f);  // x 40..47, y 20..23
    canvas.endFrame();
    std::vector<uint8_t> pixels(10 * 6 * 4, 9);
    TEST_ASSERT(canvas.captureRegion(39, 19, 10, 6, pixels.data(), pixels.size()));
    TEST_ASSERT(isColour(at(pixels, 10, 0, 0), 0, 0, 0));
    TEST_ASSERT(isColour(at(pixels, 10, 1, 1), 0, 0, 255));
    TEST_ASSERT(isColour(at(pixels, 10, 8, 4), 0, 0, 255));
    TEST_ASSERT(isColour(at(pixels, 10, 9, 5), 0, 0, 0));
    return true;
}

UNIT_TEST(canvas_virtual_capture_rejects_bad_arguments) {
    CANVAS_REQUIRE_GL();
    VirtualCanvas canvas;
    std::vector<uint8_t> pixels(64 * 32 * 4, 9);
    TEST_ASSERT(!canvas.captureFrame(pixels.data(), pixels.size()));  // not initialised
    TEST_ASSERT(start(canvas));
    TEST_ASSERT(!canvas.captureFrame(pixels.data(), pixels.size()));  // not configured
    TEST_ASSERT(canvas.configure(64, 32));
    TEST_ASSERT(!canvas.captureFrame(nullptr, pixels.size()));
    TEST_ASSERT(!canvas.captureFrame(pixels.data(), pixels.size() - 1));
    TEST_ASSERT(!canvas.captureRegion(-1, 0, 4, 4, pixels.data(), pixels.size()));
    TEST_ASSERT(!canvas.captureRegion(0, -1, 4, 4, pixels.data(), pixels.size()));
    TEST_ASSERT(!canvas.captureRegion(61, 0, 4, 4, pixels.data(), pixels.size()));
    TEST_ASSERT(!canvas.captureRegion(0, 29, 4, 4, pixels.data(), pixels.size()));
    for (uint8_t v : pixels) {
        TEST_ASSERT_EQ(static_cast<int>(v), 9);  // a refused capture writes nothing
    }
    TEST_ASSERT(canvas.captureRegion(60, 28, 4, 4, pixels.data(), pixels.size()));  // exactly to the corner
    return true;
}

UNIT_TEST(canvas_virtual_capture_rejects_negative_sizes) {
    CANVAS_REQUIRE_GL();
    VirtualCanvas canvas;
    TEST_ASSERT(start(canvas));
    TEST_ASSERT(canvas.configure(64, 32));
    std::vector<uint8_t> pixels(64 * 32 * 4, 9);
    const bool captured = canvas.captureRegion(8, 8, -4, -4, pixels.data(), pixels.size());
    while (glGetError() != GL_NO_ERROR) {
    }
    TEST_ASSERT(!captured);
    return true;
}

UNIT_TEST(canvas_virtual_async_capture_is_one_frame_behind) {
    CANVAS_REQUIRE_GL();
    VirtualCanvas canvas;
    TEST_ASSERT(start(canvas));
    TEST_ASSERT(canvas.configure(16, 8));
    std::vector<uint8_t> pixels(16 * 8 * 4, 9);
    TEST_ASSERT(!canvas.isAsyncCaptureReady());
    TEST_ASSERT(!canvas.getAsyncCaptureResult(pixels.data(), pixels.size()));  // nothing was started

    canvas.beginFrame();
    fill(0, 0, 16, 8, 1.0f, 0.0f, 0.0f);
    canvas.endFrame();
    canvas.startAsyncCapture();
    canvas.beginFrame();
    fill(0, 0, 16, 8, 0.0f, 1.0f, 0.0f);
    canvas.endFrame();
    canvas.startAsyncCapture();

    TEST_ASSERT(canvas.isAsyncCaptureReady());
    TEST_ASSERT(!canvas.getAsyncCaptureResult(nullptr, pixels.size()));
    TEST_ASSERT(!canvas.getAsyncCaptureResult(pixels.data(), pixels.size() - 1));
    TEST_ASSERT_EQ(static_cast<int>(pixels[0]), 9);
    TEST_ASSERT(canvas.getAsyncCaptureResult(pixels.data(), pixels.size()));
    TEST_ASSERT(isColour(at(pixels, 16, 0, 0), 255, 0, 0));  // the previous frame: red
    TEST_ASSERT(isColour(at(pixels, 16, 15, 7), 255, 0, 0));

    canvas.startAsyncCapture();
    TEST_ASSERT(canvas.getAsyncCaptureResult(pixels.data(), pixels.size()));
    TEST_ASSERT(isColour(at(pixels, 16, 7, 3), 0, 255, 0));
    TEST_ASSERT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
    return true;
}

UNIT_TEST(canvas_virtual_first_async_capture_has_no_result) {
    CANVAS_REQUIRE_GL();
    VirtualCanvas canvas;
    TEST_ASSERT(start(canvas));
    TEST_ASSERT(canvas.configure(16, 8));
    canvas.beginFrame();
    fill(0, 0, 16, 8, 1.0f, 0.0f, 0.0f);
    canvas.endFrame();
    canvas.startAsyncCapture();
    std::vector<uint8_t> pixels(16 * 8 * 4, 9);
    // "false if not ready or failed": either nothing yet, or the frame that was asked for.
    if (canvas.getAsyncCaptureResult(pixels.data(), pixels.size())) {
        TEST_ASSERT(isColour(at(pixels, 16, 0, 0), 255, 0, 0));
    }
    return true;
}

UNIT_TEST(canvas_virtual_async_capture_can_be_scaled) {
    CANVAS_REQUIRE_GL();
    VirtualCanvas canvas;
    TEST_ASSERT(start(canvas));
    TEST_ASSERT(canvas.configure(64, 32));
    canvas.beginFrame();
    fill(0, 0, 32, 32, 1.0f, 0.0f, 0.0f);
    fill(32, 0, 32, 32, 0.0f, 0.0f, 1.0f);
    canvas.endFrame();
    std::vector<uint8_t> pixels(16 * 8 * 4, 9);
    canvas.startAsyncCapture(16, 8);
    canvas.startAsyncCapture(16, 8);
    TEST_ASSERT(canvas.getAsyncCaptureResult(pixels.data(), pixels.size()));
    TEST_ASSERT(isColour(at(pixels, 16, 2, 4), 255, 0, 0));    // the whole canvas, scaled: left half red
    TEST_ASSERT(isColour(at(pixels, 16, 13, 4), 0, 0, 255));
    // back to the canvas size: the scaled frames are dropped
    std::vector<uint8_t> full(64 * 32 * 4, 9);
    canvas.startAsyncCapture();
    TEST_ASSERT(!canvas.getAsyncCaptureResult(full.data(), full.size()));
    canvas.startAsyncCapture();
    TEST_ASSERT(canvas.getAsyncCaptureResult(full.data(), full.size()));
    TEST_ASSERT(isColour(at(full, 64, 40, 4), 0, 0, 255));
    TEST_ASSERT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
    return true;
}

UNIT_TEST(canvas_virtual_resize_drops_a_pending_async_capture) {
    CANVAS_REQUIRE_GL();
    VirtualCanvas canvas;
    std::vector<uint8_t> pixels(32 * 16 * 4, 9);
    canvas.startAsyncCapture();  // not configured: ignored
    TEST_ASSERT(!canvas.isAsyncCaptureReady());
    TEST_ASSERT(start(canvas));
    TEST_ASSERT(canvas.configure(16, 8));
    canvas.startAsyncCapture();
    canvas.startAsyncCapture();
    TEST_ASSERT(canvas.configure(32, 16));
    // the old, smaller frame must not be handed out as the new canvas
    TEST_ASSERT(!canvas.isAsyncCaptureReady());
    TEST_ASSERT(!canvas.getAsyncCaptureResult(pixels.data(), pixels.size()));

    canvas.beginFrame();
    fill(0, 0, 32, 16, 0.0f, 0.0f, 1.0f);
    canvas.endFrame();
    canvas.startAsyncCapture();
    canvas.startAsyncCapture();
    TEST_ASSERT(canvas.getAsyncCaptureResult(pixels.data(), pixels.size()));
    TEST_ASSERT(isColour(at(pixels, 32, 31, 15), 0, 0, 255));
    TEST_ASSERT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
    return true;
}
