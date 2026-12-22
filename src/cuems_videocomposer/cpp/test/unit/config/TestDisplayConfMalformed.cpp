/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// display.conf with bad input: a generated or hand-edited file must never stop the videocomposer or make it lose
// the rest of the file.
#include "../UnitTest.h"
#include "ConfigTestSupport.h"
#include "display/DisplayConfigurationManager.h"

using namespace videocomposer;
using namespace videocomposer::unit::configtest;

namespace {

// true if the file loads and the lines after the bad one still apply
bool survivesRefresh(const std::string& value) {
    TempDir tmp;
    TEST_ASSERT(tmp.ok());
    const std::string in = tmp.write("display.conf",
        "[output:A]\nrefresh=" + value + "\ncanvas_region=0,0,1920,1080\n[output:B]\nresolution=1280x720\n");
    DisplayConfigurationManager m;
    try {
        TEST_ASSERT(m.loadFromFile(in));
    } catch (const std::exception& e) {
        std::cerr << "loadFromFile threw on refresh=" << value << ": " << e.what() << "\n";
        return false;
    }
    TEST_ASSERT_EQ(m.getOutputConfig("A")->refreshRate, 0.0);  // no rate asked for
    TEST_ASSERT_EQ(m.getOutputConfig("A")->canvasWidth, 1920);
    TEST_ASSERT(m.getOutputConfig("B") != nullptr);
    TEST_ASSERT_EQ(m.getOutputConfig("B")->width, 1280);
    return true;
}

}  // namespace

UNIT_TEST(config_display_missing_file_fails_and_keeps_the_configuration) {
    TempDir tmp;
    TEST_ASSERT(tmp.ok());
    DisplayConfigurationManager m;
    m.setResolutionPolicy(ResolutionPolicy::UHD_4K);
    m.setOutputResolution("A", 800, 600);
    TEST_ASSERT(!m.loadFromFile(tmp.path("absent.conf")));
    TEST_ASSERT(m.getResolutionPolicy() == ResolutionPolicy::UHD_4K);
    TEST_ASSERT_EQ(m.getOutputConfig("A")->width, 800);
    return true;
}

UNIT_TEST(config_display_bad_global_values_keep_the_defaults) {
    TempDir tmp;
    TEST_ASSERT(tmp.ok());
    const std::string in = tmp.write("display.conf",
        "resolution_policy=8k\ncanvas_layout=diagonal\ncanvas_size=wide\nno_equals_sign\n=orphan value\n"
        "unknown_key=1\n[output:A]\nresolution=1280x720\n");
    DisplayConfigurationManager m;
    TEST_ASSERT(m.loadFromFile(in));
    TEST_ASSERT(!m.wasResolutionPolicySpecified());
    TEST_ASSERT(m.getResolutionPolicy() == ResolutionPolicy::HD_1080P);
    TEST_ASSERT(m.getCanvasLayout() == CanvasLayout::AUTO_HORIZONTAL);
    TEST_ASSERT_EQ(m.getConfiguration().canvasWidth, 0);
    TEST_ASSERT_EQ(m.getConfiguration().canvasHeight, 0);
    TEST_ASSERT_EQ(m.getOutputConfig("A")->width, 1280);  // the rest of the file applies
    return true;
}

// No inline comments: the value is everything after '='
UNIT_TEST(config_display_inline_comment_makes_an_unknown_policy) {
    TempDir tmp;
    TEST_ASSERT(tmp.ok());
    DisplayConfigurationManager m;
    TEST_ASSERT(m.loadFromFile(tmp.write("display.conf", "resolution_policy=native  # x\n")));
    TEST_ASSERT(!m.wasResolutionPolicySpecified());
    TEST_ASSERT(m.getResolutionPolicy() == ResolutionPolicy::HD_1080P);
    return true;
}

UNIT_TEST(config_display_unparsable_numbers_keep_the_defaults) {
    TempDir tmp;
    TEST_ASSERT(tmp.ok());
    DisplayConfigurationManager m;
    TEST_ASSERT(m.loadFromFile(tmp.write("display.conf",
        "[output:A]\nresolution=fullhd\ncanvas_region=left\nblend=soft\n")));
    const OutputConfiguration* o = m.getOutputConfig("A");
    TEST_ASSERT(o != nullptr);
    TEST_ASSERT_EQ(o->width, 0);
    TEST_ASSERT_EQ(o->height, 0);
    TEST_ASSERT_EQ(o->canvasX, 0);
    TEST_ASSERT_EQ(o->canvasWidth, 0);
    TEST_ASSERT(!o->blend.hasBlending());
    TEST_ASSERT_EQ(o->blend.gamma, 2.2f);
    return true;
}

UNIT_XFAIL(config_display_non_numeric_refresh_is_ignored,
           "refresh= goes through std::stod with no catch: the load throws and the videocomposer stops at start") {
    return survivesRefresh("auto");
}

UNIT_XFAIL(config_display_empty_refresh_is_ignored,
           "an empty refresh= throws std::invalid_argument out of loadFromFile") {
    return survivesRefresh("");
}

UNIT_XFAIL(config_display_overflowing_refresh_is_ignored,
           "refresh=1e999 throws std::out_of_range out of loadFromFile") {
    return survivesRefresh("1e999");
}

UNIT_XFAIL(config_display_loading_a_directory_fails,
           "a directory opens as a file: loadFromFile returns true and throws away the current configuration") {
    TempDir tmp;
    TEST_ASSERT(tmp.ok());
    DisplayConfigurationManager m;
    m.setOutputResolution("A", 800, 600);
    TEST_ASSERT(!m.loadFromFile(tmp.dir()));
    TEST_ASSERT(m.getOutputConfig("A") != nullptr);
    return true;
}
