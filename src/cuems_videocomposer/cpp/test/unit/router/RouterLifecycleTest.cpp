/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// Layer lifecycle (docs/osc-reference.md §4.2). The application has no loader thread here, so a load is
// synchronous; the tests that need real media make a small clip with the ffmpeg tool and skip without it.
#include "RouterRig.h"

#include <cstdio>
#include <cstdlib>
#include <unistd.h>

using namespace videocomposer;
using namespace videocomposer::unit::router;

namespace {

class Clip {
public:
    Clip(int width, int height) {
        path = "/tmp/vc-router-" + std::to_string(::getpid()) + "-" + std::to_string(width) + ".mp4";
        const std::string command = "ffmpeg -nostdin -loglevel quiet -y -f lavfi -i testsrc=size=" +
                                    std::to_string(width) + "x" + std::to_string(height) +
                                    ":rate=25:duration=0.4 -c:v mpeg4 " + path;
        ok = std::system(command.c_str()) == 0;
    }
    ~Clip() {
        std::remove(path.c_str());
        std::remove((path + ".idx").c_str());
    }
    std::string path;
    bool ok = false;
};

}  // namespace

UNIT_TEST(router_load_creates_the_layer_and_loads_the_media) {
    Clip clip(64, 48);
    if (!clip.ok) UNIT_SKIP("no ffmpeg tool to make a clip");
    Rig rig;
    bool handled = false;
    captureLog([&] { handled = rig.send("layer/load", {clip.path, "cue-1_0"}); });
    TEST_ASSERT(handled);
    VideoLayer* layer = rig.layers->getLayerByCueId("cue-1_0");
    TEST_ASSERT(layer != nullptr);
    TEST_ASSERT(layer->isReady());
    TEST_ASSERT(layer->getFrameInfo().width == 64 && layer->getFrameInfo().height == 48);
    TEST_ASSERT(layer->properties().width == 64 && layer->properties().height == 48);
    // "A newly loaded layer is hidden and does not follow timecode"
    TEST_ASSERT(!layer->properties().visible);
    TEST_ASSERT(!layer->getMtcFollow());
    return true;
}

UNIT_TEST(router_load_of_an_existing_id_reloads_it) {
    Clip first(64, 48);
    Clip second(96, 64);
    if (!first.ok || !second.ok) UNIT_SKIP("no ffmpeg tool to make a clip");
    Rig rig;
    captureLog([&] {
        rig.send("layer/load", {first.path, "a"});
        rig.send("layer/a/opacity", {"0.5"});
        rig.send("layer/a/loop/period", {"10", "1"});
        rig.send("layer/load", {second.path, "a"});
    });
    TEST_ASSERT(rig.layers->getLayerCount() == 1);
    VideoLayer* layer = rig.layers->getLayerByCueId("a");
    TEST_ASSERT(layer->getFrameInfo().width == 96);
    TEST_ASSERT(!layer->playback().hasLoopPeriod());  // the old cue's period does not apply
    TEST_ASSERT(close(layer->properties().opacity, 0.5));
    return true;
}

UNIT_TEST(router_load_of_a_missing_file_fails_and_needs_two_arguments) {
    Rig rig;
    bool handled = true;
    captureLog([&] { handled = rig.send("layer/load", {"/tmp/vc-router-no-such-file.mov", "a"}); });
    TEST_ASSERT(!handled);
    VideoLayer* layer = rig.layers->getLayerByCueId("a");  // commands may follow at once: the layer exists
    TEST_ASSERT(layer != nullptr && !layer->isReady());
    TEST_ASSERT(!rig.send("layer/load", {"/tmp/only-the-path"}));
    TEST_ASSERT(!rig.send("layer/load"));
    TEST_ASSERT(rig.layers->getLayerCount() == 1);
    return true;
}

UNIT_TEST(router_load_shared_uses_the_drivers_decoder) {
    Rig rig;
    VideoLayer* driver = rig.addLayer("driver");
    FakeInput* input = Rig::setInput(driver, std::make_unique<FakeInput>(320, 240));
    bool handled = false;
    captureLog([&] { handled = rig.send("layer/load_shared", {"/media/a.mov", "second", "driver"}); });
    TEST_ASSERT(handled);
    VideoLayer* second = rig.layers->getLayerByCueId("second");
    TEST_ASSERT(second != nullptr);
    TEST_ASSERT(second->getInputSource() == input);
    TEST_ASSERT(second->playback().isSharedLayer());
    TEST_ASSERT(driver->playback().isDecodeDriver());
    TEST_ASSERT(second->properties().width == 320);
    return true;
}

UNIT_TEST(router_load_shared_waits_for_a_driver_that_is_still_loading) {
    Rig rig;
    bool handled = false;
    captureLog([&] { handled = rig.send("layer/load_shared", {"/media/a.mov", "second", "driver"}); });
    TEST_ASSERT(handled);
    VideoLayer* second = rig.layers->getLayerByCueId("second");
    TEST_ASSERT(second != nullptr && !second->isReady());
    return true;
}

UNIT_TEST(router_load_shared_refuses_ndi_and_missing_arguments) {
    Rig rig;
    bool handled = true;
    captureLog([&] { handled = rig.send("layer/load_shared", {"ndi://CAM (1)", "second", "driver"}); });
    TEST_ASSERT(!handled);
    TEST_ASSERT(!rig.send("layer/load_shared", {"/media/a.mov", "second"}));
    TEST_ASSERT(rig.layers->getLayerCount() == 0);
    return true;
}

