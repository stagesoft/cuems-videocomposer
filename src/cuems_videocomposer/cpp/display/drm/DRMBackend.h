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
 * DRMBackend.h - DRM/KMS display backend
 * 
 * Part of the Virtual Canvas architecture for cuems-videocomposer.
 * Primary display backend for production use with lowest latency.
 * 
 * Features:
 * - Direct DRM/KMS rendering (no compositor)
 * - Multi-output support with Virtual Canvas
 * - Edge blending and warping for projection mapping
 * - Atomic modesetting
 * - GBM/EGL integration
 * - VAAPI zero-copy support
 */

#ifndef VIDEOCOMPOSER_DRMBACKEND_H
#define VIDEOCOMPOSER_DRMBACKEND_H

#include "../DisplayBackend.h"
#include "../OutputInfo.h"
#include "../OutputRegion.h"
#include "../MultiOutputRenderer.h"
#include "DRMOutputManager.h"
#include "DRMSurface.h"
#include "../CadenceStats.h"
#include "../CanvasSize.h"
#ifdef HAVE_CONTRACT
#include "../../remote/ContractServer.h"
#endif
#include <vector>
#include <map>
#include <array>
#include <memory>
#include <chrono>
#include <optional>

namespace videocomposer {

// Forward declarations
class OpenGLRenderer;
class LayerManager;
class OSDManager;
class VirtualCanvas;
class OutputBlitShader;
class OutputSinkManager;
class DisplayConfigurationManager;
class StartupSplash;

/**
 * DRMBackend - DRM/KMS display backend for direct rendering
 * 
 * Provides:
 * - Direct GPU access via DRM/KMS
 * - Multi-output rendering with per-output surfaces
 * - Lowest possible latency (no compositor overhead)
 * - Hardware cursor support (future)
 */
class DRMBackend : public DisplayBackend {
public:
    DRMBackend();
    virtual ~DRMBackend();
    
    // ===== DisplayBackend Interface =====
    
    bool openWindow() override;
    void closeWindow() override;
    bool isWindowOpen() const override;
    
    void render(LayerManager* layerManager, OSDManager* osdManager = nullptr) override;
    void handleEvents() override;
    
    void resize(unsigned int width, unsigned int height) override;
    void getWindowSize(unsigned int* width, unsigned int* height) const override;
    
    void setPosition(int x, int y) override;
    void getWindowPos(int* x, int* y) const override;
    
    void setFullscreen(int action) override;
    bool getFullscreen() const override;
    
    void setOnTop(int action) override;
    bool getOnTop() const override;
    
    bool supportsMultiDisplay() const override { return true; }

    /**
     * Aggregate of DRMSurface::hasFatalModesetError across all surfaces.
     * Returns true if any surface failed cold-boot verification + retry —
     * the run loop must exit so systemd Restart=on-failure recovers.
     */
    bool hasFatalError() const override;
    
    void* getContext() override;
    void makeCurrent() override;
    void clearCurrent() override;
    
    OpenGLRenderer* getRenderer() override;
    
#ifdef HAVE_EGL
    EGLDisplay getEGLDisplay() const override;
    bool hasVaapiSupport() const override { return true; }
    PFNEGLCREATEIMAGEKHRPROC getEglCreateImageKHR() const override;
    PFNEGLDESTROYIMAGEKHRPROC getEglDestroyImageKHR() const override;
    PFNGLEGLIMAGETARGETTEXTURE2DOESPROC getGlEGLImageTargetTexture2DOES() const override;
    PFNGLEGLIMAGETARGETTEXSTORAGEEXTPROC getGlEGLImageTargetTexStorageEXT() const override;
    bool isDesktopGL() const override { return true; }  // DRM/KMS always uses Desktop GL
#endif
    
#ifdef HAVE_VAAPI_INTEROP
    VADisplay getVADisplay() const override;
#endif
    
    // ===== DRM-Specific Methods =====
    
