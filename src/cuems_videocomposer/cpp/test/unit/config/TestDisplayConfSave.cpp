/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// display.conf written by the videocomposer: the text itself, the save-then-load round trip and the default path.
#include "../UnitTest.h"
#include "ConfigTestSupport.h"
#include "display/DisplayConfigurationManager.h"

using namespace videocomposer;
using namespace videocomposer::unit::configtest;

namespace {

bool sameOutput(const OutputConfiguration& a, const OutputConfiguration& b) {
    TEST_ASSERT_EQ(a.name, b.name);
    TEST_ASSERT_EQ(a.width, b.width);
    TEST_ASSERT_EQ(a.height, b.height);
    TEST_ASSERT_EQ(a.refreshRate, b.refreshRate);
    TEST_ASSERT_EQ(a.refreshInterlaced, b.refreshInterlaced);
    TEST_ASSERT_EQ(a.canvasX, b.canvasX);
    TEST_ASSERT_EQ(a.canvasY, b.canvasY);
    TEST_ASSERT_EQ(a.canvasWidth, b.canvasWidth);
    TEST_ASSERT_EQ(a.canvasHeight, b.canvasHeight);
    TEST_ASSERT_EQ(a.blend.left, b.blend.left);
    TEST_ASSERT_EQ(a.blend.right, b.blend.right);
    TEST_ASSERT_EQ(a.blend.top, b.blend.top);
    TEST_ASSERT_EQ(a.blend.bottom, b.blend.bottom);
    TEST_ASSERT_EQ(a.blend.gamma, b.blend.gamma);
    TEST_ASSERT_EQ(a.enabled, b.enabled);
    return true;
}

}  // namespace

UNIT_TEST(config_display_round_trip_keeps_every_saved_field) {
    DisplayConfiguration c;
    c.name = "two projectors";
    c.resolutionPolicy = ResolutionPolicy::NATIVE;
    c.canvasLayout = CanvasLayout::CUSTOM;
    c.canvasWidth = 3540;
    c.canvasHeight = 1080;

    OutputConfiguration left;
    left.name = "HDMI-A-1";
    left.width = 1920;
    left.height = 1080;
    left.refreshRate = 59.94;
    left.canvasWidth = 1920;
    left.canvasHeight = 1080;
    left.blend.right = 300.5f;
    left.blend.gamma = 1.8f;
    OutputConfiguration right = left;
    right.name = "DP-1";
    right.refreshRate = 50.0;
    right.refreshInterlaced = true;
    right.canvasX = 1620;
    right.canvasY = -8;
    right.blend = BlendEdges();
    right.blend.left = 300.5f;
    right.blend.top = 2.0f;
    right.blend.bottom = 3.0f;
    right.enabled = false;
    c.outputs = {left, right};

    TempDir tmp;
    TEST_ASSERT(tmp.ok());
    DisplayConfigurationManager saver;
    saver.setConfiguration(c);
    TEST_ASSERT(saver.saveToFile(tmp.path("display.conf")));

    DisplayConfigurationManager loader;
    TEST_ASSERT(loader.loadFromFile(tmp.path("display.conf")));
    const DisplayConfiguration& back = loader.getConfiguration();
    TEST_ASSERT_EQ(back.name, c.name);
    TEST_ASSERT(back.resolutionPolicy == c.resolutionPolicy);
    TEST_ASSERT(loader.wasResolutionPolicySpecified());
    TEST_ASSERT(back.canvasLayout == c.canvasLayout);
    TEST_ASSERT_EQ(back.canvasWidth, c.canvasWidth);
    TEST_ASSERT_EQ(back.canvasHeight, c.canvasHeight);
    TEST_ASSERT_EQ(back.outputs.size(), c.outputs.size());
    TEST_ASSERT(sameOutput(back.outputs[0], c.outputs[0]));
    TEST_ASSERT(sameOutput(back.outputs[1], c.outputs[1]));
    return true;
}

UNIT_TEST(config_display_round_trip_of_every_policy_and_layout) {
    TempDir tmp;
    TEST_ASSERT(tmp.ok());
    const ResolutionPolicy policies[] = {ResolutionPolicy::NATIVE, ResolutionPolicy::MAXIMUM,
                                         ResolutionPolicy::HD_1080P, ResolutionPolicy::HD_720P,
                                         ResolutionPolicy::UHD_4K, ResolutionPolicy::CUSTOM};
    const CanvasLayout layouts[] = {CanvasLayout::AUTO_HORIZONTAL, CanvasLayout::AUTO_VERTICAL,
                                    CanvasLayout::AUTO_GRID, CanvasLayout::CUSTOM};
    for (ResolutionPolicy policy : policies) {
        for (CanvasLayout layout : layouts) {
            DisplayConfigurationManager saver;
            saver.setResolutionPolicy(policy);
            saver.setCanvasLayout(layout);
            TEST_ASSERT(saver.saveToFile(tmp.path("p.conf")));
            DisplayConfigurationManager loader;
            TEST_ASSERT(loader.loadFromFile(tmp.path("p.conf")));
            TEST_ASSERT(loader.getResolutionPolicy() == policy);
            TEST_ASSERT(loader.getCanvasLayout() == layout);
        }
    }
    return true;
}

