/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// Layer and master colour adjustments on the output pixels (docs/osc-reference.md, 4.6 and 4.7).
#include "RenderFixture.h"

#include <algorithm>

using namespace videocomposer;
using namespace videocomposer::unit;
using namespace videocomposer::unit::render;

namespace {

const Rgba kBase{200, 100, 50};

// The colour the output shows for a full screen layer of `colour` with the given trims.
std::array<uint8_t, 4> adjusted(Rig& rig, const LayerProperties::ColorAdjustment& trims, Rgba colour = kBase) {
    Still still(solid(32, 32, colour));
    still.props().colorAdjust = trims;
    rig.draw(still);
    return rig.at(16, 16);
}

bool equalChannels(const std::array<uint8_t, 4>& p) {
    return std::abs(p[0] - p[1]) <= 3 && std::abs(p[1] - p[2]) <= 3;
}

}  // namespace

UNIT_TEST(render_neutral_colour_settings_leave_the_media_as_it_is) {
    RENDER_RIG(rig, 32, 32);
    TEST_ASSERT(nearRgb(adjusted(rig, {}), 200, 100, 50, 2));
    return true;
}

UNIT_TEST(render_brightness_adds_to_every_channel) {
    RENDER_RIG(rig, 32, 32);
    LayerProperties::ColorAdjustment trims;
    trims.brightness = 0.2f;
    TEST_ASSERT(nearRgb(adjusted(rig, trims), 251, 151, 101));
    trims.brightness = -0.2f;
    TEST_ASSERT(nearRgb(adjusted(rig, trims), 149, 49, 0));
    trims.brightness = 1.0f;
    TEST_ASSERT(nearRgb(adjusted(rig, trims), 255, 255, 255));
    trims.brightness = -1.0f;
    TEST_ASSERT(nearRgb(adjusted(rig, trims), 0, 0, 0));
    return true;
}

UNIT_TEST(render_contrast_scales_around_mid_grey) {
    RENDER_RIG(rig, 32, 32);
    LayerProperties::ColorAdjustment trims;
    trims.contrast = 0.0f;
    TEST_ASSERT(nearRgb(adjusted(rig, trims), 128, 128, 128));
    trims.contrast = 2.0f;
    TEST_ASSERT(nearRgb(adjusted(rig, trims), 255, 73, 0));
    return true;
}

UNIT_TEST(render_saturation_zero_is_grey_and_two_is_more_vivid) {
    RENDER_RIG(rig, 32, 32);
    LayerProperties::ColorAdjustment trims;
    trims.saturation = 0.0f;
    const auto grey = adjusted(rig, trims);
    TEST_ASSERT(equalChannels(grey));
    TEST_ASSERT(grey[0] > 100 && grey[0] < 140);  // the luminance of (200,100,50)
    trims.saturation = 2.0f;
    const auto vivid = adjusted(rig, trims);
    TEST_ASSERT(vivid[0] > 230);
    TEST_ASSERT(vivid[2] < 20);
    return true;
}

UNIT_TEST(render_hue_rotates_red_towards_green_and_blue) {
    RENDER_RIG(rig, 32, 32);
    LayerProperties::ColorAdjustment trims;
    trims.hue = 120.0f;
    auto p = adjusted(rig, trims, kRed);
    TEST_ASSERT(p[1] > p[0] + 50 && p[1] > p[2] + 50);
    trims.hue = -120.0f;
    p = adjusted(rig, trims, kRed);
    TEST_ASSERT(p[2] > p[0] + 50 && p[2] > p[1] + 50);
    trims.hue = 180.0f;
    p = adjusted(rig, trims, kRed);
    TEST_ASSERT(p[1] > p[0] + 50 && p[2] > p[0] + 50);
    trims.hue = 90.0f;
    TEST_ASSERT(nearRgb(adjusted(rig, trims, {128, 128, 128}), 128, 128, 128));  // greys have no hue
    return true;
}

