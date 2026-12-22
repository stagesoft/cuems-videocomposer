/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// Per-output colour in the blit: canvas colour -> the five trims -> the 3D LUT -> the edge-blend ramp
// (CLAUDE.md "Where it sits", ranges of docs/osc-reference.md 4.6, display/OutputColor.h).
#include "canvas_support.h"

using namespace videocomposer;
using namespace canvastest;

namespace {

struct Rig {
    OutputBlitShader shader;
    Target out{32, 16};
    OutputRegion region = OutputRegion::createDefault("o", 32, 16);
    bool ready = shader.init();

    // the colour of the middle pixel after blitting a flat canvas of `in`
    std::array<uint8_t, 4> through(Rgb in) {
        Picture canvas(32, 16, solid(in.r, in.g, in.b));
        blitInto(shader, canvas, region, out);
        return out.pixel(16, 8);
    }
};

std::shared_ptr<OutputLutTexture> upload(const CubeLut& lut) {
    std::string error;
    return OutputLutTexture::create(lut, error);
}

}  // namespace

UNIT_TEST(canvas_color_brightness_and_contrast) {
    CANVAS_REQUIRE_GL();
    Rig rig;
    TEST_ASSERT(rig.ready);
    const Rgb in{51, 102, 204};  // 0.2, 0.4, 0.8

    rig.region.color.brightness = 0.2f;
    TEST_ASSERT(rig.region.hasColor());
    TEST_ASSERT(nearRgb(rig.through(in), 102, 153, 255, 1));
    rig.region.color.brightness = -1.0f;
    TEST_ASSERT(nearRgb(rig.through(in), 0, 0, 0, 1));

    rig.region.color.resetTrims();
    rig.region.color.contrast = 2.0f;  // (c - 0.5) * 2 + 0.5, clipped
    TEST_ASSERT(nearRgb(rig.through(in), 0, to8(0.3), 255, 2));
    rig.region.color.contrast = 0.0f;  // everything mid grey
    TEST_ASSERT(nearRgb(rig.through(in), 128, 128, 128, 1));
    TEST_ASSERT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
    return true;
}

UNIT_TEST(canvas_color_saturation_hue_and_gamma) {
    CANVAS_REQUIRE_GL();
    Rig rig;
    TEST_ASSERT(rig.ready);
    rig.region.color.saturation = 0.0f;  // grey at the Rec.601 luma
    const int luma = static_cast<int>(std::lround(0.299 * 200 + 0.587 * 100 + 0.114 * 50));
    TEST_ASSERT(nearRgb(rig.through({200, 100, 50}), luma, luma, luma, 1));

    rig.region.color.resetTrims();
    rig.region.color.hue = 180.0f;  // half a turn around the grey axis
    TEST_ASSERT(nearRgb(rig.through({128, 128, 128}), 128, 128, 128, 1));
    // (0.6, 0.4, 0.4) turned by 180 degrees with the luma-preserving rotation
    TEST_ASSERT(nearRgb(rig.through({153, 102, 102}), to8(0.2852), to8(0.4852), to8(0.4852), 2));

    rig.region.color.resetTrims();
    rig.region.color.gamma = 2.0f;  // c^(1/gamma): brighter
    TEST_ASSERT(nearRgb(rig.through({64, 16, 255}), to8(std::sqrt(64 / 255.0)), to8(std::sqrt(16 / 255.0)), 255, 1));
    rig.region.color.gamma = 0.5f;
    TEST_ASSERT(nearRgb(rig.through({128, 255, 0}), to8(std::pow(128 / 255.0, 2.0)), 255, 0, 1));
    return true;
}

UNIT_TEST(canvas_color_identity_lut_changes_nothing) {
    CANVAS_REQUIRE_GL();
    Rig rig;
    TEST_ASSERT(rig.ready);
    for (int n : {2, 5, 33}) {  // texel-centre addressing: exact at every size
        rig.region.lut = upload(identityLut(n));
        TEST_ASSERT(rig.region.lut != nullptr);
        TEST_ASSERT(rig.region.hasColor());
        TEST_ASSERT(nearRgb(rig.through({51, 130, 204}), 51, 130, 204, 1));
        TEST_ASSERT(nearRgb(rig.through({0, 255, 3}), 0, 255, 3, 1));
    }
    TEST_ASSERT(rig.region.colorDraw->checked);
    TEST_ASSERT(!rig.region.colorDraw->failed);
    return true;
}

