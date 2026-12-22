/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// Composite transforms, resets and the application commands (docs/osc-reference.md §4.1, §4.7).
#include "RouterRig.h"

using namespace videocomposer;
using namespace videocomposer::unit::router;

UNIT_TEST(router_master_opacity_is_clamped) {
    Rig rig;
    TEST_ASSERT(rig.send("master/opacity", {"0.4"}));
    TEST_ASSERT(close(rig.master().opacity, 0.4));
    TEST_ASSERT(rig.send("master/opacity", {"9"}));
    TEST_ASSERT(close(rig.master().opacity, 1.0));
    TEST_ASSERT(rig.send("master/opacity", {"-9"}));
    TEST_ASSERT(close(rig.master().opacity, 0.0));
    TEST_ASSERT(!rig.send("master/opacity"));
    TEST_ASSERT(close(rig.master().opacity, 0.0));
    return true;
}

UNIT_TEST(router_master_position_scale_rotation) {
    Rig rig;
    TEST_ASSERT(rig.send("master/position", {"0.1", "-0.2"}));
    TEST_ASSERT(close(rig.master().x, 0.1) && close(rig.master().y, -0.2));
    TEST_ASSERT(rig.send("master/scale", {"2", "3"}));
    TEST_ASSERT(close(rig.master().scaleX, 2) && close(rig.master().scaleY, 3));
    TEST_ASSERT(rig.send("master/xscale", {"4"}));
    TEST_ASSERT(close(rig.master().scaleX, 4) && close(rig.master().scaleY, 3));
    TEST_ASSERT(rig.send("master/yscale", {"5"}));
    TEST_ASSERT(close(rig.master().scaleX, 4) && close(rig.master().scaleY, 5));
    TEST_ASSERT(rig.send("master/rotation", {"45"}));
    TEST_ASSERT(close(rig.master().rotation, 45));
    TEST_ASSERT(!rig.send("master/position", {"1"}));
    TEST_ASSERT(!rig.send("master/scale", {"1"}));
    TEST_ASSERT(!rig.send("master/xscale"));
    TEST_ASSERT(!rig.send("master/yscale"));
    TEST_ASSERT(!rig.send("master/rotation"));
    TEST_ASSERT(close(rig.master().x, 0.1) && close(rig.master().scaleY, 5) && close(rig.master().rotation, 45));
    return true;
}

UNIT_TEST(router_master_corners) {
    Rig rig;
    TEST_ASSERT(rig.send("master/corners", {"1", "2", "3", "4", "5", "6", "7", "8"}));
    TEST_ASSERT(rig.master().cornerDeform.enabled);
    for (int i = 0; i < 8; ++i) TEST_ASSERT(close(rig.master().cornerDeform.corners[i], i + 1));
    TEST_ASSERT(!rig.send("master/corners", {"0", "0"}));
    for (int corner = 1; corner <= 4; ++corner) {
        rig.send("master/reset");
        const std::string command = "master/corner" + std::to_string(corner);
        TEST_ASSERT(!rig.send(command, {"1"}));
        TEST_ASSERT(!rig.master().cornerDeform.enabled);
        TEST_ASSERT(rig.send(command, {"0.5", "-0.5"}));
        TEST_ASSERT(rig.master().cornerDeform.enabled);
        for (int i = 0; i < 8; ++i) {
            const double expected = i == 2 * (corner - 1) ? 0.5 : i == 2 * (corner - 1) + 1 ? -0.5 : 0.0;
            TEST_ASSERT(close(rig.master().cornerDeform.corners[i], expected));
        }
    }
    return true;
}

UNIT_TEST(router_master_reset_restores_the_composite) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    rig.send("layer/a/opacity", {"0.5"});
    rig.send("master/opacity", {"0.5"});
    rig.send("master/corner1", {"0.1", "0.1"});
    rig.send("master/gamma", {"2"});
    TEST_ASSERT(rig.master().isActive());
    TEST_ASSERT(rig.send("master/reset"));
    TEST_ASSERT(!rig.master().isActive());
    TEST_ASSERT(rig.layers->getLayerCount() == 1);
    TEST_ASSERT(close(a->properties().opacity, 0.5));
    return true;
}

UNIT_TEST(router_reset_removes_layers_and_master_but_keeps_display_settings) {
    Rig rig;
    rig.addLayer("a");
    rig.addLayer("b");
    rig.send("master/opacity", {"0.5"});
    bool handled = false;
    captureLog([&] { handled = rig.send("reset"); });
    TEST_ASSERT(handled);
    TEST_ASSERT(rig.layers->getLayerCount() == 0);
    TEST_ASSERT(!rig.master().isActive());
    TEST_ASSERT(rig.backend->calls.empty());
    // layer numbers restart after reset
    TEST_ASSERT(rig.addLayer("c")->getLayerId() == 1);
    return true;
}

UNIT_TEST(router_quit_stops_the_compositor) {
    Rig rig;
    rig.setRunning(true);
    TEST_ASSERT(rig.app.shouldContinue());
    TEST_ASSERT(rig.send("quit"));
    TEST_ASSERT(!rig.app.shouldContinue());
    return true;
}

UNIT_TEST(router_offset_sets_every_layer) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    VideoLayer* b = rig.addLayer("b");
    TEST_ASSERT(rig.send("offset", {"-125"}));
    TEST_ASSERT(a->getTimeOffset() == -125 && b->getTimeOffset() == -125);
    TEST_ASSERT(rig.config->getInt("offset", 0) == -125);
    TEST_ASSERT(!rig.send("offset"));
    TEST_ASSERT(a->getTimeOffset() == -125);
    return true;
}

UNIT_TEST(router_fps_is_stored_and_must_be_positive) {
    Rig rig;
    TEST_ASSERT(rig.send("fps", {"29.97"}));
    TEST_ASSERT(close(rig.config->getDouble("fps", 0), 29.97));
    TEST_ASSERT(!rig.send("fps", {"0"}));
    TEST_ASSERT(!rig.send("fps", {"-5"}));
    TEST_ASSERT(!rig.send("fps"));
    TEST_ASSERT(close(rig.config->getDouble("fps", 0), 29.97));
    return true;
}

UNIT_TEST(router_app_seek_moves_the_first_layer) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    VideoLayer* b = rig.addLayer("b");
    rig.send("layer/b/zorder", {"-1"});
    FakeInput* inputA = Rig::setInput(a);
    FakeInput* inputB = Rig::setInput(b);
    TEST_ASSERT(rig.send("seek", {"7"}));
    TEST_ASSERT(inputB->seeks.size() == 1 && inputB->seeks[0] == 7);
    TEST_ASSERT(inputA->seeks.empty());
    TEST_ASSERT(!rig.send("seek"));
    return true;
}

// Documented as not implemented: the only observable fact is that nothing is created
UNIT_TEST(router_unimplemented_commands_create_nothing) {
    Rig rig;
    TEST_ASSERT(rig.send("load", {"/tmp/x.mov"}));
    TEST_ASSERT(rig.send("layer/add", {"x"}));
    TEST_ASSERT(rig.send("layer/list"));
    TEST_ASSERT(!rig.send("load"));
    TEST_ASSERT(!rig.send("layer/add"));
    TEST_ASSERT(rig.layers->getLayerCount() == 0);
    return true;
}
