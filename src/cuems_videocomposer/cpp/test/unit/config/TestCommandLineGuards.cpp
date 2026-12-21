/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// --hang-guard, --saturation-monitor and --vc-profile: the operator flags of OPERATOR_FLAGS. Their documented rule
// (ConfigurationManager.cpp) is that a mistake stops the start with a message (result 2) and is never guessed.
#include "../UnitTest.h"
#include "ConfigTestSupport.h"
#include "config/ConfigurationManager.h"

using namespace videocomposer;
using namespace videocomposer::unit::configtest;

namespace {

struct Parsed {
    int rc;
    std::string error;
};

Parsed parse(ConfigurationManager& c, std::vector<std::string> args) {
    args.insert(args.begin(), "cuems-videocomposer");
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(&a[0]);
    argv.push_back(nullptr);
    CerrCapture capture;
    const int rc = c.parseCommandLine(static_cast<int>(args.size()), argv.data());
    return {rc, capture.text()};
}

}  // namespace

UNIT_TEST(config_cli_hang_guard_on_and_off_spellings) {
    const struct { std::vector<std::string> args; bool on; } rows[] = {
        {{"--hang-guard=on"}, true},    {{"--hang-guard=1"}, true},   {{"--hang-guard=TRUE"}, true},
        {{"--hang-guard"}, true},       {{"--hang-guard", "On"}, true}, {{"--hang-guard=off"}, false},
        {{"--hang-guard=0"}, false},    {{"--hang-guard=False"}, false}, {{"--hang-guard", "off"}, false},
    };
    for (const auto& row : rows) {
        ConfigurationManager c;
        const Parsed p = parse(c, row.args);
        TEST_ASSERT_EQ(p.rc, 0);
        TEST_ASSERT(p.error.empty());
        TEST_ASSERT_EQ(c.getBool("hang_guard_on", !row.on), row.on);
        TEST_ASSERT_EQ(c.getBool("hang_guard_off", row.on), !row.on);
        TEST_ASSERT(c.getMovieFile().empty());
    }
    return true;
}

UNIT_TEST(config_cli_hang_guard_is_neither_without_the_flag) {
    ConfigurationManager c;
    TEST_ASSERT_EQ(parse(c, {"--verbose"}).rc, 0);
    TEST_ASSERT(!c.getBool("hang_guard_on", false));
    TEST_ASSERT(!c.getBool("hang_guard_off", false));
    return true;
}

UNIT_TEST(config_cli_hang_guard_bad_value_stops_the_start) {
    ConfigurationManager c;
    const Parsed p = parse(c, {"--hang-guard=ofr"});
    TEST_ASSERT_EQ(p.rc, 2);
    TEST_ASSERT(contains(p.error, "--hang-guard=ofr is not a valid value"));
    TEST_ASSERT(!c.getBool("hang_guard_on", false));
    TEST_ASSERT(!c.getBool("hang_guard_off", false));
    return true;
}

UNIT_TEST(config_cli_saturation_monitor_on_and_off) {
    ConfigurationManager c;
    TEST_ASSERT_EQ(parse(c, {"--saturation-monitor=OFF"}).rc, 0);
    TEST_ASSERT(c.getBool("saturation_monitor_off", false));
    for (const char* on : {"--saturation-monitor=on", "--saturation-monitor"}) {
        c.setBool("saturation_monitor_off", true);
        TEST_ASSERT_EQ(parse(c, {on}).rc, 0);
        TEST_ASSERT(!c.getBool("saturation_monitor_off", true));
    }
    for (const char* off : {"0", "false"}) {
        ConfigurationManager d;
        TEST_ASSERT_EQ(parse(d, {"--saturation-monitor", off}).rc, 0);
        TEST_ASSERT(d.getBool("saturation_monitor_off", false));
    }
    const Parsed p = parse(c, {"--saturation-monitor=maybe"});
    TEST_ASSERT_EQ(p.rc, 2);
    TEST_ASSERT(contains(p.error, "--saturation-monitor=maybe is not a valid value"));
    return true;
}

UNIT_TEST(config_cli_vc_profile_needs_a_name) {
    for (const std::vector<std::string>& args :
         {std::vector<std::string>{"--vc-profile=HD"}, std::vector<std::string>{"--vc-profile", "HD"}}) {
        ConfigurationManager c;
        TEST_ASSERT_EQ(parse(c, args).rc, 0);
        TEST_ASSERT_EQ(c.getString("vc_profile"), std::string("hd"));  // stored lowercase
        TEST_ASSERT(c.getMovieFile().empty());
    }
    for (const std::vector<std::string>& args :
         {std::vector<std::string>{"--vc-profile"}, std::vector<std::string>{"--vc-profile="},
          std::vector<std::string>{"--vc-profile", "--verbose"}}) {
        ConfigurationManager c;
        const Parsed p = parse(c, args);
        TEST_ASSERT_EQ(p.rc, 2);
        TEST_ASSERT(contains(p.error, "--vc-profile needs a profile name"));
    }
    return true;
}

// Close enough to match the prefix, not close enough to mean anything
UNIT_TEST(config_cli_guard_flag_lookalike_is_refused) {
    ConfigurationManager c;
    const Parsed p = parse(c, {"--hang-guardian=off"});
    TEST_ASSERT_EQ(p.rc, 2);
    TEST_ASSERT(contains(p.error, "unrecognized option '--hang-guardian'"));
    TEST_ASSERT(!c.getBool("hang_guard_off", false));
    return true;
}
