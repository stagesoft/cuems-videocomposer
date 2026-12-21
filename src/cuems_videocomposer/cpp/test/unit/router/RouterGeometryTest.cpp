/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// Layer position, scale, warping, crop, panorama and fit_output (docs/osc-reference.md §4.5).
#include "RouterRig.h"

using namespace videocomposer;
using namespace videocomposer::unit::router;

namespace {

bool cornersAre(const LayerProperties& p, const std::vector<double>& expected) {
    for (int i = 0; i < 8; ++i) {
        if (!close(p.cornerDeform.corners[i], expected[i])) return false;
    }
    return true;
}

OutputRegion region(const std::string& name, int x, int y, int w, int h) {
    return OutputRegion::createDefault(name, w, h, x, y);
}

// Two 1920x1080 outputs side by side; the right one is listed first on purpose
void twoOutputs(Rig& rig) {
    rig.backend->canvasWidth = 3840;
    rig.backend->canvasHeight = 1080;
    rig.backend->regions = {region("HDMI-A-2", 1920, 0, 1920, 1080), region("HDMI-A-1", 0, 0, 1920, 1080)};
}

}  // namespace

UNIT_TEST(router_position_truncates_fractions) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    TEST_ASSERT(rig.send("layer/a/position", {"100", "-50"}));
    TEST_ASSERT(a->properties().x == 100 && a->properties().y == -50);
    TEST_ASSERT(rig.send("layer/a/position", {"12.9", "-3.7"}));
    TEST_ASSERT(a->properties().x == 12 && a->properties().y == -3);
    TEST_ASSERT(!rig.send("layer/a/position", {"5"}));
    TEST_ASSERT(!rig.send("layer/a/position"));
    TEST_ASSERT(a->properties().x == 12 && a->properties().y == -3);
    return true;
}

UNIT_TEST(router_scale_and_rotation) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    TEST_ASSERT(rig.send("layer/a/scale", {"0.5", "0.25"}));
    TEST_ASSERT(close(a->properties().scaleX, 0.5) && close(a->properties().scaleY, 0.25));
    TEST_ASSERT(rig.send("layer/a/xscale", {"2"}));
    TEST_ASSERT(close(a->properties().scaleX, 2) && close(a->properties().scaleY, 0.25));
    TEST_ASSERT(rig.send("layer/a/yscale", {"3"}));
    TEST_ASSERT(close(a->properties().scaleX, 2) && close(a->properties().scaleY, 3));
    TEST_ASSERT(rig.send("layer/a/rotation", {"-90.5"}));
    TEST_ASSERT(close(a->properties().rotation, -90.5));
    TEST_ASSERT(!rig.send("layer/a/scale", {"1"}));
    TEST_ASSERT(!rig.send("layer/a/xscale"));
    TEST_ASSERT(!rig.send("layer/a/yscale"));
    TEST_ASSERT(!rig.send("layer/a/rotation"));
    TEST_ASSERT(close(a->properties().scaleX, 2) && close(a->properties().scaleY, 3));
    TEST_ASSERT(close(a->properties().rotation, -90.5));
    return true;
}

UNIT_TEST(router_corners_set_offsets_and_enable_warping) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    const std::vector<std::string> eight = {"0.1", "0.2", "0.3", "0.4", "0.5", "0.6", "0.7", "0.8"};
    TEST_ASSERT(rig.send("layer/a/corners", eight));
    TEST_ASSERT(a->properties().cornerDeform.enabled);
    TEST_ASSERT(cornersAre(a->properties(), {0.1, 0.2, 0.3, 0.4, 0.5, 0.6, 0.7, 0.8}));
    const std::vector<std::string> seven(eight.begin(), eight.begin() + 7);
    TEST_ASSERT(!rig.send("layer/a/corners", seven));
    TEST_ASSERT(cornersAre(a->properties(), {0.1, 0.2, 0.3, 0.4, 0.5, 0.6, 0.7, 0.8}));
    return true;
}

UNIT_TEST(router_single_corner_commands_change_their_own_pair) {
    Rig rig;
    for (int corner = 1; corner <= 4; ++corner) {
        const std::string id = "c" + std::to_string(corner);
        VideoLayer* layer = rig.addLayer(id);
        for (float& v : layer->properties().cornerDeform.corners) v = 0.0f;
        TEST_ASSERT(rig.send("layer/" + id + "/corner" + std::to_string(corner), {"-0.25", "0.5"}));
        std::vector<double> expected(8, 0.0);
        expected[2 * (corner - 1)] = -0.25;
        expected[2 * (corner - 1) + 1] = 0.5;
        TEST_ASSERT(cornersAre(layer->properties(), expected));
        TEST_ASSERT(layer->properties().cornerDeform.enabled);
        TEST_ASSERT(!rig.send("layer/" + id + "/corner" + std::to_string(corner), {"1"}));
        TEST_ASSERT(cornersAre(layer->properties(), expected));
    }
    return true;
}

