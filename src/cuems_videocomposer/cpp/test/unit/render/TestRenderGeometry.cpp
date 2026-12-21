/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// Where a layer lands: orientation, fit, position, scale, rotation (docs/osc-reference.md, 4.5).
#include "RenderFixture.h"

using namespace videocomposer;
using namespace videocomposer::unit;
using namespace videocomposer::unit::render;

UNIT_TEST(render_picture_is_upright_and_unmirrored) {
    RENDER_RIG(rig, 64, 64);
    Still still(quadrants(64, 64));
    rig.draw(still);
    TEST_ASSERT(rig.shows(8, 8, kRed));
    TEST_ASSERT(rig.shows(56, 8, kGreen));
    TEST_ASSERT(rig.shows(8, 56, kBlue));
    TEST_ASSERT(rig.shows(56, 56, kWhite));
    return true;
}

// "scale 1 = media fitted inside the whole canvas, keeping aspect"
UNIT_TEST(render_narrow_media_is_pillarboxed) {
    RENDER_RIG(rig, 128, 64);
    Still still(solid(32, 32, kRed));
    rig.draw(still);
    TEST_ASSERT(rig.shows(34, 32, kRed));
    TEST_ASSERT(rig.shows(93, 32, kRed));
    TEST_ASSERT(rig.shows(29, 32, kBlack));
    TEST_ASSERT(rig.shows(98, 32, kBlack));
    TEST_ASSERT(rig.shows(64, 1, kRed));
    TEST_ASSERT(rig.shows(64, 62, kRed));
    return true;
}

UNIT_TEST(render_wide_media_is_letterboxed) {
    RENDER_RIG(rig, 128, 64);
    Still still(solid(128, 32, kGreen));
    rig.draw(still);
    TEST_ASSERT(rig.shows(1, 18, kGreen));
    TEST_ASSERT(rig.shows(126, 45, kGreen));
    TEST_ASSERT(rig.shows(64, 13, kBlack));
    TEST_ASSERT(rig.shows(64, 50, kBlack));
    return true;
}

UNIT_TEST(render_letterbox_off_stretches_to_the_output) {
    RENDER_RIG(rig, 128, 64);
    rig.renderer.setLetterbox(false);
    TEST_ASSERT(!rig.renderer.getLetterbox());
    Still still(solid(32, 32, kRed));
    rig.draw(still);
    TEST_ASSERT(rig.shows(1, 1, kRed));
    TEST_ASSERT(rig.shows(126, 62, kRed));
    return true;
}

// The display aspect of the media, not its pixel dimensions, decides the fit (anamorphic sources).
UNIT_TEST(render_fit_follows_the_display_aspect_of_anamorphic_media) {
    RENDER_RIG(rig, 128, 64);
    FrameBuffer squarePixelsButWide = solid(32, 32, kRed);
    FrameInfo info = squarePixelsButWide.info();
    info.aspect = 2.0f;
    FrameBuffer anamorphic;
    anamorphic.allocate(info);
    std::memcpy(anamorphic.data(), squarePixelsButWide.data(), anamorphic.size());
    Still still(anamorphic);
    rig.draw(still);
    TEST_ASSERT(rig.shows(1, 32, kRed));
    TEST_ASSERT(rig.shows(126, 32, kRed));
    return true;
}

// Media that states no aspect is fitted by its dimensions.
UNIT_TEST(render_fit_uses_the_dimensions_when_the_aspect_is_unknown) {
    RENDER_RIG(rig, 128, 64);
    FrameBuffer square = solid(32, 32, kRed);
    FrameInfo info = square.info();
    info.aspect = 0.0f;
    FrameBuffer unknown;
    unknown.allocate(info);
    std::memcpy(unknown.data(), square.data(), unknown.size());
    Still still(unknown);
    rig.draw(still);
    TEST_ASSERT(rig.shows(34, 32, kRed));
    TEST_ASSERT(rig.shows(29, 32, kBlack));
    return true;
}

UNIT_TEST(render_scale_half_covers_the_centre) {
    RENDER_RIG(rig, 128, 64);
    Still still(solid(128, 64, kRed));
    still.props().scaleX = still.props().scaleY = 0.5f;
    rig.draw(still);
    TEST_ASSERT(rig.shows(34, 18, kRed));
    TEST_ASSERT(rig.shows(93, 45, kRed));
    TEST_ASSERT(rig.shows(29, 32, kBlack));
    TEST_ASSERT(rig.shows(98, 32, kBlack));
    TEST_ASSERT(rig.shows(64, 13, kBlack));
    TEST_ASSERT(rig.shows(64, 50, kBlack));
    return true;
}

UNIT_TEST(render_xscale_and_yscale_act_on_one_axis_each) {
    RENDER_RIG(rig, 64, 64);
    Still still(solid(64, 64, kRed));
    still.props().scaleX = 0.5f;
    rig.draw(still);
    TEST_ASSERT(rig.shows(8, 32, kBlack));
    TEST_ASSERT(rig.shows(32, 2, kRed));
    still.props().scaleX = 1.0f;
    still.props().scaleY = 0.5f;
    rig.draw(still);
    TEST_ASSERT(rig.shows(32, 8, kBlack));
    TEST_ASSERT(rig.shows(2, 32, kRed));
    return true;
}

