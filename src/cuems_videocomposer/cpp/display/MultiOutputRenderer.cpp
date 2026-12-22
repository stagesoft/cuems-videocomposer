/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileContributor: Ion Reguera <ion@stagelab.coop>
 *
 * This file is part of cuems-videocomposer.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

/**
 * MultiOutputRenderer.cpp - Multi-output rendering implementation
 * 
 * Uses Virtual Canvas architecture: all layers render to a single FBO,
 * then regions are blitted to physical outputs with blend/warp.
 */

#include "MultiOutputRenderer.h"
#include "OutputLutTexture.h"
#include "../output/OutputSinkManager.h"
#include "../layer/LayerManager.h"
#include "../utils/Logger.h"
#include "OutputSnapshot.h"

#include <GL/glew.h>
#include <GL/gl.h>
#include <cstring>
#include <algorithm>

namespace videocomposer {

MultiOutputRenderer::MultiOutputRenderer() {
}

MultiOutputRenderer::~MultiOutputRenderer() {
    cleanup();
}

#ifdef HAVE_EGL
bool MultiOutputRenderer::init(EGLDisplay eglDisplay, EGLContext eglContext) {
    if (initialized_) {
        LOG_WARNING << "MultiOutputRenderer: Already initialized";
        return true;
    }
    
    // Create Virtual Canvas
    canvas_ = std::make_unique<VirtualCanvas>();
    if (!canvas_->init(eglDisplay, eglContext)) {
        LOG_ERROR << "MultiOutputRenderer: Failed to initialize VirtualCanvas";
        return false;
    }
    
    // Create OpenGL renderer for layer compositing
    renderer_ = std::make_unique<OpenGLRenderer>();
    if (!renderer_->init()) {
        LOG_ERROR << "MultiOutputRenderer: Failed to initialize OpenGLRenderer";
        canvas_.reset();
        return false;
    }
    
    // Create blit shader for output rendering
    blitShader_ = std::make_unique<OutputBlitShader>();
    if (!blitShader_->init()) {
        LOG_ERROR << "MultiOutputRenderer: Failed to initialize OutputBlitShader";
        renderer_.reset();
        canvas_.reset();
        return false;
    }
    
    // The largest canvas this GPU can hold: a declared canvas beyond it is not attempted (1amfwm7hrv0)
    {
        GLint maxTexture = 0, maxRenderbuffer = 0;
        GLint maxViewport[2] = {0, 0};
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTexture);
        glGetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &maxRenderbuffer);
        glGetIntegerv(GL_MAX_VIEWPORT_DIMS, maxViewport);
        int limit = 0;
        for (GLint v : {maxTexture, maxRenderbuffer, maxViewport[0], maxViewport[1]}) {
            if (v > 0 && (limit == 0 || v < limit)) {
                limit = v;
            }
        }
        canvasSizeLimit_ = limit;
        LOG_INFO << "MultiOutputRenderer: largest canvas side this GPU allows: " << limit << " px (texture "
                 << maxTexture << ", renderbuffer " << maxRenderbuffer << ", viewport " << maxViewport[0] << "x"
                 << maxViewport[1] << ")";
    }
    
    initialized_ = true;
    
    LOG_INFO << "MultiOutputRenderer: Initialized with Virtual Canvas mode";
    return true;
}
#endif

void MultiOutputRenderer::configureOutputs(const std::vector<OutputRegion>& regions,
                                           const std::vector<OutputSurface*>& surfaces) {
    if (regions.size() != surfaces.size()) {
        LOG_ERROR << "MultiOutputRenderer: Region/surface count mismatch";
        return;
    }
    
    outputs_.clear();
    outputRegions_ = regions;
    
    for (size_t i = 0; i < surfaces.size(); ++i) {
        OutputState state;
        state.surface = surfaces[i];
        state.region = regions[i];
        outputs_.push_back(std::move(state));
        
        LOG_INFO << "MultiOutputRenderer: Configured output " << i
                 << " (" << regions[i].name << ")"
                 << " canvas: " << regions[i].canvasX << "," << regions[i].canvasY
                 << " " << regions[i].canvasWidth << "x" << regions[i].canvasHeight;
    }
    
    // Reconfigure canvas size
    reconfigureCanvas();
}

