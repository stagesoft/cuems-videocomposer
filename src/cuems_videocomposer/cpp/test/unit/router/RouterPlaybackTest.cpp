/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// Timecode, playback and loops (docs/osc-reference.md §4.3, §4.11).
#include "RouterRig.h"

#include "guard/HangGuard.h"

using namespace videocomposer;
using namespace videocomposer::unit::router;

namespace {

// The layer reaches the end of its media and is updated, as the main loop would
void reachEnd(VideoLayer* layer) {
    captureLog([&] {
        layer->seek(layer->getFrameInfo().totalFrames);
        layer->update();
    });
}

}  // namespace

UNIT_TEST(router_mtcfollow_follows_on_anything_but_zero_or_empty) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    TEST_ASSERT(!a->getMtcFollow());
    for (const char* on : {"1", "Midi Through Port-0"}) {
        TEST_ASSERT(rig.send("layer/a/mtcfollow", {on}));
        TEST_ASSERT(a->getMtcFollow());
        TEST_ASSERT(rig.send("layer/a/mtcfollow", {"0"}));
        TEST_ASSERT(!a->getMtcFollow());
    }
    rig.send("layer/a/mtcfollow", {"1"});
    TEST_ASSERT(rig.send("layer/a/mtcfollow", {""}));
    TEST_ASSERT(!a->getMtcFollow());
    rig.send("layer/a/mtcfollow", {"1"});
    TEST_ASSERT(!rig.send("layer/a/mtcfollow"));
    TEST_ASSERT(a->getMtcFollow());
    return true;
}

UNIT_TEST(router_mtcfollow_refused_by_the_hang_guard_is_recorded) {
    Rig rig;
    VideoLayer* first = rig.addLayer("guard-a");
    VideoLayer* second = rig.addLayer("guard-b");
    for (VideoLayer* layer : {first, second}) {
        auto input = std::make_unique<FakeInput>(3840, 2160);
        input->fourK = true;
        Rig::setInput(layer, std::move(input));
    }
    MachineProfile capped;
    capped.cap = 1;
    capped.armed = true;
    bool handled = false;
    captureLog([&] {
        initHangGuard(capped);
        rig.send("layer/guard-a/mtcfollow", {"1"});
        handled = rig.send("layer/guard-b/mtcfollow", {"1"});
    });
    const bool firstFollows = first->getMtcFollow();
    const bool secondFollows = second->getMtcFollow();
    LoadOutcome outcome;
    const bool recorded = rig.layers->getLoadOutcome("guard-b", outcome);
    captureLog([&] {
        rig.send("layer/guard-a/mtcfollow", {"0"});
        initHangGuard(MachineProfile());  // back to monitor-only for the other tests
    });
    TEST_ASSERT(handled);
    TEST_ASSERT(firstFollows);
    TEST_ASSERT(!secondFollows);
    TEST_ASSERT(recorded);
    TEST_ASSERT(outcome.result == LoadOutcome::Result::refused);
    return true;
}

UNIT_TEST(router_integer_offset_is_the_engine_offset) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    captureLog([&] { rig.send("layer/a/offset", {"-250"}); });
    TEST_ASSERT(a->playback().engineOffsetState().raw() == -250);
    // with no MTC receiver in this process it is applied as received
    TEST_ASSERT(a->hasPendingEngineOffset() || a->getTimeOffset() == -250);
    TEST_ASSERT(!rig.send("layer/a/offset"));
    TEST_ASSERT(a->playback().engineOffsetState().raw() == -250);
    return true;
}

UNIT_TEST(router_timecode_offset_is_converted_at_the_media_rate) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    Rig::setInput(a, std::make_unique<FakeInput>(1920, 1080, 25.0));
    TEST_ASSERT(rig.send("layer/a/offset", {"00:00:10:00"}));
    TEST_ASSERT(a->getTimeOffset() == 250);
    VideoLayer* b = rig.addLayer("b");
    Rig::setInput(b, std::make_unique<FakeInput>(1920, 1080, 50.0));
    TEST_ASSERT(rig.send("layer/b/offset", {"00:01:00:03"}));
    TEST_ASSERT(b->getTimeOffset() == 3003);
    VideoLayer* c = rig.addLayer("c");
    Rig::setInput(c, std::make_unique<FakeInput>(1920, 1080, 30000.0 / 1001.0));
    TEST_ASSERT(rig.send("layer/c/offset", {"00;01;00;02"}));  // drop-frame: labels 00 and 01 do not exist
    TEST_ASSERT(c->getTimeOffset() == 1800);
    return true;
}

UNIT_TEST(router_timecode_offset_before_the_load_assumes_25_fps) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    TEST_ASSERT(rig.send("layer/a/offset", {"00:00:02:05"}));
    TEST_ASSERT(a->getTimeOffset() == 55);
    return true;
}

