/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// Shared by the renderer tests: still pictures as layers, an offscreen output, and reads in screen coordinates.
// Screen coordinates here have (0, 0) at the TOP left and y growing downwards, as the OSC documentation does.
#ifndef VIDEOCOMPOSER_RENDERFIXTURE_H
#define VIDEOCOMPOSER_RENDERFIXTURE_H

#include "../UnitTest.h"
#include "../common/GLTestContext.h"

#include "../../../display/OpenGLRenderer.h"
#include "../../../input/InputSource.h"
#include "../../../layer/VideoLayer.h"
#include "../../../sync/SyncSource.h"

#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

namespace videocomposer {
namespace unit {
namespace render {

struct Rgba {
    uint8_t r, g, b, a = 255;
};

const Rgba kBlack{0, 0, 0}, kRed{255, 0, 0}, kGreen{0, 255, 0}, kBlue{0, 0, 255}, kWhite{255, 255, 255};

inline FrameInfo frameInfo(int width, int height, PixelFormat format = PixelFormat::BGRA32) {
    FrameInfo info;
    info.width = width;
    info.height = height;
    info.aspect = static_cast<float>(width) / height;
    info.framerate = 25.0;
    info.totalFrames = 250;
    info.format = format;
    return info;
}

// paint(x, y) gives the colour of the pixel at column x, row y (row 0 on top), in the byte order of `format`
// (BGRA32 or RGBA32).
template <class Paint>
FrameBuffer picture(int width, int height, Paint paint, PixelFormat format = PixelFormat::BGRA32) {
    FrameBuffer frame;
    frame.allocate(frameInfo(width, height, format));
    const bool bgr = format == PixelFormat::BGRA32;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const Rgba c = paint(x, y);
            uint8_t* p = frame.data() + (static_cast<size_t>(y) * width + x) * 4;
            p[0] = bgr ? c.b : c.r;
            p[1] = c.g;
            p[2] = bgr ? c.r : c.b;
            p[3] = c.a;
        }
    }
    return frame;
}

inline FrameBuffer solid(int width, int height, Rgba colour) {
    return picture(width, height, [colour](int, int) { return colour; });
}

// Top left red, top right green, bottom left blue, bottom right white.
inline FrameBuffer quadrants(int width, int height) {
    return picture(width, height, [width, height](int x, int y) {
        if (y < height / 2) return x < width / 2 ? kRed : kGreen;
        return x < width / 2 ? kBlue : kWhite;
    });
}

// A file source whose every frame is the current picture.
class StillSource : public InputSource {
public:
    explicit StillSource(const FrameBuffer& frame) : frame_(frame) {}
    FrameBuffer& frame() { return frame_; }

    bool open(const std::string&) override { return true; }
    void close() override {}
    bool isReady() const override { return true; }
    bool readFrame(int64_t, FrameBuffer& out) override {
        if (!out.allocate(frame_.info())) return false;
        std::memcpy(out.data(), frame_.data(), frame_.size());
        return true;
    }
    bool seek(int64_t) override { return true; }
    FrameInfo getFrameInfo() const override { return frame_.info(); }
    int64_t getCurrentFrame() const override { return 0; }
    CodecType detectCodec() const override { return CodecType::SOFTWARE; }
    bool supportsDirectGPUTexture() const override { return false; }
    DecodeBackend getOptimalBackend() const override { return DecodeBackend::CPU_SOFTWARE; }

private:
    FrameBuffer frame_;
};

class FrameClock : public SyncSource {
public:
    int64_t frame = 0;
    bool connect(const char*) override { return true; }
    void disconnect() override {}
    bool isConnected() const override { return true; }
    int64_t pollFrame(uint8_t* rolling) override {
        if (rolling) *rolling = 1;
        return frame;
    }
    int64_t getCurrentFrame() const override { return frame; }
    const char* getName() const override { return "frame-clock"; }
    double getFramerate() const override { return 25.0; }
    long getTimeMs() const override { return static_cast<long>(frame * 40); }
};

// A visible layer showing `content`, loaded the way the application loads it: MTC following and update().
struct Still {
    std::unique_ptr<VideoLayer> layer;
    StillSource* source = nullptr;
    FrameClock* clock = nullptr;