void MultiOutputRenderer::reconfigureCanvas() {
    if (!canvas_) {
        return;
    }
    
    std::vector<canvas::Driven> driven;
    for (const auto& output : outputs_) {
        const OutputRegion& r = output.region;
        driven.push_back(canvas::Driven{r.name, canvas::Rect{r.canvasX, r.canvasY, r.canvasWidth, r.canvasHeight}});
    }
    
    const canvas::CanvasChoice choice = canvas::canvasToConfigure(
        declared_ ? &*declared_ : nullptr, driven, canvasSizeLimit_,
        [this](int w, int h) { return canvas_->configure(w, h); });
    
    switch (choice.source) {
        case canvas::CanvasSource::Driven:
            LOG_INFO << "MultiOutputRenderer: Canvas configured to " << canvas::toString(choice.size);
            break;
        case canvas::CanvasSource::Declared:
            LOG_INFO << "MultiOutputRenderer: Canvas configured to " << canvas::toString(choice.size)
                     << " (declared by display.conf; the driven outputs cover " << canvas::toString(choice.driven)
                     << ")";
            break;
        case canvas::CanvasSource::DrivenBeyondLimit:
        case canvas::CanvasSource::DrivenAfterFailure:
            LOG_ERROR << "MultiOutputRenderer: the canvas display.conf declares, " << canvas::toString(choice.wanted)
                      << ", cannot be had: " << choice.reason << ". Using the driven outputs' "
                      << canvas::toString(choice.driven)
                      << " instead: the engine's canvas and this one differ, so cues are misplaced";
            LOG_INFO << "MultiOutputRenderer: Canvas configured to " << canvas::toString(choice.size);
            break;
        case canvas::CanvasSource::None:
            if (choice.driven.valid()) {
                LOG_ERROR << "MultiOutputRenderer: no canvas could be allocated (the driven outputs need "
                          << canvas::toString(choice.driven) << ")";
            }
            break;
    }
}

void MultiOutputRenderer::cleanup() {
    blitShader_.reset();
    renderer_.reset();
    canvas_.reset();
    
    outputs_.clear();
    outputRegions_.clear();
    
    initialized_ = false;
}

void MultiOutputRenderer::setOutputSinkManager(OutputSinkManager* sinkManager) {
    outputSinkManager_ = sinkManager;
}

void MultiOutputRenderer::setCaptureEnabled(bool enabled, int width, int height) {
    captureEnabled_ = enabled;
    if (enabled) {
        setCaptureResolution(width, height);  // none given: the canvas size, not the one of an earlier enable
    }
}

void MultiOutputRenderer::setCaptureResolution(int width, int height) {
    captureWidth_ = width;
    captureHeight_ = height;
}

void MultiOutputRenderer::render(LayerManager* layerManager, OSDManager* osdManager,
                                 const std::vector<OutputSurface*>* onlySurfaces,
                                 bool recomposite) {
    if (!initialized_ || outputs_.empty() || !canvas_) {
        return;
    }
    
    // Step 1: Render all layers to virtual canvas. Skipped when the caller
    // says the canvas is still current -- the FBO keeps its contents, so the
    // blits below simply reuse the last composite.
    if (recomposite) {
        renderToCanvas(layerManager, osdManager);
    }
    
    // Step 2: Blit canvas regions to each output
    blitToOutputs(onlySurfaces);
    
    // Step 3: Capture for virtual outputs (sinks). Tied to the composite:
    // capturing an unchanged canvas would just duplicate the previous frame.
    if (recomposite && captureEnabled_ && outputSinkManager_) {
        captureForVirtualOutputs();
    }

    // Step 4: Delete the textures the renderer deferred this frame, after the
    // swaps (same place X11/Wayland do it). Without this the DRM path never
    // drains texturesToDelete_ and every resized CPU-path texture is kept.
    //
    // Only with a context current. cleanupDeferredTextures() clears its list
    // whether or not glDeleteTextures took effect, so with no context the
    // deletes would be silently lost and the textures kept for good - the same
    // failure as a no-op delete in ~VaapiInterop (869en65tm). Today the last
    // output's context is still current here, but that is a side effect of not
    // releasing it between outputs, so check instead of relying on it. Skipped
    // frames just retry: the list is kept. (EGL check: this is the DRM path;
    // the GLX backends do their own drain.)
    if (renderer_ && eglGetCurrentContext() != EGL_NO_CONTEXT) {
        renderer_->cleanupDeferredTextures();
    }
}

void MultiOutputRenderer::renderToCanvas(LayerManager* layerManager, OSDManager* osdManager) {
    if (!canvas_ || !renderer_) {
        return;
    }
    
    // Begin rendering to canvas
    canvas_->beginFrame();
    
    // Set viewport to full canvas
    renderer_->setViewport(0, 0, canvas_->getWidth(), canvas_->getHeight());
    
    // Get all layers sorted by z-order
    auto layers = layerManager->getLayersSortedByZOrder();
    
    // Convert to const vector (reuse scratch buffer to avoid per-frame alloc)
    constLayersScratch_.clear();
    constLayersScratch_.reserve(layers.size());
    for (auto* layer : layers) {
        constLayersScratch_.push_back(layer);
    }

    // Composite all layers
    renderer_->compositeLayers(constLayersScratch_);
    
    // Render OSD if available
    // TODO: OSD rendering to canvas
    (void)osdManager;
    
    // End canvas rendering
    canvas_->endFrame();
}

