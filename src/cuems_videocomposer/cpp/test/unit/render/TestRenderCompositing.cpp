/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// Visibility, stacking, opacity and blend modes (docs/osc-reference.md, 4.4).
#include "RenderFixture.h"

#include "../../../layer/LayerManager.h"

using namespace videocomposer;
using namespace videocomposer::unit;
using namespace videocomposer::unit::render;

namespace {

const Rgba kUnder{50, 120, 200}, kOver{200, 100, 50};

// `over` drawn after `under`, both full screen.
struct Pair {
    Still under, over;
    Pair(Rgba u, Rgba o) : under(solid(32, 32, u), 1), over(solid(32, 32, o), 2) {}
    std::vector<const VideoLayer*> list() const { return {under.get(), over.get()}; }
};

}  // namespace

UNIT_TEST(render_hidden_waiting_and_blank_layers_are_not_drawn) {
    RENDER_RIG(rig, 32, 32);
    Still still(solid(32, 32, kRed));
    rig.draw(still);
    TEST_ASSERT(rig.shows(16, 16, kRed));
    still.props().visible = false;
    TEST_ASSERT(!rig.renderer.renderLayer(still.get()));
    rig.draw(still);
    TEST_ASSERT(rig.shows(16, 16, kBlack));
    still.props().visible = true;
    still.props().awaitingFrame = true;
    TEST_ASSERT(!rig.renderer.renderLayer(still.get()));
    rig.draw(still);
    TEST_ASSERT(rig.shows(16, 16, kBlack));
    still.props().awaitingFrame = false;
    still.props().tailBlank = true;
    TEST_ASSERT(!rig.renderer.renderLayer(still.get()));
    rig.draw(still);
    TEST_ASSERT(rig.shows(16, 16, kBlack));
    return true;
}

UNIT_TEST(render_nothing_to_draw_gives_black) {
    RENDER_RIG(rig, 32, 32);
    rig.target.clear(1.0f, 1.0f, 1.0f, 1.0f);
    rig.draw(std::vector<const VideoLayer*>{});
    TEST_ASSERT(rig.shows(16, 16, kBlack));

    VideoLayer empty;  // no source
    empty.properties().visible = true;
    VideoLayer noFrame;  // a source but no update(): nothing decoded yet
    noFrame.setInputSource(std::unique_ptr<InputSource>(new StillSource(solid(32, 32, kRed))));
    noFrame.properties().visible = true;
    TEST_ASSERT(!rig.renderer.renderLayer(nullptr));
    TEST_ASSERT(!rig.renderer.renderLayer(&empty));
    TEST_ASSERT(!rig.renderer.renderLayer(&noFrame));
    rig.draw(std::vector<const VideoLayer*>{nullptr, &empty, &noFrame});
    TEST_ASSERT(rig.shows(16, 16, kBlack));
    return true;
}

UNIT_TEST(render_layers_are_painted_in_list_order) {
    RENDER_RIG(rig, 32, 32);
    Pair pair(kRed, kGreen);
    rig.draw(pair.list());
    TEST_ASSERT(rig.shows(16, 16, kGreen));
    rig.draw({pair.over.get(), pair.under.get()});
    TEST_ASSERT(rig.shows(16, 16, kRed));
    return true;
}

// "In this version a lower value is drawn on top."
UNIT_TEST(render_lower_zorder_is_drawn_on_top) {
    RENDER_RIG(rig, 32, 32);
    LayerManager manager;
    Still first(solid(32, 32, kRed), 1), second(solid(32, 32, kGreen), 2);
    first.props().zOrder = -3;
    second.props().zOrder = 5;
    TEST_ASSERT(manager.addLayer(std::move(second.layer)) >= 0);
    TEST_ASSERT(manager.addLayer(std::move(first.layer)) >= 0);
    const LayerManager& constManager = manager;
    rig.draw(constManager.getLayersSortedByZOrder());
    TEST_ASSERT(rig.shows(16, 16, kRed));
    return true;
}

