/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// display/*, output/* and ndi/discover (docs/osc-reference.md §4.8, §4.9). Light coverage: argument checks,
// the show lock and one success path, seen through a fake backend and the log.
#include "RouterRig.h"

using namespace videocomposer;
using namespace videocomposer::unit::router;

namespace {

void oneOutput(Rig& rig) {
    OutputInfo out;
    out.name = "HDMI-A-1";
    out.width = 1920;
    out.height = 1080;
    out.refreshRate = 60.0;
    out.connected = true;
    out.enabled = true;
    OutputMode mode;
    mode.width = 1280;
    mode.height = 720;
    mode.refreshRate = 59.94;
    mode.preferred = true;
    out.modes.push_back(mode);
    OutputInfo spare = out;
    spare.name = "DP-1";
    spare.connected = false;
    spare.enabled = false;
    rig.backend->outputs = {out, spare};
    rig.backend->regions = {OutputRegion::createDefault("HDMI-A-1", 1920, 1080)};
}

bool sendQuietly(Rig& rig, const std::string& path, const std::vector<std::string>& args = {}) {
    bool handled = false;
    captureLog([&] { handled = rig.send(path, args); });
    return handled;
}

}  // namespace

UNIT_TEST(router_display_list_and_modes_log_the_outputs) {
    Rig rig;
    oneOutput(rig);
    bool handled = false;
    std::string log = captureLog([&] { handled = rig.send("display/list"); });
    TEST_ASSERT(handled);
    TEST_ASSERT(occurrences(log, "HDMI-A-1") >= 1 && occurrences(log, "DP-1") >= 1);
    log = captureLog([&] { handled = rig.send("display/modes", {"HDMI-A-1"}); });
    TEST_ASSERT(handled);
    TEST_ASSERT(occurrences(log, "1280x720@59.94") == 1);
    TEST_ASSERT(!sendQuietly(rig, "display/modes", {"VGA-9"}));
    TEST_ASSERT(!sendQuietly(rig, "display/modes"));
    return true;
}

UNIT_TEST(router_display_mode_sets_an_available_mode_only) {
    Rig rig;
    oneOutput(rig);
    TEST_ASSERT(!sendQuietly(rig, "display/mode", {"HDMI-A-1", "1280"}));
    TEST_ASSERT(!sendQuietly(rig, "display/mode", {"VGA-9", "1280", "720"}));
    TEST_ASSERT(!sendQuietly(rig, "display/mode", {"HDMI-A-1", "800", "600"}));
    TEST_ASSERT(!sendQuietly(rig, "display/mode", {"HDMI-A-1", "1280", "720", "25"}));
    TEST_ASSERT(rig.backend->calls.empty());
    TEST_ASSERT(sendQuietly(rig, "display/mode", {"HDMI-A-1", "1280", "720", "60"}));
    TEST_ASSERT(rig.backend->calls.size() == 1 && rig.backend->calls[0] == "mode HDMI-A-1 1280 720 59.94");
    rig.backend->accept = false;
    TEST_ASSERT(!sendQuietly(rig, "display/mode", {"HDMI-A-1", "1280", "720"}));
    return true;
}

UNIT_TEST(router_display_settings_pass_their_arguments_to_the_backend) {
    Rig rig;
    TEST_ASSERT(sendQuietly(rig, "display/resolution_mode"));  // no argument logs the options
    TEST_ASSERT(rig.backend->calls.empty());
    TEST_ASSERT(sendQuietly(rig, "display/resolution_mode", {"720p"}));
    TEST_ASSERT(sendQuietly(rig, "display/region", {"HDMI-A-1", "10", "20"}));
    TEST_ASSERT(sendQuietly(rig, "display/region", {"HDMI-A-1", "10", "20", "640", "480"}));
    TEST_ASSERT(sendQuietly(rig, "display/blend", {"HDMI-A-1", "1", "2", "3", "4"}));
    TEST_ASSERT(sendQuietly(rig, "display/blend", {"HDMI-A-1", "1", "2", "3", "4", "1.8"}));
    TEST_ASSERT(sendQuietly(rig, "display/save", {"/tmp/vc-router-display.conf"}));
    TEST_ASSERT(sendQuietly(rig, "display/save"));
    TEST_ASSERT(sendQuietly(rig, "display/load", {"/tmp/vc-router-display.conf"}));
    TEST_ASSERT(sendQuietly(rig, "display/load"));
    const std::vector<std::string> expected = {
        "resolution 720p",
        "region HDMI-A-1 10 20 0 0",
        "region HDMI-A-1 10 20 640 480",
        "blend HDMI-A-1 1 2 3 4 2.2",  // gamma defaults to 2.2
        "blend HDMI-A-1 1 2 3 4 1.8",
        "save /tmp/vc-router-display.conf",
        "save ",
        "load /tmp/vc-router-display.conf",
        "load "};
    TEST_ASSERT(rig.backend->calls == expected);
    return true;
}

UNIT_TEST(router_display_backend_refusals_are_reported) {
    Rig rig;
    rig.backend->accept = false;
    TEST_ASSERT(!sendQuietly(rig, "display/resolution_mode", {"8k"}));
    TEST_ASSERT(!sendQuietly(rig, "display/region", {"VGA-9", "0", "0"}));
    TEST_ASSERT(!sendQuietly(rig, "display/blend", {"VGA-9", "0", "0", "0", "0"}));
    TEST_ASSERT(!sendQuietly(rig, "display/save"));
    TEST_ASSERT(!sendQuietly(rig, "display/load"));
    TEST_ASSERT(!sendQuietly(rig, "display/region", {"HDMI-A-1", "0"}));
    TEST_ASSERT(!sendQuietly(rig, "display/blend", {"HDMI-A-1", "0", "0", "0"}));
    return true;
}

