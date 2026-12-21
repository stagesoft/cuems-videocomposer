/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// Layer visibility, opacity, stacking and blend mode (docs/osc-reference.md §4.4).
#include "RouterRig.h"

using namespace videocomposer;
using namespace videocomposer::unit::router;

UNIT_TEST(router_visible_shows_and_hides_the_layer) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    TEST_ASSERT(!a->properties().visible);
    TEST_ASSERT(rig.send("layer/a/visible", {"1"}));
    TEST_ASSERT(a->properties().visible);
    TEST_ASSERT(a->properties().awaitingFrame);  // shown only once a fresh frame is ready
    TEST_ASSERT(rig.send("layer/a/visible", {"0"}));
    TEST_ASSERT(!a->properties().visible);
    TEST_ASSERT(!rig.send("layer/a/visible"));
    TEST_ASSERT(!a->properties().visible);
    return true;
}

UNIT_TEST(router_visible_at_arms_and_cancels_the_reveal) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    TEST_ASSERT(rig.send("layer/a/visible_at", {"1"}));
    TEST_ASSERT(a->visibleAtPending());
    TEST_ASSERT(!a->properties().visible);  // revealed only on the first frame with content time >= 0
    captureLog([&] { rig.send("layer/a/visible_at", {"0"}); });
    TEST_ASSERT(!a->visibleAtPending());
    TEST_ASSERT(!a->properties().visible);
    TEST_ASSERT(!rig.send("layer/a/visible_at"));
    TEST_ASSERT(!a->visibleAtPending());
    return true;
}

UNIT_TEST(router_opacity_is_clamped_to_0_1) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    TEST_ASSERT(rig.send("layer/a/opacity", {"0.3"}));
    TEST_ASSERT(close(a->properties().opacity, 0.3));
    TEST_ASSERT(rig.send("layer/a/opacity", {"1.7"}));
    TEST_ASSERT(close(a->properties().opacity, 1.0));
    TEST_ASSERT(rig.send("layer/a/opacity", {"-2"}));
    TEST_ASSERT(close(a->properties().opacity, 0.0));
    TEST_ASSERT(rig.send("layer/a/opacity", {"0.5", "extra"}));  // extra arguments are ignored
    TEST_ASSERT(!rig.send("layer/a/opacity"));
    TEST_ASSERT(close(a->properties().opacity, 0.5));
    return true;
}

UNIT_TEST(router_zorder_sets_the_stacking_value) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    VideoLayer* b = rig.addLayer("b");
    TEST_ASSERT(rig.send("layer/a/zorder", {"5"}));
    TEST_ASSERT(rig.send("layer/b/zorder", {"-3"}));
    TEST_ASSERT(a->properties().zOrder == 5);
    TEST_ASSERT(b->properties().zOrder == -3);
    TEST_ASSERT(rig.layers->getLayers().front() == b);  // the list follows the value
    TEST_ASSERT(!rig.send("layer/a/zorder"));
    TEST_ASSERT(a->properties().zOrder == 5);
    return true;
}

UNIT_TEST(router_blendmode_selects_the_documented_modes) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    const LayerProperties::BlendMode modes[] = {LayerProperties::NORMAL, LayerProperties::MULTIPLY,
                                                LayerProperties::SCREEN, LayerProperties::OVERLAY};
    for (int i = 3; i >= 0; --i) {
        TEST_ASSERT(rig.send("layer/a/blendmode", {std::to_string(i)}));
        TEST_ASSERT(a->properties().blendMode == modes[i]);
    }
    TEST_ASSERT(rig.send("layer/a/blendmode", {"2"}));
    TEST_ASSERT(!rig.send("layer/a/blendmode", {"4"}));
    TEST_ASSERT(!rig.send("layer/a/blendmode", {"-1"}));
    TEST_ASSERT(!rig.send("layer/a/blendmode"));
    TEST_ASSERT(a->properties().blendMode == LayerProperties::SCREEN);
    return true;
}

UNIT_TEST(router_reorder_moves_the_stacking_value) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    VideoLayer* b = rig.addLayer("b");
    VideoLayer* c = rig.addLayer("c");
    rig.send("layer/a/zorder", {"0"});
    rig.send("layer/b/zorder", {"10"});
    rig.send("layer/c/zorder", {"20"});
    for (const char* action : {"top", "front"}) {
        rig.send("layer/a/zorder", {"0"});
        TEST_ASSERT(rig.send("layer/reorder", {"a", action}));
        TEST_ASSERT(a->properties().zOrder > c->properties().zOrder);
    }
    for (const char* action : {"bottom", "back"}) {
        rig.send("layer/c/zorder", {"20"});
        rig.send("layer/a/zorder", {"5"});
        TEST_ASSERT(rig.send("layer/reorder", {"c", action}));
        TEST_ASSERT(c->properties().zOrder < a->properties().zOrder);
    }
    rig.send("layer/a/zorder", {"0"});
    rig.send("layer/c/zorder", {"20"});
    TEST_ASSERT(rig.send("layer/reorder", {"a", "up"}));
    TEST_ASSERT(a->properties().zOrder > b->properties().zOrder);
    TEST_ASSERT(a->properties().zOrder < c->properties().zOrder);
    TEST_ASSERT(rig.send("layer/reorder", {"c", "down"}));
    TEST_ASSERT(c->properties().zOrder < a->properties().zOrder);
    TEST_ASSERT(c->properties().zOrder > b->properties().zOrder - 1);
    TEST_ASSERT(rig.send("layer/reorder", {"b", "7"}));
    TEST_ASSERT(b->properties().zOrder == 7);
    // the layer number works as the id too
    TEST_ASSERT(rig.send("layer/reorder", {"2", "9"}));
    TEST_ASSERT(b->properties().zOrder == 9);
    return true;
}

UNIT_TEST(router_reorder_needs_an_existing_layer_and_an_action) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    TEST_ASSERT(!rig.send("layer/reorder"));
    TEST_ASSERT(!rig.send("layer/reorder", {"a"}));
    bool handled = true;
    const std::string log = captureLog([&] { handled = rig.send("layer/reorder", {"gone", "top"}); });
    TEST_ASSERT(!handled);
    TEST_ASSERT(occurrences(log, "gone") == 1);
    TEST_ASSERT(a->properties().zOrder == 0);
    return true;
}

UNIT_XFAIL(router_reorder_refuses_an_unknown_action,
           "an action outside the documented words or a number sets zorder to 0 and reports success") {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    rig.send("layer/a/zorder", {"5"});
    const bool handled = rig.send("layer/reorder", {"a", "upward"});
    TEST_ASSERT(a->properties().zOrder == 5);
    TEST_ASSERT(!handled);
    return true;
}