    /**
     * Get all detected outputs (override)
     */
    std::vector<OutputInfo> getOutputs() const override;
    std::vector<OutputRegion> getCanvasRegions() const override { return outputRegions_; }
    bool getCanvasSize(int& width, int& height) const override;
    
    /**
     * Get output count (override)
     */
    size_t getOutputCount() const override;
    
    /**
     * Configure output region (override)
     */
    bool configureOutputRegion(const std::string& outputName, int canvasX, int canvasY,
                                int canvasWidth = 0, int canvasHeight = 0) override;
    
    /**
     * Configure edge blending (override)
     */
    bool configureOutputBlend(const std::string& outputName, float left, float right,
                               float top, float bottom, float gamma = 2.2f) override;
    
    /**
     * Set output resolution/mode (override)
     */
    bool setOutputMode(const std::string& outputName, int width, int height, double refresh = 0.0) override;
    
    /**
     * Per-output color, applied hot (override; programme phase 3). Each writes
     * outputRegions_ first (the one owner, which configureOutputBlend/Region and
     * setOutputMode copy wholesale into the renderer) and then pushes the same
     * values to the renderer without a reconfigure. Unsupported in legacy mode.
     */
    OutputColorStatus configureOutputColor(const std::string& outputName,
                                           const OutputColor& trims) override;
    OutputColorStatus configureOutputLut(const std::string& outputName,
                                         const std::string& resolvedPath,
                                         const std::string& displayValue,
                                         OutputLutLoadInfo& info) override;
    OutputColorStatus clearOutputLut(const std::string& outputName) override;
    OutputColorStatus resetOutputColor(const std::string& outputName) override;
    OutputColorStatus getOutputColors(std::vector<OutputColorReport>& out) const override;
    
    /**
     * Enable/disable frame capture (override)
     */
    void setCaptureEnabled(bool enabled, int width = 0, int height = 0) override;
    
    /**
     * Check if capture is enabled (override)
     */
    bool isCaptureEnabled() const override;
    
    /**
     * Set output sink manager (override)
     */
    void setOutputSinkManager(OutputSinkManager* sinkManager) override;
    
    /**
     * Set resolution mode (override)
     */
    bool setResolutionMode(const std::string& mode) override;
    void setResolutionExplicit(bool explicit_) { resolutionExplicit_ = explicit_; }
    
    /**
     * Save display configuration (override)
     */
    bool saveConfiguration(const std::string& path = "") override;
    
    /**
     * Load display configuration (override)
     */
    bool loadConfiguration(const std::string& path = "") override;
    
    /**
     * Get configuration manager
     */
    DisplayConfigurationManager* getConfigManager() { return configManager_.get(); }
    
    /**
     * Get surface for a specific output
     */
    DRMSurface* getSurface(const std::string& name);
    
    /**
     * Get primary surface (first output)
     */
    DRMSurface* getPrimarySurface();

    /// Cadence engine (plan 1amfwm7gpz7 §5.1): drmCrtcGetSequence on the pacing CRTC, published as VblankNow.
    void samplePresentNow() override;

    /**
     * Get all surfaces (for startup splash: render logo on each output)
     */
    const std::map<std::string, std::unique_ptr<DRMSurface>>& getSurfaces() const { return surfaces_; }

    /**
     * Get DRM output manager
     */
    DRMOutputManager* getOutputManager() { return outputManager_.get(); }
    
    /**
     * Set the device path for DRM
     * Must be called before openWindow()
     */
    void setDevicePath(const std::string& path) { devicePath_ = path; }
    
    // ===== Virtual Canvas Mode =====
    
    /**
     * Enable/disable Virtual Canvas mode
     * Must be called before openWindow() or will take effect on next open.
     * 
     * Virtual Canvas mode:
     * - All layers render to a single canvas FBO
     * - Regions are blitted to outputs with blend/warp
     * - Supports layers spanning multiple outputs
     * - Required for projection mapping
     */
    void setVirtualCanvasMode(bool enabled) { useVirtualCanvas_ = enabled; }
    bool isVirtualCanvasMode() const { return useVirtualCanvas_; }
    
