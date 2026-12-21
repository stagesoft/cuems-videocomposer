/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// The command line, as listed by --help, README.md and docs/user-guide.md. --display-backend is covered by
// TestDisplayBackend.cpp; the guard flags are in TestCommandLineGuards.cpp.
#include "../UnitTest.h"
#include "ConfigTestSupport.h"
#include "config/ConfigurationManager.h"

using namespace videocomposer;
using namespace videocomposer::unit::configtest;

namespace {

int parse(ConfigurationManager& c, std::vector<std::string> args) {
    args.insert(args.begin(), "cuems-videocomposer");
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(&a[0]);
    argv.push_back(nullptr);
    return c.parseCommandLine(static_cast<int>(args.size()), argv.data());
}

}  // namespace

UNIT_TEST(config_cli_boolean_flags_long_and_short) {
    const struct { const char* flag; const char* key; } rows[] = {
        {"--remote", "remote_en"},           {"-R", "remote_en"},
        {"--mq", "mq_en"},                   {"-Q", "mq_en"},
        {"--quiet", "want_quiet"},           {"-q", "want_quiet"},
        {"--verbose", "want_verbose"},       {"-v", "want_verbose"},
        {"--midi-clkadj", "midi_clkadj"},    {"--midi-clk", "midi_clkadj"},
        {"--fullscreen", "start_fullscreen"}, {"-s", "start_fullscreen"},
        {"--ontop", "start_ontop"},          {"-a", "start_ontop"},
        {"--noindex", "want_noindex"},       {"-n", "want_noindex"},
        {"--no-splash", "no_splash"},        {"--nosplash", "no_splash"},
    };
    for (const auto& row : rows) {
        ConfigurationManager c;
        TEST_ASSERT_EQ(parse(c, {row.flag}), 0);
        TEST_ASSERT(c.getBool(row.key, false));
        TEST_ASSERT(c.unrecognizedOptions().empty());
        TEST_ASSERT(c.getMovieFile().empty());
    }
    return true;
}

UNIT_TEST(config_cli_options_with_a_value) {
    ConfigurationManager c;
    TEST_ASSERT_EQ(parse(c, {"--osc", "9100", "--fps", "23.976", "--offset", "-25", "--midi", "-1",
                             "--output-latency-ms", "40", "--hw-decode", "VAAPI", "show.mov"}), 0);
    TEST_ASSERT_EQ(c.getInt("osc_port"), 9100);
    TEST_ASSERT_EQ(c.getDouble("fps"), 23.976);
    TEST_ASSERT_EQ(c.getInt("offset"), -25);
    TEST_ASSERT_EQ(c.getString("midi_port"), std::string("-1"));
    TEST_ASSERT_EQ(c.getInt("output_latency_ms"), 40);
    TEST_ASSERT_EQ(c.getString("hardware_decoder"), std::string("vaapi"));
    TEST_ASSERT_EQ(c.getMovieFile(), std::string("show.mov"));  // no value was mistaken for the file
    TEST_ASSERT(c.unrecognizedOptions().empty());
    return true;
}

UNIT_TEST(config_cli_short_forms_and_aliases) {
    ConfigurationManager c;
    TEST_ASSERT_EQ(parse(c, {"-O", "9200", "-f", "50", "-o", "12", "-m", "24:0", "--hw", "cuda"}), 0);
    TEST_ASSERT_EQ(c.getInt("osc_port"), 9200);
    TEST_ASSERT_EQ(c.getDouble("fps"), 50.0);
    TEST_ASSERT_EQ(c.getInt("offset"), 12);
    TEST_ASSERT_EQ(c.getString("midi_port"), std::string("24:0"));
    TEST_ASSERT_EQ(c.getString("hardware_decoder"), std::string("cuda"));
    for (const char* alias : {"--hw-decoder", "--decode"}) {
        ConfigurationManager d;
        TEST_ASSERT_EQ(parse(d, {alias, "Software"}), 0);
        TEST_ASSERT_EQ(d.getString("hardware_decoder"), std::string("software"));
    }
    return true;
}

UNIT_TEST(config_cli_resolution_is_lowercased_and_marked_explicit) {
    for (const char* flag : {"--resolution", "--res", "-r"}) {
        ConfigurationManager c;
        TEST_ASSERT_EQ(parse(c, {flag, "NATIVE"}), 0);
        TEST_ASSERT_EQ(c.getString("resolution_mode"), std::string("native"));
        TEST_ASSERT(c.isResolutionExplicit());
    }
    return true;
}

// Without its value an option changes nothing; in particular the resolution does not count as chosen
UNIT_TEST(config_cli_value_option_at_the_end_changes_nothing) {
    ConfigurationManager c;
    c.setString("midi_port", "kept");
    TEST_ASSERT_EQ(parse(c, {"--midi"}), 0);
    TEST_ASSERT_EQ(c.getString("midi_port"), std::string("kept"));
    TEST_ASSERT_EQ(parse(c, {"--resolution"}), 0);
    TEST_ASSERT(!c.isResolutionExplicit());
    TEST_ASSERT_EQ(c.getString("resolution_mode"), std::string("1080p"));
    c.setDouble("fps", 25.0);
    c.setInt("offset", 3);
    TEST_ASSERT_EQ(parse(c, {"--fps"}), 0);
    TEST_ASSERT_EQ(parse(c, {"--offset"}), 0);
    TEST_ASSERT_EQ(c.getDouble("fps"), 25.0);
    TEST_ASSERT_EQ(c.getInt("offset"), 3);
    TEST_ASSERT_EQ(parse(c, {"--hw-decode"}), 0);
    TEST_ASSERT_EQ(c.getString("hardware_decoder"), std::string("auto"));
    TEST_ASSERT_EQ(parse(c, {"--output-latency-ms"}), 0);
    TEST_ASSERT_EQ(c.getInt("output_latency_ms", -1), -1);
    TEST_ASSERT(c.unrecognizedOptions().empty());
    TEST_ASSERT(c.getMovieFile().empty());
    return true;
}

