/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// The display configuration manager's setters, change listeners and resolution policies.
#include "../UnitTest.h"
#include "ConfigTestSupport.h"
#include "display/DisplayConfigurationManager.h"

using namespace videocomposer;

UNIT_TEST(config_display_policy_strings_accept_names_and_aliases) {
    const struct { const char* text; ResolutionPolicy policy; const char* canonical; } rows[] = {
        {"native", ResolutionPolicy::NATIVE, "native"},   {"NATIVE", ResolutionPolicy::NATIVE, "native"},
        {"maximum", ResolutionPolicy::MAXIMUM, "maximum"}, {"max", ResolutionPolicy::MAXIMUM, "maximum"},
        {"highest", ResolutionPolicy::MAXIMUM, "maximum"}, {"1080p", ResolutionPolicy::HD_1080P, "1080p"},
        {"1080", ResolutionPolicy::HD_1080P, "1080p"},     {"FHD", ResolutionPolicy::HD_1080P, "1080p"},
        {"720p", ResolutionPolicy::HD_720P, "720p"},       {"720", ResolutionPolicy::HD_720P, "720p"},
        {"hd", ResolutionPolicy::HD_720P, "720p"},         {"4K", ResolutionPolicy::UHD_4K, "4k"},
        {"uhd", ResolutionPolicy::UHD_4K, "4k"},           {"2160p", ResolutionPolicy::UHD_4K, "4k"},
        {"Custom", ResolutionPolicy::CUSTOM, "custom"},
    };
    for (const auto& row : rows) {
        DisplayConfigurationManager m;
        // start from another value, so that a no-op cannot pass
        m.setResolutionPolicy(row.policy == ResolutionPolicy::NATIVE ? ResolutionPolicy::MAXIMUM
                                                                     : ResolutionPolicy::NATIVE);
        TEST_ASSERT(m.setResolutionPolicyFromString(row.text));
        TEST_ASSERT(m.getResolutionPolicy() == row.policy);
        TEST_ASSERT_EQ(m.getResolutionPolicyString(), std::string(row.canonical));
    }
    return true;
}

UNIT_TEST(config_display_policy_strings_refuse_the_rest) {
    DisplayConfigurationManager m;
    m.setResolutionPolicy(ResolutionPolicy::UHD_4K);
    for (const char* bad : {"", "8k", "1080i", " 1080p", "1080p ", "native\r"}) {
        TEST_ASSERT(!m.setResolutionPolicyFromString(bad));
        TEST_ASSERT(m.getResolutionPolicy() == ResolutionPolicy::UHD_4K);
    }
    TEST_ASSERT_EQ(std::string(resolutionPolicyToString(static_cast<ResolutionPolicy>(99))), std::string("unknown"));
    TEST_ASSERT_EQ(std::string(canvasLayoutToString(static_cast<CanvasLayout>(99))), std::string("unknown"));
    return true;
}

UNIT_TEST(config_display_target_resolution_of_each_policy) {
    const struct { ResolutionPolicy policy; int w, h; bool highest; } rows[] = {
        {ResolutionPolicy::NATIVE, 0, 0, false},       {ResolutionPolicy::MAXIMUM, 0, 0, true},
        {ResolutionPolicy::HD_1080P, 1920, 1080, false}, {ResolutionPolicy::HD_720P, 1280, 720, false},
        {ResolutionPolicy::UHD_4K, 3840, 2160, false}, {ResolutionPolicy::CUSTOM, 0, 0, false},
    };
    for (const auto& row : rows) {
        int w = -1, h = -1;
        bool highest = !row.highest;
        DisplayConfigurationManager::getResolutionForPolicy(row.policy, w, h, highest);
        TEST_ASSERT_EQ(w, row.w);
        TEST_ASSERT_EQ(h, row.h);
        TEST_ASSERT_EQ(highest, row.highest);
    }
    return true;
}

UNIT_TEST(config_display_listeners_hear_changes_only) {
    DisplayConfigurationManager m;
    int calls = 0;
    ResolutionPolicy seen = ResolutionPolicy::CUSTOM;
    m.addChangeListener([&](const DisplayConfiguration& c) {
        ++calls;
        seen = c.resolutionPolicy;
    });
    m.setResolutionPolicy(ResolutionPolicy::HD_1080P);  // already so
    m.setCanvasLayout(CanvasLayout::AUTO_HORIZONTAL);   // already so
    TEST_ASSERT_EQ(calls, 0);
    m.setResolutionPolicy(ResolutionPolicy::NATIVE);
    TEST_ASSERT_EQ(calls, 1);
    TEST_ASSERT(seen == ResolutionPolicy::NATIVE);
    m.setCanvasLayout(CanvasLayout::CUSTOM);
    TEST_ASSERT_EQ(calls, 2);
    m.setCanvasSize(10, 20);
    m.setConfiguration(DisplayConfiguration());
    m.setOutputConfig("A", OutputConfiguration());
    m.setOutputResolution("A", 1, 2);
    m.setOutputCanvasRegion("A", 1, 2, 3, 4);
    m.setOutputBlend("A", BlendEdges());
    m.setOutputEnabled("A", false);
    TEST_ASSERT_EQ(calls, 9);
    return true;
}

