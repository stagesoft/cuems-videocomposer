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
 * MultiOutputRenderer.h - Multi-output rendering orchestration
 * 
 * Part of the Virtual Canvas architecture for cuems-videocomposer.
 * 
 * Renders all layers to a single VirtualCanvas, then blits regions
 * to physical outputs with optional edge blending and warping.
 * 
 * Features:
 * - Single unified canvas for all content (layers can span outputs)
 * - Edge blending for projector overlap
 * - Geometric warping for keystone/curved surfaces
 * - Frame capture for virtual outputs (NDI, streaming)
 * - Synchronized multi-output presentation
 */

#ifndef VIDEOCOMPOSER_MULTIOUTPUTRENDERER_H
#define VIDEOCOMPOSER_MULTIOUTPUTRENDERER_H

#include "OutputInfo.h"
#include "OutputConfig.h"
#include "OutputRegion.h"
#include "VirtualCanvas.h"
#include "OutputBlitShader.h"
#include "CanvasSize.h"
#include "OpenGLRenderer.h"
#include "../layer/LayerManager.h"
#include "../osd/OSDManager.h"
#include <vector>
#include <memory>
#include <optional>
#include <map>
#include <functional>

#ifdef HAVE_EGL
#include <EGL/egl.h>
#endif

namespace videocomposer {

// Forward declarations
class OutputSurface;
class OutputSinkManager;

/**
 * Geometry definitions
 */
struct Rect {
    float x = 0.0f;
    float y = 0.0f;
    float width = 1.0f;
    float height = 1.0f;
    
    static Rect fullFrame() { return Rect{0.0f, 0.0f, 1.0f, 1.0f}; }
    
    bool operator==(const Rect& other) const {
        return x == other.x && y == other.y && 
               width == other.width && height == other.height;
    }
};

/**
 * Blend mode for layer compositing
 */
enum class BlendMode {
    NORMAL,
    ADDITIVE,
    MULTIPLY,
    SCREEN
};

/**
 * Per-layer rendering information for an output
 */
struct LayerRenderInfo {
    int layerId = -1;
    Rect sourceRegion = Rect::fullFrame();  // Region of video to show
    Rect destRegion = Rect::fullFrame();     // Where on output to render
    float opacity = 1.0f;
    BlendMode blendMode = BlendMode::NORMAL;
};

/**
 * Abstract base class for output surfaces
 * Implemented by DRMSurface, WaylandSurface, X11Surface, etc.
 */
class OutputSurface {
public:
    virtual ~OutputSurface() = default;
    
    virtual void makeCurrent() = 0;
    virtual void releaseCurrent() = 0;
    virtual void swapBuffers() = 0;
    
    // Schedule page flip (DRM-specific, no-op for X11/Wayland)
    // Called immediately after swapBuffers to minimize latency
    virtual bool schedulePageFlip() { return true; }
    
    // Page flip synchronization (DRM-specific)
    virtual bool isFlipPending() const { return false; }
    virtual void waitForFlip() {}
    
    virtual uint32_t getWidth() const = 0;
    virtual uint32_t getHeight() const = 0;
    virtual const OutputInfo& getOutputInfo() const = 0;
};

/**
 * MultiOutputRenderer - Orchestrates rendering to multiple displays
 * 
 * Uses VirtualCanvas architecture:
 * 1. All layers render to a single FBO (VirtualCanvas)
 * 2. Regions are blitted to each output with blend/warp via OutputBlitShader
 */
class MultiOutputRenderer {
public:
    MultiOutputRenderer();
    ~MultiOutputRenderer();
    
    // ===== Initialization =====
    
    /**
     * Initialize with EGL context for Virtual Canvas mode
     * This is the preferred initialization method for DRM/KMS.
     * 
     * @param eglDisplay EGL display
     * @param eglContext Shared EGL context (must be current when calling GL functions)
     * @return true on success
     */
#ifdef HAVE_EGL
    bool init(EGLDisplay eglDisplay, EGLContext eglContext);
#endif
    
    /**
     * Configure output regions for Virtual Canvas mode
     * Call after init() to set up output layout.
     * 
     * @param regions Vector of output regions defining canvas layout
     * @param surfaces Corresponding output surfaces (not owned)
     */
    void configureOutputs(const std::vector<OutputRegion>& regions,
                          const std::vector<OutputSurface*>& surfaces);
    
    /**
     * Reconfigure canvas size (call when outputs change). The size is canvas::canvasToConfigure()'s: the driven
     * regions, and the sections display.conf declares when set (1amfwm7hrv0).
     */
    void reconfigureCanvas();
    
    /**
     * display.conf's sections, when this videocomposer uses the file's layout (canvas_layout=custom); nullopt
     * otherwise. Set by the backend before the first configureOutputs(); kept for every later re-configuration.
     */
    void setDeclaredLayout(std::optional<canvas::DeclaredFile> declared) { declared_ = std::move(declared); }
    
    /**
     * The largest canvas side this GPU allows (the smallest of its texture, renderbuffer and viewport limits), read
     * at init(); 0 when unknown.
     */
    int canvasSizeLimit() const { return canvasSizeLimit_; }
    
    /**
     * Cleanup resources
     */
    void cleanup();
    
    /**
     * Check if initialized
     */
    bool isInitialized() const { return initialized_; }
    