UNIT_TEST(config_cli_osc_without_a_port_is_the_default_port) {
    ConfigurationManager c;
    c.setInt("osc_port", 1234);
    TEST_ASSERT_EQ(parse(c, {"--osc"}), 0);
    TEST_ASSERT_EQ(c.getInt("osc_port"), 7000);
    return true;
}

UNIT_XFAIL(config_cli_osc_without_a_port_leaves_the_next_option,
           "--osc takes the next word even if it is an option: --osc --verbose sets port 0 and loses --verbose") {
    ConfigurationManager c;
    TEST_ASSERT_EQ(parse(c, {"--osc", "--verbose"}), 0);
    TEST_ASSERT(c.getBool("want_verbose", false));
    TEST_ASSERT_EQ(c.getInt("osc_port"), 7000);
    return true;
}

UNIT_TEST(config_cli_ndi_discovery_with_and_without_timeout) {
    ConfigurationManager c;
    TEST_ASSERT_EQ(parse(c, {"--discover-ndi", "7"}), 0);
    TEST_ASSERT(c.getBool("discover_ndi", false));
    TEST_ASSERT_EQ(c.getInt("ndi_discovery_timeout", -1), 7);
    ConfigurationManager d;
    TEST_ASSERT_EQ(parse(d, {"--list-ndi", "--verbose"}), 0);
    TEST_ASSERT(d.getBool("discover_ndi", false));
    TEST_ASSERT_EQ(d.getInt("ndi_discovery_timeout", -1), -1);
    TEST_ASSERT(d.getBool("want_verbose", false));
    return true;
}

UNIT_TEST(config_cli_first_bare_word_is_the_movie_and_unknown_flags_are_named) {
    ConfigurationManager c;
    TEST_ASSERT_EQ(parse(c, {"--hang-gaurd=off", "a.mov", "-z", "b.mov", "--osc=9000"}), 0);
    TEST_ASSERT_EQ(c.getMovieFile(), std::string("a.mov"));
    const std::vector<std::string> unknown = {"--hang-gaurd=off", "-z", "--osc=9000"};
    TEST_ASSERT(c.unrecognizedOptions() == unknown);
    TEST_ASSERT_EQ(c.getInt("osc_port"), 7000);
    const std::vector<std::string> all = {"--hang-gaurd=off", "a.mov", "-z", "b.mov", "--osc=9000"};
    TEST_ASSERT(c.getArguments() == all);
    return true;
}

UNIT_TEST(config_cli_a_second_parse_forgets_the_earlier_words) {
    ConfigurationManager c;
    TEST_ASSERT_EQ(parse(c, {"a.mov", "-v"}), 0);
    TEST_ASSERT_EQ(parse(c, {"b.mov"}), 0);
    TEST_ASSERT_EQ(c.getMovieFile(), std::string("b.mov"));
    TEST_ASSERT_EQ(c.getArguments().size(), static_cast<std::size_t>(1));
    return true;
}

// The application reads the file first and then the command line: the command line wins
UNIT_TEST(config_cli_overrides_the_file) {
    TempDir tmp;
    TEST_ASSERT(tmp.ok());
    ConfigurationManager c;
    TEST_ASSERT(c.loadFromFile(tmp.write("rc", "osc_port=8000\nresolution_mode=720p\nwant_verbose=yes\n")));
    TEST_ASSERT_EQ(parse(c, {"--osc", "9000"}), 0);
    TEST_ASSERT_EQ(c.getInt("osc_port"), 9000);
    TEST_ASSERT_EQ(c.getString("resolution_mode"), std::string("720p"));
    TEST_ASSERT(c.getBool("want_verbose", false));
    TEST_ASSERT(!c.isResolutionExplicit());  // a file's value is not the command line's
    return true;
}

UNIT_TEST(config_cli_help_prints_the_options_and_asks_to_exit) {
    for (const char* flag : {"--help", "-h"}) {
        ConfigurationManager c;
        int rc = -1;
        const std::string out = captureStdout([&] { rc = parse(c, {flag, "--verbose"}); });
        TEST_ASSERT_EQ(rc, 1);
        TEST_ASSERT(!c.getBool("want_verbose", true));  // nothing after it is applied
        TEST_ASSERT(contains(out, "Usage: cuems-videocomposer [OPTIONS] [VIDEO_FILE]"));
        // the options README.md lists
        for (const char* option : {"--help", "--version", "--osc", "--resolution", "--fullscreen", "--midi",
                                   "--fps", "--offset", "--verbose", "--quiet", "--hw-decode", "--no-splash",
                                   "--display-backend"}) {
            TEST_ASSERT(contains(out, option));
        }
    }
    return true;
}

// The number is the CMake project's; it is not compared here, only that one is printed
UNIT_TEST(config_cli_version_prints_and_asks_to_exit) {
    for (const char* flag : {"--version", "-V"}) {
        ConfigurationManager c;
        int rc = -1;
        const std::string out = captureStdout([&] { rc = parse(c, {flag}); });
        TEST_ASSERT_EQ(rc, 1);
        TEST_ASSERT(contains(out, "cuems-videocomposer version "));
        TEST_ASSERT(contains(out, "GNU General Public License"));
        TEST_ASSERT(!contains(out, "Usage:"));
    }
    return true;
}
