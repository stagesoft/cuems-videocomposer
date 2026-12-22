/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// What only the X11 and Wayland backends draw, on a compatibility context like theirs: the OSD and the master
// transforms.
#include "RenderFixture.h"

#include "../../../osd/OSDRenderer.h"

using namespace videocomposer;
using namespace videocomposer::unit;
using namespace videocomposer::unit::render;

namespace {

// A compatibility-profile context, current while the object lives; the core context afterwards.
class CompatContext {
public:
    CompatContext() {
        core_ = GLTestContext::get();
        if (!core_) return;
        const EGLint attribs[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE};
        EGLConfig config = nullptr;
        EGLint count = 0;
        if (!eglChooseConfig(core_->display(), attribs, &config, 1, &count) || count < 1) return;
        context_ = eglCreateContext(core_->display(), config, EGL_NO_CONTEXT, nullptr);
        if (context_ == EGL_NO_CONTEXT) return;
        if (!eglMakeCurrent(core_->display(), EGL_NO_SURFACE, EGL_NO_SURFACE, context_)) return;
        glewInit();
        drainGlErrors();
        GLint profile = 0;
        glGetIntegerv(GL_CONTEXT_PROFILE_MASK, &profile);
        drainGlErrors();
        ok_ = (profile & GL_CONTEXT_CORE_PROFILE_BIT) == 0;
    }
    ~CompatContext() {
        if (!core_) return;
        GLTestContext::get();  // makes the core context current
        if (context_ != EGL_NO_CONTEXT) eglDestroyContext(core_->display(), context_);
        glewInit();
        drainGlErrors();
    }
    bool ok() const { return ok_; }

private:
    GLTestContext* core_ = nullptr;
    EGLContext context_ = EGL_NO_CONTEXT;
    bool ok_ = false;
};

// An OSD bitmap as OSDRenderer makes it: row 0 is the top row.
template <class Paint>
GLuint osdTexture(int width, int height, Paint paint) {
    const FrameBuffer frame = picture(width, height, paint, PixelFormat::RGBA32);
    GLuint id = 0;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, frame.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);
    return id;
}

}  // namespace

#define RENDER_DESKTOP(name, width, height)                               \
    RENDER_REQUIRE_GL();                                                  \
    CompatContext compat;                                                 \
    if (!compat.ok()) UNIT_SKIP("no compatibility OpenGL context");       \
    Rig name(width, height);                                              \
    TEST_ASSERT(name.ok())

UNIT_TEST(render_desktop_layers_draw_as_on_drm) {
    RENDER_DESKTOP(rig, 64, 64);
    Still still(quadrants(64, 64));
    rig.draw(still);
    TEST_ASSERT(rig.shows(8, 8, kRed));
    TEST_ASSERT(rig.shows(56, 56, kWhite));
    return true;
}

// OSD items are placed in output pixels from the top left.
UNIT_TEST(render_desktop_osd_item_is_placed_from_the_top_left) {
    RENDER_DESKTOP(rig, 64, 64);
    const GLuint text = osdTexture(16, 8, [](int x, int y) { return y < 4 ? (x < 8 ? kRed : kGreen) : kBlue; });
    rig.target.clear(0, 0, 0, 1);
    rig.renderer.renderOSDItems({{text, 8, 4, 16, 8, false}});
    TEST_ASSERT(glGetError() == GL_NO_ERROR);
    TEST_ASSERT(rig.shows(10, 5, kRed));
    TEST_ASSERT(rig.shows(20, 5, kGreen));
    TEST_ASSERT(rig.shows(10, 10, kBlue));
    TEST_ASSERT(rig.shows(6, 8, kBlack));
    TEST_ASSERT(rig.shows(26, 8, kBlack));
    TEST_ASSERT(rig.shows(16, 2, kBlack));
    TEST_ASSERT(rig.shows(16, 14, kBlack));
    return true;
}

