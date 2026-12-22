/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// display.conf as a generator writes it: global keys, [output:*] sections, per-output keys, defaults, reload.
// The syntax asserted here is the documented one (CLAUDE.md, "display.conf syntax as the VC parser reads it"; the
// engine's reader, cuems-engine tools/display_conf.py, mirrors it for enabled=).
#include "../UnitTest.h"
#include "ConfigTestSupport.h"
#include "display/DisplayConfigurationManager.h"

using namespace videocomposer;
using namespace videocomposer::unit::configtest;

namespace {

bool load(DisplayConfigurationManager& m, const std::string& text) {
    TempDir tmp;
    return tmp.ok() && m.loadFromFile(tmp.write("display.conf", text));
}

}  // namespace

UNIT_TEST(config_display_defaults_of_a_new_manager) {
    DisplayConfigurationManager m;
    const DisplayConfiguration& c = m.getConfiguration();
    TEST_ASSERT_EQ(c.name, std::string("default"));
    TEST_ASSERT(c.resolutionPolicy == ResolutionPolicy::HD_1080P);  // documented default: 1080p
    TEST_ASSERT(c.canvasLayout == CanvasLayout::AUTO_HORIZONTAL);
    TEST_ASSERT_EQ(c.canvasWidth, 0);  // 0 = auto-calculate
    TEST_ASSERT_EQ(c.canvasHeight, 0);
    TEST_ASSERT(c.outputs.empty());
    TEST_ASSERT(!m.wasResolutionPolicySpecified());
    TEST_ASSERT(m.lastLoadedText().empty());
    return true;
}

UNIT_TEST(config_display_loads_global_keys) {
    DisplayConfigurationManager m;
    TEST_ASSERT(load(m, "name=main hall\nresolution_policy=native\ncanvas_layout=grid\ncanvas_size=7680x2160\n"));
    TEST_ASSERT_EQ(m.getConfiguration().name, std::string("main hall"));
    TEST_ASSERT(m.getResolutionPolicy() == ResolutionPolicy::NATIVE);
    TEST_ASSERT(m.wasResolutionPolicySpecified());
    TEST_ASSERT(m.getCanvasLayout() == CanvasLayout::AUTO_GRID);
    TEST_ASSERT_EQ(m.getConfiguration().canvasWidth, 7680);
    TEST_ASSERT_EQ(m.getConfiguration().canvasHeight, 2160);
    return true;
}

UNIT_TEST(config_display_loads_each_canvas_layout) {
    const struct { const char* text; CanvasLayout layout; } rows[] = {
        {"horizontal", CanvasLayout::AUTO_HORIZONTAL},
        {"vertical", CanvasLayout::AUTO_VERTICAL},
        {"grid", CanvasLayout::AUTO_GRID},
        {"custom", CanvasLayout::CUSTOM},
    };
    for (const auto& row : rows) {
        DisplayConfigurationManager m;
        TEST_ASSERT(load(m, std::string("canvas_layout=") + row.text + "\n"));
        TEST_ASSERT(m.getCanvasLayout() == row.layout);
    }
    return true;
}

// The backend keeps the command line's policy unless the file says one itself
UNIT_TEST(config_display_reports_whether_the_file_set_a_policy) {
    DisplayConfigurationManager m;
    TEST_ASSERT(load(m, "resolution_policy=720p\n"));
    TEST_ASSERT(m.wasResolutionPolicySpecified());
    // the next file has no such line: the flag and the policy of the previous load must not survive
    TEST_ASSERT(load(m, "canvas_layout=custom\n"));
    TEST_ASSERT(!m.wasResolutionPolicySpecified());
    TEST_ASSERT(m.getResolutionPolicy() == ResolutionPolicy::HD_1080P);
    return true;
}