UNIT_TEST(router_corner_deform_sets_offsets_without_enabling) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    TEST_ASSERT(rig.send("layer/a/corner_deform", {"1", "2", "3", "4", "5", "6", "7", "8"}));
    TEST_ASSERT(!a->properties().cornerDeform.enabled);
    TEST_ASSERT(cornersAre(a->properties(), {1, 2, 3, 4, 5, 6, 7, 8}));
    TEST_ASSERT(rig.send("layer/a/corner_deform_enable", {"1"}));
    TEST_ASSERT(a->properties().cornerDeform.enabled);
    TEST_ASSERT(rig.send("layer/a/corner_deform_enable", {"0"}));
    TEST_ASSERT(!a->properties().cornerDeform.enabled);
    TEST_ASSERT(rig.send("layer/a/corner_deform_hq", {"1"}));
    TEST_ASSERT(a->properties().cornerDeform.highQuality);
    TEST_ASSERT(rig.send("layer/a/corner_deform_hq", {"0"}));
    TEST_ASSERT(!a->properties().cornerDeform.highQuality);
    TEST_ASSERT(!rig.send("layer/a/corner_deform", {"1", "2"}));
    TEST_ASSERT(!rig.send("layer/a/corner_deform_enable"));
    TEST_ASSERT(!rig.send("layer/a/corner_deform_hq"));
    return true;
}

UNIT_TEST(router_crop_sets_toggles_and_disables) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    TEST_ASSERT(rig.send("layer/a/crop", {"10", "20", "300", "200"}));
    const auto& crop = a->properties().crop;
    TEST_ASSERT(crop.enabled && crop.x == 10 && crop.y == 20 && crop.width == 300 && crop.height == 200);
    TEST_ASSERT(rig.send("layer/a/crop"));  // no arguments toggles
    TEST_ASSERT(!crop.enabled);
    TEST_ASSERT(rig.send("layer/a/crop"));
    TEST_ASSERT(crop.enabled && crop.width == 300);
    TEST_ASSERT(rig.send("layer/a/crop/disable"));
    TEST_ASSERT(!crop.enabled);
    TEST_ASSERT(!rig.send("layer/a/crop", {"1", "2", "3"}));
    TEST_ASSERT(!crop.enabled && crop.x == 10);
    return true;
}

UNIT_TEST(router_panorama_toggles_or_takes_a_flag) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    TEST_ASSERT(rig.send("layer/a/panorama"));
    TEST_ASSERT(a->properties().panoramaMode);
    TEST_ASSERT(rig.send("layer/a/panorama"));
    TEST_ASSERT(!a->properties().panoramaMode);
    TEST_ASSERT(rig.send("layer/a/panorama", {"1"}));
    TEST_ASSERT(rig.send("layer/a/panorama", {"1"}));
    TEST_ASSERT(a->properties().panoramaMode);
    TEST_ASSERT(rig.send("layer/a/panorama", {"0"}));
    TEST_ASSERT(!a->properties().panoramaMode);
    return true;
}

UNIT_TEST(router_pan_moves_the_half_width_window_and_stays_inside) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    Rig::setInput(a, std::make_unique<FakeInput>(1920, 1080));
    TEST_ASSERT(rig.send("layer/a/pan", {"400"}));
    TEST_ASSERT(a->properties().panoramaMode);
    TEST_ASSERT(a->properties().panOffset == 400);
    TEST_ASSERT(rig.send("layer/a/pan", {"5000"}));
    TEST_ASSERT(a->properties().panOffset == 960);  // the window is 960 wide
    TEST_ASSERT(rig.send("layer/a/pan", {"-5"}));
    TEST_ASSERT(a->properties().panOffset == 0);
    TEST_ASSERT(!rig.send("layer/a/pan"));
    return true;
}

UNIT_XFAIL(router_pan_sent_before_the_load_completes_is_kept,
           "with no input yet the offset is clamped against width 0, so the pan is lost") {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    // §4.2: layer commands may be sent right after layer/load, before loading finishes
    TEST_ASSERT(rig.send("layer/a/pan", {"400"}));
    Rig::setInput(a, std::make_unique<FakeInput>(1920, 1080));
    TEST_ASSERT(a->properties().panOffset == 400);
    return true;
}

