/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// Offscreen OpenGL for tests: an EGL core 3.3 context with no window and no X server (Mesa software rendering is
// enough), the same kind of context the DRM backend draws with.
#ifndef VIDEOCOMPOSER_GLTESTCONTEXT_H
#define VIDEOCOMPOSER_GLTESTCONTEXT_H

#include <GL/glew.h>
#include <EGL/egl.h>

#include <array>
#include <cstdint>

namespace videocomposer {
namespace unit {

class GLTestContext {
public:
    // The process-wide context, current on return. nullptr if this machine cannot make one.
    static GLTestContext* get();

    EGLDisplay display() const { return display_; }
    EGLContext context() const { return context_; }

private:
    bool create();
    EGLDisplay display_ = EGL_NO_DISPLAY;
    EGLContext context_ = EGL_NO_CONTEXT;
};

// An RGBA8 framebuffer to draw into and read back. Needs a current context.
class Target {
public:
    Target(int width, int height);
    ~Target();
    Target(const Target&) = delete;
    Target& operator=(const Target&) = delete;

    bool ok() const { return complete_; }
    int width() const { return width_; }
    int height() const { return height_; }
    GLuint framebuffer() const { return framebuffer_; }

    void bind() const;                                    // binds it and sets the viewport to its size
    void clear(float r, float g, float b, float a) const;
    // R, G, B, A at (x, y); y counts from the BOTTOM row, as in OpenGL.
    std::array<uint8_t, 4> pixel(int x, int y) const;

private:
    int width_, height_;
    GLuint framebuffer_ = 0, texture_ = 0;
    bool complete_ = false;
};

// true when every channel of `got` is within `tolerance` of the wanted RGB
bool nearRgb(const std::array<uint8_t, 4>& got, int r, int g, int b, int tolerance = 4);

}  // namespace unit
}  // namespace videocomposer

#endif  // VIDEOCOMPOSER_GLTESTCONTEXT_H