UNIT_TEST(render_desktop_osd_transparency_and_state) {
    RENDER_DESKTOP(rig, 64, 64);
    const GLuint glyph = osdTexture(32, 32, [](int x, int) {
        return x < 16 ? Rgba{255, 255, 255, 0} : Rgba{255, 255, 255, 128};
    });
    Still still(solid(64, 64, kBlue));
    rig.draw(still);
    rig.renderer.renderOSDItems({{0, 0, 0, 64, 64, false}, {glyph, 0, 0, 32, 32, false}});
    TEST_ASSERT(rig.shows(8, 8, kBlue));
    TEST_ASSERT(rig.shows(24, 8, {128, 128, 255}));
    TEST_ASSERT(rig.shows(48, 48, kBlue));  // the item without a texture is skipped
    rig.draw(still);                        // the video layer is drawn as before
    TEST_ASSERT(rig.shows(24, 8, kBlue));
    rig.renderer.renderOSDItems({});
    TEST_ASSERT(glGetError() == GL_NO_ERROR);
    TEST_ASSERT(rig.shows(24, 8, kBlue));
    return true;
}

UNIT_TEST(render_desktop_master_scale_shrinks_the_composite) {
    RENDER_DESKTOP(rig, 64, 64);
    Still still(quadrants(64, 64));
    rig.renderer.masterProperties().scaleX = 0.5f;
    rig.renderer.masterProperties().scaleY = 0.5f;
    rig.draw(still);
    TEST_ASSERT(rig.shows(20, 20, kRed));
    TEST_ASSERT(rig.shows(44, 44, kWhite));
    TEST_ASSERT(rig.shows(12, 32, kBlack));
    TEST_ASSERT(rig.shows(32, 52, kBlack));
    return true;
}

// Master position is in normalised coordinates: 0.5 is a quarter of the output.
UNIT_TEST(render_desktop_master_position_and_rotation) {
    RENDER_DESKTOP(rig, 64, 64);
    Still still(quadrants(64, 64));
    MasterProperties& master = rig.renderer.masterProperties();
    master.x = 0.5f;
    rig.draw(still);
    TEST_ASSERT(rig.shows(8, 8, kBlack));
    TEST_ASSERT(rig.shows(24, 8, kRed));
    TEST_ASSERT(rig.shows(56, 8, kGreen));
    master.x = 0.0f;
    master.rotation = 180.0f;
    rig.draw(still);
    TEST_ASSERT(rig.shows(8, 8, kWhite));
    TEST_ASSERT(rig.shows(56, 56, kRed));
    return true;
}

UNIT_TEST(render_desktop_master_corners_warp_the_composite) {
    RENDER_DESKTOP(rig, 64, 64);
    Still still(quadrants(64, 64));
    MasterProperties& master = rig.renderer.masterProperties();
    const float inward[8] = {0.5f, 0.5f, -0.5f, 0.5f, -0.5f, -0.5f, 0.5f, -0.5f};
    std::copy(inward, inward + 8, master.cornerDeform.corners);
    master.cornerDeform.enabled = true;
    rig.draw(still);
    TEST_ASSERT(rig.shows(20, 20, kRed));
    TEST_ASSERT(rig.shows(44, 44, kWhite));
    TEST_ASSERT(rig.shows(12, 32, kBlack));
    TEST_ASSERT(rig.shows(32, 52, kBlack));
    return true;
}

UNIT_TEST(render_desktop_master_colour) {
    RENDER_DESKTOP(rig, 32, 32);
    Still still(solid(32, 32, {200, 100, 50}));
    rig.renderer.masterProperties().colorAdjust.brightness = 0.2f;
    rig.draw(still);
    TEST_ASSERT(rig.shows(16, 16, {251, 151, 101}));
    return true;
}

UNIT_XFAIL(render_desktop_master_opacity_fades_the_composite,
           "the master quad is drawn with GL_REPLACE, which discards the glColor opacity") {
    RENDER_DESKTOP(rig, 32, 32);
    Still still(solid(32, 32, kRed));
    rig.renderer.masterProperties().opacity = 0.5f;
    rig.draw(still);
    TEST_ASSERT(rig.shows(16, 16, {128, 0, 0}));
    return true;
}

UNIT_XFAIL(render_desktop_master_transforms_survive_a_colour_setting,
           "with master colour on, the shader ignores the fixed-function matrices: scale and position are lost") {
    RENDER_DESKTOP(rig, 64, 64);
    Still still(solid(64, 64, kRed));
    rig.renderer.masterProperties().scaleX = 0.5f;
    rig.renderer.masterProperties().scaleY = 0.5f;
    rig.renderer.masterProperties().colorAdjust.brightness = 0.001f;
    rig.draw(still);
    TEST_ASSERT(rig.shows(32, 32, kRed));
    TEST_ASSERT(rig.shows(4, 4, kBlack));
    return true;
}
