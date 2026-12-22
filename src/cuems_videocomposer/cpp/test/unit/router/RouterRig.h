/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// Support for the RemoteCommandRouter tests: a real VideoComposerApplication that is never initialised, given a
// fake display backend and real layer, OSD and configuration objects; a fake input source; a log capture.
#ifndef VIDEOCOMPOSER_UNIT_ROUTER_RIG_H
#define VIDEOCOMPOSER_UNIT_ROUTER_RIG_H

#include "../UnitTest.h"

#include "VideoComposerApplication.h"
#include "config/ConfigurationManager.h"
#include "display/DisplayBackend.h"
#include "display/OpenGLRenderer.h"
#include "input/InputSource.h"
#include "layer/LayerManager.h"
#include "layer/VideoLayer.h"
#include "osd/OSDManager.h"
#include "remote/RemoteCommandRouter.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace videocomposer {
namespace unit {
namespace router {

// A display backend that records what it is asked. Its renderer is never initialised: only the master
// properties it holds are used.
class FakeBackend : public DisplayBackend {
public:
    OpenGLRenderer renderer;
    std::vector<OutputInfo> outputs;
    std::vector<OutputRegion> regions;
    int canvasWidth = 0;
    int canvasHeight = 0;
    bool accept = true;              // what the configure/save/load calls answer
    bool capture = false;
    std::vector<std::string> calls;  // one line per changing call

    bool openWindow() override { return true; }
    void closeWindow() override {}
    bool isWindowOpen() const override { return true; }
    void render(LayerManager*, OSDManager*) override {}
    void handleEvents() override {}
    void resize(unsigned int, unsigned int) override {}
    void getWindowSize(unsigned int* w, unsigned int* h) const override { *w = canvasWidth; *h = canvasHeight; }
    void setPosition(int, int) override {}
    void getWindowPos(int* x, int* y) const override { *x = 0; *y = 0; }
    void setFullscreen(int) override {}
    bool getFullscreen() const override { return false; }
    void setOnTop(int) override {}
    bool getOnTop() const override { return false; }
    bool supportsMultiDisplay() const override { return true; }
    OpenGLRenderer* getRenderer() override { return &renderer; }
    std::vector<OutputInfo> getOutputs() const override { return outputs; }
    std::vector<OutputRegion> getCanvasRegions() const override { return regions; }
    bool getCanvasSize(int& w, int& h) const override {
        w = canvasWidth;
        h = canvasHeight;
        return w > 0 && h > 0;
    }
    bool configureOutputRegion(const std::string& name, int x, int y, int w, int h) override;
    bool configureOutputBlend(const std::string& name, float l, float r, float t, float b, float gamma) override;
    bool setOutputMode(const std::string& name, int w, int h, double refresh) override;
    bool setResolutionMode(const std::string& mode) override;
    bool saveConfiguration(const std::string& path) override;
    bool loadConfiguration(const std::string& path) override;
    void setCaptureEnabled(bool enabled, int w, int h) override;
    bool isCaptureEnabled() const override { return capture; }
};

// An input source with a chosen geometry; it never delivers pixels.
class FakeInput : public InputSource {
public:
    FrameInfo info;
    bool fourK = false;
    std::vector<int64_t> seeks;

    FakeInput(int width = 1920, int height = 1080, double fps = 25.0, int64_t frames = 100) {
        info.width = width;
        info.height = height;
        info.aspect = static_cast<float>(width) / static_cast<float>(height);
        info.framerate = fps;
        info.totalFrames = frames;
    }
    bool open(const std::string&) override { return true; }
    void close() override {}
    bool isReady() const override { return true; }
    bool readFrame(int64_t, FrameBuffer&) override { return false; }
    bool seek(int64_t frame) override {
        seeks.push_back(frame);
        return true;
    }
    FrameInfo getFrameInfo() const override { return info; }
    int64_t getCurrentFrame() const override { return seeks.empty() ? -1 : seeks.back(); }
    CodecType detectCodec() const override { return CodecType::SOFTWARE; }
    bool supportsDirectGPUTexture() const override { return false; }
    DecodeBackend getOptimalBackend() const override { return DecodeBackend::CPU_SOFTWARE; }
    bool isFourKClass() const override { return fourK; }
};

// Application + router. The show lock is pointed at a private path, so the machine's own lock cannot
// change a result; lock() / unlock() create and remove that file.
class Rig {
public:
    enum Parts { Full, NoBackend };
    explicit Rig(Parts parts = Full);
    ~Rig();

    VideoComposerApplication app;
    LayerManager* layers = nullptr;          // owned by app
    OSDManager* osd = nullptr;               // owned by app
    ConfigurationManager* config = nullptr;  // owned by app
    FakeBackend* backend = nullptr;          // owned by app, null with NoBackend
    std::unique_ptr<RemoteCommandRouter> router;

    // Routes "/videocomposer/" + path
    bool send(const std::string& path, const std::vector<std::string>& args = {});
    // A layer as layer/load leaves it before the media arrives (hidden, no input)
    VideoLayer* addLayer(const std::string& cueId);
    // Gives the layer an input; returns it for inspection (owned by the layer)
    static FakeInput* setInput(VideoLayer* layer, std::unique_ptr<FakeInput> input = std::make_unique<FakeInput>());

    MasterProperties& master() { return app.renderer().masterProperties(); }
    void setRunning(bool running);
    void lock();
    void unlock();

private:
    std::string lockPath_;
};

// Runs fn with std::cout and std::cerr captured and returns what was written (the program's log). Keep
// assertions outside fn, or their messages are swallowed.
std::string captureLog(const std::function<void()>& fn);
size_t occurrences(const std::string& text, const std::string& needle);

inline bool close(double a, double b, double tolerance = 1e-4) {
    return a - b < tolerance && b - a < tolerance;
}

}  // namespace router
}  // namespace unit
}  // namespace videocomposer

#endif  // VIDEOCOMPOSER_UNIT_ROUTER_RIG_H
