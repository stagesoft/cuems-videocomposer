/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// OutputBlitShader: which part of the canvas reaches an output, at which size, and the warp displacement
// (display/OutputRegion.h, display/OutputBlitGlsl.h). y counts from the bottom row, as OpenGL does.
#include "canvas_support.h"

using namespace videocomposer;
using namespace canvastest;

namespace {

// A warp mesh whose displacement texture is one value everywhere. 0.5 = no displacement.
class UniformWarp : public WarpMesh {
public:
    UniformWarp(float dx, float dy) {
        const float texel[2] = {dx, dy};
        glGenTextures(1, &texture_);
        glBindTexture(GL_TEXTURE_2D, texture_);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RG32F, 1, 1, 0, GL_RG, GL_FLOAT, texel);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    ~UniformWarp() override { glDeleteTextures(1, &texture_); }
    unsigned int getTexture() const override { return texture_; }

private:
    GLuint texture_ = 0;
};

// red of the picture coordinates() at canvas column x (with sampling between two columns)
int columnRed(double canvasX) { return static_cast<int>(std::lround((canvasX - 0.5) * 4)); }

}  // namespace

UNIT_TEST(canvas_blit_one_to_one_shows_exactly_the_region) {
    CANVAS_REQUIRE_GL();
    OutputBlitShader shader;
    TEST_ASSERT(shader.init());
    Picture canvas(64, 32, coordinates());
    const OutputRegion region = OutputRegion::createDefault("HDMI-A-1", 20, 10, 30, 12);
    Target out(20, 10);
    blitInto(shader, canvas, region, out);
    for (const auto& p : {std::pair<int, int>{0, 0}, {19, 0}, {0, 9}, {19, 9}, {7, 4}}) {
        TEST_ASSERT(nearRgb(out.pixel(p.first, p.second), (30 + p.first) * 4, (12 + p.second) * 4, 77, 1));
    }
    TEST_ASSERT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
    return true;
}

UNIT_TEST(canvas_blit_two_regions_side_by_side_split_the_canvas) {
    CANVAS_REQUIRE_GL();
    OutputBlitShader shader;
    TEST_ASSERT(shader.init());
    Picture canvas(32, 8, [](int x, int) { return x < 16 ? Rgb{255, 0, 0} : Rgb{0, 0, 255}; });
    Target left(16, 8), right(16, 8);
    blitInto(shader, canvas, OutputRegion::createDefault("L", 16, 8, 0, 0), left);
    blitInto(shader, canvas, OutputRegion::createDefault("R", 16, 8, 16, 0), right);
    for (int x : {0, 8, 15}) {
        TEST_ASSERT(nearRgb(left.pixel(x, 4), 255, 0, 0, 1));
        TEST_ASSERT(nearRgb(right.pixel(x, 4), 0, 0, 255, 1));
    }
    return true;
}

UNIT_TEST(canvas_blit_scales_the_region_to_the_physical_output) {
    CANVAS_REQUIRE_GL();
    OutputBlitShader shader;
    TEST_ASSERT(shader.init());
    // four flat quadrants of an 8x8 region at (8,0), shown on a 32x16 output
    Picture canvas(16, 8, [](int x, int y) {
        if (x < 8) return Rgb{9, 9, 9};
        return Rgb{x < 12 ? 200 : 20, y < 4 ? 200 : 20, 0};
    });
    OutputRegion region = OutputRegion::createDefault("o", 8, 8, 8, 0);
    region.physicalWidth = 32;
    region.physicalHeight = 16;
    TEST_ASSERT(!region.isOneToOne());
    TEST_ASSERT_EQ(region.getScaleX(), 4.0f);
    TEST_ASSERT_EQ(region.getScaleY(), 2.0f);
    Target out(32, 16);
    blitInto(shader, canvas, region, out);
    TEST_ASSERT(nearRgb(out.pixel(4, 2), 200, 200, 0, 1));
    TEST_ASSERT(nearRgb(out.pixel(27, 2), 20, 200, 0, 1));
    TEST_ASSERT(nearRgb(out.pixel(4, 13), 200, 20, 0, 1));
    TEST_ASSERT(nearRgb(out.pixel(27, 13), 20, 20, 0, 1));
    TEST_ASSERT(nearRgb(out.pixel(13, 6), 200, 200, 0, 1));  // just inside the first quadrant
    TEST_ASSERT(nearRgb(out.pixel(18, 9), 20, 20, 0, 1));
    return true;
}

UNIT_TEST(canvas_blit_simple_stretches_a_source_rectangle) {
    CANVAS_REQUIRE_GL();
    OutputBlitShader shader;
    TEST_ASSERT(shader.init());
    Picture canvas(32, 16, [](int x, int y) { return (x >= 4 && x < 12 && y >= 2 && y < 6) ? Rgb{0, 255, 0}
                                                                                           : Rgb{255, 0, 0}; });
    Target out(16, 8);
    out.clear(0, 0, 0, 1);
    shader.blitSimple(canvas.texture(), 32, 16, 4, 2, 8, 4, 16, 8);
    TEST_ASSERT(nearRgb(out.pixel(1, 1), 0, 255, 0, 1));
    TEST_ASSERT(nearRgb(out.pixel(14, 6), 0, 255, 0, 1));
    TEST_ASSERT(nearRgb(out.pixel(8, 4), 0, 255, 0, 1));
    return true;
}

