/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// Addresses, layer ids, the text command interface and unknown commands (docs/osc-reference.md §2-§4).
#include "RouterRig.h"

using namespace videocomposer;
using namespace videocomposer::unit::router;

UNIT_TEST(router_cue_id_addresses_its_layer_only) {
    Rig rig;
    VideoLayer* a = rig.addLayer("2ac1fe93-aaaa_0");
    VideoLayer* b = rig.addLayer("77b0c1d2-bbbb_0");
    TEST_ASSERT(rig.send("layer/77b0c1d2-bbbb_0/opacity", {"0.25"}));
    TEST_ASSERT(close(b->properties().opacity, 0.25));
    TEST_ASSERT(close(a->properties().opacity, 1.0));
    return true;
}

UNIT_TEST(router_digit_id_addresses_the_internal_layer_number) {
    Rig rig;
    VideoLayer* a = rig.addLayer("cue-a");
    VideoLayer* b = rig.addLayer("cue-b");
    TEST_ASSERT(rig.send("layer/2/opacity", {"0.5"}));
    TEST_ASSERT(close(b->properties().opacity, 0.5));
    TEST_ASSERT(close(a->properties().opacity, 1.0));
    // a live cue id wins over the layer number
    VideoLayer* c = rig.addLayer("1");
    TEST_ASSERT(rig.send("layer/1/opacity", {"0.75"}));
    TEST_ASSERT(close(c->properties().opacity, 0.75));
    TEST_ASSERT(close(a->properties().opacity, 1.0));
    return true;
}

UNIT_TEST(router_unknown_cue_id_never_reaches_a_numbered_layer) {
    Rig rig;
    rig.addLayer("cue-a");
    VideoLayer* second = rig.addLayer("cue-b");
    bool handled = true;
    captureLog([&] { handled = rig.send("layer/2ac1fe93-gone/opacity", {"0"}); });
    TEST_ASSERT(!handled);
    TEST_ASSERT(close(second->properties().opacity, 1.0));
    // "A number of up to 9 digits": ten digits is a cue id, not a layer number
    captureLog([&] { handled = rig.send("layer/0000000002/opacity", {"0"}); });
    TEST_ASSERT(!handled);
    TEST_ASSERT(close(second->properties().opacity, 1.0));
    return true;
}

UNIT_TEST(router_unknown_layer_is_logged_on_1st_10th_and_100th_miss) {
    Rig rig;
    int handled = 0;
    const std::string log = captureLog([&] {
        for (int i = 0; i < 100; ++i) handled += rig.send("layer/gone-cue/visible", {"1"}) ? 1 : 0;
    });
    TEST_ASSERT(handled == 0);
    TEST_ASSERT(occurrences(log, "Layer not found") == 3);
    TEST_ASSERT(occurrences(log, "gone-cue") == 3);
    TEST_ASSERT(occurrences(log, "1 miss ") == 1);
    TEST_ASSERT(occurrences(log, "10 misses") == 1);
    TEST_ASSERT(occurrences(log, "100 misses") == 1);
    return true;
}

UNIT_TEST(router_unknown_layer_counters_are_bounded) {
    Rig rig;
    const std::string log = captureLog([&] {
        rig.send("layer/first-cue/play");
        for (int i = 0; i < 4096; ++i) rig.send("layer/other-" + std::to_string(i) + "/play");
        rig.send("layer/first-cue/play");  // its count was dropped with the table: a first miss again
    });
    TEST_ASSERT(occurrences(log, "first-cue") == 2);
    TEST_ASSERT(occurrences(log, "2 misses") == 0);
    return true;
}

UNIT_TEST(router_cmd_runs_a_command_given_as_text) {
    Rig rig;
    TEST_ASSERT(rig.send("cmd", {"osd/smpte 42"}));
    TEST_ASSERT(rig.osd->isModeEnabled(OSDManager::SMPTE));
    TEST_ASSERT(rig.osd->getSMPTEYPercent() == 42);
    // several arguments, repeated and trailing spaces
    VideoLayer* a = rig.addLayer("a");
    TEST_ASSERT(rig.send("cmd", {"layer/a/position  12   -7  "}));
    TEST_ASSERT(a->properties().x == 12);
    TEST_ASSERT(a->properties().y == -7);
    // no arguments at all
    TEST_ASSERT(rig.send("cmd", {"reset"}));
    TEST_ASSERT(rig.layers->getLayerCount() == 0);
    return true;
}

UNIT_TEST(router_cmd_without_text_or_with_unknown_text_does_nothing) {
    Rig rig;
    TEST_ASSERT(!rig.send("cmd"));
    TEST_ASSERT(!rig.send("cmd", {""}));
    TEST_ASSERT(!rig.send("cmd", {"no/such/command 1"}));
    TEST_ASSERT(rig.layers->getLayerCount() == 0);
    TEST_ASSERT(rig.osd->getMode() == OSDManager::BOX);
    return true;
}

