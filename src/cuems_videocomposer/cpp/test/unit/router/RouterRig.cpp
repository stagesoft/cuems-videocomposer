/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "RouterRig.h"

#include "display/ShowLock.h"
#include "utils/Logger.h"

#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <unistd.h>

namespace videocomposer {
namespace unit {
namespace router {

namespace {

// The application takes its components only from initialize(), which needs a display, MIDI and the network.
// An explicit instantiation may name private members, so the tests install their own without changing the
// program.
template <typename Tag, typename Tag::type Member>
struct Expose {
    friend typename Tag::type memberOf(Tag) { return Member; }
};
#define ROUTER_EXPOSE(tag, type_, member)                                              \
    struct tag {                                                                       \
        using type = type_ VideoComposerApplication::*;                                \
        friend type memberOf(tag);                                                     \
    };                                                                                 \
    template struct Expose<tag, &VideoComposerApplication::member>;
ROUTER_EXPOSE(BackendTag, std::unique_ptr<DisplayBackend>, displayBackend_)
ROUTER_EXPOSE(LayersTag, std::unique_ptr<LayerManager>, layerManager_)
ROUTER_EXPOSE(OsdTag, std::unique_ptr<OSDManager>, osdManager_)
ROUTER_EXPOSE(ConfigTag, std::unique_ptr<ConfigurationManager>, config_)
ROUTER_EXPOSE(RunningTag, bool, running_)
#undef ROUTER_EXPOSE

// The logger writes to the journal instead of stdout when JOURNAL_STREAM is set; it reads it once.
const int unsetJournal = ::unsetenv("JOURNAL_STREAM");

}  // namespace

bool FakeBackend::configureOutputRegion(const std::string& name, int x, int y, int w, int h) {
    std::ostringstream os;
    os << "region " << name << " " << x << " " << y << " " << w << " " << h;
    calls.push_back(os.str());
    return accept;
}

bool FakeBackend::configureOutputBlend(const std::string& name, float l, float r, float t, float b, float gamma) {
    std::ostringstream os;
    os << "blend " << name << " " << l << " " << r << " " << t << " " << b << " " << gamma;
    calls.push_back(os.str());
    return accept;
}

bool FakeBackend::setOutputMode(const std::string& name, int w, int h, double refresh) {
    std::ostringstream os;
    os << "mode " << name << " " << w << " " << h << " " << refresh;
    calls.push_back(os.str());
    return accept;
}

bool FakeBackend::setResolutionMode(const std::string& mode) {
    calls.push_back("resolution " + mode);
    return accept;
}

bool FakeBackend::saveConfiguration(const std::string& path) {
    calls.push_back("save " + path);
    return accept;
}

bool FakeBackend::loadConfiguration(const std::string& path) {
    calls.push_back("load " + path);
    return accept;
}

void FakeBackend::setCaptureEnabled(bool enabled, int w, int h) {
    capture = enabled;
    std::ostringstream os;
    os << "capture " << enabled << " " << w << " " << h;
    calls.push_back(os.str());
}

Rig::Rig(Parts parts) {
    auto layerManager = std::make_unique<LayerManager>();
    layers = layerManager.get();
    app.*memberOf(LayersTag{}) = std::move(layerManager);
    auto osdManager = std::make_unique<OSDManager>();
    osd = osdManager.get();
    app.*memberOf(OsdTag{}) = std::move(osdManager);
    auto configuration = std::make_unique<ConfigurationManager>();
    config = configuration.get();
    config->setString("hardware_decoder", "software");
    app.*memberOf(ConfigTag{}) = std::move(configuration);
    if (parts == Full) {
        auto fake = std::make_unique<FakeBackend>();
        backend = fake.get();
        app.*memberOf(BackendTag{}) = std::move(fake);
    }
    router = std::make_unique<RemoteCommandRouter>(&app, layers);

    lockPath_ = "/tmp/vc-router-test-" + std::to_string(::getpid()) + ".lock";
    std::remove(lockPath_.c_str());
    setShowLockPathForTesting(lockPath_);
}

Rig::~Rig() {
    std::remove(lockPath_.c_str());
    setShowLockPathForTesting("");
}

bool Rig::send(const std::string& path, const std::vector<std::string>& args) {
    return router->routeCommand("/videocomposer/" + path, args);
}

VideoLayer* Rig::addLayer(const std::string& cueId) {
    layers->addLayerWithId(cueId, std::make_unique<VideoLayer>());
    return layers->getLayerByCueId(cueId);
}

FakeInput* Rig::setInput(VideoLayer* layer, std::unique_ptr<FakeInput> input) {
    FakeInput* raw = input.get();
    layer->setInputSource(std::move(input));
    return raw;
}

void Rig::setRunning(bool running) { app.*memberOf(RunningTag{}) = running; }

void Rig::lock() {
    if (FILE* f = std::fopen(lockPath_.c_str(), "w")) {
        std::fclose(f);
    }
}

void Rig::unlock() { std::remove(lockPath_.c_str()); }

std::string captureLog(const std::function<void()>& fn) {
    Logger& logger = Logger::getInstance();
    const Logger::Level level = logger.getLevel();
    const bool quiet = logger.isQuiet();
    logger.setLevel(Logger::INFO);
    logger.setQuiet(false);
    std::ostringstream sink;
    std::streambuf* out = std::cout.rdbuf(sink.rdbuf());
    std::streambuf* err = std::cerr.rdbuf(sink.rdbuf());
    fn();
    std::cout.rdbuf(out);
    std::cerr.rdbuf(err);
    logger.setLevel(level);
    logger.setQuiet(quiet);
    return sink.str();
}

size_t occurrences(const std::string& text, const std::string& needle) {
    size_t n = 0;
    for (size_t at = text.find(needle); at != std::string::npos; at = text.find(needle, at + 1)) {
        ++n;
    }
    return n;
}

}  // namespace router
}  // namespace unit
}  // namespace videocomposer