UNIT_TEST(config_display_listener_removal_is_by_id) {
    DisplayConfigurationManager m;
    int first = 0, second = 0;
    const int a = m.addChangeListener([&](const DisplayConfiguration&) { ++first; });
    const int b = m.addChangeListener([&](const DisplayConfiguration&) { ++second; });
    TEST_ASSERT_NE(a, b);
    m.removeChangeListener(a);
    m.removeChangeListener(12345);  // unknown id: nothing happens
    m.setCanvasSize(1, 1);
    TEST_ASSERT_EQ(first, 0);
    TEST_ASSERT_EQ(second, 1);
    return true;
}

UNIT_TEST(config_display_a_load_notifies_with_the_loaded_configuration) {
    unit::configtest::TempDir tmp;
    TEST_ASSERT(tmp.ok());
    DisplayConfigurationManager m;
    std::size_t outputsSeen = 0;
    m.addChangeListener([&](const DisplayConfiguration& c) { outputsSeen = c.outputs.size(); });
    TEST_ASSERT(m.loadFromFile(tmp.write("display.conf", "[output:A]\n[output:B]\n")));
    TEST_ASSERT_EQ(outputsSeen, static_cast<std::size_t>(2));
    return true;
}

UNIT_TEST(config_display_output_setters_create_then_update) {
    DisplayConfigurationManager m;
    const DisplayConfigurationManager& view = m;
    TEST_ASSERT(view.getOutputConfig("A") == nullptr);
    m.setOutputResolution("A", 1280, 720, 50.0);
    m.setOutputCanvasRegion("A", 1, 2, 3, 4);
    m.setOutputEnabled("A", false);
    TEST_ASSERT_EQ(m.getConfiguration().outputs.size(), static_cast<std::size_t>(1));
    const OutputConfiguration* o = view.getOutputConfig("A");
    TEST_ASSERT(o != nullptr);
    TEST_ASSERT_EQ(o->width, 1280);
    TEST_ASSERT_EQ(o->height, 720);
    TEST_ASSERT_EQ(o->refreshRate, 50.0);
    TEST_ASSERT_EQ(o->canvasX, 1);
    TEST_ASSERT_EQ(o->canvasY, 2);
    TEST_ASSERT_EQ(o->canvasWidth, 3);
    TEST_ASSERT_EQ(o->canvasHeight, 4);
    TEST_ASSERT(!o->enabled);

    OutputConfiguration replacement;
    replacement.name = "someone else";  // the key wins over the struct's name
    replacement.width = 640;
    m.setOutputConfig("A", replacement);
    TEST_ASSERT_EQ(m.getConfiguration().outputs.size(), static_cast<std::size_t>(1));
    TEST_ASSERT_EQ(view.getOutputConfig("A")->name, std::string("A"));
    TEST_ASSERT_EQ(view.getOutputConfig("A")->width, 640);
    TEST_ASSERT(view.getOutputConfig("A")->enabled);
    TEST_ASSERT(view.getOutputConfig("someone else") == nullptr);
    return true;
}

UNIT_TEST(config_display_reset_clears_everything_loaded) {
    unit::configtest::TempDir tmp;
    TEST_ASSERT(tmp.ok());
    DisplayConfigurationManager m;
    TEST_ASSERT(m.loadFromFile(tmp.write("display.conf",
        "name=x\nresolution_policy=4k\ncanvas_layout=custom\ncanvas_size=5x6\n[output:A]\ncolor_gamma=abc\n")));
    TEST_ASSERT_EQ(m.lastLoadReport().colorErrors, 1);
    m.resetToDefaults();
    TEST_ASSERT_EQ(m.getConfiguration().name, std::string("default"));
    TEST_ASSERT(m.getResolutionPolicy() == ResolutionPolicy::HD_1080P);
    TEST_ASSERT(m.getCanvasLayout() == CanvasLayout::AUTO_HORIZONTAL);
    TEST_ASSERT_EQ(m.getConfiguration().canvasWidth, 0);
    TEST_ASSERT(m.getConfiguration().outputs.empty());
    TEST_ASSERT(!m.wasResolutionPolicySpecified());
    TEST_ASSERT(m.lastLoadedText().empty());
    TEST_ASSERT_EQ(m.lastLoadReport().colorErrors, 0);
    TEST_ASSERT(m.lastLoadReport().colorWithoutCanvasRegion.empty());
    return true;
}

UNIT_TEST(config_display_set_configuration_stamps_it) {
    DisplayConfiguration c;
    c.name = "set";
    c.createdAt = "2001-02-03T04:05:06";
    DisplayConfigurationManager m;
    m.setConfiguration(c);
    TEST_ASSERT_EQ(m.getConfiguration().name, std::string("set"));
    TEST_ASSERT_EQ(m.getConfiguration().createdAt, std::string("2001-02-03T04:05:06"));  // kept
    TEST_ASSERT_NE(m.getConfiguration().modifiedAt, c.createdAt);
    TEST_ASSERT_EQ(m.getConfiguration().modifiedAt.size(), static_cast<std::size_t>(19));  // YYYY-MM-DDTHH:MM:SS
    TEST_ASSERT_EQ(m.getConfiguration().modifiedAt[10], 'T');
    c.createdAt.clear();
    m.setConfiguration(c);
    TEST_ASSERT_EQ(m.getConfiguration().createdAt, m.getConfiguration().modifiedAt);
    return true;
}
