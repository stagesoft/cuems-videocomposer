/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// Crop, panorama window and corner deformation, checked on the output pixels (docs/osc-reference.md, 4.5).
#include "RenderFixture.h"

#include <algorithm>

using namespace videocomposer;
using namespace videocomposer::unit;
using namespace videocomposer::unit::render;

namespace {

bool everywhere(const Rig& rig, Rgba wanted) {
    const int w = rig.target.width(), h = rig.target.height();
    return rig.shows(3, 3, wanted) && rig.shows(w - 4, 3, wanted) && rig.shows(3, h - 4, wanted) &&
           rig.shows(w - 4, h - 4, wanted) && rig.shows(w / 2, h / 2, wanted);
}

void crop(Still& still, int x, int y, int width, int height) {
    still.props().crop = {x, y, width, height, true};
    still.update();
}

void setCorners(LayerProperties& props, const float (&offsets)[8]) {
    std::copy(offsets, offsets + 8, props.cornerDeform.corners);
    props.cornerDeform.enabled = true;
}

}  // namespace

// Crop is given in media pixels: only that rectangle of the media is shown.
UNIT_TEST(render_crop_shows_only_the_chosen_rectangle) {
    RENDER_RIG(rig, 64, 64);
    Still still(quadrants(64, 64));
    crop(still, 0, 0, 32, 32);
    rig.draw(still);
    TEST_ASSERT(everywhere(rig, kRed));
    crop(still, 32, 0, 32, 32);
    rig.draw(still);
    TEST_ASSERT(everywhere(rig, kGreen));
    crop(still, 32, 32, 32, 32);
    rig.draw(still);
    TEST_ASSERT(everywhere(rig, kWhite));
    crop(still, 0, 32, 64, 32);  // the bottom half
    rig.draw(still);
    TEST_ASSERT(rig.shows(8, 8, kBlue));
    TEST_ASSERT(rig.shows(56, 56, kWhite));
    return true;
}

UNIT_TEST(render_crop_removed_shows_the_whole_media_again) {
    RENDER_RIG(rig, 64, 64);
    Still still(quadrants(64, 64));
    crop(still, 0, 0, 32, 32);
    rig.draw(still);
    TEST_ASSERT(everywhere(rig, kRed));
    still.props().crop.enabled = false;
    still.update();
    rig.draw(still);
    TEST_ASSERT(rig.shows(8, 8, kRed));
    TEST_ASSERT(rig.shows(56, 8, kGreen));
    TEST_ASSERT(rig.shows(56, 56, kWhite));
    return true;
}

// "Half-width window"; "pan moves the window"; the offset stays within the media.
UNIT_TEST(render_panorama_shows_the_half_width_window_at_the_pan_offset) {
    RENDER_RIG(rig, 64, 64);
    Still still(quadrants(64, 64));
    still.props().panoramaMode = true;
    still.update();
    rig.draw(still);
    TEST_ASSERT(rig.shows(8, 8, kRed));
    TEST_ASSERT(rig.shows(56, 8, kRed));
    TEST_ASSERT(rig.shows(56, 56, kBlue));
    still.props().panOffset = 32;
    still.update();
    rig.draw(still);
    TEST_ASSERT(rig.shows(8, 8, kGreen));
    TEST_ASSERT(rig.shows(56, 56, kWhite));
    still.props().panOffset = 16;  // the middle of the media
    still.update();
    rig.draw(still);
    TEST_ASSERT(rig.shows(8, 8, kRed));
    TEST_ASSERT(rig.shows(56, 8, kGreen));
    return true;
}

UNIT_TEST(render_panorama_pan_is_held_inside_the_media) {
    RENDER_RIG(rig, 64, 64);
    Still still(quadrants(64, 64));
    still.props().panoramaMode = true;
    still.props().panOffset = 10000;
    still.update();
    rig.draw(still);
    TEST_ASSERT(rig.shows(8, 8, kGreen));
    TEST_ASSERT(rig.shows(56, 56, kWhite));
    still.props().panOffset = -10000;
    still.update();
    rig.draw(still);
    TEST_ASSERT(rig.shows(8, 8, kRed));
    TEST_ASSERT(rig.shows(56, 56, kBlue));
    return true;
}

// Documented limitation: "HAP and hardware-decoded video are drawn uncropped."
UNIT_TEST(render_crop_and_panorama_leave_gpu_frames_whole) {
    RENDER_RIG(rig, 64, 64);
    GPUTextureFrameBuffer frame;
    TEST_ASSERT(gpuPicture(frame, 64, 64, [](int x, int) { return x < 32 ? kRed : kGreen; }));
    LayerProperties props = visibleProps();
    props.crop = {0, 0, 32, 32, true};
    TEST_ASSERT(rig.drawGpu(frame, props));
    TEST_ASSERT(rig.shows(8, 32, kRed));
    TEST_ASSERT(rig.shows(56, 32, kGreen));
    props.crop.enabled = false;
    props.panoramaMode = true;
    TEST_ASSERT(rig.drawGpu(frame, props));
    TEST_ASSERT(rig.shows(56, 32, kGreen));
    return true;
}

UNIT_TEST(render_corners_pulled_inwards_shrink_the_picture) {
    RENDER_RIG(rig, 64, 64);
    Still still(quadrants(64, 64));
    setCorners(still.props(), {0.5f, 0.5f, -0.5f, 0.5f, -0.5f, -0.5f, 0.5f, -0.5f});
    rig.draw(still);
    TEST_ASSERT(rig.shows(20, 20, kRed));
    TEST_ASSERT(rig.shows(44, 20, kGreen));
    TEST_ASSERT(rig.shows(20, 44, kBlue));
    TEST_ASSERT(rig.shows(44, 44, kWhite));
    TEST_ASSERT(rig.shows(12, 32, kBlack));
    TEST_ASSERT(rig.shows(52, 32, kBlack));
    TEST_ASSERT(rig.shows(32, 12, kBlack));
    TEST_ASSERT(rig.shows(32, 52, kBlack));
    return true;
}

