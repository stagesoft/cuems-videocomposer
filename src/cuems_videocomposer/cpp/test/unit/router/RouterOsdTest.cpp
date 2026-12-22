/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// On-screen display settings (docs/osc-reference.md §4.10).
#include "RouterRig.h"

using namespace videocomposer;
using namespace videocomposer::unit::router;

namespace {

// smpte and frame follow the same rules
bool checkPositioned(Rig& rig, const std::string& command, OSDManager::Mode mode, int (OSDManager::*y)() const) {
    TEST_ASSERT(!rig.osd->isModeEnabled(mode));
    TEST_ASSERT(rig.send(command));  // no argument toggles
    TEST_ASSERT(rig.osd->isModeEnabled(mode));
    TEST_ASSERT(rig.send(command));
    TEST_ASSERT(!rig.osd->isModeEnabled(mode));
    for (int percent : {0, 100, 37}) {
        TEST_ASSERT(rig.send(command, {std::to_string(percent)}));
        TEST_ASSERT(rig.osd->isModeEnabled(mode));
        TEST_ASSERT((rig.osd->*y)() == percent);
    }
    TEST_ASSERT(!rig.send(command, {"101"}));
    TEST_ASSERT(rig.osd->isModeEnabled(mode) && (rig.osd->*y)() == 37);
    TEST_ASSERT(rig.send(command, {"-1"}));  // -1 hides
    TEST_ASSERT(!rig.osd->isModeEnabled(mode));
    return true;
}

}  // namespace

UNIT_TEST(router_osd_smpte_toggle_position_and_hide) {
    Rig rig;
    return checkPositioned(rig, "osd/smpte", OSDManager::SMPTE, &OSDManager::getSMPTEYPercent);
}

UNIT_TEST(router_osd_frame_toggle_position_and_hide) {
    Rig rig;
    return checkPositioned(rig, "osd/frame", OSDManager::FRAME, &OSDManager::getFrameYPercent);
}

UNIT_TEST(router_osd_text_sets_and_toggles) {
    Rig rig;
    bool handled = false;
    captureLog([&] { handled = rig.send("osd/text", {"two", "words"}); });
    TEST_ASSERT(handled);
    TEST_ASSERT(rig.osd->getText() == "two words");
    TEST_ASSERT(rig.osd->isModeEnabled(OSDManager::TEXT));
    captureLog([&] { rig.send("osd/text"); });
    TEST_ASSERT(!rig.osd->isModeEnabled(OSDManager::TEXT));
    TEST_ASSERT(rig.osd->getText() == "two words");
    captureLog([&] { rig.send("osd/text"); });
    TEST_ASSERT(rig.osd->isModeEnabled(OSDManager::TEXT));
    return true;
}

UNIT_TEST(router_osd_box_toggles_or_takes_a_flag) {
    Rig rig;
    const bool initially = rig.osd->isModeEnabled(OSDManager::BOX);
    captureLog([&] { rig.send("osd/box"); });
    TEST_ASSERT(rig.osd->isModeEnabled(OSDManager::BOX) != initially);
    captureLog([&] { rig.send("osd/box"); });
    TEST_ASSERT(rig.osd->isModeEnabled(OSDManager::BOX) == initially);
    captureLog([&] { rig.send("osd/box", {"0"}); });
    TEST_ASSERT(!rig.osd->isModeEnabled(OSDManager::BOX));
    captureLog([&] { rig.send("osd/box", {"1"}); });
    TEST_ASSERT(rig.osd->isModeEnabled(OSDManager::BOX));
    return true;
}

UNIT_TEST(router_osd_font_and_text_position) {
    Rig rig;
    TEST_ASSERT(rig.send("osd/font", {"/usr/share/fonts/x.ttf"}));
    TEST_ASSERT(rig.osd->getFontFile() == "/usr/share/fonts/x.ttf");
    TEST_ASSERT(!rig.send("osd/font"));
    TEST_ASSERT(rig.send("osd/pos", {"2", "100"}));
    TEST_ASSERT(rig.osd->getTextXAlign() == 2 && rig.osd->getTextYPercent() == 100);
    TEST_ASSERT(rig.send("osd/pos", {"0", "0"}));
    TEST_ASSERT(rig.osd->getTextXAlign() == 0 && rig.osd->getTextYPercent() == 0);
    TEST_ASSERT(!rig.send("osd/pos", {"3", "50"}));
    TEST_ASSERT(!rig.send("osd/pos", {"-1", "50"}));
    TEST_ASSERT(!rig.send("osd/pos", {"1", "101"}));
    TEST_ASSERT(!rig.send("osd/pos", {"1", "-1"}));
    TEST_ASSERT(!rig.send("osd/pos", {"1"}));
    TEST_ASSERT(rig.osd->getTextXAlign() == 0 && rig.osd->getTextYPercent() == 0);
    return true;
}

UNIT_TEST(router_osd_without_an_osd_is_refused) {
    VideoComposerApplication app;  // never initialised: no OSD
    LayerManager layers;
    RemoteCommandRouter router(&app, &layers);
    for (const char* command : {"osd/frame", "osd/smpte", "osd/text", "osd/box", "osd/font", "osd/pos"}) {
        TEST_ASSERT(!router.routeCommand(std::string("/videocomposer/") + command, {"1", "1"}));
    }
    return true;
}
