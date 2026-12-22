/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileContributor: Ion Reguera <ion@stagelab.coop>
 */
// MultiOutputRenderer: one composite on the virtual canvas, a region of it blitted to each output
// (display/MultiOutputRenderer.h). The outputs here are offscreen framebuffers.
#include "canvas_support.h"

#include "../../../display/MultiOutputRenderer.h"
#include "../../../display/OutputSnapshot.h"
#include "../../../input/InputSource.h"
#include "../../../layer/OutputFit.h"
#include "../../../layer/VideoLayer.h"
#include "../../../output/OutputSinkManager.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <unistd.h>

using namespace videocomposer;
using namespace canvastest;

namespace {

// A monitor: binds its own framebuffer when made current, and counts its buffer swaps.
class Screen : public OutputSurface {
public:
    Screen(const std::string& name, int width, int height) : target(width, height) {
        info_.name = name;
        info_.width = width;
        info_.height = height;
        target.clear(1.0f, 0.0f, 1.0f, 1.0f);  // magenta: "never drawn"
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    void makeCurrent() override { target.bind(); }
    void releaseCurrent() override {}
    void swapBuffers() override { ++swaps; }
    uint32_t getWidth() const override { return info_.width; }
    uint32_t getHeight() const override { return info_.height; }
    const OutputInfo& getOutputInfo() const override { return info_; }

    Target target;
    int swaps = 0;

private:
    OutputInfo info_;
};

// A live source that always has a new flat white frame.
class WhiteSource : public InputSource {
public:
    WhiteSource(int width, int height) {
        info_.width = width;
        info_.height = height;
        info_.aspect = static_cast<float>(width) / height;
        info_.framerate = 25.0;
        info_.format = PixelFormat::BGRA32;
    }
    bool open(const std::string&) override { return true; }
    void close() override {}
    bool isReady() const override { return true; }
    bool isLiveStream() const override { return true; }
    bool readFrame(int64_t, FrameBuffer& buffer) override {
        if (!buffer.allocate(info_)) return false;
        std::memset(buffer.data(), 255, buffer.size());
        return true;
    }
    bool seek(int64_t) override { return true; }
    FrameInfo getFrameInfo() const override { return info_; }
    int64_t getCurrentFrame() const override { return 0; }
    CodecType detectCodec() const override { return CodecType::SOFTWARE; }
    bool supportsDirectGPUTexture() const override { return false; }
    DecodeBackend getOptimalBackend() const override { return DecodeBackend::CPU_SOFTWARE; }

private:
    FrameInfo info_;
};

struct Frame {
    int width = 0, height = 0;
    PixelFormat format = PixelFormat::YUV420P;
    std::vector<uint8_t> data;
};

class RecordingSink : public OutputSink {
public:
    explicit RecordingSink(std::vector<Frame>* frames) : frames_(frames) {}
    bool open(const std::string&, const OutputSinkConfig&) override { return true; }
    void close() override {}
    bool isReady() const override { return true; }
    bool writeFrame(const FrameData& frame) override {
        frames_->push_back({frame.width, frame.height, frame.format,
                            std::vector<uint8_t>(frame.data, frame.data + frame.size)});
        return true;
    }
    Type getType() const override { return Type::FILE; }
    std::string getId() const override { return "canvas-test"; }
    std::string getDescription() const override { return "records frames"; }

private:
    std::vector<Frame>* frames_;
};

bool start(MultiOutputRenderer& renderer) {
    GLTestContext* gl = GLTestContext::get();
    return renderer.init(gl->display(), gl->context());
}

// Draw straight into the canvas, standing in for the compositor; render(recomposite=false) then shows it.
void paint(MultiOutputRenderer& renderer, int x, int y, int w, int h, float r, float g, float b) {
    glBindFramebuffer(GL_FRAMEBUFFER, renderer.getCanvas()->getFBO());
    glEnable(GL_SCISSOR_TEST);
    glScissor(x, y, w, h);
    glClearColor(r, g, b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void show(MultiOutputRenderer& renderer, const std::vector<OutputSurface*>* only = nullptr) {
    LayerManager layers;
    renderer.render(&layers, nullptr, only, false);
}

bool shows(const Screen& screen, int r, int g, int b) {
    const int w = static_cast<int>(screen.getWidth());
    const int h = static_cast<int>(screen.getHeight());
    return nearRgb(screen.target.pixel(0, 0), r, g, b, 1) && nearRgb(screen.target.pixel(w / 2, h / 2), r, g, b, 1) &&
           nearRgb(screen.target.pixel(w - 1, h - 1), r, g, b, 1);
}

// Two 32x24 outputs side by side; the left half of the canvas red, the right half blue.
struct Pair {
    MultiOutputRenderer renderer;
    Screen left{"HDMI-A-1", 32, 24};
    Screen right{"HDMI-A-2", 32, 24};
    bool ready = false;
    std::vector<OutputRegion> regions{OutputRegion::createDefault("HDMI-A-1", 32, 24, 0, 0),
                                      OutputRegion::createDefault("HDMI-A-2", 32, 24, 32, 0)};
    bool setUp() {
        if (!start(renderer)) return false;
        renderer.configureOutputs(regions, {&left, &right});
        if (renderer.getCanvasWidth() != 64 || renderer.getCanvasHeight() != 24) return false;
        paint(renderer, 0, 0, 32, 24, 1, 0, 0);
        paint(renderer, 32, 0, 32, 24, 0, 0, 1);
        return true;
    }
};

}  // namespace

UNIT_TEST(canvas_multi_init_reads_the_gpu_limit_and_can_be_repeated) {
    CANVAS_REQUIRE_GL();
    MultiOutputRenderer renderer;
    TEST_ASSERT(!renderer.isInitialized());
    TEST_ASSERT_EQ(renderer.getCanvasWidth(), 0);
    TEST_ASSERT_EQ(renderer.getCanvasHeight(), 0);
    TEST_ASSERT_EQ(renderer.canvasSizeLimit(), 0);
    TEST_ASSERT(start(renderer));
    TEST_ASSERT(renderer.isInitialized());
    TEST_ASSERT(renderer.isVirtualCanvasMode());
    TEST_ASSERT(renderer.getCanvas() != nullptr);
    TEST_ASSERT(renderer.getRenderer() != nullptr);
    TEST_ASSERT(renderer.colorProgramAvailable());

    GLint texture = 0, renderbuffer = 0, viewport[2] = {0, 0};
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &texture);
    glGetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &renderbuffer);
    glGetIntegerv(GL_MAX_VIEWPORT_DIMS, viewport);
    TEST_ASSERT_EQ(renderer.canvasSizeLimit(), std::min({texture, renderbuffer, viewport[0], viewport[1]}));