    explicit Still(const FrameBuffer& content, int id = 1) : layer(new VideoLayer()) {
        layer->setLayerId(id);
        source = new StillSource(content);
        clock = new FrameClock();
        layer->setInputSource(std::unique_ptr<InputSource>(source));
        layer->setSyncSource(std::unique_ptr<SyncSource>(clock));
        layer->setMtcFollow(true);
        layer->properties().visible = true;
        layer->update();
    }
    LayerProperties& props() { return layer->properties(); }
    void update() { layer->update(); }
    // The next frame of the source is `content`.
    void next(const FrameBuffer& content) {
        source->frame() = content;
        ++clock->frame;
        layer->update();
    }
    const VideoLayer* get() const { return layer.get(); }
};

// Under systemd (JOURNAL_STREAM set) the logger writes to the journal, where a test cannot read it back.
inline bool logCanBeCaptured() { return std::getenv("JOURNAL_STREAM") == nullptr; }

inline void drainGlErrors() {
    for (int i = 0; i < 32 && glGetError() != GL_NO_ERROR; ++i) {
    }
}

// A renderer drawing into an offscreen output of the given size. Needs a current context.
struct Rig {
    Target target;
    OpenGLRenderer renderer;
    bool initialised = false;

    Rig(int width, int height) : target(width, height) {
        drainGlErrors();
        target.bind();
        initialised = renderer.init();
        renderer.setViewport(0, 0, width, height);
        drainGlErrors();
    }
    bool ok() const { return target.ok() && initialised; }

    void draw(const std::vector<const VideoLayer*>& layers) {
        target.bind();
        renderer.setViewport(0, 0, target.width(), target.height());
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        renderer.compositeLayers(layers);
        drainGlErrors();
    }
    void draw(const Still& still) { draw(std::vector<const VideoLayer*>{still.get()}); }
    // The GPU path, on a black output.
    bool drawGpu(const GPUTextureFrameBuffer& frame, const LayerProperties& props) {
        target.clear(0.0f, 0.0f, 0.0f, 1.0f);
        renderer.setViewport(0, 0, target.width(), target.height());
        const bool drawn = renderer.renderLayerFromGPU(frame, props, frame.info());
        drainGlErrors();
        return drawn;
    }

    std::array<uint8_t, 4> at(int x, int y) const { return target.pixel(x, target.height() - 1 - y); }
    bool shows(int x, int y, Rgba wanted, int tolerance = 4) const {
        const bool ok = nearRgb(at(x, y), wanted.r, wanted.g, wanted.b, tolerance);
        if (!ok) std::fprintf(stderr, "  at screen %d,%d\n", x, y);
        return ok;
    }
};

inline LayerProperties visibleProps() {
    LayerProperties props;
    props.visible = true;
    return props;
}

// An uncompressed RGBA texture holding `paint`, as the software-to-GPU upload builds it.
template <class Paint>
bool gpuPicture(GPUTextureFrameBuffer& out, int width, int height, Paint paint, bool isHap = false) {
    const FrameBuffer frame = picture(width, height, paint, PixelFormat::RGBA32);
    return out.allocate(frameInfo(width, height, PixelFormat::RGBA32), GL_RGBA8, isHap) &&
           out.uploadUncompressedData(frame.data(), frame.size(), width, height, GL_RGBA8);
}

}  // namespace render
}  // namespace unit
}  // namespace videocomposer

#define RENDER_REQUIRE_GL() \
    if (!videocomposer::unit::GLTestContext::get()) UNIT_SKIP("no offscreen OpenGL")
#define RENDER_RIG(name, width, height) \
    RENDER_REQUIRE_GL();                \
    Rig name(width, height);            \
    TEST_ASSERT(name.ok())

#endif  // VIDEOCOMPOSER_RENDERFIXTURE_H
