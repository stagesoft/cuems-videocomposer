/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// OutputBlitShader edge blending: widths in output pixels, a smoothstep ramp shaped by gamma, for projector overlap
// (docs/osc-reference.md "display/blend", display/OutputRegion.h BlendEdges). Ramp values are computed at the pixel
// centres from the GLSL definition of smoothstep. y counts from the bottom row, as on the scanned-out picture.
#include "canvas_support.h"

using namespace videocomposer;
using namespace canvastest;

namespace {

constexpr int kW = 64;
constexpr int kH = 48;

struct Rig {
    OutputBlitShader shader;
    Picture canvas{kW, kH, solid(255, 255, 255)};
    Target out{kW, kH};
    OutputRegion region = OutputRegion::createDefault("o", kW, kH);
    bool ready = shader.init();
    void draw() { blitInto(shader, canvas, region, out); }
    int at(int x, int y) const { return out.pixel(x, y)[0]; }
};

bool close(int got, int want, int tolerance = 1) {
    if (std::abs(got - want) <= tolerance) return true;
    std::fprintf(stderr, "level is %d; wanted %d\n", got, want);
    return false;
}

}  // namespace

UNIT_TEST(canvas_blend_is_off_by_default) {
    CANVAS_REQUIRE_GL();
    Rig rig;
    TEST_ASSERT(rig.ready);
    TEST_ASSERT(!rig.region.hasBlending());
    TEST_ASSERT_EQ(rig.region.blend.gamma, 2.2f);
    rig.draw();
    TEST_ASSERT(close(rig.at(0, 0), 255, 0));
    TEST_ASSERT(close(rig.at(kW - 1, kH - 1), 255, 0));
    return true;
}

UNIT_TEST(canvas_blend_left_ramp_is_smoothstep_over_the_given_width) {
    CANVAS_REQUIRE_GL();
    Rig rig;
    TEST_ASSERT(rig.ready);
    rig.region.blend.left = 16;
    rig.region.blend.gamma = 1.0f;
    TEST_ASSERT(rig.region.hasBlending());
    rig.draw();
    for (int x : {0, 3, 7, 8, 12, 15}) {
        TEST_ASSERT(close(rig.at(x, 20), to8(smooth(16, x + 0.5))));
    }
    TEST_ASSERT(close(rig.at(16, 20), 255, 0));
    TEST_ASSERT(close(rig.at(kW - 1, 20), 255, 0));  // the other edges are untouched
    TEST_ASSERT(close(rig.at(30, 0), 255, 0));
    TEST_ASSERT(close(rig.at(30, kH - 1), 255, 0));
    return true;
}

UNIT_TEST(canvas_blend_right_ramp_mirrors_the_left) {
    CANVAS_REQUIRE_GL();
    Rig rig;
    TEST_ASSERT(rig.ready);
    rig.region.blend.right = 24;
    rig.region.blend.gamma = 1.0f;
    rig.draw();
    for (int i : {0, 5, 11, 12, 23}) {  // i pixels in from the right edge
        TEST_ASSERT(close(rig.at(kW - 1 - i, 10), to8(smooth(24, i + 0.5))));
    }
    TEST_ASSERT(close(rig.at(kW - 25, 10), 255, 0));
    TEST_ASSERT(close(rig.at(0, 10), 255, 0));
    return true;
}

UNIT_TEST(canvas_blend_gamma_shapes_the_ramp) {
    CANVAS_REQUIRE_GL();
    Rig rig;
    TEST_ASSERT(rig.ready);
    rig.region.blend.left = 32;
    for (float gamma : {0.5f, 2.0f, 3.0f}) {
        rig.region.blend.gamma = gamma;
        rig.draw();
        for (int x : {4, 16, 28}) {
            TEST_ASSERT(close(rig.at(x, 5), to8(std::pow(smooth(32, x + 0.5), gamma))));
        }
        TEST_ASSERT(close(rig.at(40, 5), 255, 0));  // gamma touches the ramp only
    }
    return true;
}

UNIT_TEST(canvas_blend_corner_multiplies_both_ramps) {
    CANVAS_REQUIRE_GL();
    Rig rig;
    TEST_ASSERT(rig.ready);
    rig.region.blend.left = 16;
    rig.region.blend.right = 16;
    rig.region.blend.top = 12;
    rig.region.blend.bottom = 12;
    rig.region.blend.gamma = 1.0f;
    rig.draw();
    // a corner pixel 6 in from the side and 4 in from the horizontal edge, at all four corners
    const int want = to8(smooth(16, 6.5) * smooth(12, 4.5));
    TEST_ASSERT(close(rig.at(6, 4), want));
    TEST_ASSERT(close(rig.at(kW - 7, 4), want));
    TEST_ASSERT(close(rig.at(6, kH - 5), want));
    TEST_ASSERT(close(rig.at(kW - 7, kH - 5), want));
    TEST_ASSERT(close(rig.at(32, 24), 255, 0));  // the middle stays at full level
    rig.region.blend.reset();
    rig.draw();
    TEST_ASSERT(close(rig.at(0, 0), 255, 0));
    return true;
}

UNIT_TEST(canvas_blend_width_is_in_output_pixels_when_scaled) {
    CANVAS_REQUIRE_GL();
    Rig rig;
    TEST_ASSERT(rig.ready);
    rig.region.canvasWidth = kW / 2;  // the canvas region is half the output's width
    rig.region.blend.left = 20;
    rig.region.blend.gamma = 1.0f;
    rig.draw();
    TEST_ASSERT(close(rig.at(10, 5), to8(smooth(20, 10.5))));
    TEST_ASSERT(close(rig.at(21, 5), 255, 0));
    return true;
}

UNIT_XFAIL(canvas_blend_top_fades_the_top_of_the_picture,
           "blend 'top' fades the bottom rows of the scanned-out picture and 'bottom' the top rows") {
    CANVAS_REQUIRE_GL();
    Rig rig;
    TEST_ASSERT(rig.ready);
    rig.region.blend.top = 12;
    rig.region.blend.gamma = 1.0f;
    rig.draw();
    // GL row kH-1 is the top line on the display (+y down in layer positions, and OutputSnapshot's PPM order)
    TEST_ASSERT(close(rig.at(30, kH - 1), to8(smooth(12, 0.5))));
    TEST_ASSERT(close(rig.at(30, 0), 255, 0));
    return true;
}

UNIT_XFAIL(canvas_blend_overlap_of_two_projectors_keeps_full_brightness,
           "the ramp signal is alpha^gamma instead of alpha^(1/gamma): the overlap's middle gets 7 % of the light") {
    CANVAS_REQUIRE_GL();
    constexpr int kOverlap = 32;
    Rig left, right;
    TEST_ASSERT(left.ready && right.ready);
    left.region.blend.right = kOverlap;
    right.region.blend.left = kOverlap;  // gamma stays at its default, 2.2
    left.draw();
    right.draw();
    // Both pictures fall on the same spot of the screen. A display of gamma 2.2 emits (signal)^2.2, the two
    // amounts of light add up, and a white canvas must stay white ("overlap region appears correctly bright").
    for (int i : {4, kOverlap / 2, kOverlap - 5}) {
        const double light = std::pow(left.at(kW - kOverlap + i, 9) / 255.0, 2.2) +
                             std::pow(right.at(i, 9) / 255.0, 2.2);
        if (std::fabs(light - 1.0) > 0.05) {
            std::fprintf(stderr, "light at overlap pixel %d is %.3f of full\n", i, light);
            return false;
        }
    }
    return true;
}