UNIT_XFAIL(router_negative_timecode_offset_keeps_its_sign,
           "the minus of \"-00:00:10:00\" sits on the zero hours and is lost: +250 is applied") {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    Rig::setInput(a, std::make_unique<FakeInput>(1920, 1080, 25.0));
    rig.send("layer/a/offset", {"-00:00:10:00"});
    TEST_ASSERT(a->getTimeOffset() == -250 || a->getTimeOffset() == 0);  // applied as sent, or refused
    return true;
}

UNIT_TEST(router_timescale_and_reverse) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    TEST_ASSERT(rig.send("layer/a/timescale", {"2.5"}));
    TEST_ASSERT(close(a->getTimeScale(), 2.5));
    TEST_ASSERT(a->getTimeOffset() == 0);
    TEST_ASSERT(rig.send("layer/a/timescale", {"0.5", "40"}));
    TEST_ASSERT(close(a->getTimeScale(), 0.5));
    TEST_ASSERT(a->getTimeOffset() == 40);
    TEST_ASSERT(!rig.send("layer/a/timescale"));
    TEST_ASSERT(close(a->getTimeScale(), 0.5));
    TEST_ASSERT(rig.send("layer/a/reverse"));
    TEST_ASSERT(close(a->getTimeScale(), -0.5));
    TEST_ASSERT(rig.send("layer/a/reverse"));
    TEST_ASSERT(close(a->getTimeScale(), 0.5));
    return true;
}

UNIT_TEST(router_loop_enables_and_zero_disables_and_clears_the_period) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    TEST_ASSERT(rig.send("layer/a/loop", {"1", "3"}));
    TEST_ASSERT(a->getWraparound());
    TEST_ASSERT(a->playback().getLoopPasses() == 3);
    TEST_ASSERT(rig.send("layer/a/loop", {"1"}));
    TEST_ASSERT(a->playback().getLoopPasses() <= 0);  // none means forever
    captureLog([&] { rig.send("layer/a/loop/period", {"10", "1", "250"}); });
    TEST_ASSERT(a->playback().hasLoopPeriod());
    TEST_ASSERT(rig.send("layer/a/loop", {"0"}));
    TEST_ASSERT(!a->getWraparound());
    TEST_ASSERT(!a->playback().hasLoopPeriod());
    return true;
}

UNIT_TEST(router_loop_period_is_set_repeated_and_cleared) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    const auto& period = a->playback().getLoopPeriod();
    TEST_ASSERT(rig.send("layer/a/loop/period", {"10", "1", "250"}));
    TEST_ASSERT(period.num == 10 && period.den == 1 && period.realFrames == 250);
    TEST_ASSERT(rig.send("layer/a/loop/period", {"10", "1", "250"}));  // safe to repeat
    TEST_ASSERT(period.num == 10 && period.den == 1 && period.realFrames == 250);
    TEST_ASSERT(rig.send("layer/a/loop/period", {"7007", "1000"}));
    TEST_ASSERT(period.num == 7007 && period.den == 1000 && period.realFrames == 0);
    TEST_ASSERT(!rig.send("layer/a/loop/period", {"5"}));
    TEST_ASSERT(a->playback().hasLoopPeriod());
    captureLog([&] { rig.send("layer/a/loop/period", {"0", "0"}); });
    TEST_ASSERT(!a->playback().hasLoopPeriod());
    return true;
}

UNIT_TEST(router_loop_keeps_the_media_looping_at_its_end) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    FakeInput* input = Rig::setInput(a);
    TEST_ASSERT(rig.send("layer/a/loop", {"1"}));
    reachEnd(a);
    TEST_ASSERT(a->getWraparound());
    TEST_ASSERT(!input->seeks.empty() && input->seeks.back() == 0);
    return true;
}

UNIT_XFAIL(router_loop_with_zero_passes_means_forever,
           "\"loop 1 0\" stores a loop count of 0, so looping is switched off at the first end of file") {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    Rig::setInput(a);
    TEST_ASSERT(rig.send("layer/a/loop", {"1", "0"}));
    reachEnd(a);
    TEST_ASSERT(a->getWraparound());
    return true;
}

UNIT_XFAIL(router_loop_without_passes_forgets_the_earlier_count,
           "\"loop 1\" keeps the file loop count of an earlier \"loop 1 1\" and stops at the end of file") {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    Rig::setInput(a);
    rig.send("layer/a/loop", {"1", "1"});
    rig.send("layer/a/loop", {"1"});
    reachEnd(a);
    TEST_ASSERT(a->getWraparound());
    return true;
}

UNIT_XFAIL(router_loop_without_argument_does_nothing,
           "\"loop\" with no argument is taken as \"loop 0\" instead of doing nothing (§2)") {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    rig.send("layer/a/loop", {"1"});
    captureLog([&] { rig.send("layer/a/loop"); });
    TEST_ASSERT(a->getWraparound());
    return true;
}