UNIT_TEST(router_file_replaces_the_source) {
    Clip clip(96, 64);
    if (!clip.ok) UNIT_SKIP("no ffmpeg tool to make a clip");
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    Rig::setInput(a, std::make_unique<FakeInput>(320, 240));
    bool handled = false;
    captureLog([&] { handled = rig.send("layer/a/file", {clip.path}); });
    TEST_ASSERT(handled);
    TEST_ASSERT(a->getFrameInfo().width == 96);
    TEST_ASSERT(rig.layers->getLayerCount() == 1);
    return true;
}

UNIT_TEST(router_file_is_refused_on_shared_and_unnamed_layers) {
    Rig rig;
    VideoLayer* driver = rig.addLayer("driver");
    FakeInput* input = Rig::setInput(driver);
    captureLog([&] { rig.send("layer/load_shared", {"/media/a.mov", "second", "driver"}); });
    bool handled = true;
    const std::string log = captureLog([&] { handled = rig.send("layer/second/file", {"/media/b.mov"}); });
    TEST_ASSERT(!handled);
    TEST_ASSERT(occurrences(log, "shared layer") >= 1);
    TEST_ASSERT(rig.layers->getLayerByCueId("second")->getInputSource() == input);
    TEST_ASSERT(!rig.send("layer/driver/file"));
    // a layer added by number only has no cue id to reload under
    const int id = rig.layers->addLayer(std::make_unique<VideoLayer>());
    captureLog([&] { handled = rig.send("layer/" + std::to_string(id) + "/file", {"/media/b.mov"}); });
    TEST_ASSERT(!handled);
    TEST_ASSERT(rig.layers->getLayerCount() == 3);
    return true;
}

UNIT_TEST(router_unload_takes_the_string_id_only) {
    Rig rig;
    rig.addLayer("a");
    rig.addLayer("b");
    bool handled = true;
    captureLog([&] { handled = rig.send("layer/unload", {"1"}); });  // layer number: not accepted
    TEST_ASSERT(!handled);
    TEST_ASSERT(rig.layers->getLayerCount() == 2);
    captureLog([&] { handled = rig.send("layer/unload", {"a"}); });
    TEST_ASSERT(handled);
    TEST_ASSERT(rig.layers->getLayerByCueId("a") == nullptr);
    TEST_ASSERT(rig.layers->getLayerByCueId("b") != nullptr);
    TEST_ASSERT(!rig.send("layer/unload"));
    TEST_ASSERT(rig.layers->getLayerCount() == 1);
    return true;
}

UNIT_TEST(router_remove_takes_the_cue_id_or_the_number_and_logs_it) {
    Rig rig;
    rig.addLayer("a");
    rig.addLayer("b");
    rig.addLayer("c");
    bool handled = false;
    std::string log = captureLog([&] { handled = rig.send("layer/remove", {"b"}); });
    TEST_ASSERT(handled);
    TEST_ASSERT(rig.layers->getLayerByCueId("b") == nullptr);
    TEST_ASSERT(occurrences(log, "Removed layer 2 (cue ID: b)") == 1);
    log = captureLog([&] { handled = rig.send("layer/remove", {"3"}); });
    TEST_ASSERT(handled);
    TEST_ASSERT(rig.layers->getLayerByCueId("c") == nullptr);
    TEST_ASSERT(rig.layers->getLayerCount() == 1);
    log = captureLog([&] { handled = rig.send("layer/remove", {"1f00-gone"}); });
    TEST_ASSERT(!handled);
    TEST_ASSERT(rig.layers->getLayerCount() == 1);
    TEST_ASSERT(occurrences(log, "1f00-gone") == 1);
    TEST_ASSERT(!rig.send("layer/remove"));
    return true;
}

UNIT_TEST(router_duplicate_copies_properties_but_no_media) {
    Rig rig;
    VideoLayer* a = rig.addLayer("a");
    Rig::setInput(a);
    rig.send("layer/a/opacity", {"0.5"});
    rig.send("layer/a/scale", {"2", "3"});
    rig.send("layer/a/rotation", {"15"});
    rig.send("layer/a/blendmode", {"2"});
    TEST_ASSERT(rig.send("layer/duplicate", {"a"}));
    TEST_ASSERT(rig.layers->getLayerCount() == 2);
    VideoLayer* copy = rig.layers->getLayer(2);
    TEST_ASSERT(copy != nullptr && copy != a);
    TEST_ASSERT(copy->getInputSource() == nullptr);
    TEST_ASSERT(close(copy->properties().opacity, 0.5));
    TEST_ASSERT(close(copy->properties().scaleX, 2) && close(copy->properties().scaleY, 3));
    TEST_ASSERT(close(copy->properties().rotation, 15));
    TEST_ASSERT(copy->properties().blendMode == LayerProperties::SCREEN);
    bool handled = true;
    captureLog([&] { handled = rig.send("layer/duplicate", {"gone"}); });
    TEST_ASSERT(!handled);
    TEST_ASSERT(!rig.send("layer/duplicate"));
    TEST_ASSERT(rig.layers->getLayerCount() == 2);
    return true;
}

UNIT_XFAIL(router_duplicate_copies_colour_crop_and_warp,
           "LayerManager::duplicateLayer copies a subset: colour, crop, panorama and corners are dropped") {
    Rig rig;
    rig.addLayer("a");
    rig.send("layer/a/brightness", {"0.5"});
    rig.send("layer/a/crop", {"1", "2", "3", "4"});
    rig.send("layer/a/corner1", {"0.1", "0.2"});
    TEST_ASSERT(rig.send("layer/duplicate", {"a"}));
    const LayerProperties& copy = rig.layers->getLayer(2)->properties();
    TEST_ASSERT(close(copy.colorAdjust.brightness, 0.5));
    TEST_ASSERT(copy.crop.enabled);
    TEST_ASSERT(copy.cornerDeform.enabled);
    return true;
}