UNIT_TEST(canvas_color_lut_axes_follow_the_cube_order) {
    CANVAS_REQUIRE_GL();
    Rig rig;
    TEST_ASSERT(rig.ready);
    // rotate the channels: a mix-up of the red-fastest order shows as another permutation
    rig.region.lut = upload(makeLut(3, [](float r, float g, float b, float* o) { o[0] = g; o[1] = b; o[2] = r; }));
    TEST_ASSERT(rig.region.lut != nullptr);
    TEST_ASSERT(nearRgb(rig.through({200, 100, 30}), 100, 30, 200, 2));
    rig.region.lut = upload(invertLut(2));
    TEST_ASSERT(nearRgb(rig.through({200, 100, 30}), 55, 155, 225, 1));
    return true;
}

UNIT_TEST(canvas_color_lut_honours_its_input_domain) {
    CANVAS_REQUIRE_GL();
    Rig rig;
    TEST_ASSERT(rig.ready);
    CubeLut lut = identityLut(9);
    for (int c = 0; c < 3; ++c) lut.domainMax[c] = 0.5f;  // inputs 0..0.5 address the whole table
    rig.region.lut = upload(lut);
    TEST_ASSERT(rig.region.lut != nullptr);
    TEST_ASSERT(nearRgb(rig.through({64, 32, 0}), 128, 64, 0, 2));
    TEST_ASSERT(nearRgb(rig.through({200, 130, 255}), 255, 255, 255, 1));  // above the domain: the last entry
    return true;
}

UNIT_TEST(canvas_color_order_is_trims_then_lut_then_ramp) {
    CANVAS_REQUIRE_GL();
    Rig rig;
    TEST_ASSERT(rig.ready);
    rig.region.color.brightness = 0.2f;
    rig.region.lut = upload(invertLut(2));
    TEST_ASSERT(rig.region.lut != nullptr);
    // invert(0.2 + 0.2) = 0.6; the other order would give 1.0
    TEST_ASSERT(nearRgb(rig.through({51, 51, 51}), 153, 153, 153, 1));

    // the ramp comes last: where it fades, the LUT's lifted black goes back towards black
    rig.region.color.resetTrims();
    rig.region.blend.left = 16;
    rig.region.blend.gamma = 1.0f;
    rig.through({0, 0, 0});  // inverted to white, then faded
    for (int x : {0, 8, 15}) {
        const int want = to8(smooth(16, x + 0.5));
        TEST_ASSERT(nearRgb(rig.out.pixel(x, 8), want, want, want, 1));
    }
    TEST_ASSERT(nearRgb(rig.out.pixel(20, 8), 255, 255, 255, 1));
    return true;
}

UNIT_TEST(canvas_color_program_keeps_geometry_and_warp) {
    CANVAS_REQUIRE_GL();
    class NoMove : public WarpMesh {
    public:
        explicit NoMove(GLuint texture) : texture_(texture) {}
        unsigned int getTexture() const override { return texture_; }
        GLuint texture_;
    };
    Rig rig;
    TEST_ASSERT(rig.ready);
    Picture canvas(64, 32, coordinates());
    Picture displacement(1, 1, solid(255, 0, 0));  // x +full, y -full: +10 % and -10 %
    rig.region = OutputRegion::createDefault("o", 20, 10, 8, 6);
    rig.region.warpMesh = std::make_shared<NoMove>(displacement.texture());
    rig.region.lut = upload(identityLut(17));
    TEST_ASSERT(rig.region.lut != nullptr);
    Target out(20, 10);
    blitInto(rig.shader, canvas, rig.region, out);
    // pixel (5,5): region origin (8,6) + (5,5) + displacement (+2,-1)
    TEST_ASSERT(nearRgb(out.pixel(5, 5), 15 * 4, 10 * 4, 77, 1));
    TEST_ASSERT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
    return true;
}