UNIT_TEST(router_display_changes_are_refused_while_a_project_is_loaded) {
    Rig rig;
    oneOutput(rig);
    rig.lock();
    TEST_ASSERT(!sendQuietly(rig, "display/mode", {"HDMI-A-1", "1280", "720"}));
    TEST_ASSERT(!sendQuietly(rig, "display/resolution_mode", {"720p"}));
    TEST_ASSERT(!sendQuietly(rig, "display/region", {"HDMI-A-1", "0", "0"}));
    TEST_ASSERT(!sendQuietly(rig, "display/blend", {"HDMI-A-1", "0", "0", "0", "0"}));
    TEST_ASSERT(!sendQuietly(rig, "display/color", {"HDMI-A-1", "brightness", "0.5"}));
    TEST_ASSERT(!sendQuietly(rig, "display/load"));
    TEST_ASSERT(rig.backend->calls.empty());
    TEST_ASSERT(sendQuietly(rig, "display/save"));  // not locked
    rig.unlock();
    TEST_ASSERT(sendQuietly(rig, "display/load"));
    return true;
}

UNIT_TEST(router_display_assign_only_checks_the_layer) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    TEST_ASSERT(sendQuietly(rig, "display/assign", {"a", "HDMI-A-1"}));
    TEST_ASSERT(a->properties().x == 0 && a->properties().y == 0);
    TEST_ASSERT(!sendQuietly(rig, "display/assign", {"gone", "HDMI-A-1"}));
    TEST_ASSERT(!sendQuietly(rig, "display/assign", {"a"}));
    return true;
}

UNIT_TEST(router_output_capture_enable_disable_status) {
    Rig rig;
    for (const char* on : {"enable", "1", "on"}) {
        TEST_ASSERT(sendQuietly(rig, "output/capture", {on}));
        TEST_ASSERT(rig.backend->capture);
        TEST_ASSERT(sendQuietly(rig, "output/capture", {"disable"}));
        TEST_ASSERT(!rig.backend->capture);
    }
    for (const char* off : {"0", "off"}) {
        rig.backend->capture = true;
        TEST_ASSERT(sendQuietly(rig, "output/capture", {off}));
        TEST_ASSERT(!rig.backend->capture);
    }
    rig.backend->calls.clear();
    TEST_ASSERT(sendQuietly(rig, "output/capture", {"enable", "640", "360"}));
    TEST_ASSERT(rig.backend->calls.size() == 1 && rig.backend->calls[0] == "capture 1 640 360");
    std::string log = captureLog([&] { rig.send("output/capture", {"status"}); });
    TEST_ASSERT(occurrences(log, "ENABLED") == 1);
    TEST_ASSERT(!sendQuietly(rig, "output/capture", {"maybe"}));
    TEST_ASSERT(!sendQuietly(rig, "output/capture"));
    TEST_ASSERT(rig.backend->capture && rig.backend->calls.size() == 1);
    return true;
}

UNIT_TEST(router_output_list_logs_the_canvas_regions) {
    Rig rig;
    oneOutput(rig);
    bool handled = false;
    const std::string log = captureLog([&] { handled = rig.send("output/list"); });
    TEST_ASSERT(handled);
    TEST_ASSERT(occurrences(log, "region HDMI-A-1 0,0,1920,1080") == 1);
    return true;
}

UNIT_TEST(router_display_commands_without_a_backend_are_refused) {
    Rig rig(Rig::NoBackend);
    TEST_ASSERT(!sendQuietly(rig, "display/list"));
    TEST_ASSERT(!sendQuietly(rig, "display/modes", {"HDMI-A-1"}));
    TEST_ASSERT(!sendQuietly(rig, "display/mode", {"HDMI-A-1", "1280", "720"}));
    TEST_ASSERT(!sendQuietly(rig, "display/resolution_mode", {"720p"}));
    TEST_ASSERT(!sendQuietly(rig, "display/region", {"HDMI-A-1", "0", "0"}));
    TEST_ASSERT(!sendQuietly(rig, "display/blend", {"HDMI-A-1", "0", "0", "0", "0"}));
    TEST_ASSERT(!sendQuietly(rig, "display/color", {"dump"}));
    TEST_ASSERT(!sendQuietly(rig, "display/save"));
    TEST_ASSERT(!sendQuietly(rig, "display/load"));
    TEST_ASSERT(!sendQuietly(rig, "output/capture", {"status"}));
    TEST_ASSERT(!sendQuietly(rig, "output/list"));
    return true;
}

UNIT_TEST(router_ndi_discover_refuses_a_bad_ip_list) {
    Rig rig;
    bool handled = false;
    const std::string log = captureLog([&] { handled = rig.send("ndi/discover", {"3", "10.0.0.1,nonsense"}); });
    TEST_ASSERT(handled);  // answered in the log, nothing searched
    TEST_ASSERT(occurrences(log, "NDI discover: bad ips") == 1);
    TEST_ASSERT(occurrences(log, "started") == 0 && occurrences(log, "done") == 0);
    return true;
}

UNIT_TEST(router_ndi_discover_starts_a_search) {
#ifdef HAVE_NDI_SDK
    UNIT_SKIP("built with the NDI SDK: a real search would use the network");
#else
    bool handled = false;
    // the application joins the discovery thread when it is destroyed, inside the capture
    const std::string log = captureLog([&] {
        Rig rig;
        handled = rig.send("ndi/discover", {"1", "10.20.0.15"});
    });
    TEST_ASSERT(handled);
    TEST_ASSERT(occurrences(log, "NDI discover: done (0)") == 1);
    TEST_ASSERT(occurrences(log, "bad ips") == 0);
    return true;
#endif
}