    /**
     * Get the multi-output renderer (for configuring output regions)
     */
    MultiOutputRenderer* getMultiOutputRenderer() { return multiRenderer_.get(); }

    /**
     * Measure end-to-end display latency at startup.
     *
     * Drives `warmupFrames + sampleFrames` full-screen presents through the
     * cue render path on every connected surface, measures the median
     * submit→flip latency, and returns the max-across-surfaces total
     * (swap_chain + 1 vsync scanout + 5 ms panel response) in ms.
     *
     * Returns the refresh-rate-derived 2 × vsync fallback (max across
     * surfaces) on measurement failure; returns the constructor 33 ms
     * default if no surfaces are available.
     *
     * @param warmupFrames frames to discard before sampling (covers
     *                     setCrtc warmup + GBM swap-chain ramp)
     * @param sampleFrames frames to capture for median + p95 stats
     * @param splash       optional StartupSplash for the palette-pulse
     *                     render path; nullptr falls back to a clear-only
     *                     measurement (still full-screen / forces buffer
     *                     rotation but skips the logo composite)
     */
    int measureDisplayLatencyMs(int warmupFrames, int sampleFrames,
                                StartupSplash* splash);
    
    /**
     * Configure output region in the virtual canvas
     * @param outputName Output name (e.g., "HDMI-A-1")
     * @param region Output region configuration
     */
    bool configureOutputRegion(const std::string& outputName, const OutputRegion& region);
    
    /**
     * Auto-configure output regions based on detected outputs
     * Arranges outputs side-by-side with optional overlap for blending.
     * 
     * @param arrangement "horizontal", "vertical", or "grid"
     * @param overlap Overlap in pixels (for edge blending)
     */
    void autoConfigureOutputs(const std::string& arrangement = "horizontal", int overlap = 0);
    
    /**
     * Get output regions
     */
    const std::vector<OutputRegion>& getOutputRegions() const { return outputRegions_; }
    
private:
    void switchOffOutputsWithoutSurface();  // D6 of 1amfwm7hrv0

    // DRM management
    std::unique_ptr<DRMOutputManager> outputManager_;
    std::unique_ptr<DisplayConfigurationManager> configManager_;
    std::map<std::string, std::unique_ptr<DRMSurface>> surfaces_;  // key = output name
    std::vector<std::string> outputOrder_;     // kernel enumeration order (DDI hardware order)
    std::vector<std::string> iterationOrder_;  // physical layout order: by display.conf canvas-x
                                               // ascending, alphabetical fallback for outputs not
                                               // covered or when display.conf is missing/invalid.
                                               // Drives modeset, render, flip, and cleanup
                                               // iteration so they happen in operator-intuitive
                                               // left-to-right physical order.
    bool regionsFromUserConfig_ = false;       // True when outputRegions_ reflects operator intent
                                               // (display.conf load, configureOutputRegion edit,
                                               // or autoConfigureOutputs). False when filled by
                                               // buildOutputRegions auto-defaults — in which case
                                               // the canvas-x values are kernel-order, not
                                               // operator-chosen, and computeIterationOrder must
                                               // ignore them and fall back to alphabetical.
    
    // Rendering - Legacy mode (per-output)
    std::unique_ptr<OpenGLRenderer> renderer_;
    
    // Rendering - Virtual Canvas mode
    std::unique_ptr<MultiOutputRenderer> multiRenderer_;
    std::vector<OutputRegion> outputRegions_;
    std::optional<canvas::DeclaredFile> declaredLayout_;  // display.conf's sections when its layout is used (1amfwm7hrv0)
    canvas::SurfacePlan surfacePlan_;                     // which connected outputs got a surface, and why not (D4)
    bool useVirtualCanvas_ = true;  // Default to Virtual Canvas mode
    bool resolutionExplicit_ = false;  // True when -r was explicitly passed
    
    // Atomic modesetting
    bool atomicPageFlip();  // Returns true if successful