    VirtualCanvas* canvas = renderer.getCanvas();
    TEST_ASSERT(start(renderer));
    TEST_ASSERT_EQ(renderer.getCanvas(), canvas);

    renderer.cleanup();
    TEST_ASSERT(!renderer.isInitialized());
    TEST_ASSERT(renderer.getCanvas() == nullptr);
    TEST_ASSERT(!renderer.colorProgramAvailable());
    renderer.reconfigureCanvas();  // nothing to do, must not crash
    TEST_ASSERT(start(renderer));
    return true;
}

UNIT_TEST(canvas_multi_each_output_shows_its_region) {
    CANVAS_REQUIRE_GL();
    Pair pair;
    TEST_ASSERT(pair.setUp());
    TEST_ASSERT_EQ(pair.renderer.getOutputCount(), static_cast<size_t>(2));
    show(pair.renderer);
    TEST_ASSERT(shows(pair.left, 255, 0, 0));
    TEST_ASSERT(shows(pair.right, 0, 0, 255));
    TEST_ASSERT_EQ(pair.left.swaps, 1);
    TEST_ASSERT_EQ(pair.right.swaps, 1);
    TEST_ASSERT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
    return true;
}

UNIT_TEST(canvas_multi_render_touches_only_the_surfaces_asked_for) {
    CANVAS_REQUIRE_GL();
    Pair pair;
    TEST_ASSERT(pair.setUp());
    const std::vector<OutputSurface*> only{&pair.right};
    show(pair.renderer, &only);
    TEST_ASSERT_EQ(pair.left.swaps, 0);
    TEST_ASSERT_EQ(pair.right.swaps, 1);
    TEST_ASSERT(shows(pair.left, 255, 0, 255));  // still the never-drawn picture
    TEST_ASSERT(shows(pair.right, 0, 0, 255));
    const std::vector<OutputSurface*> none;
    show(pair.renderer, &none);
    TEST_ASSERT_EQ(pair.left.swaps + pair.right.swaps, 1);
    return true;
}

UNIT_TEST(canvas_multi_disabled_output_is_black_but_still_swapped) {
    CANVAS_REQUIRE_GL();
    Pair pair;
    pair.regions[1].enabled = false;
    TEST_ASSERT(pair.setUp());
    show(pair.renderer);
    TEST_ASSERT(shows(pair.left, 255, 0, 0));
    TEST_ASSERT(shows(pair.right, 0, 0, 0));
    TEST_ASSERT_EQ(pair.right.swaps, 1);
    // and it is left alone when it is not part of the pass
    const std::vector<OutputSurface*> only{&pair.left};
    show(pair.renderer, &only);
    TEST_ASSERT_EQ(pair.right.swaps, 1);
    return true;
}

UNIT_TEST(canvas_multi_render_composites_a_fresh_canvas_unless_told_not_to) {
    CANVAS_REQUIRE_GL();
    Pair pair;
    TEST_ASSERT(pair.setUp());
    LayerManager layers;
    pair.renderer.render(&layers, nullptr, nullptr, false);
    TEST_ASSERT(shows(pair.left, 255, 0, 0));
    pair.renderer.render(&layers);  // no layers: the composite is black
    TEST_ASSERT(shows(pair.left, 0, 0, 0));
    TEST_ASSERT(shows(pair.right, 0, 0, 0));
    pair.renderer.render(&layers, nullptr, nullptr, false);
    TEST_ASSERT(shows(pair.left, 0, 0, 0));
    return true;
}

UNIT_TEST(canvas_multi_layer_fitted_to_a_region_appears_on_that_output_only) {
    CANVAS_REQUIRE_GL();
    // Side by side and stacked: place a layer as /fit_output does (layer/OutputFit.h) and look at both outputs.
    for (const bool stacked : {false, true}) {
        for (int chosen = 0; chosen < 2; ++chosen) {
            MultiOutputRenderer renderer;
            TEST_ASSERT(start(renderer));
            Screen a("A", 64, 36), b("B", 64, 36);
            std::vector<OutputRegion> regions{
                OutputRegion::createDefault("A", 64, 36, 0, 0),
                OutputRegion::createDefault("B", 64, 36, stacked ? 0 : 64, stacked ? 36 : 0)};
            renderer.configureOutputs(regions, {&a, &b});
            const int canvasW = stacked ? 64 : 128;
            const int canvasH = stacked ? 72 : 36;
            TEST_ASSERT_EQ(renderer.getCanvasWidth(), canvasW);
            TEST_ASSERT_EQ(renderer.getCanvasHeight(), canvasH);

            LayerManager layers;
            auto owned = std::make_unique<VideoLayer>();
            VideoLayer* layer = owned.get();
            layer->setInputSource(std::make_unique<WhiteSource>(64, 36));
            layer->setLayerId(7001 + chosen);
            layer->properties().visible = true;
            const OutputRegion& r = regions[chosen];
            const FitPlacement p = computeOutputFit(
                FitRegion{r.name, r.canvasX, r.canvasY, r.canvasWidth, r.canvasHeight}, canvasW, canvasH, 64, 36,
                FitMode::Fill);
            layer->properties().x = p.x;
            layer->properties().y = p.y;
            layer->properties().scaleX = layer->properties().scaleY = static_cast<float>(p.scale);
            layer->update();
            TEST_ASSERT(layers.addLayer(std::move(owned)) >= 0);
            renderer.render(&layers);
            TEST_ASSERT(shows(chosen == 0 ? a : b, 255, 255, 255));
            TEST_ASSERT(shows(chosen == 0 ? b : a, 0, 0, 0));
        }
    }
    return true;
}

UNIT_TEST(canvas_multi_rejects_a_region_and_surface_count_mismatch) {
    CANVAS_REQUIRE_GL();
    Pair pair;
    TEST_ASSERT(pair.setUp());
    pair.renderer.configureOutputs(pair.regions, {&pair.left});
    pair.renderer.configureOutputs({}, {&pair.left});
    TEST_ASSERT_EQ(pair.renderer.getOutputCount(), static_cast<size_t>(2));
    TEST_ASSERT_EQ(pair.renderer.getCanvasWidth(), 64);
    show(pair.renderer);
    TEST_ASSERT(shows(pair.right, 0, 0, 255));
    return true;
}

UNIT_TEST(canvas_multi_canvas_is_the_bounding_box_of_the_regions) {
    CANVAS_REQUIRE_GL();
    MultiOutputRenderer renderer;
    TEST_ASSERT(start(renderer));
    Screen a("A", 40, 30), b("B", 20, 10);
    renderer.configureOutputs({OutputRegion::createDefault("A", 40, 30, 0, 0),
                               OutputRegion::createDefault("B", 20, 10, 100, 50)},
                              {&a, &b});
    TEST_ASSERT_EQ(renderer.getCanvasWidth(), 120);
    TEST_ASSERT_EQ(renderer.getCanvasHeight(), 60);
    renderer.configureOutputs({OutputRegion::createDefault("A", 40, 30, 0, 0)}, {&a});  // unplugged one output
    TEST_ASSERT_EQ(renderer.getCanvasWidth(), 40);
    TEST_ASSERT_EQ(renderer.getCanvasHeight(), 30);
    TEST_ASSERT_EQ(renderer.getOutputCount(), static_cast<size_t>(1));
    return true;
}

UNIT_TEST(canvas_multi_canvas_follows_the_declared_layout) {
    CANVAS_REQUIRE_GL();
    MultiOutputRenderer renderer;
    TEST_ASSERT(start(renderer));
    Screen a("HDMI-A-1", 64, 32);
    const std::vector<OutputRegion> regions{OutputRegion::createDefault("HDMI-A-1", 64, 32)};
    // a second, unplugged output is declared to the right: it still counts
    renderer.setDeclaredLayout(canvas::plainSections("[output:HDMI-A-1]\ncanvas_region=0,0,64,32\n"
                                                     "[output:HDMI-A-2]\ncanvas_region=64,0,64,48\n"));
    renderer.configureOutputs(regions, {&a});
    TEST_ASSERT_EQ(renderer.getCanvasWidth(), 128);
    TEST_ASSERT_EQ(renderer.getCanvasHeight(), 48);

    // beyond what the GPU can hold: the driven outputs' canvas
    const std::string huge = "[output:HDMI-A-2]\ncanvas_region=" + std::to_string(renderer.canvasSizeLimit()) +
                             ",0,64,32\n";
    renderer.setDeclaredLayout(canvas::plainSections(huge));
    renderer.reconfigureCanvas();
    TEST_ASSERT_EQ(renderer.getCanvasWidth(), 64);
    TEST_ASSERT_EQ(renderer.getCanvasHeight(), 32);

    renderer.setDeclaredLayout(std::nullopt);
    renderer.reconfigureCanvas();
    TEST_ASSERT_EQ(renderer.getCanvasWidth(), 64);
    TEST_ASSERT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
    return true;
}

UNIT_TEST(canvas_multi_region_beyond_the_gpu_limit_gives_no_canvas) {
    CANVAS_REQUIRE_GL();
    MultiOutputRenderer renderer;
    TEST_ASSERT(start(renderer));
    Screen a("A", 16, 16);
    renderer.configureOutputs({OutputRegion::createDefault("A", 16, 16, renderer.canvasSizeLimit(), 0)}, {&a});
    while (glGetError() != GL_NO_ERROR) {
    }
    TEST_ASSERT_EQ(renderer.getCanvasWidth(), 0);
    TEST_ASSERT_EQ(renderer.getCanvas()->getFBO(), 0u);
    renderer.configureOutputs({OutputRegion::createDefault("A", 16, 16)}, {&a});  // a sane layout recovers
    TEST_ASSERT_EQ(renderer.getCanvasWidth(), 16);
    return true;
}

UNIT_TEST(canvas_multi_output_color_changes_one_output_without_reconfiguring) {
    CANVAS_REQUIRE_GL();
    Pair pair;
    TEST_ASSERT(pair.setUp());
    const GLuint canvasTexture = pair.renderer.getCanvas()->getTexture();
    OutputColor color;
    color.contrast = 0.0f;  // flat mid grey
    auto state = std::make_shared<ColorDrawState>();
    TEST_ASSERT(pair.renderer.setOutputColor("HDMI-A-2", color, nullptr, state));
    TEST_ASSERT(!pair.renderer.setOutputColor("DP-7", color, nullptr, state));
    TEST_ASSERT(!pair.renderer.setOutputColor("", color, nullptr, state));
    show(pair.renderer);
    TEST_ASSERT(shows(pair.left, 255, 0, 0));
    TEST_ASSERT(shows(pair.right, 128, 128, 128));
    TEST_ASSERT(state->checked);
    TEST_ASSERT_EQ(pair.renderer.getCanvas()->getTexture(), canvasTexture);  // same canvas, same picture

    pair.renderer.reconfigureCanvas();  // colour survives it
    paint(pair.renderer, 32, 0, 32, 24, 0, 0, 1);
    show(pair.renderer);
    TEST_ASSERT(shows(pair.right, 128, 128, 128));
    return true;
}

UNIT_TEST(canvas_multi_replaced_lut_is_freed_at_the_next_pass) {
    CANVAS_REQUIRE_GL();
    Pair pair;
    TEST_ASSERT(pair.setUp());
    std::string error;
    auto lut = OutputLutTexture::create(invertLut(2), error);
    TEST_ASSERT(lut != nullptr);
    const GLuint name = lut->texture();
    TEST_ASSERT(pair.renderer.setOutputColor("HDMI-A-1", OutputColor{}, lut, std::make_shared<ColorDrawState>()));
    lut.reset();
    show(pair.renderer);
    TEST_ASSERT(shows(pair.left, 0, 255, 255));  // red inverted
    TEST_ASSERT(pair.renderer.setOutputColor("HDMI-A-1", OutputColor{}, nullptr,
                                             std::make_shared<ColorDrawState>()));
    TEST_ASSERT(glIsTexture(name));
    show(pair.renderer);
    TEST_ASSERT(!glIsTexture(name));
    TEST_ASSERT(shows(pair.left, 255, 0, 0));
    return true;
}

UNIT_TEST(canvas_multi_surfaces_are_queried_and_presented_by_index) {
    CANVAS_REQUIRE_GL();
    MultiOutputRenderer renderer;
    TEST_ASSERT(start(renderer));
    Screen a("HDMI-A-1", 16, 16);
    renderer.configureOutputs({OutputRegion::createDefault("HDMI-A-1", 16, 16),
                               OutputRegion::createDefault("DP-1", 16, 16, 16, 0)},
                              {&a, nullptr});  // a region with no surface still belongs to the canvas
    TEST_ASSERT_EQ(renderer.getCanvasWidth(), 32);
    TEST_ASSERT(renderer.getOutputInfo(0) != nullptr);
    TEST_ASSERT(renderer.getOutputInfo(0)->name == "HDMI-A-1");
    TEST_ASSERT(renderer.getOutputInfo(1) == nullptr);
    TEST_ASSERT(renderer.getOutputInfo(2) == nullptr);
    TEST_ASSERT(renderer.getOutputInfo(-1) == nullptr);
    renderer.presentAll();
    TEST_ASSERT_EQ(a.swaps, 1);
    show(renderer);
    TEST_ASSERT_EQ(a.swaps, 2);
    return true;
}

UNIT_TEST(canvas_multi_render_without_init_or_outputs_does_nothing) {
    CANVAS_REQUIRE_GL();
    MultiOutputRenderer renderer;
    Screen a("A", 16, 16);
    renderer.configureOutputs({OutputRegion::createDefault("A", 16, 16)}, {&a});  // before init: no canvas
    TEST_ASSERT_EQ(renderer.getCanvasWidth(), 0);
    show(renderer);
    TEST_ASSERT_EQ(a.swaps, 0);
    TEST_ASSERT(start(renderer));
    renderer.configureOutputs({}, {});
    show(renderer);
    TEST_ASSERT_EQ(a.swaps, 0);
    TEST_ASSERT(shows(a, 255, 0, 255));
    return true;
}

UNIT_TEST(canvas_multi_sinks_receive_the_canvas_when_capture_is_on) {
    CANVAS_REQUIRE_GL();
    Pair pair;
    TEST_ASSERT(pair.setUp());
    std::vector<Frame> frames;
    OutputSinkManager sinks;
    TEST_ASSERT(sinks.addSink(std::make_unique<RecordingSink>(&frames)));
    pair.renderer.setOutputSinkManager(&sinks);
    LayerManager layers;
    pair.renderer.render(&layers);
    TEST_ASSERT(!pair.renderer.isCaptureEnabled());
    TEST_ASSERT(frames.empty());

    pair.renderer.setCaptureEnabled(true);
    TEST_ASSERT(pair.renderer.isCaptureEnabled());
    show(pair.renderer);  // an unchanged canvas is not captured again
    TEST_ASSERT(frames.empty());

    // a white layer fills the canvas; the second capture hands out the first composite
    auto layer = std::make_unique<VideoLayer>();
    layer->setInputSource(std::make_unique<WhiteSource>(64, 24));
    layer->setLayerId(7100);
    layer->properties().visible = true;
    layer->update();
    TEST_ASSERT(layers.addLayer(std::move(layer)) >= 0);
    pair.renderer.render(&layers);
    TEST_ASSERT(frames.empty());  // nothing has been read into the other buffer yet
    pair.renderer.render(&layers);
    TEST_ASSERT_EQ(frames.size(), static_cast<size_t>(1));
    TEST_ASSERT_EQ(frames[0].width, 64);
    TEST_ASSERT_EQ(frames[0].height, 24);
    TEST_ASSERT(frames[0].format == PixelFormat::RGBA32);
    TEST_ASSERT_EQ(frames[0].data.size(), static_cast<size_t>(64 * 24 * 4));
    TEST_ASSERT_EQ(static_cast<int>(frames[0].data[0]), 255);
    TEST_ASSERT_EQ(static_cast<int>(frames[0].data[frames[0].data.size() - 2]), 255);

    pair.renderer.setCaptureEnabled(false);
    pair.renderer.render(&layers);
    TEST_ASSERT_EQ(frames.size(), static_cast<size_t>(1));
    return true;
}

UNIT_TEST(canvas_multi_capture_resolution_is_honoured) {
    CANVAS_REQUIRE_GL();
    Pair pair;
    TEST_ASSERT(pair.setUp());
    std::vector<Frame> frames;
    OutputSinkManager sinks;
    TEST_ASSERT(sinks.addSink(std::make_unique<RecordingSink>(&frames)));
    pair.renderer.setOutputSinkManager(&sinks);
    pair.renderer.setCaptureEnabled(true);
    pair.renderer.setCaptureResolution(32, 12);
    LayerManager layers;
    pair.renderer.render(&layers);
    pair.renderer.render(&layers);
    TEST_ASSERT(!frames.empty());
    TEST_ASSERT_EQ(frames.back().width, 32);
    TEST_ASSERT_EQ(frames.back().height, 12);
    return true;
}

// "capture enable" without a size means the canvas size, also after an "enable" that gave one.
UNIT_TEST(canvas_multi_capture_enabled_without_a_size_returns_to_the_canvas) {
    CANVAS_REQUIRE_GL();
    Pair pair;
    TEST_ASSERT(pair.setUp());
    std::vector<Frame> frames;
    OutputSinkManager sinks;
    TEST_ASSERT(sinks.addSink(std::make_unique<RecordingSink>(&frames)));
    pair.renderer.setOutputSinkManager(&sinks);
    LayerManager layers;
    pair.renderer.setCaptureEnabled(true, 32, 12);
    pair.renderer.render(&layers);
    pair.renderer.render(&layers);
    TEST_ASSERT(!frames.empty());
    TEST_ASSERT_EQ(frames.back().width, 32);
    TEST_ASSERT_EQ(frames.back().height, 12);

    frames.clear();
    pair.renderer.setCaptureEnabled(false);
    pair.renderer.setCaptureEnabled(true);
    pair.renderer.render(&layers);
    pair.renderer.render(&layers);
    TEST_ASSERT(!frames.empty());
    TEST_ASSERT_EQ(frames.back().width, 64);
    TEST_ASSERT_EQ(frames.back().height, 24);
    return true;
}

UNIT_TEST(canvas_multi_snapshot_records_what_each_output_shows) {
    CANVAS_REQUIRE_GL();
    char dir[] = "/tmp/canvas-snap-XXXXXX";
    TEST_ASSERT(mkdtemp(dir) != nullptr);
    setenv("VIDEOCOMPOSER_SNAPSHOT_DIR", dir, 1);
    OutputSnapshot::installFromEnv();  // once per process; another test may have been first
    unsetenv("VIDEOCOMPOSER_SNAPSHOT_DIR");
    OutputSnapshot::requestForTest();
    if (!OutputSnapshot::enabled()) {
        rmdir(dir);
        UNIT_SKIP("snapshots could not be enabled");
    }
    Pair pair;
    TEST_ASSERT(pair.setUp());
    paint(pair.renderer, 0, 0, 32, 12, 0, 1, 0);  // bottom half of the left output green
    show(pair.renderer);

    // the directory is ours unless snapshots were already on: then the files are under /tmp or that directory
    std::string found;
    for (const std::string base : {std::string(dir), std::string("/tmp")}) {
        for (int round = 1; round < 16 && found.empty(); ++round) {
            const std::string path = base + "/HDMI-A-1-" + std::to_string(round) + ".ppm";
            if (std::ifstream(path).good()) found = path;
        }
        if (!found.empty()) break;
    }
    TEST_ASSERT(!found.empty());
    std::ifstream file(found, std::ios::binary);
    std::string magic;
    int width = 0, height = 0, max = 0;
    file >> magic >> width >> height >> max;
    file.get();
    std::vector<char> pixels(32 * 24 * 3);
    file.read(pixels.data(), static_cast<std::streamsize>(pixels.size()));
    const bool complete = file.good();
    file.close();
    std::remove(found.c_str());
    std::string second = found;
    second.replace(second.find("HDMI-A-1"), 8, "HDMI-A-2");
    const bool both = std::remove(second.c_str()) == 0;
    rmdir(dir);

    TEST_ASSERT(both);
    TEST_ASSERT(complete);
    TEST_ASSERT(magic == "P6");
    TEST_ASSERT_EQ(width, 32);
    TEST_ASSERT_EQ(height, 24);
    // PPM rows run top-down: red in the first row, green in the last
    TEST_ASSERT_EQ(static_cast<unsigned char>(pixels[0]), 255);
    TEST_ASSERT_EQ(static_cast<unsigned char>(pixels[1]), 0);
    TEST_ASSERT_EQ(static_cast<unsigned char>(pixels[23 * 32 * 3]), 0);
    TEST_ASSERT_EQ(static_cast<unsigned char>(pixels[23 * 32 * 3 + 1]), 255);
    return true;
}
