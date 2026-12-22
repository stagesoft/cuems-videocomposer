/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// ConfigurationManager: built-in defaults, typed values and the ~/.videocomposerrc file.
#include "../UnitTest.h"
#include "ConfigTestSupport.h"
#include "config/ConfigurationManager.h"

using namespace videocomposer;
using namespace videocomposer::unit::configtest;

UNIT_TEST(config_app_defaults) {
    ConfigurationManager c;
    TEST_ASSERT_EQ(c.getInt("osc_port"), 7000);
    TEST_ASSERT_EQ(c.getString("resolution_mode"), std::string("1080p"));
    TEST_ASSERT_EQ(c.getString("hardware_decoder"), std::string("auto"));
    TEST_ASSERT_EQ(c.getString("midi_port"), std::string("-1"));  // autodetect
    TEST_ASSERT_EQ(c.getDouble("fps", 9.0), 0.0);                 // the file's own rate
    TEST_ASSERT_EQ(c.getDouble("delay", 9.0), -1.0);
    TEST_ASSERT_EQ(c.getInt("offset", 9), 0);
    for (const char* off : {"remote_en", "mq_en", "want_quiet", "want_verbose", "midi_clkadj", "start_fullscreen",
                            "start_ontop", "want_noindex", "no_splash"}) {
        TEST_ASSERT(!c.getBool(off, true));
    }
    TEST_ASSERT(c.getBool("want_letterbox", false));
    TEST_ASSERT(c.getMovieFile().empty());
    TEST_ASSERT(c.getArguments().empty());
    TEST_ASSERT(c.unrecognizedOptions().empty());
    TEST_ASSERT(!c.isResolutionExplicit());
    return true;
}

UNIT_TEST(config_app_typed_values) {
    ConfigurationManager c;
    for (const char* yes : {"1", "true", "yes", "on"}) {
        c.setString("k", yes);
        TEST_ASSERT(c.getBool("k", false));
    }
    for (const char* no : {"0", "false", "no", "off", "", "2"}) {
        c.setString("k", no);
        TEST_ASSERT(!c.getBool("k", true));
    }
    c.setBool("k", true);
    TEST_ASSERT_EQ(c.getString("k"), std::string("1"));
    c.setBool("k", false);
    TEST_ASSERT_EQ(c.getString("k"), std::string("0"));
    c.setInt("k", -42);
    TEST_ASSERT_EQ(c.getInt("k"), -42);
    c.setDouble("k", 29.97);
    TEST_ASSERT_EQ(c.getDouble("k"), 29.97);
    c.setString("k", "not a number");
    TEST_ASSERT_EQ(c.getInt("k", 5), 0);
    TEST_ASSERT_EQ(c.getDouble("k", 5.0), 0.0);
    TEST_ASSERT_EQ(c.getDouble("absent", 5.5), 5.5);
    TEST_ASSERT(c.getBool("absent", true));
    TEST_ASSERT_EQ(c.getString("absent"), std::string(""));
    return true;
}

UNIT_TEST(config_app_file_is_read_with_trimming_and_comments) {
    TempDir tmp;
    TEST_ASSERT(tmp.ok());
    const std::string in = tmp.write("rc",
        "# osc_port=1\n"
        "\n"
        "  osc_port \t=  9000\t \n"
        "expression=a=b\n"
        "empty=\n"
        "blank=   \n"
        "no separator here\n"
        "midi_port=20:0\n"
        "midi_port=21:0\n");
    ConfigurationManager c;
    TEST_ASSERT(c.loadFromFile(in));
    TEST_ASSERT_EQ(c.getString("osc_port"), std::string("9000"));
    TEST_ASSERT_EQ(c.getString("expression"), std::string("a=b"));
    TEST_ASSERT_EQ(c.getString("empty", "x"), std::string(""));
    TEST_ASSERT_EQ(c.getString("blank", "x"), std::string(""));
    TEST_ASSERT_EQ(c.getString("midi_port"), std::string("21:0"));  // the last one wins
    TEST_ASSERT_EQ(c.getString("no separator here", "absent"), std::string("absent"));
    TEST_ASSERT_EQ(c.getString("# osc_port", "absent"), std::string("absent"));
    TEST_ASSERT_EQ(c.getString("resolution_mode"), std::string("1080p"));  // unmentioned keys keep their default
    return true;
}

UNIT_XFAIL(config_app_file_with_crlf_lines_is_read,
           "only spaces and tabs are trimmed: a CRLF file keeps '\\r' in every value, so booleans read false") {
    TempDir tmp;
    TEST_ASSERT(tmp.ok());
    ConfigurationManager c;
    TEST_ASSERT(c.loadFromFile(tmp.write("rc", "want_verbose=true\r\nhardware_decoder=software\r\n")));
    TEST_ASSERT_EQ(c.getString("hardware_decoder"), std::string("software"));
    TEST_ASSERT(c.getBool("want_verbose", false));
    return true;
}

UNIT_TEST(config_app_missing_file_fails_and_keeps_the_values) {
    TempDir tmp;
    TEST_ASSERT(tmp.ok());
    ConfigurationManager c;
    c.setInt("osc_port", 8123);
    TEST_ASSERT(!c.loadFromFile(tmp.path("absent")));
    TEST_ASSERT_EQ(c.getInt("osc_port"), 8123);
    return true;
}

UNIT_TEST(config_app_save_then_load_round_trip) {
    TempDir tmp;
    TEST_ASSERT(tmp.ok());
    ConfigurationManager saver;
    saver.setInt("osc_port", 7100);
    saver.setBool("want_letterbox", false);
    saver.setDouble("fps", 23.976);
    saver.setString("vc_profile", "quiet room");
    TEST_ASSERT(saver.saveToFile(tmp.path("rc")));
    TEST_ASSERT(readAll(tmp.path("rc")).compare(0, 1, "#") == 0);  // a header comment the reader skips

    ConfigurationManager loader;
    TEST_ASSERT(loader.loadFromFile(tmp.path("rc")));
    TEST_ASSERT_EQ(loader.getInt("osc_port"), 7100);
    TEST_ASSERT(!loader.getBool("want_letterbox", true));
    TEST_ASSERT_EQ(loader.getDouble("fps"), 23.976);
    TEST_ASSERT_EQ(loader.getString("vc_profile"), std::string("quiet room"));
    TEST_ASSERT_EQ(loader.getString("hardware_decoder"), std::string("auto"));
    return true;
}

UNIT_TEST(config_app_save_into_a_missing_directory_fails) {
    TempDir tmp;
    TEST_ASSERT(tmp.ok());
    ConfigurationManager c;
    TEST_ASSERT(!c.saveToFile(tmp.path("no/such/rc")));
    TEST_ASSERT(!c.saveToFile(""));
    return true;
}

UNIT_XFAIL(config_app_save_on_a_full_disk_fails,
           "saveToFile never checks the stream after writing: a failed write is reported as success") {
    if (::access("/dev/full", W_OK) != 0) UNIT_SKIP("no /dev/full");
    ConfigurationManager c;
    TEST_ASSERT(!c.saveToFile("/dev/full"));
    return true;
}

UNIT_TEST(config_app_rc_path_is_in_home) {
    {
        ScopedEnv home("HOME", "/home/somebody");
        TEST_ASSERT_EQ(ConfigurationManager().getConfigFilePath(), std::string("/home/somebody/.videocomposerrc"));
    }
    ScopedEnv noHome("HOME", nullptr);
    TEST_ASSERT_EQ(ConfigurationManager().getConfigFilePath(), std::string(".videocomposerrc"));
    return true;
}