    /**
     * Commit a page flip for exactly these surfaces, in the order given.
     *
     * Only plane properties go into the request -- never MODE_ID or ACTIVE --
     * so a CRTC left out simply keeps scanning out the buffer it already has.
     * That is what lets outputs on different refresh rates flip on their own
     * vblank instead of all being held to the slowest one.
     *
     * Every participant must already be isAtomicEligible(): the check has to
     * happen BEFORE prepareAtomicFlip(), which locks a GBM buffer. Dropping a
     * surface after that point would strand the buffer, and a surface with no
     * free buffers never becomes ready again.
     *
     * On any failure the whole commit is abandoned, every prepared surface is
     * cancelled, and the participants fall back to individual page flips --
     * libdrm has no way to withdraw a property already added to the request.
     */
    bool atomicPageFlipSubset(const std::vector<DRMSurface*>& participants);

    // The historical render path: wait for every surface's flip, then commit
    // all CRTCs together. Kept behind VIDEOCOMPOSER_COUPLED_PACING for A/B
    // measurement against the decoupled path, using one binary.
    void renderVirtualCanvasCoupled(LayerManager* layerManager, OSDManager* osdManager);

    // Per-surface pacing: each output presents on its own vblank.
    void renderVirtualCanvasDecoupled(LayerManager* layerManager, OSDManager* osdManager);

    // Cadence statistics (plan R9 step S1), VIDEOCOMPOSER_CADENCE_STATS=1.
    // The composite of iteration k is presented by the flip that completes
    // during iteration k+1, so each surface keeps the samples of its last
    // submitted composite until that flip's msc is known.
    std::unique_ptr<CadenceStats> cadenceStats_;
    std::map<std::string, std::vector<CadenceStats::Sample>> cadencePending_;
    std::map<std::string, int64_t> cadenceStampedMsc_;
    std::vector<CadenceStats::Sample> collectCadenceSamples(LayerManager* layerManager) const;
    void stampCadenceFlips();
    // Hardware-configuration contract, phase 2a: report only (docs/contract-v1.md).
    // The snapshot is rebuilt on the render thread when contractDirty_ is set by
    // a configuration change, copied into the holder, served by the server's
    // own threads.
    bool contractDirty_ = false;
#ifdef HAVE_CONTRACT
    ContractSnapshotHolder contractSnapshot_;
    std::unique_ptr<ContractServer> contractServer_;
    std::string contractGpuPci_;   // read once at start: the device does not change under a running VC
    void startContract();
    void publishContractSnapshot(bool announce);
    void publishContractWarning(const std::string& kind, const std::string& detail);
    // Outputs whose first color draw failed, as of the last snapshot: a failure
    // happens during a draw, not in a config call, so render() compares this
    // count to republish `applied=false` (programme phase 3, plan 2.7 r9).
    std::size_t contractColorDrawFailures_ = 0;
    std::size_t countColorDrawFailures() const;
#endif

    /**
     * Surfaces that may present this iteration, in physical layout order.
     *
     * Each surface answers for itself. An earlier version grouped them into
     * refresh-rate classes and held a class back until every member was ready,
     * to keep a blended pair on one canvas frame -- but that coherence was
     * never real: a commit spanning several CRTCs still latches each one at ITS
     * own vblank, so the pair was always separated by the physical phase
     * offset. What the grouping did buy was the defect: the batched commit tied
     * the group to its most out-of-phase member and cost it a vblank every
     * vblank. Outputs that genuinely run in phase still land on the same vblank
     * here, without being grouped -- they simply come ready together, blit the
     * same canvas generation (the FBO is reused between composites) and commit
     * microseconds apart. See 869emcrwa.
     */
    std::vector<DRMSurface*> collectReadySurfaces(std::chrono::steady_clock::time_point now);