UNIT_TEST(render_corners_all_moved_alike_translate_the_picture) {
    RENDER_RIG(rig, 64, 64);
    Still still(solid(64, 64, kRed));
    setCorners(still.props(), {0.5f, 0.0f, 0.5f, 0.0f, 0.5f, 0.0f, 0.5f, 0.0f});  // a quarter of the width
    rig.draw(still);
    TEST_ASSERT(rig.shows(12, 32, kBlack));
    TEST_ASSERT(rig.shows(20, 32, kRed));
    TEST_ASSERT(rig.shows(62, 32, kRed));
    return true;
}

// Offsets belong to the vertices (-1,-1), (+1,-1), (+1,+1), (-1,+1) in that order (y upwards, as in OpenGL).
UNIT_TEST(render_each_corner_offset_moves_its_own_corner_only) {
    RENDER_RIG(rig, 64, 64);
    const int screen[4][2] = {{2, 61}, {61, 61}, {61, 2}, {2, 2}};
    const float inward[4][2] = {{0.6f, 0.6f}, {-0.6f, 0.6f}, {-0.6f, -0.6f}, {0.6f, -0.6f}};
    for (int corner = 0; corner < 4; ++corner) {
        Still still(solid(64, 64, kRed), corner + 1);
        float offsets[8] = {};
        offsets[corner * 2] = inward[corner][0];
        offsets[corner * 2 + 1] = inward[corner][1];
        setCorners(still.props(), offsets);
        rig.draw(still);
        for (int other = 0; other < 4; ++other) {
            TEST_ASSERT(rig.shows(screen[other][0], screen[other][1], other == corner ? kBlack : kRed));
        }
    }
    return true;
}

UNIT_TEST(render_corner_offsets_without_enabling_do_nothing) {
    RENDER_RIG(rig, 64, 64);
    Still still(solid(64, 64, kRed));
    setCorners(still.props(), {0.5f, 0.5f, -0.5f, 0.5f, -0.5f, -0.5f, 0.5f, -0.5f});
    still.props().cornerDeform.enabled = false;
    rig.draw(still);
    TEST_ASSERT(everywhere(rig, kRed));
    return true;
}

UNIT_TEST(render_high_quality_warp_covers_the_same_shape) {
    RENDER_RIG(rig, 64, 64);
    Still still(quadrants(64, 64));
    setCorners(still.props(), {0.5f, 0.5f, -0.5f, 0.5f, -0.5f, -0.5f, 0.5f, -0.5f});
    still.props().cornerDeform.highQuality = true;
    rig.draw(still);
    TEST_ASSERT(rig.shows(20, 20, kRed));
    TEST_ASSERT(rig.shows(44, 44, kWhite));
    TEST_ASSERT(rig.shows(12, 32, kBlack));

    GPUTextureFrameBuffer frame;
    TEST_ASSERT(gpuPicture(frame, 64, 64, [](int, int) { return kGreen; }));
    LayerProperties props = visibleProps();
    setCorners(props, {0.5f, 0.5f, -0.5f, 0.5f, -0.5f, -0.5f, 0.5f, -0.5f});
    props.cornerDeform.highQuality = true;
    TEST_ASSERT(rig.drawGpu(frame, props));
    TEST_ASSERT(rig.shows(32, 32, kGreen));
    TEST_ASSERT(rig.shows(12, 32, kBlack));
    return true;
}

UNIT_TEST(render_corners_warp_gpu_frames) {
    RENDER_RIG(rig, 64, 64);
    GPUTextureFrameBuffer frame;
    TEST_ASSERT(gpuPicture(frame, 64, 64, [](int, int) { return kGreen; }));
    LayerProperties props = visibleProps();
    setCorners(props, {0.5f, 0.5f, -0.5f, 0.5f, -0.5f, -0.5f, 0.5f, -0.5f});
    TEST_ASSERT(rig.drawGpu(frame, props));
    TEST_ASSERT(rig.shows(32, 32, kGreen));
    TEST_ASSERT(rig.shows(12, 32, kBlack));
    TEST_ASSERT(rig.shows(32, 52, kBlack));
    return true;
}

// A square picture on a 2:1 output occupies columns 32..96. Moving only its top right corner must leave the
// other three where they are.
UNIT_XFAIL(render_corner_offset_on_a_pillarboxed_layer_leaves_the_other_corners,
           "the homography is built on the fitted quad but applied to the unit quad: other corners move too") {
    RENDER_RIG(rig, 128, 64);
    Still still(solid(64, 64, kRed));
    setCorners(still.props(), {0, 0, 0, 0, -0.5f, -0.5f, 0, 0});
    rig.draw(still);
    TEST_ASSERT(rig.shows(34, 61, kRed));    // bottom left
    TEST_ASSERT(rig.shows(93, 61, kRed));    // bottom right
    TEST_ASSERT(rig.shows(34, 2, kRed));     // top left
    TEST_ASSERT(rig.shows(29, 61, kBlack));
    TEST_ASSERT(rig.shows(98, 61, kBlack));
    TEST_ASSERT(rig.shows(92, 3, kBlack));   // the moved corner has left
    return true;
}