UNIT_TEST(canvas_blit_neutral_warp_changes_nothing) {
    CANVAS_REQUIRE_GL();
    OutputBlitShader shader;
    TEST_ASSERT(shader.init());
    Picture canvas(40, 20, coordinates());
    OutputRegion region = OutputRegion::createDefault("o", 40, 20);
    region.warpMesh = std::make_shared<UniformWarp>(0.5f, 0.5f);
    TEST_ASSERT(region.hasWarping());
    Target out(40, 20);
    blitInto(shader, canvas, region, out);
    for (const auto& p : {std::pair<int, int>{0, 0}, {39, 19}, {13, 7}}) {
        TEST_ASSERT(nearRgb(out.pixel(p.first, p.second), p.first * 4, p.second * 4, 77, 1));
    }
    return true;
}

UNIT_TEST(canvas_blit_warp_displaces_by_a_tenth_of_the_output_and_clamps) {
    CANVAS_REQUIRE_GL();
    OutputBlitShader shader;
    TEST_ASSERT(shader.init());
    Picture canvas(40, 20, coordinates());
    OutputRegion region = OutputRegion::createDefault("o", 40, 20);
    Target out(40, 20);

    // x +full (+10 % of 40 = 4 columns), y -full (-10 % of 20 = 2 rows)
    region.warpMesh = std::make_shared<UniformWarp>(1.0f, 0.0f);
    blitInto(shader, canvas, region, out);
    TEST_ASSERT(nearRgb(out.pixel(10, 10), 14 * 4, 8 * 4, 77, 1));
    TEST_ASSERT(nearRgb(out.pixel(0, 19), 4 * 4, 17 * 4, 77, 1));
    // past the edge the last texel is repeated, never wrapped
    TEST_ASSERT(nearRgb(out.pixel(39, 0), 39 * 4, 0, 77, 1));
    TEST_ASSERT(nearRgb(out.pixel(36, 1), 39 * 4, 0, 77, 1));

    // the other direction
    region.warpMesh = std::make_shared<UniformWarp>(0.0f, 1.0f);
    blitInto(shader, canvas, region, out);
    TEST_ASSERT(nearRgb(out.pixel(10, 10), 6 * 4, 12 * 4, 77, 1));
    TEST_ASSERT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
    return true;
}

UNIT_TEST(canvas_blit_warp_stays_inside_the_region) {
    CANVAS_REQUIRE_GL();
    OutputBlitShader shader;
    TEST_ASSERT(shader.init());
    // the output shows columns 10..29: a warp must not pull in the neighbour's columns
    Picture canvas(40, 20, coordinates());
    OutputRegion region = OutputRegion::createDefault("o", 20, 20, 10, 0);
    region.warpMesh = std::make_shared<UniformWarp>(1.0f, 0.5f);
    Target out(20, 20);
    blitInto(shader, canvas, region, out);
    TEST_ASSERT(nearRgb(out.pixel(0, 5), 12 * 4, 5 * 4, 77, 1));         // +10 % of 20 = 2 columns
    TEST_ASSERT(nearRgb(out.pixel(19, 5), columnRed(30.0), 5 * 4, 77, 3));  // clamped to the region's right edge
    return true;
}

UNIT_TEST(canvas_blit_before_init_and_after_cleanup_draws_nothing) {
    CANVAS_REQUIRE_GL();
    OutputBlitShader shader;
    Picture canvas(8, 8, solid(255, 255, 255));
    const OutputRegion region = OutputRegion::createDefault("o", 8, 8);
    Target out(8, 8);
    TEST_ASSERT(!shader.isInitialized());
    TEST_ASSERT(!shader.colorProgramAvailable());
    blitInto(shader, canvas, region, out);
    TEST_ASSERT(nearRgb(out.pixel(4, 4), 0, 0, 0, 0));

    TEST_ASSERT(shader.init());
    TEST_ASSERT(shader.init());  // twice is harmless
    TEST_ASSERT(shader.isInitialized());
    TEST_ASSERT(shader.colorProgramAvailable());
    blitInto(shader, canvas, region, out);
    TEST_ASSERT(nearRgb(out.pixel(4, 4), 255, 255, 255, 0));

    shader.cleanup();
    TEST_ASSERT(!shader.isInitialized());
    TEST_ASSERT(!shader.colorProgramAvailable());
    blitInto(shader, canvas, region, out);
    TEST_ASSERT(nearRgb(out.pixel(4, 4), 0, 0, 0, 0));

    TEST_ASSERT(shader.init());  // and it can come back
    blitInto(shader, canvas, region, out);
    TEST_ASSERT(nearRgb(out.pixel(4, 4), 255, 255, 255, 0));
    return true;
}