    // Coupled is the default (0.1.2-10): every output presents on the slowest
    // CRTC's vblank with one atomic commit for all. It is the model the cadence
    // smoother was written against ("one pollFrame per vsync") and the one the
    // stutter-free pulldown work was validated on. Per-surface pacing (869emcrwa)
    // is opt-in with VIDEOCOMPOSER_PER_SURFACE_PACING=1 until the per-output
    // cadence work lands -- see cuems-RELATIONS Plans/2026-10-20-vc-per-surface-
    // pacing-stutter-review.md. VIDEOCOMPOSER_COUPLED_PACING=1 still forces coupled.
    bool coupledPacing_ = true;

    // Cadence engine tick (plan 1amfwm7gpz7 §5.1): the pacing surface is the enabled surface with the longest
    // vsync period; on a tie, the one whose flip completed last (the coupled loop wakes on it).
    std::string pacingSurfaceName_;
    uint32_t pacingCrtcId_ = 0;
    bool pacingFrozen_ = false;            // chosen once per mode set: a per-frame choice mixes CRTC counters
    int pacingTallyRenders_ = 0;
    std::map<std::string, int> pacingTally_;
    int64_t pacingPeriodNs_ = 0;
    bool crtcSequenceSupported_ = true;    // drmCrtcGetSequence answered; else VblankNow derives from the tick
    bool cadenceLegacyLogged_ = false;
    int64_t prevLanding_ = -1;             // the vblank the last submit lands on (sequence at submit + 1)
    int64_t traceTargetThisFrame_ = -1;    // VIDEOCOMPOSER_CADENCE_TRACE bookkeeping
    int64_t submitSeq_ = -1;               // the pacing CRTC's sequence read right after the last submit (-1: none)
    uint32_t submitCrtc_ = 0;              // the CRTC that sequence was read on
    int64_t submitOffsetUs_ = 0;           // that submit's offset from the vblank `submitSeq_`
    int64_t submitDeadlineUs_ = 0;         // the deadline that submit was judged against (trace)
    int64_t flipPeriodUs_ = 0;
    // Learnt flip deadline (§5.1): the submit offsets, in 64 bins of the period, of the flips that landed one vblank
    // after their submit (made the next vblank) and two (missed it); reset when the period changes.
    static constexpr int kDeadlineBins = 64;
    std::array<uint32_t, kDeadlineBins> deadlineOnTime_{};
    std::array<uint32_t, kDeadlineBins> deadlineLate_{};
    int64_t deadlineBinsPeriodUs_ = 0;
    int64_t traceTargetPrevFrame_ = -1;
    int64_t learntDeadlineUs(int64_t periodUs) const;
    DRMSurface* choosePacingSurface();
    void publishTickAfterFlipWait();
    void recordSubmitLanding();

    // Last time the canvas was composited, to bound composites to the fastest
    // output's rate rather than the loop's iteration rate.
    std::chrono::steady_clock::time_point lastCompositeTime_{};

    /**
     * Warn when the enabled outputs do not all run at the same refresh rate.
     *
     * renderVirtualCanvas() waits for every surface's flip and then submits a
     * single atomic commit for all CRTCs, so a canvas that mixes refresh rates
     * is paced by the SLOWEST one: the faster outputs really do present at the
     * slower rate. Nothing in the pipeline says so, which is how a room can be
     * commissioned broken (ClickUp 869emcrwa).
     *
     * Advisory only -- logs and returns. Failing openWindow() would fall back
     * to HeadlessDisplay, and hasFatalError() would make systemd restart-loop;
     * both are worse than the symptom.
     *
     * @param context Where the check ran from, for the log line.
     */
    void warnIfMixedRefreshRates(const char* context);

    // Last mixed-rate signature reported, so chained mode changes do not log
    // the same warning several times. Cleared when the rates become uniform.
    std::string lastMixedRefreshSignature_;
    
    // Configuration
    std::string devicePath_;
    int primaryOutput_ = 0;
    
    // State
    bool initialized_ = false;
    bool fullscreen_ = true;  // DRM is always "fullscreen"
    