UNIT_TEST(render_opacity_mixes_with_what_is_below) {
    RENDER_RIG(rig, 32, 32);
    Pair pair(kBlue, kRed);
    pair.over.props().opacity = 0.25f;
    rig.draw(pair.list());
    TEST_ASSERT(rig.shows(16, 16, {64, 0, 191}));
    pair.over.props().opacity = 0.0f;
    rig.draw(pair.list());
    TEST_ASSERT(rig.shows(16, 16, kBlue));
    pair.over.props().opacity = 1.0f;
    rig.draw(pair.list());
    TEST_ASSERT(rig.shows(16, 16, kRed));
    return true;
}

UNIT_TEST(render_media_alpha_lets_the_lower_layer_through) {
    RENDER_RIG(rig, 64, 32);
    Still under(solid(64, 32, kBlue), 1);
    Still over(picture(64, 32, [](int x, int) { return x < 32 ? Rgba{255, 0, 0, 0} : Rgba{255, 0, 0, 128}; }), 2);
    rig.draw({under.get(), over.get()});
    TEST_ASSERT(rig.shows(8, 16, kBlue));
    TEST_ASSERT(rig.shows(56, 16, {128, 0, 127}));
    over.props().opacity = 0.5f;  // media alpha and layer opacity multiply
    rig.draw({under.get(), over.get()});
    TEST_ASSERT(rig.shows(56, 16, {64, 0, 191}));
    return true;
}

UNIT_TEST(render_blend_multiply) {
    RENDER_RIG(rig, 32, 32);
    Pair pair(kUnder, kOver);
    pair.over.props().blendMode = LayerProperties::MULTIPLY;
    rig.draw(pair.list());
    TEST_ASSERT(rig.shows(16, 16, {39, 47, 39}));  // under * over / 255
    return true;
}

UNIT_TEST(render_blend_screen) {
    RENDER_RIG(rig, 32, 32);
    Pair pair(kUnder, kOver);
    pair.over.props().blendMode = LayerProperties::SCREEN;
    rig.draw(pair.list());
    TEST_ASSERT(rig.shows(16, 16, {211, 173, 211}));  // under + over - under * over / 255
    return true;
}

UNIT_TEST(render_blend_additive_adds_and_saturates) {
    RENDER_RIG(rig, 32, 32);
    Pair pair(kUnder, kOver);
    pair.over.props().blendMode = LayerProperties::OVERLAY;  // "3 additive (overlay)"
    rig.draw(pair.list());
    TEST_ASSERT(rig.shows(16, 16, {250, 220, 250}));
    pair.over.props().opacity = 0.5f;
    rig.draw(pair.list());
    TEST_ASSERT(rig.shows(16, 16, {150, 170, 225}));
    Pair bright({200, 200, 200}, {200, 200, 200});
    bright.over.props().blendMode = LayerProperties::OVERLAY;
    rig.draw(bright.list());
    TEST_ASSERT(rig.shows(16, 16, kWhite));
    return true;
}

UNIT_TEST(render_blend_mode_of_one_layer_does_not_carry_to_the_next) {
    RENDER_RIG(rig, 32, 32);
    Pair pair(kRed, kGreen);
    pair.under.props().blendMode = LayerProperties::OVERLAY;
    rig.draw(pair.list());
    TEST_ASSERT(rig.shows(16, 16, kGreen));  // the normal layer on top replaces, it does not add
    return true;
}

UNIT_XFAIL(render_blend_multiply_obeys_opacity,
           "multiply uses GL_DST_COLOR/GL_ZERO: a layer at opacity 0 still darkens what is below") {
    RENDER_RIG(rig, 32, 32);
    Pair pair(kUnder, kOver);
    pair.over.props().blendMode = LayerProperties::MULTIPLY;
    pair.over.props().opacity = 0.0f;
    rig.draw(pair.list());
    TEST_ASSERT(rig.shows(16, 16, kUnder));
    return true;
}

UNIT_XFAIL(render_blend_screen_obeys_opacity,
           "screen uses GL_ONE/GL_ONE_MINUS_SRC_COLOR: a layer at opacity 0 still brightens what is below") {
    RENDER_RIG(rig, 32, 32);
    Pair pair(kUnder, kOver);
    pair.over.props().blendMode = LayerProperties::SCREEN;
    pair.over.props().opacity = 0.0f;
    rig.draw(pair.list());
    TEST_ASSERT(rig.shows(16, 16, kUnder));
    return true;
}
