/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// Shared helpers of the canvas_ tests: known pictures to feed the blit, pixel read-back and LUT builders.
#ifndef VIDEOCOMPOSER_CANVAS_SUPPORT_H
#define VIDEOCOMPOSER_CANVAS_SUPPORT_H

#include "../UnitTest.h"
#include "../common/GLTestContext.h"

#include "../../../display/CubeLut.h"
#include "../../../display/OutputBlitShader.h"
#include "../../../display/OutputLutTexture.h"
#include "../../../display/OutputRegion.h"

#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace canvastest {

using videocomposer::unit::GLTestContext;
using videocomposer::unit::nearRgb;
using videocomposer::unit::Target;

#define CANVAS_REQUIRE_GL() \
    do { \
        if (!GLTestContext::get()) UNIT_SKIP("no offscreen OpenGL"); \
        canvastest::resetGl(); \
    } while (0)

// The context is shared by every test of the program: start from plain state.
inline void resetGl() {
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    glActiveTexture(GL_TEXTURE0);
    glUseProgram(0);
    while (glGetError() != GL_NO_ERROR) {
    }
}

struct Rgb {
    int r, g, b;
};

// A source picture: colour of the texel (x, y), y counted from the BOTTOM row as OpenGL does.
using Painter = std::function<Rgb(int x, int y)>;

class Picture {
public:
    Picture(int width, int height, const Painter& paint) : width_(width), height_(height) {
        std::vector<uint8_t> data(static_cast<size_t>(width) * height * 4, 255);
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const Rgb c = paint(x, y);
                uint8_t* p = &data[(static_cast<size_t>(y) * width + x) * 4];
                p[0] = static_cast<uint8_t>(c.r);
                p[1] = static_cast<uint8_t>(c.g);
                p[2] = static_cast<uint8_t>(c.b);
            }
        }
        glGenTextures(1, &texture_);
        glBindTexture(GL_TEXTURE_2D, texture_);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, data.data());
        // the same sampling as the virtual canvas
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    ~Picture() { glDeleteTextures(1, &texture_); }
    Picture(const Picture&) = delete;
    Picture& operator=(const Picture&) = delete;

    GLuint texture() const { return texture_; }
    int width() const { return width_; }
    int height() const { return height_; }

private:
    int width_, height_;
    GLuint texture_ = 0;
};

inline Painter solid(int r, int g, int b) {
    return [=](int, int) { return Rgb{r, g, b}; };
}

// Every texel different: red follows x, green follows y.
inline Painter coordinates() {
    return [](int x, int y) { return Rgb{x * 4, y * 4, 77}; };
}

// Blit one region of `picture` into `out` as the output pass does (clear to black, then blit).
inline void blitInto(videocomposer::OutputBlitShader& shader, const Picture& picture,
                     const videocomposer::OutputRegion& region, const Target& out) {
    out.clear(0.0f, 0.0f, 0.0f, 1.0f);
    shader.blit(picture.texture(), picture.width(), picture.height(), region);
}

// GLSL smoothstep(0, edge, x), from its definition in the GLSL specification.
inline double smooth(double edge, double x) {
    double t = x / edge;
    t = t < 0.0 ? 0.0 : (t > 1.0 ? 1.0 : t);
    return t * t * (3.0 - 2.0 * t);
}

inline int to8(double v) {
    v = v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v);
    return static_cast<int>(std::lround(v * 255.0));
}

// A cube LUT whose entry for the grid point (r, g, b) is f(r, g, b); red runs fastest, as in a .cube file.
inline videocomposer::CubeLut makeLut(int n, const std::function<void(float, float, float, float*)>& f) {
    videocomposer::CubeLut lut;
    lut.size = n;
    for (int b = 0; b < n; ++b) {
        for (int g = 0; g < n; ++g) {
            for (int r = 0; r < n; ++r) {
                float out[3];
                f(r / float(n - 1), g / float(n - 1), b / float(n - 1), out);
                lut.rgb.insert(lut.rgb.end(), out, out + 3);
            }
        }
    }
    return lut;
}

inline videocomposer::CubeLut identityLut(int n) {
    return makeLut(n, [](float r, float g, float b, float* o) { o[0] = r; o[1] = g; o[2] = b; });
}

inline videocomposer::CubeLut invertLut(int n) {
    return makeLut(n, [](float r, float g, float b, float* o) { o[0] = 1 - r; o[1] = 1 - g; o[2] = 1 - b; });
}

}  // namespace canvastest

#endif  // VIDEOCOMPOSER_CANVAS_SUPPORT_H