UNIT_TEST(router_commands_without_a_handler_are_refused) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    // §4.12
    TEST_ASSERT(!rig.send("layer/a/remove"));
    TEST_ASSERT(!rig.send("midi/connect", {"x"}));
    TEST_ASSERT(!rig.send("midi/disconnect"));
    TEST_ASSERT(!rig.send("osd/timecode", {"10"}));
    TEST_ASSERT(!rig.send("check"));
    TEST_ASSERT(!rig.send("display/warp"));
    TEST_ASSERT(!rig.send("layer/a/no_such_thing", {"1"}));
    TEST_ASSERT(!rig.send("layer/no_such_thing", {"1"}));
    TEST_ASSERT(!rig.send(""));
    // wildcards are not supported
    bool handled = true;
    captureLog([&] { handled = rig.send("layer/*/opacity", {"0"}); });
    TEST_ASSERT(!handled);
    TEST_ASSERT(close(a->properties().opacity, 1.0));
    TEST_ASSERT(rig.layers->getLayerCount() == 1);
    return true;
}

UNIT_TEST(router_registered_commands_are_routed) {
    Rig rig;
    std::vector<std::string> seen;
    rig.router->registerAppCommand("unit/echo", [&](const std::vector<std::string>& args) {
        seen = args;
        return true;
    });
    VideoLayer* a = rig.addLayer("a");
    VideoLayer* target = nullptr;
    rig.router->registerLayerCommand("unit/echo", [&](VideoLayer* layer, const std::vector<std::string>&) {
        target = layer;
        return true;
    });
    TEST_ASSERT(rig.send("unit/echo", {"x", "y"}));
    TEST_ASSERT(seen.size() == 2 && seen[0] == "x" && seen[1] == "y");
    TEST_ASSERT(rig.send("layer/a/unit/echo"));
    TEST_ASSERT(target == a);
    return true;
}

UNIT_XFAIL(router_address_without_separator_is_not_a_command,
           "\"/videocomposerreset\" is run as \"reset\": the prefix is stripped without its slash") {
    Rig rig;
    rig.addLayer("a");
    captureLog([&] { rig.router->routeCommand("/videocomposerreset", {}); });
    TEST_ASSERT(rig.layers->getLayerCount() == 1);
    return true;
}

UNIT_TEST(router_without_application_refuses_what_needs_it) {
    LayerManager layers;
    layers.addLayerWithId("a", std::make_unique<VideoLayer>());
    RemoteCommandRouter router(nullptr, &layers);
    const std::vector<std::string> eight(8, "1");
    const char* commands[] = {
        "reset", "fps", "offset", "layer/load", "layer/load_shared", "layer/unload", "layer/a/file",
        "layer/a/fit_output", "osd/frame", "osd/smpte", "osd/text", "osd/box", "osd/font", "osd/pos",
        "art/timescale", "art/loop", "art/reverse", "art/pan", "ndi/discover",
        "master/opacity", "master/position", "master/scale", "master/xscale", "master/yscale", "master/rotation",
        "master/corners", "master/corner1", "master/corner2", "master/corner3", "master/corner4", "master/reset",
        "master/brightness", "master/contrast", "master/saturation", "master/hue", "master/gamma",
        "master/color/reset"};
    for (const char* command : commands) {
        if (router.routeCommand(std::string("/videocomposer/") + command, eight)) {
            std::cerr << "handled without an application: " << command << "\n";
            return false;
        }
    }
    // art/timescale with a single argument takes the other handler
    TEST_ASSERT(!router.routeCommand("/videocomposer/art/timescale", {"2"}));
    TEST_ASSERT(router.routeCommand("/videocomposer/quit", {}));
    TEST_ASSERT(layers.getLayerCount() == 1);
    return true;
}

UNIT_TEST(router_without_layer_manager_refuses_layer_list_commands) {
    VideoComposerApplication app;
    RemoteCommandRouter router(&app, nullptr);
    TEST_ASSERT(!router.routeCommand("/videocomposer/seek", {"1"}));
    TEST_ASSERT(!router.routeCommand("/videocomposer/layer/remove", {"1"}));
    TEST_ASSERT(!router.routeCommand("/videocomposer/layer/duplicate", {"1"}));
    TEST_ASSERT(!router.routeCommand("/videocomposer/layer/reorder", {"1", "top"}));
    TEST_ASSERT(!router.routeCommand("/videocomposer/layer/list", {}));
    TEST_ASSERT(!router.routeCommand("/videocomposer/art/timescale", {"2"}));
    TEST_ASSERT(!router.routeCommand("/videocomposer/art/timescale", {"2", "3"}));
    TEST_ASSERT(!router.routeCommand("/videocomposer/art/loop", {"1"}));
    TEST_ASSERT(!router.routeCommand("/videocomposer/art/reverse", {}));
    TEST_ASSERT(!router.routeCommand("/videocomposer/art/pan", {"1"}));
    return true;
}