UNIT_TEST(canvas_color_only_outputs_with_colour_use_the_colour_program) {
    CANVAS_REQUIRE_GL();
    Rig rig;
    TEST_ASSERT(rig.ready);
    TEST_ASSERT(!rig.region.hasColor());
    TEST_ASSERT(nearRgb(rig.through({10, 20, 30}), 10, 20, 30, 0));
    TEST_ASSERT(!rig.region.colorDraw->checked);  // never drawn with the colour program

    rig.region.color.brightness = 0.2f;
    rig.through({10, 20, 30});
    TEST_ASSERT(rig.region.colorDraw->checked);
    TEST_ASSERT(!rig.region.colorDraw->failed);

    // an output whose first colour draw failed is drawn without colour from then on
    rig.region.colorDraw->failed = true;
    TEST_ASSERT(nearRgb(rig.through({10, 20, 30}), 10, 20, 30, 0));
    return true;
}

UNIT_TEST(canvas_color_failing_draw_is_detected_and_falls_back) {
    CANVAS_REQUIRE_GL();
    Rig rig;
    TEST_ASSERT(rig.ready);
    rig.region.color.brightness = 0.2f;
    // provoke a GL error inside the colour pass: a 3D texture offered as the 2D canvas
    GLuint wrongKind = 0;
    glGenTextures(1, &wrongKind);
    glBindTexture(GL_TEXTURE_3D, wrongKind);
    glBindTexture(GL_TEXTURE_3D, 0);
    rig.out.clear(0, 0, 0, 1);
    rig.shader.blit(wrongKind, 32, 16, rig.region);
    TEST_ASSERT(rig.region.colorDraw->checked);
    TEST_ASSERT(rig.region.colorDraw->failed);
    while (glGetError() != GL_NO_ERROR) {
    }
    glDeleteTextures(1, &wrongKind);
    // copies of the region share the verdict
    const OutputRegion copy = rig.region;
    TEST_ASSERT(copy.colorDraw->failed);
    TEST_ASSERT(nearRgb(rig.through({51, 51, 51}), 51, 51, 51, 1));  // shown, without the brightness
    return true;
}

UNIT_TEST(canvas_color_stale_gl_errors_are_not_blamed_on_the_colour_program) {
    CANVAS_REQUIRE_GL();
    Rig rig;
    TEST_ASSERT(rig.ready);
    rig.region.color.brightness = 0.2f;
    Picture canvas(32, 16, solid(51, 51, 51));
    rig.out.clear(0, 0, 0, 1);
    glEnable(static_cast<GLenum>(0x1234));  // someone else's error, still pending
    rig.shader.blit(canvas.texture(), 32, 16, rig.region);
    TEST_ASSERT(rig.region.colorDraw->checked);
    TEST_ASSERT(!rig.region.colorDraw->failed);
    TEST_ASSERT(nearRgb(rig.out.pixel(3, 3), 102, 102, 102, 1));
    return true;
}

UNIT_TEST(canvas_color_blit_leaves_the_gl_state_the_layer_renderer_expects) {
    CANVAS_REQUIRE_GL();
    Rig rig;
    TEST_ASSERT(rig.ready);
    rig.region.lut = upload(identityLut(2));
    for (int pass = 0; pass < 2; ++pass) {  // colour program, then the plain one
        rig.through({1, 2, 3});
        GLint value = -1;
        glGetIntegerv(GL_ACTIVE_TEXTURE, &value);
        TEST_ASSERT_EQ(value, GL_TEXTURE0);  // textures are bound without glActiveTexture elsewhere
        glGetIntegerv(GL_CURRENT_PROGRAM, &value);
        TEST_ASSERT_EQ(value, 0);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &value);
        TEST_ASSERT_EQ(value, 0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &value);
        TEST_ASSERT_EQ(value, 0);
        glActiveTexture(GL_TEXTURE2);
        glGetIntegerv(GL_TEXTURE_BINDING_3D, &value);
        glActiveTexture(GL_TEXTURE0);
        TEST_ASSERT_EQ(value, 0);
        rig.region.lut.reset();
    }
    OutputLutTexture::drainDeferred(true);
    return true;
}
