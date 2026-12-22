/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// From connected outputs to canvas regions, under each canvas_layout.
#include "../UnitTest.h"
#include "ConfigTestSupport.h"
#include "display/DisplayConfigurationManager.h"

using namespace videocomposer;

namespace {

OutputInfo info(const char* name, int w, int h, bool enabled = true) {
    OutputInfo o;
    o.name = name;
    o.width = w;
    o.height = h;
    o.connected = true;
    o.enabled = enabled;
    return o;
}

// Three outputs of different sizes, so that a wrong axis or a wrong size shows
std::vector<OutputInfo> three() { return {info("A", 1920, 1080), info("B", 1280, 720), info("C", 1024, 768)}; }

bool is(const OutputRegion& r, const char* name, int x, int y, int w, int h) {
    if (r.name == name && r.canvasX == x && r.canvasY == y && r.canvasWidth == w && r.canvasHeight == h) return true;
    std::cerr << "region " << r.name << " " << r.canvasX << "," << r.canvasY << "," << r.canvasWidth << ","
              << r.canvasHeight << " expected " << name << " " << x << "," << y << "," << w << "," << h << "\n";
    return false;
}

}  // namespace

UNIT_TEST(config_display_regions_horizontal_layout) {
    DisplayConfigurationManager m;
    const auto r = m.generateOutputRegions(three());
    TEST_ASSERT_EQ(r.size(), static_cast<std::size_t>(3));
    TEST_ASSERT(is(r[0], "A", 0, 0, 1920, 1080));
    TEST_ASSERT(is(r[1], "B", 1920, 0, 1280, 720));
    TEST_ASSERT(is(r[2], "C", 3200, 0, 1024, 768));
    for (const auto& region : r) TEST_ASSERT(region.isOneToOne());
    return true;
}

UNIT_TEST(config_display_regions_vertical_layout) {
    DisplayConfigurationManager m;
    m.setCanvasLayout(CanvasLayout::AUTO_VERTICAL);
    const auto r = m.generateOutputRegions(three());
    TEST_ASSERT_EQ(r.size(), static_cast<std::size_t>(3));
    TEST_ASSERT(is(r[0], "A", 0, 0, 1920, 1080));
    TEST_ASSERT(is(r[1], "B", 0, 1080, 1280, 720));
    TEST_ASSERT(is(r[2], "C", 0, 1800, 1024, 768));
    return true;
}

// Two columns; a new row starts below the tallest output of the previous one
UNIT_TEST(config_display_regions_grid_layout) {
    DisplayConfigurationManager m;
    m.setCanvasLayout(CanvasLayout::AUTO_GRID);
    auto outputs = std::vector<OutputInfo>{info("A", 1280, 720), info("B", 1920, 1080), info("C", 1024, 768),
                                           info("D", 800, 600), info("E", 640, 480)};
    const auto r = m.generateOutputRegions(outputs);
    TEST_ASSERT_EQ(r.size(), static_cast<std::size_t>(5));
    TEST_ASSERT(is(r[0], "A", 0, 0, 1280, 720));
    TEST_ASSERT(is(r[1], "B", 1280, 0, 1920, 1080));
    TEST_ASSERT(is(r[2], "C", 0, 1080, 1024, 768));
    TEST_ASSERT(is(r[3], "D", 1024, 1080, 800, 600));
    TEST_ASSERT(is(r[4], "E", 0, 1848, 640, 480));
    return true;
}

// Neither a disabled connector nor an output the operator turned off takes room on the canvas
UNIT_TEST(config_display_regions_skip_disabled_outputs_and_close_the_gap) {
    DisplayConfigurationManager m;
    m.setOutputEnabled("B", false);
    const auto r = m.generateOutputRegions(
        {info("A", 1920, 1080), info("B", 1280, 720), info("X", 1920, 1080, false), info("C", 1024, 768)});
    TEST_ASSERT_EQ(r.size(), static_cast<std::size_t>(2));
    TEST_ASSERT(is(r[0], "A", 0, 0, 1920, 1080));
    TEST_ASSERT(is(r[1], "C", 1920, 0, 1024, 768));
    return true;
}

UNIT_TEST(config_display_regions_of_no_output_are_none) {
    DisplayConfigurationManager m;
    TEST_ASSERT(m.generateOutputRegions({}).empty());
    return true;
}

UNIT_TEST(config_display_regions_custom_layout_uses_the_file) {
    DisplayConfigurationManager m;
    m.setCanvasLayout(CanvasLayout::CUSTOM);
    m.setOutputCanvasRegion("A", 100, 50, 960, 540);
    BlendEdges blend;
    blend.right = 120.0f;
    blend.gamma = 1.6f;
    m.setOutputBlend("A", blend);
    m.setOutputCanvasRegion("B", 1060, 50, 0, -1);  // no usable size: the output's own
    const auto r = m.generateOutputRegions(three());
    TEST_ASSERT_EQ(r.size(), static_cast<std::size_t>(3));
    TEST_ASSERT(is(r[0], "A", 100, 50, 960, 540));
    TEST_ASSERT_EQ(r[0].physicalWidth, 1920);  // the mode is not the region
    TEST_ASSERT_EQ(r[0].physicalHeight, 1080);
    TEST_ASSERT_EQ(r[0].blend.right, 120.0f);
    TEST_ASSERT_EQ(r[0].blend.gamma, 1.6f);
    TEST_ASSERT(is(r[1], "B", 1060, 50, 1280, 720));
    TEST_ASSERT(!r[1].hasBlending());
    TEST_ASSERT(is(r[2], "C", 0, 0, 1024, 768));  // not in the file
    return true;
}

// blend= and canvas_region reach a region only under canvas_layout=custom
UNIT_TEST(config_display_regions_auto_layout_ignores_region_and_blend) {
    DisplayConfigurationManager m;
    m.setOutputCanvasRegion("A", 100, 50, 960, 540);
    BlendEdges blend;
    blend.left = 64.0f;
    m.setOutputBlend("A", blend);
    const auto r = m.generateOutputRegions({info("A", 1920, 1080)});
    TEST_ASSERT_EQ(r.size(), static_cast<std::size_t>(1));
    TEST_ASSERT(is(r[0], "A", 0, 0, 1920, 1080));
    TEST_ASSERT(!r[0].hasBlending());
    return true;
}