UNIT_TEST(router_fit_output_places_on_the_leftmost_output_filling_it) {
    Rig rig;
    twoOutputs(rig);
    VideoLayer* a = rig.addLayer("a");
    Rig::setInput(a, std::make_unique<FakeInput>(640, 360));
    bool handled = false;
    const std::string log = captureLog([&] { handled = rig.send("layer/a/fit_output"); });
    TEST_ASSERT(handled);
    TEST_ASSERT(a->hasOutputFit());
    TEST_ASSERT(a->properties().x == -960 && a->properties().y == 0);  // canvas pixels from the centre
    TEST_ASSERT(close(a->properties().scaleX, 1.0) && close(a->properties().scaleY, 1.0));
    TEST_ASSERT(occurrences(log, "fit_output: a -> HDMI-A-1 fill") == 1);
    return true;
}

UNIT_TEST(router_fit_output_takes_an_output_and_native_size) {
    Rig rig;
    twoOutputs(rig);
    VideoLayer* a = rig.addLayer("a");
    Rig::setInput(a, std::make_unique<FakeInput>(640, 360));
    bool handled = false;
    captureLog([&] { handled = rig.send("layer/a/fit_output", {"HDMI-A-2", "native"}); });
    TEST_ASSERT(handled);
    TEST_ASSERT(a->properties().x == 960 && a->properties().y == 0);
    TEST_ASSERT(close(a->properties().scaleX, 1.0 / 3.0) && close(a->properties().scaleY, 1.0 / 3.0));
    // the two words in either order, and "fill" given explicitly
    captureLog([&] { handled = rig.send("layer/a/fit_output", {"fill", "HDMI-A-1", "ignored"}); });
    TEST_ASSERT(handled);
    TEST_ASSERT(a->properties().x == -960 && close(a->properties().scaleX, 1.0));
    return true;
}

UNIT_TEST(router_fit_output_unknown_output_changes_nothing) {
    Rig rig;
    twoOutputs(rig);
    VideoLayer* a = rig.addLayer("a");
    bool handled = true;
    const std::string log = captureLog([&] { handled = rig.send("layer/a/fit_output", {"DP-9"}); });
    TEST_ASSERT(!handled);
    TEST_ASSERT(!a->hasOutputFit());
    TEST_ASSERT(a->properties().x == 0 && close(a->properties().scaleX, 1.0));
    TEST_ASSERT(occurrences(log, "unknown output 'DP-9' (have: HDMI-A-1, HDMI-A-2)") == 1);
    return true;
}

UNIT_TEST(router_fit_output_needs_a_canvas_and_an_enabled_output) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    bool handled = true;
    captureLog([&] { handled = rig.send("layer/a/fit_output"); });  // no canvas
    TEST_ASSERT(!handled);
    twoOutputs(rig);
    for (auto& r : rig.backend->regions) r.enabled = false;
    captureLog([&] { handled = rig.send("layer/a/fit_output"); });
    TEST_ASSERT(!handled);
    TEST_ASSERT(!a->hasOutputFit());
    Rig bare(Rig::NoBackend);
    bare.addLayer("a");
    captureLog([&] { handled = bare.send("layer/a/fit_output"); });
    TEST_ASSERT(!handled);
    return true;
}

UNIT_TEST(router_fit_output_before_the_load_is_redone_when_the_size_is_known) {
    Rig rig;
    twoOutputs(rig);
    VideoLayer* a = rig.addLayer("a");
    captureLog([&] { rig.send("layer/a/fit_output", {"HDMI-A-2", "native"}); });
    TEST_ASSERT(a->properties().x == 960);
    Rig::setInput(a, std::make_unique<FakeInput>(640, 360));
    captureLog([&] { a->update(); });
    TEST_ASSERT(close(a->properties().scaleX, 1.0 / 3.0));
    return true;
}

UNIT_TEST(router_position_or_scale_overrides_fit_output) {
    Rig rig;
    twoOutputs(rig);
    const std::vector<std::pair<std::string, std::vector<std::string>>> overrides = {
        {"position", {"5", "6"}}, {"scale", {"2", "2"}}, {"xscale", {"2"}}, {"yscale", {"2"}}};
    int n = 0;
    for (const auto& command : overrides) {
        const std::string id = "l" + std::to_string(n++);
        VideoLayer* layer = rig.addLayer(id);
        captureLog([&] { rig.send("layer/" + id + "/fit_output"); });
        TEST_ASSERT(layer->hasOutputFit());
        TEST_ASSERT(rig.send("layer/" + id + "/" + command.first, command.second));
        TEST_ASSERT(!layer->hasOutputFit());
        const int x = layer->properties().x;
        const float sx = layer->properties().scaleX;
        Rig::setInput(layer, std::make_unique<FakeInput>(640, 360));
        captureLog([&] { layer->update(); });
        TEST_ASSERT(layer->properties().x == x && close(layer->properties().scaleX, sx));
    }
    return true;
}