UNIT_TEST(config_display_loads_all_output_keys) {
    DisplayConfigurationManager m;
    TEST_ASSERT(load(m,
        "canvas_layout=custom\n"
        "[output:HDMI-A-1]\n"
        "resolution=3840x2160\n"
        "refresh=59.94\n"
        "canvas_region=1920,120,3840,2160\n"
        "blend=10,20.5,30,40,1.8\n"
        "enabled=true\n"));
    TEST_ASSERT_EQ(m.getConfiguration().outputs.size(), static_cast<std::size_t>(1));
    const OutputConfiguration* o = m.getOutputConfig("HDMI-A-1");
    TEST_ASSERT(o != nullptr);
    TEST_ASSERT_EQ(o->name, std::string("HDMI-A-1"));
    TEST_ASSERT_EQ(o->width, 3840);
    TEST_ASSERT_EQ(o->height, 2160);
    TEST_ASSERT_EQ(o->refreshRate, 59.94);
    TEST_ASSERT(!o->refreshInterlaced);
    TEST_ASSERT_EQ(o->canvasX, 1920);
    TEST_ASSERT_EQ(o->canvasY, 120);
    TEST_ASSERT_EQ(o->canvasWidth, 3840);
    TEST_ASSERT_EQ(o->canvasHeight, 2160);
    TEST_ASSERT_EQ(o->blend.left, 10.0f);
    TEST_ASSERT_EQ(o->blend.right, 20.5f);
    TEST_ASSERT_EQ(o->blend.top, 30.0f);
    TEST_ASSERT_EQ(o->blend.bottom, 40.0f);
    TEST_ASSERT_EQ(o->blend.gamma, 1.8f);
    TEST_ASSERT(o->enabled);
    return true;
}

UNIT_TEST(config_display_output_without_keys_keeps_defaults) {
    DisplayConfigurationManager m;
    TEST_ASSERT(load(m, "[output:DP-2]\n"));
    const OutputConfiguration* o = m.getOutputConfig("DP-2");
    TEST_ASSERT(o != nullptr);
    TEST_ASSERT_EQ(o->width, 0);  // 0 = use policy default
    TEST_ASSERT_EQ(o->height, 0);
    TEST_ASSERT_EQ(o->refreshRate, 0.0);
    TEST_ASSERT_EQ(o->canvasWidth, 0);  // 0 = same as physical
    TEST_ASSERT(!o->blend.hasBlending());
    TEST_ASSERT_EQ(o->blend.gamma, 2.2f);
    TEST_ASSERT(o->enabled);
    TEST_ASSERT(!o->hasColor());
    return true;
}

UNIT_TEST(config_display_blend_without_gamma_keeps_default_gamma) {
    DisplayConfigurationManager m;
    TEST_ASSERT(load(m, "[output:A]\nblend=100,200\n"));
    const OutputConfiguration* o = m.getOutputConfig("A");
    TEST_ASSERT(o != nullptr);
    TEST_ASSERT_EQ(o->blend.left, 100.0f);
    TEST_ASSERT_EQ(o->blend.right, 200.0f);
    TEST_ASSERT_EQ(o->blend.top, 0.0f);
    TEST_ASSERT_EQ(o->blend.bottom, 0.0f);
    TEST_ASSERT_EQ(o->blend.gamma, 2.2f);
    return true;
}

// Both readers: only "true" or "1" keep an output on, the last enabled= line wins, and a spaced key is another key
UNIT_TEST(config_display_enabled_follows_the_contract_shared_with_the_engine) {
    DisplayConfigurationManager m;
    TEST_ASSERT(load(m,
        "[output:T]\nenabled=true\n"
        "[output:ONE]\nenabled=1\n"
        "[output:F]\nenabled=false\n"
        "[output:ZERO]\nenabled=0\n"
        "[output:CAP]\nenabled=True\n"
        "[output:SPACED]\nenabled = false\n"
        "[output:LAST]\nenabled=false\nenabled=true\n"
        "[output:LASTOFF]\nenabled=true\nenabled=false\n"));
    const struct { const char* name; bool on; } rows[] = {
        {"T", true}, {"ONE", true}, {"F", false}, {"ZERO", false}, {"CAP", false}, {"SPACED", true},
        {"LAST", true}, {"LASTOFF", false},
    };
    for (const auto& row : rows) {
        const OutputConfiguration* o = m.getOutputConfig(row.name);
        TEST_ASSERT(o != nullptr);
        TEST_ASSERT_EQ(o->enabled, row.on);
    }
    return true;
}