    /**
     * Check if using Virtual Canvas mode
     */
    bool isVirtualCanvasMode() const { return true; }
    
    // ===== Virtual Canvas Access =====
    
    /**
     * Get the virtual canvas (for direct access if needed)
     */
    VirtualCanvas* getCanvas() { return canvas_.get(); }
    const VirtualCanvas* getCanvas() const { return canvas_.get(); }

    /**
     * The renderer that composites the canvas (its master properties are the
     * ones that take effect in Virtual Canvas mode)
     */
    OpenGLRenderer* getRenderer() { return renderer_.get(); }
    
    /**
     * Get canvas dimensions
     */
    int getCanvasWidth() const { return canvas_ ? canvas_->getWidth() : 0; }
    int getCanvasHeight() const { return canvas_ ? canvas_->getHeight() : 0; }
    
    // ===== Layer Mapping =====
    
    // ===== Virtual Output Integration =====
    
    /**
     * Set the output sink manager for virtual outputs
     */
    void setOutputSinkManager(OutputSinkManager* sinkManager);
    
    /**
     * Enable or disable frame capture for virtual outputs. width and height give the captured size;
     * without them it is the canvas size.
     */
    void setCaptureEnabled(bool enabled, int width = 0, int height = 0);
    
    /**
     * Check if capture is enabled
     */
    bool isCaptureEnabled() const { return captureEnabled_; }
    
    /**
     * Set capture resolution
     */
    void setCaptureResolution(int width, int height);
    
    // ===== Rendering =====
    
    /**
     * Render all outputs
     * @param layerManager Layer manager with video layers
     * @param osdManager Optional OSD manager
     * @param onlySurfaces When non-null, only these surfaces are blitted and
     *        swapped; the rest keep the buffer they are already scanning out.
     *        Per-surface pacing needs this: a surface that swaps without a
     *        matching flip drains its GBM buffer pool.
     * @param recomposite When false the canvas FBO is reused as-is and only
     *        the blits run. Lets outputs on different refresh rates share one
     *        composite instead of forcing one per loop iteration.
     */
    void render(LayerManager* layerManager, OSDManager* osdManager = nullptr,
                const std::vector<OutputSurface*>* onlySurfaces = nullptr,
                bool recomposite = true);
    
    /**
     * Present all outputs (synchronized swap/flip)
     */
    void presentAll();
    
    // ===== Query =====
    
    /**
     * Get output count
     */
    size_t getOutputCount() const { return outputs_.size(); }
    
    /**
     * Get output info by index
     */
    const OutputInfo* getOutputInfo(int index) const;
    
    /**
     * Whether the per-output color blit program linked (programme phase 3). When
     * false every output is drawn without color, whatever its region carries.
     */
    bool colorProgramAvailable() const {
        return blitShader_ && blitShader_->colorProgramAvailable();
    }
    
    /**
     * Put an output's color on both renderer copies of its region (outputs_[i].region
     * and outputRegions_), without a reconfigure: no FBO or canvas reallocation, so a
     * slider at 10 Hz is cheap. The caller (DRMBackend) has already written the same
     * values on its own regions, the owner that every rebuild copies.
     * @return false when no region has that name
     */
    bool setOutputColor(const std::string& name, const OutputColor& color,
                        const std::shared_ptr<OutputLutTexture>& lut,
                        const std::shared_ptr<ColorDrawState>& colorDraw);
    
private:
    /**
     * Per-output rendering state
     */
    struct OutputState {
        OutputSurface* surface = nullptr;
        OutputRegion region;                      // Canvas region for this output
    };
    
    // Virtual Canvas components
    std::unique_ptr<VirtualCanvas> canvas_;
    std::unique_ptr<OutputBlitShader> blitShader_;
    
    std::vector<OutputState> outputs_;
    std::vector<OutputRegion> outputRegions_;     // Output regions in canvas
    std::unique_ptr<OpenGLRenderer> renderer_;

    // Scratch buffer reused by renderToCanvas() to avoid per-frame heap
    // allocation when materializing the const VideoLayer* list for compositing.
    std::vector<const VideoLayer*> constLayersScratch_;

    // Virtual output capture
    OutputSinkManager* outputSinkManager_ = nullptr;  // Not owned
    int captureWidth_ = 0;
    int captureHeight_ = 0;
    bool captureEnabled_ = false;
    
    bool initialized_ = false;
    
    std::optional<canvas::DeclaredFile> declared_;  // setDeclaredLayout()
    int canvasSizeLimit_ = 0;                       // read at init()
    
    // ===== Private Methods =====
    
    /**
     * Render all layers to the virtual canvas
     */
    void renderToCanvas(LayerManager* layerManager, OSDManager* osdManager);
    
    /**
     * Blit canvas regions to all outputs
     */
    void blitToOutputs(const std::vector<OutputSurface*>* onlySurfaces);
    
    /**
     * Blit canvas region to a single output
     */
    void blitToOutput(OutputState& output);
    
    /**
     * Capture frame for virtual outputs
     */
    void captureForVirtualOutputs();
    
    /**
     * Find output by name
     */
    int findOutputByName(const std::string& name) const;
};

} // namespace videocomposer

#endif // VIDEOCOMPOSER_MULTIOUTPUTRENDERER_H