UNIT_TEST(render_gamma_above_one_brightens_and_below_one_darkens) {
    RENDER_RIG(rig, 32, 32);
    LayerProperties::ColorAdjustment trims;
    trims.gamma = 2.0f;
    TEST_ASSERT(nearRgb(adjusted(rig, trims), 226, 160, 113));
    trims.gamma = 0.5f;
    TEST_ASSERT(nearRgb(adjusted(rig, trims), 157, 39, 10));
    trims.gamma = 2.0f;
    TEST_ASSERT(nearRgb(adjusted(rig, trims, kBlack), 0, 0, 0));
    TEST_ASSERT(nearRgb(adjusted(rig, trims, kWhite), 255, 255, 255));
    return true;
}

UNIT_TEST(render_layer_colour_is_per_layer) {
    RENDER_RIG(rig, 64, 32);
    Still left(solid(32, 32, kBase), 1), right(solid(32, 32, kBase), 2);
    left.props().x = -16;
    right.props().x = 16;
    left.props().colorAdjust.brightness = 0.2f;
    rig.draw({left.get(), right.get()});
    TEST_ASSERT(rig.shows(16, 16, {251, 151, 101}));
    TEST_ASSERT(rig.shows(48, 16, kBase));
    return true;
}

// "Master (the whole composite)": the background is part of it.
UNIT_TEST(render_master_colour_applies_to_the_whole_composite) {
    RENDER_RIG(rig, 64, 32);
    Still still(solid(32, 32, kBase));  // pillarboxed: columns 16..48
    rig.renderer.masterProperties().colorAdjust.brightness = 0.2f;
    rig.draw(still);
    TEST_ASSERT(rig.shows(32, 16, {251, 151, 101}));
    TEST_ASSERT(rig.shows(4, 16, {51, 51, 51}));
    GLint bound = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &bound);
    TEST_ASSERT(static_cast<GLuint>(bound) == rig.target.framebuffer());  // back on the caller's output
    rig.renderer.masterProperties().colorAdjust.reset();
    rig.draw(still);
    TEST_ASSERT(rig.shows(32, 16, kBase));
    TEST_ASSERT(rig.shows(4, 16, kBlack));
    return true;
}

UNIT_TEST(render_master_colour_keeps_the_picture_upright) {
    RENDER_RIG(rig, 64, 64);
    Still still(quadrants(64, 64));
    rig.renderer.masterProperties().colorAdjust.contrast = 0.5f;
    rig.draw(still);
    TEST_ASSERT(rig.shows(8, 8, {191, 64, 64}));
    TEST_ASSERT(rig.shows(56, 8, {64, 191, 64}));
    TEST_ASSERT(rig.shows(8, 56, {64, 64, 191}));
    return true;
}

UNIT_TEST(render_master_colour_each_trim_works) {
    RENDER_RIG(rig, 32, 32);
    Still still(solid(32, 32, kBase));
    MasterProperties::ColorAdjustment& master = rig.renderer.masterProperties().colorAdjust;
    master.saturation = 0.0f;
    rig.draw(still);
    TEST_ASSERT(equalChannels(rig.at(16, 16)));
    master.reset();
    master.hue = 120.0f;
    rig.draw(still);
    TEST_ASSERT(rig.at(16, 16)[1] > rig.at(16, 16)[0]);
    master.reset();
    master.gamma = 2.0f;
    rig.draw(still);
    TEST_ASSERT(rig.shows(16, 16, {226, 160, 113}));
    return true;
}

UNIT_TEST(render_master_colour_comes_after_layer_colour) {
    RENDER_RIG(rig, 32, 32);
    Still still(solid(32, 32, kBase));
    still.props().colorAdjust.brightness = -0.2f;  // blue clips at 0 here
    rig.renderer.masterProperties().colorAdjust.brightness = 0.2f;
    rig.draw(still);
    TEST_ASSERT(rig.shows(16, 16, {200, 100, 51}));
    return true;
}

