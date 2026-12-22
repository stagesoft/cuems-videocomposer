/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// Layer and master colour (docs/osc-reference.md §4.6, §4.7): ranges, clamping, hue folding, reset.
#include "RouterRig.h"

using namespace videocomposer;
using namespace videocomposer::unit::router;

namespace {

struct Range {
    const char* name;
    double low, high, neutral, inside;
};
const Range kRanges[] = {{"brightness", -1.0, 1.0, 0.0, 0.25},
                         {"contrast", 0.0, 2.0, 1.0, 1.5},
                         {"saturation", 0.0, 2.0, 1.0, 0.5},
                         {"gamma", 0.1, 3.0, 1.0, 2.2}};

template <typename Adjust>
float& field(Adjust& adjust, const std::string& name) {
    if (name == "brightness") return adjust.brightness;
    if (name == "contrast") return adjust.contrast;
    if (name == "saturation") return adjust.saturation;
    if (name == "gamma") return adjust.gamma;
    return adjust.hue;
}

// The same rules for one layer ("layer/a/") and for the composite ("master/")
template <typename Adjust>
bool checkRanges(Rig& rig, const std::string& prefix, Adjust& adjust) {
    for (const Range& range : kRanges) {
        const std::string command = prefix + range.name;
        TEST_ASSERT(close(field(adjust, range.name), range.neutral));
        TEST_ASSERT(rig.send(command, {std::to_string(range.inside)}));
        TEST_ASSERT(close(field(adjust, range.name), range.inside));
        TEST_ASSERT(!rig.send(command));
        TEST_ASSERT(close(field(adjust, range.name), range.inside));
        TEST_ASSERT(rig.send(command, {"100"}));
        TEST_ASSERT(close(field(adjust, range.name), range.high));
        TEST_ASSERT(rig.send(command, {"-100"}));
        TEST_ASSERT(close(field(adjust, range.name), range.low));
    }
    return true;
}

template <typename Adjust>
bool checkHue(Rig& rig, const std::string& command, Adjust& adjust) {
    const std::pair<const char*, double> folds[] = {{"30", 30},    {"180", 180},  {"-180", -180}, {"190", -170},
                                                    {"-190", 170}, {"360", 0},    {"725", 5},     {"-540", -180}};
    for (const auto& fold : folds) {
        TEST_ASSERT(rig.send(command, {fold.first}));
        TEST_ASSERT(close(adjust.hue, fold.second));
    }
    TEST_ASSERT(rig.send(command, {"45"}));
    for (const char* bad : {"inf", "-inf", "nan", "warm", ""}) {
        bool handled = true;
        const std::string log = captureLog([&] { handled = rig.send(command, {bad}); });
        TEST_ASSERT(!handled);
        TEST_ASSERT(close(adjust.hue, 45));
        TEST_ASSERT(occurrences(log, "not a finite number") == 1);
    }
    TEST_ASSERT(!rig.send(command));
    TEST_ASSERT(close(adjust.hue, 45));
    return true;
}

template <typename Adjust>
bool isNeutral(Adjust& a) {
    return a.brightness == 0.0f && a.contrast == 1.0f && a.saturation == 1.0f && a.hue == 0.0f && a.gamma == 1.0f;
}

}  // namespace

UNIT_TEST(router_layer_colour_is_clamped_to_its_range) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    return checkRanges(rig, "layer/a/", a->properties().colorAdjust);
}

UNIT_TEST(router_layer_hue_is_folded_and_refuses_non_numbers) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    return checkHue(rig, "layer/a/hue", a->properties().colorAdjust);
}

UNIT_TEST(router_layer_colour_reset_restores_neutral_only) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    for (const char* name : {"brightness", "contrast", "saturation", "hue", "gamma"}) {
        rig.send(std::string("layer/a/") + name, {"0.5"});
    }
    rig.send("layer/a/opacity", {"0.5"});
    TEST_ASSERT(!isNeutral(a->properties().colorAdjust));
    TEST_ASSERT(rig.send("layer/a/color/reset"));
    TEST_ASSERT(isNeutral(a->properties().colorAdjust));
    TEST_ASSERT(close(a->properties().opacity, 0.5));
    return true;
}

UNIT_TEST(router_master_colour_is_clamped_to_the_layer_ranges) {
    Rig rig;
    return checkRanges(rig, "master/", rig.master().colorAdjust);
}

UNIT_TEST(router_master_hue_is_folded_and_refuses_non_numbers) {
    Rig rig;
    return checkHue(rig, "master/hue", rig.master().colorAdjust);
}

UNIT_TEST(router_master_colour_leaves_the_layers_alone) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    rig.send("master/brightness", {"0.5"});
    rig.send("master/hue", {"10"});
    TEST_ASSERT(isNeutral(a->properties().colorAdjust));
    rig.send("master/position", {"0.5", "0.5"});
    TEST_ASSERT(rig.send("master/color/reset"));
    TEST_ASSERT(isNeutral(rig.master().colorAdjust));
    TEST_ASSERT(close(rig.master().x, 0.5));  // colour only
    return true;
}