void MultiOutputRenderer::blitToOutputs(const std::vector<OutputSurface*>* onlySurfaces) {
    if (!blitShader_ || !canvas_) {
        return;
    }
    
    for (auto& output : outputs_) {
        if (output.surface) {
            // Outputs left out of this pass must not swap either -- a swap
            // with no flip behind it locks a GBM buffer that never comes back.
            // That includes the disabled-region branch below, which swaps a
            // cleared buffer purely to keep the atomic commit happy.
            if (onlySurfaces &&
                std::find(onlySurfaces->begin(), onlySurfaces->end(), output.surface)
                    == onlySurfaces->end()) {
                continue;
            }
            if (output.region.enabled) {
                blitToOutput(output);
            } else {
                // Still need to swap buffers for atomic modesetting to work
                // (all surfaces must have front buffers available)
                output.surface->makeCurrent();
                glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
                glClear(GL_COLOR_BUFFER_BIT);
                output.surface->swapBuffers();
            }
        }
    }

    // Delete the LUT textures whose last region copy went away since the last
    // frame (OutputLutTexture's destructor only queues them). Once per frame,
    // and only with the context current: without one the deletes would be
    // silent no-ops, so the list is kept for the next frame instead.
    if (eglGetCurrentContext() != EGL_NO_CONTEXT) {
        OutputLutTexture::drainDeferred(true);
    }

    if (OutputSnapshot::enabled()) {
        size_t enabledOutputs = 0;
        for (const auto& output : outputs_) {
            if (output.surface && output.region.enabled) {
                ++enabledOutputs;
            }
        }
        OutputSnapshot::endPass(enabledOutputs);
    }
}

void MultiOutputRenderer::blitToOutput(OutputState& output) {
    if (!output.surface || !blitShader_ || !canvas_) {
        return;
    }

    // Make output surface current
    output.surface->makeCurrent();
    
    // Set viewport to output size
    glViewport(0, 0, output.region.physicalWidth, output.region.physicalHeight);
    
    // Clear to black
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    
    // Blit canvas region to output with blend/warp
    blitShader_->blit(
        canvas_->getTexture(),
        canvas_->getWidth(),
        canvas_->getHeight(),
        output.region
    );

    if (OutputSnapshot::wanted(output.region.name)) {
        OutputSnapshot::capture(output.region.name, output.region.physicalWidth,
                                output.region.physicalHeight);
    }

    // Swap buffers
    output.surface->swapBuffers();

    // NOTE: Page flips are now handled by DRMBackend for atomic modesetting support
    // This allows all outputs to flip on the same vsync for 60fps dual-output
    //
    // Do NOT call releaseCurrent() here — on Intel Mesa with 3+ GBM surfaces,
    // fully unbinding the EGL context between outputs (eglMakeCurrent with
    // EGL_NO_SURFACE) can prevent the next makeCurrent from functioning
    // correctly.  The next output's makeCurrent() implicitly unbinds the
    // previous surface, which is both correct and avoids the driver issue.
}


void MultiOutputRenderer::presentAll() {
    for (auto& output : outputs_) {
        if (output.surface) {
            output.surface->swapBuffers();
        }
    }
}

const OutputInfo* MultiOutputRenderer::getOutputInfo(int index) const {
    if (index < 0 || index >= static_cast<int>(outputs_.size())) {
        return nullptr;
    }
    if (!outputs_[index].surface) {
        return nullptr;
    }
    return &outputs_[index].surface->getOutputInfo();
}

void MultiOutputRenderer::captureForVirtualOutputs() {
    if (!outputSinkManager_ || !canvas_) {
        return;
    }
    
    // Start async capture from canvas (double-buffered PBO)
    const bool scaled = captureWidth_ > 0 && captureHeight_ > 0;
    canvas_->startAsyncCapture(scaled ? captureWidth_ : 0, scaled ? captureHeight_ : 0);
    
    // Check if previous capture is ready
    if (canvas_->isAsyncCaptureReady()) {
        // Allocate frame data
        int width = scaled ? captureWidth_ : canvas_->getWidth();
        int height = scaled ? captureHeight_ : canvas_->getHeight();
        size_t bufferSize = static_cast<size_t>(width * height * 4);
        
        FrameData frame;
        frame.width = width;
        frame.height = height;
        frame.format = PixelFormat::RGBA32;
        frame.size = bufferSize;
        frame.data = new uint8_t[bufferSize];
        frame.ownsData = true;
        
        if (canvas_->getAsyncCaptureResult(frame.data, bufferSize)) {
            outputSinkManager_->writeFrameToAll(frame);
        }
    }
}

int MultiOutputRenderer::findOutputByName(const std::string& name) const {
    for (size_t i = 0; i < outputs_.size(); ++i) {
        if (outputs_[i].surface && 
            outputs_[i].surface->getOutputInfo().name == name) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool MultiOutputRenderer::setOutputColor(const std::string& name, const OutputColor& color,
                                         const std::shared_ptr<OutputLutTexture>& lut,
                                         const std::shared_ptr<ColorDrawState>& colorDraw) {
    // Both copies, matched by region name (the owner's name), so the blit pass and
    // whatever reads outputRegions_ agree. A replaced LUT drops its last reference
    // here; its texture is deleted by the drain at the end of the next blit pass.
    bool found = false;
    for (auto& output : outputs_) {
        if (output.region.name == name) {
            output.region.color = color;
            output.region.lut = lut;
            output.region.colorDraw = colorDraw;
            found = true;
        }
    }
    for (auto& region : outputRegions_) {
        if (region.name == name) {
            region.color = color;
            region.lut = lut;
            region.colorDraw = colorDraw;
            found = true;
        }
    }
    return found;
}

} // namespace videocomposer