UNIT_TEST(router_loop_region_is_stored_and_cleared) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    const auto& region = a->properties().loopRegion;
    TEST_ASSERT(rig.send("layer/a/loop/region", {"10", "90"}));
    TEST_ASSERT(region.enabled && region.startFrame == 10 && region.endFrame == 90);
    TEST_ASSERT(region.loopCount == -1 && region.currentLoopCount == -1);
    TEST_ASSERT(rig.send("layer/a/loop/region", {"20", "80", "4"}));
    TEST_ASSERT(region.startFrame == 20 && region.loopCount == 4 && region.currentLoopCount == 4);
    TEST_ASSERT(!rig.send("layer/a/loop/region", {"1"}));
    TEST_ASSERT(region.startFrame == 20);
    TEST_ASSERT(rig.send("layer/a/loop/region/disable"));
    TEST_ASSERT(!region.enabled);
    return true;
}

UNIT_TEST(router_autounload_removes_the_layer_at_end_of_media) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    VideoLayer* b = rig.addLayer("b");
    Rig::setInput(a);
    Rig::setInput(b);
    TEST_ASSERT(rig.send("layer/a/autounload", {"1"}));
    TEST_ASSERT(rig.send("layer/b/autounload", {"1"}));
    TEST_ASSERT(rig.send("layer/b/autounload", {"0"}));
    TEST_ASSERT(!rig.send("layer/b/autounload"));
    captureLog([&] {
        a->seek(100);
        b->seek(100);
        rig.layers->updateAll();
    });
    TEST_ASSERT(rig.layers->getLayerByCueId("a") == nullptr);
    TEST_ASSERT(rig.layers->getLayerByCueId("b") == b);
    return true;
}

UNIT_TEST(router_play_pause_and_seek) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    TEST_ASSERT(!rig.send("layer/a/play"));  // no media
    TEST_ASSERT(!rig.send("layer/a/seek", {"10"}));
    TEST_ASSERT(!a->isPlaying());
    FakeInput* input = Rig::setInput(a);
    TEST_ASSERT(rig.send("layer/a/play"));
    TEST_ASSERT(a->isPlaying());
    TEST_ASSERT(rig.send("layer/a/pause"));
    TEST_ASSERT(!a->isPlaying());
    TEST_ASSERT(rig.send("layer/a/seek", {"42"}));
    TEST_ASSERT(input->seeks.back() == 42);
    TEST_ASSERT(a->getCurrentFrame() == 42);
    TEST_ASSERT(!rig.send("layer/a/seek"));
    TEST_ASSERT(a->getCurrentFrame() == 42);
    return true;
}

UNIT_TEST(router_legacy_commands_act_on_the_first_layer_only) {
    Rig rig;
    VideoLayer* first = rig.addLayer("a");
    VideoLayer* other = rig.addLayer("b");
    rig.send("layer/a/zorder", {"-1"});
    Rig::setInput(first, std::make_unique<FakeInput>(1920, 1080));
    TEST_ASSERT(rig.send("art/timescale", {"2"}));
    TEST_ASSERT(close(first->getTimeScale(), 2));
    TEST_ASSERT(rig.send("art/timescale", {"3", "15"}));
    TEST_ASSERT(close(first->getTimeScale(), 3) && first->getTimeOffset() == 15);
    TEST_ASSERT(rig.send("art/loop", {"1"}));
    TEST_ASSERT(first->getWraparound());
    TEST_ASSERT(rig.send("art/loop", {"0"}));
    TEST_ASSERT(!first->getWraparound());
    TEST_ASSERT(rig.send("art/reverse"));
    TEST_ASSERT(close(first->getTimeScale(), -3));
    TEST_ASSERT(rig.send("art/pan", {"5000"}));
    TEST_ASSERT(first->properties().panoramaMode && first->properties().panOffset == 960);
    TEST_ASSERT(rig.send("art/pan", {"-1"}));
    TEST_ASSERT(first->properties().panOffset == 0);
    TEST_ASSERT(!rig.send("art/timescale"));
    TEST_ASSERT(!rig.send("art/pan"));
    TEST_ASSERT(close(other->getTimeScale(), 1) && !other->getWraparound() && !other->properties().panoramaMode);
    return true;
}

UNIT_TEST(router_legacy_commands_without_layers_are_refused) {
    Rig rig;
    TEST_ASSERT(!rig.send("art/timescale", {"2"}));
    TEST_ASSERT(!rig.send("art/timescale", {"2", "1"}));
    TEST_ASSERT(!rig.send("art/loop", {"1"}));
    TEST_ASSERT(!rig.send("art/reverse"));
    TEST_ASSERT(!rig.send("art/pan", {"1"}));
    TEST_ASSERT(!rig.send("seek", {"1"}));
    return true;
}