// Plain form (first column, key=value without spaces), and nothing for what was never asked
UNIT_TEST(config_display_saved_text_is_plain_and_omits_unset_values) {
    TempDir tmp;
    TEST_ASSERT(tmp.ok());
    DisplayConfigurationManager m;
    m.setOutputEnabled("A", true);
    TEST_ASSERT(m.saveToFile(tmp.path("display.conf")));
    const std::string saved = readAll(tmp.path("display.conf"));
    TEST_ASSERT(contains(saved, "\nresolution_policy=1080p\n"));
    TEST_ASSERT(contains(saved, "\ncanvas_layout=horizontal\n"));
    TEST_ASSERT(contains(saved, "\n[output:A]\n"));
    TEST_ASSERT(contains(saved, "\ncanvas_region=0,0,0,0\n"));
    TEST_ASSERT(contains(saved, "\nenabled=true\n"));
    TEST_ASSERT(!contains(saved, "canvas_size="));
    TEST_ASSERT(!contains(saved, "resolution="));
    TEST_ASSERT(!contains(saved, "refresh="));
    TEST_ASSERT(!contains(saved, "color_"));
    TEST_ASSERT(!contains(saved, " = "));
    TEST_ASSERT(!contains(saved, "\r"));
    // every global key precedes the first section
    TEST_ASSERT(saved.find("canvas_layout=") < saved.find("[output:"));
    TEST_ASSERT(saved.find("resolution_policy=") < saved.find("[output:"));
    return true;
}

UNIT_TEST(config_display_saved_refresh_marks_interlaced) {
    TempDir tmp;
    TEST_ASSERT(tmp.ok());
    DisplayConfigurationManager m;
    OutputConfiguration o;
    o.width = 1920;
    o.height = 1080;
    o.refreshRate = 60.0;
    o.refreshInterlaced = true;
    m.setOutputConfig("A", o);
    TEST_ASSERT(m.saveToFile(tmp.path("display.conf")));
    TEST_ASSERT(contains(readAll(tmp.path("display.conf")), "\nresolution=1920x1080\nrefresh=60i\n"));
    return true;
}

UNIT_TEST(config_display_save_into_a_missing_directory_fails) {
    TempDir tmp;
    TEST_ASSERT(tmp.ok());
    DisplayConfigurationManager m;
    TEST_ASSERT(!m.saveToFile(tmp.path("no/such/dir/display.conf")));
    TEST_ASSERT(!m.saveToFile(tmp.dir()));
    TEST_ASSERT(!m.saveToFile(""));
    return true;
}

UNIT_XFAIL(config_display_save_on_a_full_disk_fails,
           "saveToFile never checks the stream after writing: a failed write is reported as success") {
    if (::access("/dev/full", W_OK) != 0) UNIT_SKIP("no /dev/full");
    DisplayConfigurationManager m;
    m.setOutputEnabled("A", true);
    TEST_ASSERT(!m.saveToFile("/dev/full"));
    return true;
}

// docs/osc-reference.md: save and load default to $XDG_CONFIG_HOME or ~/.config, cuems-videocomposer/display.conf
UNIT_TEST(config_display_default_path_follows_xdg_then_home) {
    ScopedEnv home("HOME", "/home/somebody");
    {
        ScopedEnv xdg("XDG_CONFIG_HOME", "/srv/cfg");
        TEST_ASSERT_EQ(DisplayConfigurationManager::getDefaultConfigPath(),
                       std::string("/srv/cfg/cuems-videocomposer/display.conf"));
    }
    ScopedEnv noXdg("XDG_CONFIG_HOME", nullptr);
    TEST_ASSERT_EQ(DisplayConfigurationManager::getDefaultConfigPath(),
                   std::string("/home/somebody/.config/cuems-videocomposer/display.conf"));
    ScopedEnv noHome("HOME", nullptr);
    TEST_ASSERT_EQ(DisplayConfigurationManager::getDefaultConfigPath(), std::string("display.conf"));
    return true;
}

// XDG Base Directory specification: unset *or empty* means ~/.config
UNIT_XFAIL(config_display_empty_xdg_config_home_means_dot_config,
           "an empty XDG_CONFIG_HOME gives /cuems-videocomposer/display.conf, at the filesystem root") {
    ScopedEnv home("HOME", "/home/somebody");
    ScopedEnv xdg("XDG_CONFIG_HOME", "");
    TEST_ASSERT_EQ(DisplayConfigurationManager::getDefaultConfigPath(),
                   std::string("/home/somebody/.config/cuems-videocomposer/display.conf"));
    return true;
}

UNIT_XFAIL(config_display_default_save_creates_its_directory,
           "nothing creates cuems-videocomposer/: a default display/save fails until someone makes it by hand") {
    TempDir tmp;
    TEST_ASSERT(tmp.ok());
    ScopedEnv xdg("XDG_CONFIG_HOME", tmp.dir().c_str());
    DisplayConfigurationManager m;
    TEST_ASSERT(m.saveToFile(DisplayConfigurationManager::getDefaultConfigPath()));
    return true;
}