    // EGL function pointers (for VAAPI interop)
#ifdef HAVE_EGL
    PFNEGLCREATEIMAGEKHRPROC eglCreateImageKHR_ = nullptr;
    PFNEGLDESTROYIMAGEKHRPROC eglDestroyImageKHR_ = nullptr;
    PFNGLEGLIMAGETARGETTEXTURE2DOESPROC glEGLImageTargetTexture2DOES_ = nullptr;
    PFNGLEGLIMAGETARGETTEXSTORAGEEXTPROC glEGLImageTargetTexStorageEXT_ = nullptr;
#endif
    
#ifdef HAVE_VAAPI_INTEROP
    VADisplay vaDisplay_ = nullptr;
#endif
    
    // Initialize EGL extensions
    void initEGLExtensions();
    
    // Initialize VAAPI
    void initVAAPI();
    
    // Initialize Virtual Canvas mode
    bool initVirtualCanvas();
    
    // Per-output color from display.conf (programme phase 3): copy each configured
    // output's color into outputRegions_ (the one owner), load and upload its LUT,
    // log one paste-ready line per output. Called from initVirtualCanvas() once
    // outputRegions_ is final, under every canvas_layout; needs the context current.
    void applyOutputColorFromConfig();
    
    // One ERROR per output with color in display.conf, when no per-output color
    // can run (`why`: DRM in legacy mode, or openWindow() failing so the app falls
    // back to headless). Never a silent no-op.
    void logConfiguredColorUnsupported(const char* why) const;
    
    // Hot per-output color (display/color): the region in outputRegions_ (the owner)
    // the call acts on, or the status to return (Unsupported without the virtual
    // canvas, UnknownOutput for a name with no region).
    OutputColorStatus findColorRegion(const std::string& outputName, OutputRegion*& region);
    
    // Push the owner's color, LUT and draw state of `region` to both renderer copies
    // (MultiOutputRenderer::setOutputColor, no reconfigure).
    void pushOutputColor(const OutputRegion& region);
    
    // Render using Virtual Canvas
    void renderVirtualCanvas(LayerManager* layerManager, OSDManager* osdManager);
    
    // Render using legacy per-output mode
    void renderLegacy(LayerManager* layerManager, OSDManager* osdManager);
    
    // Build output regions from detected outputs
    void buildOutputRegions();

    // Get surface names sorted by physical CRTC position (left-to-right, top-to-bottom)
    std::vector<std::string> getSortedOutputNames() const;

    // (Re)compute iterationOrder_ from outputRegions_ + surfaces_. Called after
    // outputRegions_ is finalized (after openWindow finishes loading display.conf,
    // and after configureOutputRegion / autoConfigureOutputs). Logs the resulting
    // order so operators can see what's driving modeset/render iteration.
    void computeIterationOrder();

    // Sort outputRegions_ in place by canvasX ascending (name as tiebreak) so
    // the vector is canonically left-to-right. Without this, MultiOutputRenderer
    // (which iterates the vector by index) and other downstream paths that
    // iterate outputRegions_ directly (rather than via orderedSurfaceNames())
    // end up using kernel discovery order — e.g. HDMI-A-1 lands at index 1
    // even when canvasX puts it on the right.
    //
    // Call sites that DO call this (anything that may set canvasX from a
    // source other than monotonic-by-construction):
    //   - openWindow() after the display.conf load swap
    //   - configureOutputRegion(name, x, y, w, h) — first overload
    //   - configureOutputRegion(name, OutputRegion) — second overload
    //
    // Call sites that intentionally do NOT (canvasX monotonic by construction;
    // sort would be a no-op AND inviting it would mask the construction-order
    // dependency some local logic relies on, e.g. blend zones in
    // autoConfigureOutputs assume outputRegions_.back() is the physical
    // predecessor):
    //   - buildOutputRegions()
    //   - autoConfigureOutputs()
    void sortOutputRegionsByCanvas();

    // Returns iterationOrder_ if populated, else falls back to alphabetical
    // (std::map iteration order over surfaces_) so any iteration site is safe
    // even if computeIterationOrder hasn't run yet.
    std::vector<std::string> orderedSurfaceNames() const;
};

} // namespace videocomposer

#endif // VIDEOCOMPOSER_DRMBACKEND_H