// "Canvas pixels from the centred position, +x right, +y down."
UNIT_TEST(render_position_is_in_canvas_pixels_right_and_down) {
    RENDER_RIG(rig, 128, 64);
    Still still(solid(128, 64, kRed));
    still.props().scaleX = still.props().scaleY = 0.25f;  // 32x16 at columns 48..80, rows 24..40
    still.props().x = 20;
    still.props().y = 10;  // now columns 68..100, rows 34..50
    rig.draw(still);
    TEST_ASSERT(rig.shows(70, 36, kRed));
    TEST_ASSERT(rig.shows(97, 47, kRed));
    TEST_ASSERT(rig.shows(65, 42, kBlack));
    TEST_ASSERT(rig.shows(103, 42, kBlack));
    TEST_ASSERT(rig.shows(84, 31, kBlack));
    TEST_ASSERT(rig.shows(84, 53, kBlack));
    still.props().x = -48;
    still.props().y = -24;  // columns 0..32, rows 0..16
    rig.draw(still);
    TEST_ASSERT(rig.shows(1, 1, kRed));
    TEST_ASSERT(rig.shows(29, 13, kRed));
    TEST_ASSERT(rig.shows(35, 8, kBlack));
    TEST_ASSERT(rig.shows(16, 19, kBlack));
    return true;
}

UNIT_TEST(render_rotation_180_turns_the_picture_upside_down) {
    RENDER_RIG(rig, 64, 64);
    Still still(quadrants(64, 64));
    still.props().rotation = 180.0f;
    rig.draw(still);
    TEST_ASSERT(rig.shows(8, 8, kWhite));
    TEST_ASSERT(rig.shows(56, 8, kBlue));
    TEST_ASSERT(rig.shows(8, 56, kGreen));
    TEST_ASSERT(rig.shows(56, 56, kRed));
    return true;
}

// The documentation does not give the sense of rotation: either is accepted, but a quarter turn must be a
// quarter turn, and three of them must undo it in the other sense.
UNIT_TEST(render_rotation_90_and_270_are_opposite_quarter_turns) {
    RENDER_RIG(rig, 64, 64);
    Still still(quadrants(64, 64));
    still.props().rotation = 90.0f;
    rig.draw(still);
    const bool redWentLeftDown = rig.at(8, 56)[0] > 200 && rig.at(8, 56)[1] < 50;
    if (redWentLeftDown) {  // counterclockwise
        TEST_ASSERT(rig.shows(8, 8, kGreen));
        TEST_ASSERT(rig.shows(56, 8, kWhite));
        TEST_ASSERT(rig.shows(56, 56, kBlue));
    } else {  // clockwise
        TEST_ASSERT(rig.shows(56, 8, kRed));
        TEST_ASSERT(rig.shows(56, 56, kGreen));
        TEST_ASSERT(rig.shows(8, 56, kWhite));
        TEST_ASSERT(rig.shows(8, 8, kBlue));
    }
    const auto at90 = rig.at(8, 8);
    still.props().rotation = 270.0f;
    rig.draw(still);
    TEST_ASSERT(rig.at(8, 8) != at90);
    TEST_ASSERT(redWentLeftDown ? rig.shows(56, 8, kRed) : rig.shows(8, 56, kRed));
    still.props().rotation = -90.0f;
    const auto at270 = rig.at(8, 8);
    rig.draw(still);
    TEST_ASSERT(rig.at(8, 8) == at270);
    return true;
}

UNIT_TEST(render_rotation_45_draws_a_diamond) {
    RENDER_RIG(rig, 64, 64);
    Still still(solid(64, 64, kRed));
    still.props().scaleX = still.props().scaleY = 0.5f;
    still.props().rotation = 45.0f;
    rig.draw(still);
    TEST_ASSERT(rig.shows(52, 32, kRed));    // beyond the unrotated half-size square
    TEST_ASSERT(rig.shows(32, 12, kRed));
    TEST_ASSERT(rig.shows(45, 45, kBlack));  // the unrotated square's corner is gone
    TEST_ASSERT(rig.shows(19, 19, kBlack));
    return true;
}

// A 128x64 picture turned a quarter turn is 64 wide and 128 tall (cut off by the output above and below).
UNIT_XFAIL(render_rotation_keeps_the_shape_on_a_wide_output,
           "rotation is applied in normalised device coordinates: on a non-square output the picture is stretched") {
    RENDER_RIG(rig, 128, 64);
    Still still(solid(128, 64, kRed));
    still.props().rotation = 90.0f;
    rig.draw(still);
    TEST_ASSERT(rig.shows(64, 32, kRed));
    TEST_ASSERT(rig.shows(8, 32, kBlack));
    TEST_ASSERT(rig.shows(120, 32, kBlack));
    return true;
}