UNIT_TEST(render_master_colour_follows_a_change_of_output_size) {
    RENDER_RIG(rig, 32, 32);
    Still still(solid(32, 32, kBase));
    rig.renderer.masterProperties().colorAdjust.brightness = 0.2f;
    rig.draw(still);
    Target wide(96, 48);
    TEST_ASSERT(wide.ok());
    wide.bind();
    rig.renderer.setViewport(0, 0, 96, 48);
    rig.renderer.compositeLayers({still.get()});
    TEST_ASSERT(nearRgb(wide.pixel(48, 24), 251, 151, 101));
    TEST_ASSERT(nearRgb(wide.pixel(28, 4), 251, 151, 101));
    TEST_ASSERT(nearRgb(wide.pixel(88, 24), 51, 51, 51));
    drainGlErrors();
    return true;
}

// "On DRM only master colour is applied": the other master settings must not disturb the picture.
UNIT_TEST(render_master_transforms_are_ignored_on_a_core_profile) {
    RENDER_RIG(rig, 64, 64);
    Still still(quadrants(64, 64));
    MasterProperties& master = rig.renderer.masterProperties();
    master.x = 0.5f;
    master.scaleX = 0.5f;
    master.rotation = 180.0f;
    master.opacity = 0.25f;
    master.cornerDeform.enabled = true;
    master.cornerDeform.corners[0] = 0.5f;
    for (int frame = 0; frame < 2; ++frame) {
        rig.draw(still);
        TEST_ASSERT(rig.shows(8, 8, kRed));
        TEST_ASSERT(rig.shows(56, 56, kWhite));
    }
    master.colorAdjust.brightness = -1.0f;
    rig.draw(still);
    TEST_ASSERT(rig.shows(8, 8, kBlack));
    return true;
}

// The master buffer cannot be made at a size no texture can have: the layers must still be shown.
UNIT_TEST(render_master_buffer_failure_draws_the_layers_directly) {
    RENDER_RIG(rig, 32, 32);
    Still still(solid(32, 32, kRed));
    rig.renderer.masterProperties().colorAdjust.brightness = 0.5f;
    rig.target.bind();
    rig.renderer.setViewport(0, 0, 100000, 100000);
    rig.renderer.compositeLayers({still.get()});
    drainGlErrors();
    TEST_ASSERT(rig.shows(16, 16, kRed));
    return true;
}

UNIT_XFAIL(render_master_colour_does_not_darken_translucent_layers,
           "the master buffer's alpha drops under a translucent layer and is blended again: the picture darkens") {
    RENDER_RIG(rig, 32, 32);
    Still under(solid(32, 32, kBlue), 1), over(solid(32, 32, kRed), 2);
    over.props().opacity = 0.5f;
    rig.renderer.masterProperties().colorAdjust.brightness = 0.001f;  // active, but changes no level
    rig.draw({under.get(), over.get()});
    TEST_ASSERT(rig.shows(16, 16, {128, 0, 128}));
    return true;
}

UNIT_XFAIL(render_layer_opacity_still_works_after_master_colour,
           "the master pass ends with glDisable(GL_BLEND) and nothing re-enables it: later frames draw layers opaque") {
    RENDER_RIG(rig, 32, 32);
    Still under(solid(32, 32, kBlue), 1), over(solid(32, 32, kRed), 2);
    over.props().opacity = 0.5f;
    rig.draw({under.get(), over.get()});
    TEST_ASSERT(rig.shows(16, 16, {128, 0, 128}));
    rig.renderer.masterProperties().colorAdjust.brightness = 0.1f;
    rig.draw({under.get(), over.get()});
    rig.renderer.masterProperties().colorAdjust.reset();  // master back to neutral
    rig.draw({under.get(), over.get()});
    TEST_ASSERT(rig.shows(16, 16, {128, 0, 128}));
    return true;
}