UNIT_TEST(config_display_keys_start_at_column_0_and_comments_too) {
    DisplayConfigurationManager m;
    TEST_ASSERT(load(m,
        "# resolution_policy=720p\n"
        " resolution_policy=4k\n"
        "resolution_policy =native\n"
        "\n"
        "[output:A]\n"
        "#resolution=640x480\n"
        "  resolution=800x600\n"
        "resolution =1024x768\n"));
    TEST_ASSERT(!m.wasResolutionPolicySpecified());
    TEST_ASSERT(m.getResolutionPolicy() == ResolutionPolicy::HD_1080P);
    TEST_ASSERT_EQ(m.getOutputConfig("A")->width, 0);
    TEST_ASSERT_EQ(m.getOutputConfig("A")->height, 0);
    return true;
}

// "Global keys go before the first section: every key after a header belongs to that output"
UNIT_TEST(config_display_global_key_after_a_header_is_not_global) {
    DisplayConfigurationManager m;
    TEST_ASSERT(load(m,
        "[output:A]\nresolution_policy=4k\ncanvas_layout=custom\ncanvas_size=100x100\nname=stolen\n"));
    TEST_ASSERT(!m.wasResolutionPolicySpecified());
    TEST_ASSERT(m.getCanvasLayout() == CanvasLayout::AUTO_HORIZONTAL);
    TEST_ASSERT_EQ(m.getConfiguration().canvasWidth, 0);
    TEST_ASSERT_EQ(m.getConfiguration().name, std::string("default"));
    return true;
}

UNIT_TEST(config_display_repeated_section_merges_and_order_is_kept) {
    DisplayConfigurationManager m;
    TEST_ASSERT(load(m,
        "[output:B]\nresolution=1280x720\n"
        "[output:A]\nresolution=1920x1080\n"
        "[output:B]\ncanvas_region=5,6,7,8\n"));
    const auto& outputs = m.getConfiguration().outputs;
    TEST_ASSERT_EQ(outputs.size(), static_cast<std::size_t>(2));
    TEST_ASSERT_EQ(outputs[0].name, std::string("B"));
    TEST_ASSERT_EQ(outputs[1].name, std::string("A"));
    TEST_ASSERT_EQ(outputs[0].width, 1280);
    TEST_ASSERT_EQ(outputs[0].canvasHeight, 8);
    TEST_ASSERT_EQ(outputs[1].width, 1920);
    TEST_ASSERT_EQ(outputs[1].canvasHeight, 0);
    return true;
}

// The engine's reader documents it too: a header other than [output:*] does not close the section
UNIT_TEST(config_display_foreign_header_does_not_close_the_section) {
    DisplayConfigurationManager m;
    TEST_ASSERT(load(m, "[output:A]\n[extra]\nresolution=1280x720\n"));
    TEST_ASSERT_EQ(m.getConfiguration().outputs.size(), static_cast<std::size_t>(1));
    TEST_ASSERT_EQ(m.getOutputConfig("A")->width, 1280);
    return true;
}

UNIT_TEST(config_display_load_replaces_the_previous_configuration) {
    DisplayConfigurationManager m;
    const std::string first = "name=one\ncanvas_size=10x20\ncanvas_layout=custom\n[output:A]\nenabled=false\n";
    const std::string second = "[output:B]\n";
    TEST_ASSERT(load(m, first));
    TEST_ASSERT_EQ(m.lastLoadedText(), first);
    TEST_ASSERT(load(m, second));
    TEST_ASSERT_EQ(m.lastLoadedText(), second);
    TEST_ASSERT(m.getOutputConfig("A") == nullptr);
    TEST_ASSERT(m.getOutputConfig("B") != nullptr);
    TEST_ASSERT_EQ(m.getConfiguration().name, std::string("default"));
    TEST_ASSERT_EQ(m.getConfiguration().canvasWidth, 0);
    TEST_ASSERT(m.getCanvasLayout() == CanvasLayout::AUTO_HORIZONTAL);
    return true;
}

UNIT_TEST(config_display_empty_file_gives_the_defaults) {
    DisplayConfigurationManager m;
    m.setOutputEnabled("A", false);
    TEST_ASSERT(load(m, ""));
    TEST_ASSERT(m.getConfiguration().outputs.empty());
    TEST_ASSERT(m.getResolutionPolicy() == ResolutionPolicy::HD_1080P);
    return true;
}

UNIT_TEST(config_display_last_line_without_newline_is_read) {
    DisplayConfigurationManager m;
    TEST_ASSERT(load(m, "[output:A]\nresolution=1280x720"));
    TEST_ASSERT_EQ(m.getOutputConfig("A")->height, 720);
    return true;
}
