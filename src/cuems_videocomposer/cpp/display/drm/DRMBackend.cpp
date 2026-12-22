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
 * DRMBackend.cpp - DRM/KMS display backend implementation
 */

#include "DRMBackend.h"
#include "../../sync/PresentTick.h"
#include <xf86drm.h>
#include "../OpenGLRenderer.h"
#include "../DisplayConfigurationManager.h"
#include "../OutputColorConfig.h"
#include "../OutputLutTexture.h"
#include "../StartupSplash.h"
#include "../OutputSnapshot.h"
#include "../../layer/LayerManager.h"
#include "../../layer/VideoLayer.h"
#include "../../osd/OSDManager.h"
#include "../../utils/Logger.h"
#ifdef HAVE_CONTRACT
#include <unistd.h>
#endif
#include <cerrno>
#include <cstring>
#include <cmath>
#include <limits>
#include <set>
#include <sstream>
#include <iomanip>

#include <algorithm>
#include <chrono>
#include <cstdlib>  // for getenv
#include <thread>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <xf86drmMode.h>  // for atomic modesetting

#ifdef HAVE_VAAPI_INTEROP
#include <va/va.h>
#include <va/va_drm.h>
#endif

namespace videocomposer {

namespace {
// Single source of truth for the runtime display-config path
// (consumed by openWindow() and initVirtualCanvas()).
constexpr const char* kStartupDisplayConf = "/run/cuems/display.conf";

// openWindow() failed: the app falls back to HeadlessDisplay, which never reads
// display.conf and has no per-output color.
constexpr const char* kNoBackendForColor =
    "the DRM backend failed to open (the headless fallback has no per-output color)";
}

DRMBackend::DRMBackend() {
    OutputSnapshot::installFromEnv();
    if (CadenceStats::enabledFromEnv()) {
        cadenceStats_ = std::make_unique<CadenceStats>();
        LOG_INFO << "DRMBackend: CadenceStats enabled (VIDEOCOMPOSER_CADENCE_STATS) -- "
                 << "coupled path only; one line per output and layer every 60 s";
    }
    outputManager_ = std::make_unique<DRMOutputManager>();
    configManager_ = std::make_unique<DisplayConfigurationManager>();
}

DRMBackend::~DRMBackend() {
    closeWindow();
}

bool DRMBackend::openWindow() {
    if (initialized_) {
        LOG_WARNING << "DRMBackend: Already initialized";
        return true;
    }
    
    LOG_INFO << "DRMBackend: Opening DRM display";
    
    // Load the startup display config once, here, so its resolution_policy can inform
    // the global modeset below and its per-output/region data is reused by
    // initVirtualCanvas() without a second parse. Global-mode precedence:
    //   CLI --resolution  >  display.conf resolution_policy  >  prior (app config / default)
    // Parsed before the DRM device is opened (it touches no device) so that every
    // failure return below can still say which outputs had color configured: when
    // openWindow() fails the app falls back to headless and this backend - the only
    // reader of display.conf - is destroyed (per-output color, plan 2.6 r13).
    if (configManager_) {
        ResolutionPolicy priorPolicy = configManager_->getResolutionPolicy();
        if (configManager_->loadFromFile(kStartupDisplayConf)) {
            if (resolutionExplicit_) {
                configManager_->setResolutionPolicy(priorPolicy);            // CLI wins
            } else if (!configManager_->wasResolutionPolicySpecified()) {
                configManager_->setResolutionPolicy(priorPolicy);            // file set none — keep prior
            } else {
                LOG_INFO << "DRMBackend: applying resolution_policy from display.conf";
            }
        }
    }

    // Initialize DRM output manager
    if (!outputManager_->init(devicePath_)) {
        LOG_ERROR << "DRMBackend: Failed to initialize DRM output manager";
        logConfiguredColorUnsupported(kNoBackendForColor);
        return false;
    }
    
    // Apply resolution mode before creating surfaces
    // This modifies the output dimensions in outputManager_
    if (configManager_) {
        ResolutionPolicy policy = configManager_->getResolutionPolicy();
        ResolutionMode resMode;
        switch (policy) {
            case ResolutionPolicy::NATIVE:   resMode = ResolutionMode::NATIVE; break;
            case ResolutionPolicy::MAXIMUM:  resMode = ResolutionMode::MAXIMUM; break;
            case ResolutionPolicy::HD_1080P: resMode = ResolutionMode::HD_1080P; break;
            case ResolutionPolicy::HD_720P:  resMode = ResolutionMode::HD_720P; break;
            case ResolutionPolicy::UHD_4K:   resMode = ResolutionMode::UHD_4K; break;
            default:                         resMode = ResolutionMode::HD_1080P; break;
        }
        outputManager_->setResolutionMode(resMode);

        // Hand the per-output requests down before the modeset runs. The resolution
        // policy is global; these are what let one output be asked for a specific
        // mode, and a refresh= here also pins that output out of refresh-rate
        // harmonization (ClickUp 869efhv04).
        std::map<std::string, DRMOutputManager::OutputModeOverride> overrides;
        for (const auto& oc : configManager_->getConfiguration().outputs) {
            if (oc.width <= 0 && oc.refreshRate <= 0.0) {
                continue;   // nothing requested for this output
            }
            DRMOutputManager::OutputModeOverride ovr;
            ovr.width       = oc.width;
            ovr.height      = oc.height;
            ovr.refreshRate = oc.refreshRate;
            ovr.interlaced  = oc.refreshInterlaced;
            overrides[oc.name] = ovr;
        }
        if (!overrides.empty()) {
            LOG_INFO << "DRMBackend: applying " << overrides.size()
                     << " per-output mode request(s) from display.conf";
        }
        outputManager_->setOutputModeOverrides(overrides);

        outputManager_->applyResolutionMode();
    }
    
    // Get connected outputs (with resolution mode applied)
    const auto& outputs = outputManager_->getOutputs();
    if (outputs.empty()) {
        LOG_ERROR << "DRMBackend: No connected outputs found";
        outputManager_->cleanup();
        logConfiguredColorUnsupported(kNoBackendForColor);
        return false;
    }
    
    LOG_INFO << "DRMBackend: Found " << outputs.size() << " connected output(s)";
    
    // Create surfaces for each output (keyed by name)
    // Share EGL display and GBM device for context sharing
    EGLContext sharedContext = EGL_NO_CONTEXT;
    EGLDisplay sharedDisplay = EGL_NO_DISPLAY;
    gbm_device* sharedGbmDevice = nullptr;
    
    // Record kernel enumeration order before storing into the sorted map
    outputOrder_.clear();
    
    // Which connected outputs get a surface (canvas::surfacesToCreate). An output the operator turned off gets no
    // surface at all - no GBM/EGL buffers, no CRTC, no modeset - so a connected but unwanted port stays dark and
    // costs nothing; skipping it only in generateOutputRegions() would drop it from the canvas while still lighting
    // it up (869efh2hr). Under the file's layout, a connected output the file does not list is treated the same way
    // (D4 of 1amfwm7hrv0), unless no listed output is connected at all.
    {
        std::vector<canvas::ConnectedOutput> connected;
        for (const auto& outputInfo : outputs) {
            const OutputConfiguration* oc =
                configManager_ ? configManager_->getOutputConfig(outputInfo.name) : nullptr;
            connected.push_back(canvas::ConnectedOutput{outputInfo.name, oc != nullptr, oc ? oc->enabled : true});
        }
        const bool customLayout = configManager_ && configManager_->getCanvasLayout() == CanvasLayout::CUSTOM;
        surfacePlan_ = canvas::surfacesToCreate(connected, customLayout);
    }
    auto inPlan = [](const std::vector<std::string>& names, const std::string& name) {
        return std::find(names.begin(), names.end(), name) != names.end();
    };
    
    for (const auto& outputInfo : outputs) {
        const std::string& outputName = outputInfo.name;

        if (inPlan(surfacePlan_.disabled, outputName)) {
            LOG_INFO << "DRMBackend: " << outputName
                     << " disabled in display.conf - no surface created";
            continue;
        }
        if (inPlan(surfacePlan_.unlisted, outputName)) {
            LOG_INFO << "DRMBackend: " << outputName
                     << " not listed in display.conf - no surface created";
            continue;
        }
        if (!inPlan(surfacePlan_.create, outputName)) {
            continue;
        }

        LOG_INFO << "DRMBackend: Creating surface for " << outputName;

        auto surface = std::make_unique<DRMSurface>(outputManager_.get(), outputName);
        
        // Pass shared resources to subsequent surfaces
        if (!surface->init(sharedContext, sharedDisplay, sharedGbmDevice)) {
            LOG_ERROR << "DRMBackend: Failed to create surface for " << outputName;
            // Continue with other outputs
            continue;
        }
        
        // Use first surface's resources for sharing
        if (sharedContext == EGL_NO_CONTEXT) {
            sharedContext = surface->getContext();
            sharedDisplay = surface->getDisplay();
            sharedGbmDevice = surface->getGbmDevice();
            LOG_INFO << "DRMBackend: First surface created shared resources (EGL display, GBM device, context)";
        }
        
        surfaces_[outputName] = std::move(surface);
        outputOrder_.push_back(outputName);
    }
    
    switchOffOutputsWithoutSurface();

    if (surfaces_.empty()) {
        LOG_ERROR << "DRMBackend: No surfaces could be created";
        outputManager_->cleanup();
        logConfiguredColorUnsupported(kNoBackendForColor);
        return false;
    }
    
    // Initialize EGL extensions
    initEGLExtensions();
    
    // Initialize VAAPI
#ifdef HAVE_VAAPI_INTEROP
    initVAAPI();
#endif
    
    // Initialize rendering
    DRMSurface* primary = getPrimarySurface();
    if (primary) {
        primary->makeCurrent();
        
        // Check for environment variable to disable Virtual Canvas (for debugging)
        const char* disableVC = std::getenv("VIDEOCOMPOSER_NO_VIRTUAL_CANVAS");
        if (disableVC && (std::string(disableVC) == "1" || std::string(disableVC) == "true")) {
            LOG_INFO << "DRMBackend: Virtual Canvas disabled via VIDEOCOMPOSER_NO_VIRTUAL_CANVAS";
            useVirtualCanvas_ = false;
        }

        // Frame pacing model. Coupled is the default: every output presents on
        // the slowest CRTC's vblank, one atomic commit for all. It is the model
        // the cadence smoother in FramerateConverterSyncSource was written
        // against ("pollFrame is called once per vsync") and the one the
        // stutter-free pulldown work (25/30 fps on 50/60 Hz, 4K at 30) was
        // validated on. Per-surface pacing (869emcrwa: each refresh-rate class
        // on its own vblank) wakes the loop once per CRTC flip; that starved the
        // smoother on every content and biased the MTC rate estimator (the
        // -11 ms anti-drift snaps of 0.1.2-9), so it is opt-in until the
        // per-output cadence work lands. Enable it only on a canvas that mixes
        // refresh rates, and watch `anti-drift SNAP` in the journal.
        // VIDEOCOMPOSER_COUPLED_PACING=1 is still honoured and wins.
        auto envTrue = [](const char* name) {
            const char* v = std::getenv(name);
            return v && (std::string(v) == "1" || std::string(v) == "true");
        };
        const bool wantPerSurface = envTrue("VIDEOCOMPOSER_PER_SURFACE_PACING");
        const bool forceCoupled   = envTrue("VIDEOCOMPOSER_COUPLED_PACING");
        coupledPacing_ = !wantPerSurface || forceCoupled;
        LOG_INFO << "DRMBackend: frame pacing = "
                 << (coupledPacing_ ? "coupled (all outputs present on the slowest CRTC's"
                                      " vblank; default)"
                                    : "per-surface (each refresh-rate class flips on its own"
                                      " vblank -- VIDEOCOMPOSER_PER_SURFACE_PACING=1, opt-in)");
        
        if (useVirtualCanvas_) {
            // Virtual Canvas mode: use MultiOutputRenderer
            if (!initVirtualCanvas()) {
                LOG_WARNING << "DRMBackend: Virtual Canvas init failed, falling back to legacy mode";
                useVirtualCanvas_ = false;
            }
        }
        
        if (!useVirtualCanvas_) {
            // Legacy mode: single OpenGLRenderer
            logConfiguredColorUnsupported(
                "this display backend has no per-output color (DRM legacy mode, no virtual canvas)");
            renderer_ = std::make_unique<OpenGLRenderer>();
            if (!renderer_->init()) {
                LOG_ERROR << "DRMBackend: Failed to initialize OpenGL renderer";
            }
        }
        
        primary->releaseCurrent();
    }
    
    // Last thing before declaring the backend up: this is the only point past
    // both the enabled= filter and initVirtualCanvas()'s per-output re-modeset.
    warnIfMixedRefreshRates("openWindow");

    initialized_ = true;
    LOG_INFO << "DRMBackend: Initialized with " << surfaces_.size() << " output(s)"
             << (useVirtualCanvas_ ? " (Virtual Canvas mode)" : " (Legacy mode)");
#ifdef HAVE_CONTRACT
    startContract();
#endif
    
    return true;
}

void DRMBackend::closeWindow() {
    if (!initialized_) {
        return;
    }
    
    LOG_INFO << "DRMBackend: Closing";
#ifdef HAVE_CONTRACT
    if (contractServer_) {
        contractServer_->stop();
        contractServer_.reset();
    }
#endif
    if (cadenceStats_) {
        cadenceStats_->logFinal();
    }
    
#ifdef HAVE_VAAPI_INTEROP
    if (vaDisplay_) {
        vaTerminate(vaDisplay_);
        vaDisplay_ = nullptr;
    }
#endif
    
    // Cleanup renderers, with the GL context current: render() releases it
    // after every frame, and a glDelete* with no context is a silent no-op.
    // Order matters for per-output LUTs (programme phase 3): the last
    // shared_ptr<OutputLutTexture> drops with outputRegions_ (the owner; the
    // renderer holds copies), so the deferred-delete list is complete only
    // after that clear, and it is drained before the context is released.
    // Without a context the drain only empties the list (those names die with
    // the context and must never be deleted in a later one).
    DRMSurface* primary = getPrimarySurface();
    if (primary) {
        primary->makeCurrent();
    }
    const bool contextCurrent = primary && eglGetCurrentContext() != EGL_NO_CONTEXT;
    multiRenderer_.reset();
    renderer_.reset();
    outputRegions_.clear();
    OutputLutTexture::endContext();
    OutputLutTexture::drainDeferred(contextCurrent);
    if (primary) {
        primary->releaseCurrent();
    }
    
    // Cleanup surfaces
    for (auto& [name, surface] : surfaces_) {
        surface->cleanup();
    }
    surfaces_.clear();
    outputOrder_.clear();
    
    // Cleanup DRM
    outputManager_->cleanup();
    
    initialized_ = false;
}

bool DRMBackend::isWindowOpen() const {
    return initialized_ && !surfaces_.empty();
}

void DRMBackend::render(LayerManager* layerManager, OSDManager* osdManager) {
    if (!initialized_ || surfaces_.empty()) {
        return;
    }
#ifdef HAVE_CONTRACT
    if (!contractDirty_ && contractServer_ && contractColorDrawFailures_ != countColorDrawFailures()) {
        contractDirty_ = true;   // a first color draw failed since the last snapshot: applied -> false
    }
    if (contractDirty_) {
        contractDirty_ = false;
        publishContractSnapshot(true);
    }
#endif

    if (useVirtualCanvas_ && multiRenderer_) {
        renderVirtualCanvas(layerManager, osdManager);
    } else {
        renderLegacy(layerManager, osdManager);
    }
}

void DRMBackend::renderVirtualCanvas(LayerManager* layerManager, OSDManager* osdManager) {
    // A single output has no mix to resolve and its own flip IS the correct
    // clock, so it stays on the coupled path -- as does anyone who asked for
    // the old behaviour explicitly.
    if (coupledPacing_ || surfaces_.size() <= 1) {
        renderVirtualCanvasCoupled(layerManager, osdManager);
    } else {
        renderVirtualCanvasDecoupled(layerManager, osdManager);
    }
}

void DRMBackend::renderVirtualCanvasCoupled(LayerManager* layerManager, OSDManager* osdManager) {
    if (!multiRenderer_) {
        return;
    }
    
    // Make primary surface context current for canvas rendering
    DRMSurface* primary = getPrimarySurface();
    if (!primary) {
        return;
    }
    
    // Process any completed flips (non-blocking)
    for (const auto& name : orderedSurfaceNames()) {
        auto& surface = surfaces_.at(name);
        surface->processFlipEvents();
    }

    primary->makeCurrent();

    // MultiOutputRenderer::render() handles:
    // 1. Rendering all layers to VirtualCanvas
    // 2. Blitting regions to each output surface (with blend/warp)
    // 3. Swapping buffers on each surface
    multiRenderer_->render(layerManager, osdManager);

    primary->releaseCurrent();

    std::vector<CadenceStats::Sample> cadenceSamples;
    if (cadenceStats_) {
        cadenceSamples = collectCadenceSamples(layerManager);
    }

    // Wait for all pending flips to complete first
    for (const auto& name : orderedSurfaceNames()) {
        auto& surface = surfaces_.at(name);
        if (surface->isFlipPending()) {
            surface->waitForFlip();
        }
    }

    if (cadenceStats_) {
        stampCadenceFlips();
    }

    // Cadence engine: the pacing CRTC's completed flip is the tick (plan 1amfwm7gpz7 §5.1).
    publishTickAfterFlipWait();

    // Check if we can use atomic modesetting with planes
    bool useAtomic = outputManager_->supportsAtomic() && surfaces_.size() > 1;
    bool allHavePlanes = true;
    bool allModesSet = true;

    if (useAtomic) {
        for (const auto& name : orderedSurfaceNames()) {
            auto& surface = surfaces_.at(name);
            if (!surface->getPlane()) {
                allHavePlanes = false;
            }
            if (!surface->isModeSet()) {
                allModesSet = false;
            }
        }
        useAtomic = allHavePlanes && allModesSet;
    }

    if (useAtomic) {
        // ATOMIC PATH: Submit all page flips in single atomic commit
        // All outputs flip on same vsync = 60fps for any number of outputs
        atomicPageFlip();
    } else {
        // LEGACY PATH: Sequential page flips in physical layout order
        // (display.conf canvas-x ascending, alphabetical fallback). The
        // first frame on each surface goes through doPageFlip which
        // performs the cold-boot modeset.
        for (const auto& name : orderedSurfaceNames()) {
            surfaces_.at(name)->schedulePageFlip();
        }
    }

    if (cadenceStats_) {
        for (const auto& name : orderedSurfaceNames()) {
            cadencePending_[name] = cadenceSamples;
        }
    }

    // Cadence engine: the vblank this submit lands on, for the next poll's target (decision S, option (c)).
    recordSubmitLanding();
}

DRMSurface* DRMBackend::choosePacingSurface() {
    // The pacing surface is chosen ONCE per mode set (plan §5.1, review N8): the enabled surface with the longest
    // vsync period; among equal periods, the one whose flip completes last most often over the first 120 renders
    // (the coupled loop wakes on it). A per-frame choice would mix the CRTCs' sequence counters, which have
    // unrelated bases (test3: ±78, ±148, ±220 vblanks between the four CRTCs), and corrupt the schedule.
    DRMSurface* longest = nullptr;
    int64_t longestPeriod = 0;
    for (const auto& name : orderedSurfaceNames()) {
        auto& surface = surfaces_.at(name);
        if (!surface) {
            continue;
        }
        const int64_t period = surface->getPresentationTiming().getExpectedVsyncDuration();
        if (period > 0 && (!longest || period > longestPeriod + 1000)) {
            longest = surface.get();
            longestPeriod = period;
        }
    }
    if (!longest) {
        return nullptr;
    }
    if (pacingFrozen_ && std::llabs(longestPeriod - pacingPeriodNs_) <= 1000) {
        auto it = surfaces_.find(pacingSurfaceName_);
        if (it != surfaces_.end() && it->second && it->second->getCrtcId() == pacingCrtcId_) {
            return it->second.get();
        }
        pacingFrozen_ = false;             // the chosen surface is gone (hotplug): choose again
    }
    if (std::llabs(longestPeriod - pacingPeriodNs_) > 1000) {
        pacingTally_.clear();              // a new period class (mode set): a fresh tally
        pacingTallyRenders_ = 0;
        pacingFrozen_ = false;
        pacingPeriodNs_ = longestPeriod;
    }
    // tally: among the surfaces of the longest period, which one completed its flip last on this render
    DRMSurface* latest = nullptr;
    int64_t latestUst = -1;
    for (const auto& name : orderedSurfaceNames()) {
        auto& surface = surfaces_.at(name);
        if (!surface) {
            continue;
        }
        const PresentationTiming& pt = surface->getPresentationTiming();
        if (std::llabs(pt.getExpectedVsyncDuration() - longestPeriod) > 1000) {
            continue;
        }
        const PresentationEntry info = pt.getInfo();
        if (info.valid && info.ust > latestUst) {
            latestUst = info.ust;
            latest = surface.get();
        }
    }
    if (latest) {
        pacingTally_[latest->getOutputInfo().name] += 1;
        ++pacingTallyRenders_;
    }
    DRMSurface* chosen = longest;          // provisional while the tally runs: a stable choice, no flip-flop
    if (pacingTallyRenders_ >= 120) {
        std::string best;
        int bestCount = -1;
        for (const auto& kv : pacingTally_) {
            if (kv.second > bestCount) {
                best = kv.first;
                bestCount = kv.second;
            }
        }
        auto it = surfaces_.find(best);
        if (it != surfaces_.end() && it->second) {
            chosen = it->second.get();
        }
        pacingFrozen_ = true;
    }
    const std::string name = chosen->getOutputInfo().name;
    if (name != pacingSurfaceName_ || chosen->getCrtcId() != pacingCrtcId_) {
        pacingSurfaceName_ = name;
        pacingCrtcId_ = chosen->getCrtcId();
        prevLanding_ = -1;                 // the landing recorded on another CRTC's counter is meaningless here
        LOG_INFO << "DRMBackend: cadence pacing surface = " << pacingSurfaceName_
                 << " (crtc " << pacingCrtcId_ << ", vsync " << (longestPeriod / 1000000.0) << " ms"
                 << (pacingFrozen_ ? ", chosen by the flip-order tally)" : ", provisional)");
    }
    return chosen;
}

void DRMBackend::publishTickAfterFlipWait() {
    if (cadenceLegacyForced()) {
        if (!cadenceLegacyLogged_) {
            LOG_INFO << "DRMBackend: VIDEOCOMPOSER_CADENCE_LEGACY=1: no vblank tick, every layer on the legacy smoother";
            cadenceLegacyLogged_ = true;
        }
        resetPresentTick();
        return;
    }
    DRMSurface* pacing = choosePacingSurface();
    if (!pacing) {
        return;
    }
    const PresentationTiming& pt = pacing->getPresentationTiming();
    const PresentationEntry info = pt.getInfo();
    const int64_t period = pt.getExpectedVsyncDuration();
    if (!info.valid || info.msc <= 0 || info.ust <= 0 || period <= 0) {
        return;   // not a valid tick (after init()/reset(), an atomic-only driver without ust): the layer holds
    }
    PresentTick tick;
    tick.msc = info.msc;
    tick.ustNs = info.ust;
    tick.periodNs = period;
    publishPresentTick(tick);
    flipPeriodUs_ = period / 1000;
    // Learn the flip deadline from what the last submit really did: the vblanks between the sequence read right
    // after it and its landing (1 = it made the next vblank, 2 = it missed it). Lateness against the target is not
    // that sample: a target built on a wrong earlier landing is late with an on-time commit (runs step3d/3e).
    int64_t depth = -1;
    if (submitSeq_ >= 0 && submitCrtc_ == pacingCrtcId_) {
        depth = info.msc - submitSeq_;
        if (deadlineBinsPeriodUs_ != flipPeriodUs_) {
            deadlineOnTime_.fill(0);
            deadlineLate_.fill(0);
            deadlineBinsPeriodUs_ = flipPeriodUs_;
        }
        if ((depth == 1 || depth == 2) && submitOffsetUs_ >= 0 && flipPeriodUs_ > 0) {
            const int bin = static_cast<int>(std::min<int64_t>(kDeadlineBins - 1,
                                                               submitOffsetUs_ * kDeadlineBins / flipPeriodUs_));
            (depth == 1 ? deadlineOnTime_ : deadlineLate_)[bin]++;
        }
    }
    if (cadenceTraceEnabled() && traceTargetPrevFrame_ >= 0) {
        LOG_INFO << "cadence-flip landed=" << info.msc << " target=" << traceTargetPrevFrame_
                 << " late=" << (info.msc - traceTargetPrevFrame_) << " ust=" << info.ust
                 << " submit_offset_us=" << submitOffsetUs_ << " deadline_us=" << submitDeadlineUs_
                 << " depth=" << depth;
    }
    submitSeq_ = -1;   // consumed: one sample per submit
}

int64_t DRMBackend::learntDeadlineUs(int64_t periodUs) const {
    // Until a missed vblank has been seen: half a period, or just past the latest on-time bin if that is later.
    // Then the bin boundary that misclassifies the fewest samples (on time above it + missed below it); a tie spans
    // a range of boundaries and its middle is taken. On clean data that is the midpoint between the latest on-time
    // and the earliest missed offset (test3 amdgpu: on time <= 6 ms, missed from 9.4 ms in 16.7 ms, runs step3d-f
    // re-paired); a stray sample moves it only by its own weight. Bounded to [0.25, 0.9] of the period.
    uint64_t onTotal = 0;
    uint64_t lateTotal = 0;
    int highestOnTime = -1;
    for (int b = 0; b < kDeadlineBins; ++b) {
        onTotal += deadlineOnTime_[b];
        lateTotal += deadlineLate_[b];
        if (deadlineOnTime_[b]) {
            highestOnTime = b;
        }
    }
    int64_t d;
    if (lateTotal == 0 || onTotal == 0) {
        d = std::max<int64_t>(periodUs / 2, (highestOnTime + 1) * periodUs / kDeadlineBins);
    } else {
        uint64_t onAbove = onTotal;   // boundary k: offsets in bins < k are judged on time
        uint64_t lateBelow = 0;
        uint64_t best = UINT64_MAX;
        int bestLo = 0;
        int bestHi = 0;
        for (int k = 0; k <= kDeadlineBins; ++k) {
            const uint64_t err = onAbove + lateBelow;
            if (err < best) {
                best = err;
                bestLo = bestHi = k;
            } else if (err == best) {
                bestHi = k;
            }
            if (k < kDeadlineBins) {
                onAbove -= deadlineOnTime_[k];
                lateBelow += deadlineLate_[k];
            }
        }
        d = static_cast<int64_t>(bestLo + bestHi) * periodUs / (2 * kDeadlineBins);
    }
    return std::min(std::max(d, periodUs / 4), periodUs * 9 / 10);
}

void DRMBackend::recordSubmitLanding() {
    traceTargetPrevFrame_ = traceTargetThisFrame_;
    submitSeq_ = -1;
    if (cadenceLegacyForced() || pacingCrtcId_ == 0 || !crtcSequenceSupported_) {
        prevLanding_ = -1;
        return;
    }
    uint64_t seq = 0;
    uint64_t ns = 0;
    if (drmCrtcGetSequence(outputManager_->getFd(), pacingCrtcId_, &seq, &ns) != 0) {
        crtcSequenceSupported_ = false;
        prevLanding_ = -1;
        LOG_WARNING << "DRMBackend: drmCrtcGetSequence unsupported on crtc " << pacingCrtcId_
                    << " (errno " << errno << "): the cadence engine targets tick + depth (option b)";
        return;
    }
    submitOffsetUs_ = (std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count() - static_cast<int64_t>(ns)) / 1000;
    submitSeq_ = static_cast<int64_t>(seq);
    submitCrtc_ = pacingCrtcId_;
    // A commit issued late in the vblank period misses the next vblank (test3 amdgpu: on time up to 6 ms into the
    // 16.7 ms period, missed from 9.4 ms); the deadline is learnt from what the submits really did (learntDeadlineUs).
    const int64_t periodUs = flipPeriodUs_ > 0 ? flipPeriodUs_ : 16667;
    const int64_t deadlineUs = learntDeadlineUs(periodUs);
    prevLanding_ = static_cast<int64_t>(seq) + 1 + (submitOffsetUs_ > deadlineUs ? 1 : 0);
    submitDeadlineUs_ = deadlineUs;
}

void DRMBackend::samplePresentNow() {
    if (cadenceLegacyForced() || !coupledPacing_ || pacingCrtcId_ == 0) {
        return;   // no tick yet (first renders) or the legacy smoother by request: nothing to sample
    }
    const PresentTick tick = currentPresentTick();
    VblankNow now;
    now.sampledAtNs = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    uint64_t seq = 0;
    uint64_t ns = 0;
    if (crtcSequenceSupported_ && drmCrtcGetSequence(outputManager_->getFd(), pacingCrtcId_, &seq, &ns) == 0) {
        now.msc = static_cast<int64_t>(seq);
        now.ustNs = static_cast<int64_t>(ns);
        // The previous submit's landing: known exactly once its flip event arrived (then it is the tick); while
        // the flip is still pending it cannot land before the next vblank (run step3c: a submit that fell late in
        // the period lands two vblanks after its sequence read, and the recorded seq + 1 was one short).
        auto it = surfaces_.find(pacingSurfaceName_);
        const bool pending = it != surfaces_.end() && it->second && it->second->isFlipPending();
        if (pending) {
            now.prevLanding = std::max(prevLanding_, now.msc + 1);
        } else {
            now.prevLanding = tick.msc >= 0 ? std::max(tick.msc, now.msc) + 0 : now.msc;
            if (now.prevLanding < now.msc) {
                now.prevLanding = now.msc;
            }
        }
        now.fromIoctl = true;
    } else {
        if (crtcSequenceSupported_) {
            crtcSequenceSupported_ = false;
            LOG_WARNING << "DRMBackend: drmCrtcGetSequence unsupported on crtc " << pacingCrtcId_
                        << " (errno " << errno << "): the cadence engine targets tick + depth (option b)";
        }
        if (tick.msc < 0) {
            return;
        }
        now.msc = tick.msc;
        now.ustNs = tick.ustNs;
        now.prevLanding = tick.msc + 1;
        now.fromIoctl = false;
    }
    publishVblankNow(now);
    traceTargetThisFrame_ = presentationTarget(now, tick, kPipelineDepth);
}


std::vector<CadenceStats::Sample> DRMBackend::collectCadenceSamples(LayerManager* layerManager) const {
    std::vector<CadenceStats::Sample> samples;
    if (!layerManager) {
        return samples;
    }
    for (const VideoLayer* layer : layerManager->getLayers()) {
        if (!layer || !layer->properties().visible) {
            continue;
        }
        const int64_t frame = layer->getCurrentFrame();
        if (frame < 0) {
            continue;
        }
        samples.push_back({layer->getLayerId(), frame, layer->getFrameInfo().framerate});
    }
    return samples;
}

void DRMBackend::stampCadenceFlips() {
    const int64_t nowNs = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    for (const auto& name : orderedSurfaceNames()) {
        auto& surface = surfaces_.at(name);
        const PresentationEntry info = surface->getPresentationTiming().getInfo();
        if (!info.valid) {
            continue;
        }
        auto stamped = cadenceStampedMsc_.find(name);
        if (stamped != cadenceStampedMsc_.end() && stamped->second == info.msc) {
            continue;  // no new flip on this surface since the last stamp
        }
        cadenceStampedMsc_[name] = info.msc;
        auto pending = cadencePending_.find(name);
        if (pending == cadencePending_.end()) {
            continue;
        }
        cadenceStats_->onPresented(name, info.msc, surface->getOutputInfo().refreshRate,
                                   pending->second, nowNs);
        cadencePending_.erase(pending);
    }
}

namespace {
// Ceiling on how long one render() may block waiting for a vblank. Past this
// it returns empty-handed so the run loop can service hotplug and OSC. Far
// longer than any real frame interval; only reached when nothing is flipping.
constexpr auto kMaxWaitPerRender = std::chrono::milliseconds(200);
}  // namespace

std::vector<DRMSurface*> DRMBackend::collectReadySurfaces(
        std::chrono::steady_clock::time_point now) {
    // Physical layout order, which the per-surface logs assume.
    std::vector<DRMSurface*> ready;
    for (const auto& name : orderedSurfaceNames()) {
        auto& surface = surfaces_.at(name);
        if (surface && surface->isReadyToPresent(now)) {
            ready.push_back(surface.get());
        }
    }
    return ready;
}

void DRMBackend::renderVirtualCanvasDecoupled(LayerManager* layerManager,
                                              OSDManager* osdManager) {
    if (!multiRenderer_) {
        return;
    }

    DRMSurface* primary = getPrimarySurface();
    if (!primary) {
        return;
    }

    const int fd = outputManager_->getFd();

    // Drain whatever has already completed, without blocking.
    DRMSurface::waitForAnyFlip(fd, 0);

    auto now = std::chrono::steady_clock::now();
    for (auto& [name, surface] : surfaces_) {
        if (surface) {
            surface->expireStuckFlip(now);
        }
    }

    std::vector<DRMSurface*> presentSet = collectReadySurfaces(now);

    // Nothing ready yet: block until the first flip completes on ANY CRTC.
    // This is the frame clock. The coupled path used the wait-for-everyone
    // barrier for the same job, which is exactly what pinned every output to
    // the slowest one.
    const auto deadline = now + kMaxWaitPerRender;
    while (presentSet.empty()) {
        now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            // Give the run loop its turn -- hotplug and OSC are waiting.
            return;
        }

        // Wake no later than the soonest time-gated surface, so surfaces that
        // produce no flip events still get through on schedule.
        auto wake = deadline;
        for (auto& [name, surface] : surfaces_) {
            if (surface && !surface->isFlipPending()) {
                wake = std::min(wake, surface->timeGateDeadline());
            }
        }
        wake = std::min(wake, deadline);
        auto waitMs = std::chrono::duration_cast<std::chrono::milliseconds>(wake - now).count();
        DRMSurface::waitForAnyFlip(fd, static_cast<int>(std::max<int64_t>(waitMs, 1)));

        now = std::chrono::steady_clock::now();
        for (auto& [name, surface] : surfaces_) {
            if (surface) {
                surface->expireStuckFlip(now);
            }
        }
        presentSet = collectReadySurfaces(now);
    }

    // Composite at most once per fastest-output interval. Without this the
    // canvas would be recomposited on every iteration, and with classes out of
    // phase the loop iterates more often than the fastest output presents --
    // more GPU work than the coupled path did, on the very configuration this
    // is meant to fix. Blits in between reuse the canvas FBO, which keeps its
    // contents.
    int64_t fastestNs = INT64_MAX;
    for (const auto& [name, surface] : surfaces_) {
        if (surface) {
            fastestNs = std::min(fastestNs, surface->vsyncIntervalNs());
        }
    }
    const bool firstComposite = lastCompositeTime_.time_since_epoch().count() == 0;
    const bool recomposite = firstComposite || fastestNs == INT64_MAX ||
                             (now - lastCompositeTime_) >= std::chrono::nanoseconds(fastestNs);
    if (recomposite) {
        lastCompositeTime_ = now;
    }

    std::vector<OutputSurface*> outs(presentSet.begin(), presentSet.end());

    primary->makeCurrent();
    multiRenderer_->render(layerManager, osdManager, &outs, recomposite);
    primary->releaseCurrent();

    // Atomic needs every participant eligible; otherwise this batch goes out
    // as individual page flips, which is also the cold-boot modeset path.
    // One commit per CRTC, never a batch. A commit spanning several CRTCs does
    // not complete until its LAST one has flipped, and the next commit over
    // those CRTCs queues behind it -- so a batch ties every output in it to its
    // most out-of-phase neighbour. Measured on the FP530 (869emcrwa), the
    // kernel holds a commit 13.9ms at one CRTC, 22.4ms at two or three, and
    // 34.1ms at four; a frame at 60Hz is 16.7ms. Only the single-CRTC commit
    // still makes its vblank.
    const bool atomicSupported = outputManager_->supportsAtomic();
    for (auto* surface : presentSet) {
        // Eligibility is per surface too: an output still warming up no longer
        // drags the rest onto the legacy path with it, and a failure on one no
        // longer aborts the others.
        if (atomicSupported && surface->isAtomicEligible()) {
            atomicPageFlipSubset({surface});
        } else {
            surface->schedulePageFlip();
        }
    }
}

void DRMBackend::warnIfMixedRefreshRates(const char* context) {
    // Read from surfaces_, not from the connector list: only outputs that
    // survived enabled= in display.conf have a surface, and harmonizeRefreshRates()
    // does not know about that filter.
    std::vector<std::pair<std::string, double>> rates;
    for (const auto& [name, surface] : surfaces_) {
        if (!surface) {
            continue;
        }
        const double hz = surface->getOutputInfo().refreshRate;
        if (hz > 0.0) {
            rates.emplace_back(name, hz);
        }
    }

    if (rates.size() < 2) {
        lastMixedRefreshSignature_.clear();
        return;
    }

    std::sort(rates.begin(), rates.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });

    double minHz = rates.front().second;
    double maxHz = rates.front().second;
    std::ostringstream signature;
    for (size_t i = 0; i < rates.size(); ++i) {
        minHz = std::min(minHz, rates[i].second);
        maxHz = std::max(maxHz, rates[i].second);
        if (i > 0) {
            signature << ", ";
        }
        signature << rates[i].first << "=" << std::fixed << std::setprecision(2)
                  << rates[i].second << "Hz";
    }

    // Same 0.5Hz tolerance harmonizeRefreshRates() uses to call two outputs equal. Below it, rates that are close
    // but not equal (60.000 next to 59.940 or 59.950) are still a beat under coupled pacing: the slowest CRTC paces
    // the commit, so a faster output repeats one vsync every 1/(max-min) seconds (plan 1amfwm7gq3y §4.3). Said once
    // per configuration, as a WARNING, since it is invisible in the rates rounded to 0.01 Hz everywhere else.
    if (maxHz - minHz <= 0.5) {
        if (maxHz - minHz > 0.005 && coupledPacing_ && signature.str() != lastMixedRefreshSignature_) {
            lastMixedRefreshSignature_ = signature.str();
            std::ostringstream exact;
            exact << std::fixed << std::setprecision(3);
            for (size_t i = 0; i < rates.size(); ++i) {
                exact << (i ? ", " : "") << rates[i].first << "=" << rates[i].second << "Hz";
            }
            LOG_WARNING << "DRMBackend: near-equal refresh rates on enabled outputs (" << context << "): "
                        << exact.str() << " -- one atomic commit paces them all at the slowest ("
                        << std::fixed << std::setprecision(3) << minHz << " Hz), so the faster outputs repeat one "
                        << "vsync every ~" << std::setprecision(0) << (1.0 / (maxHz - minHz))
                        << " s; give every output the same mode (same refresh= in display.conf)";
        } else if (maxHz - minHz <= 0.005) {
            lastMixedRefreshSignature_.clear();
        }
        return;
    }

    if (signature.str() == lastMixedRefreshSignature_) {
        return;
    }
    lastMixedRefreshSignature_ = signature.str();
#ifdef HAVE_CONTRACT
    publishContractWarning("mixed_refresh", std::string(context) + ": " + signature.str());
#endif

    if (!coupledPacing_ && surfaces_.size() > 1) {
        // Per-surface pacing handles this: each class flips on its own vblank.
        // Still worth stating, because it is a configuration worth noticing.
        LOG_INFO << "DRMBackend: mixed refresh rates on enabled outputs (" << context
                 << "): " << signature.str()
                 << " -- per-surface pacing active, each output flips at its own rate";
        return;
    }

    LOG_ERROR << "DRMBackend: MIXED REFRESH RATES on enabled outputs (" << context
              << "): " << signature.str();
    LOG_ERROR << "  The virtual canvas flips every output in one atomic commit, so all of "
              << "them are paced by the slowest CRTC (" << std::fixed << std::setprecision(2)
              << minHz << "Hz). The faster outputs will present at that rate and report "
              << "dropped frames.";
    LOG_ERROR << "  Mitigation: give every output the same refresh= in display.conf; "
              << "per-surface pacing (VIDEOCOMPOSER_PER_SURFACE_PACING=1) is opt-in and "
              << "not yet validated for stutter-free playback. Refs ClickUp 869emcrwa.";
}

bool DRMBackend::atomicPageFlip() {
    // Coupled path: every surface participates, so this is the historical
    // behaviour unchanged -- including falling all of them back to individual
    // page flips if the commit fails.
    std::vector<DRMSurface*> all;
    for (const auto& name : orderedSurfaceNames()) {
        auto& surface = surfaces_.at(name);
        if (surface) {
            all.push_back(surface.get());
        }
    }
    return atomicPageFlipSubset(all);
}

bool DRMBackend::atomicPageFlipSubset(const std::vector<DRMSurface*>& participants) {
    if (participants.empty()) {
        return true;  // nothing to present this pass
    }

    drmModeAtomicReq* request = outputManager_->createAtomicRequest();
    if (!request) {
        LOG_WARNING << "DRMBackend: Failed to create atomic request";
        return false;
    }
    
    std::vector<DRMSurface*> preparedSurfaces;
    bool success = true;

    // Callers pass surfaces in physical layout order, so the atomic request,
    // the per-surface logs, and the cold-boot modeset sequence all reflect the
    // operator's intended left-to-right monitor order.
    for (auto* surface : participants) {
        const std::string& name = surface->getOutputName();

        // Eligibility first: prepareAtomicFlip() locks a GBM buffer, and a
        // surface dropped after that point would strand it.
        DRMPlane* plane = surface->getPlane();
        if (!plane || !plane->propertiesLoaded) {
            LOG_WARNING << "DRMBackend: No plane for surface " << name;
            success = false;
            break;
        }

        uint32_t fbId = surface->prepareAtomicFlip();
        if (fbId == 0) {
            LOG_WARNING << "DRMBackend: Failed to prepare surface " << name;
            success = false;
            break;
        }
        preparedSurfaces.push_back(surface);
        
        // Set plane properties for atomic commit
        // FB_ID - the framebuffer to display
        if (drmModeAtomicAddProperty(request, plane->planeId, plane->propFbId, fbId) < 0) {
            LOG_WARNING << "DRMBackend: Failed to set FB_ID for plane " << plane->planeId;
            success = false;
            break;
        }
        
        // CRTC_ID - which CRTC this plane is connected to
        if (drmModeAtomicAddProperty(request, plane->planeId, plane->propCrtcId, surface->getCrtcId()) < 0) {
            LOG_WARNING << "DRMBackend: Failed to set CRTC_ID for plane " << plane->planeId;
            success = false;
            break;
        }
        
        // Source rectangle (in 16.16 fixed point)
        uint32_t w = surface->getWidth();
        uint32_t h = surface->getHeight();
        drmModeAtomicAddProperty(request, plane->planeId, plane->propSrcX, 0);
        drmModeAtomicAddProperty(request, plane->planeId, plane->propSrcY, 0);
        drmModeAtomicAddProperty(request, plane->planeId, plane->propSrcW, w << 16);
        drmModeAtomicAddProperty(request, plane->planeId, plane->propSrcH, h << 16);
        
        // Destination rectangle
        drmModeAtomicAddProperty(request, plane->planeId, plane->propCrtcX, 0);
        drmModeAtomicAddProperty(request, plane->planeId, plane->propCrtcY, 0);
        drmModeAtomicAddProperty(request, plane->planeId, plane->propCrtcW, w);
        drmModeAtomicAddProperty(request, plane->planeId, plane->propCrtcH, h);
    }
    
    if (success) {
        // Commit atomically with NONBLOCK + PAGE_FLIP_EVENT:
        // - NONBLOCK: returns immediately instead of blocking until vsync
        // - PAGE_FLIP_EVENT: kernel sends per-CRTC events when flip completes
        //   (handled by pageFlipHandler2 via processFlipEvents/waitForFlip)
        // Do NOT use ALLOW_MODESET — it forces full modeset (link training,
        // DPMS) which takes 2+ vsyncs. Only needed for initial modeset.
        uint32_t flags = DRM_MODE_ATOMIC_NONBLOCK | DRM_MODE_PAGE_FLIP_EVENT;
        if (outputManager_->commitAtomic(request, flags)) {
            // Success — mark surfaces as flip-pending; buffer release is
            // deferred to pageFlipHandler2 when flip event fires
            for (auto* surface : preparedSurfaces) {
                surface->finalizeAtomicFlipAsync();
            }
        } else {
            LOG_WARNING << "DRMBackend: Atomic commit failed";
            success = false;
        }
    }
    
    if (!success) {
        // Cancel prepared surfaces and fall back to legacy. Only the
        // participants: surfaces left out of this commit are mid-interval on
        // their own rate and must not be flipped early.
        for (auto* surface : preparedSurfaces) {
            surface->cancelAtomicFlip();
        }
        for (auto* surface : participants) {
            surface->schedulePageFlip();
        }
    }
    
    drmModeAtomicFree(request);
    return success;
}
    
void DRMBackend::renderLegacy(LayerManager* layerManager, OSDManager* osdManager) {
    (void)osdManager;  // OSD rendering handled separately

    // MPV-STYLE: Process flip events first (non-blocking), render, THEN wait.
    // Iterate in physical layout order so first-frame modeset (which lives
    // inside doPageFlip via schedulePageFlip below) follows the operator's
    // expected left-to-right sequence.
    auto names = orderedSurfaceNames();
    for (const auto& name : names) {
        auto& surface = surfaces_.at(name);
        surface->processFlipEvents();
    }

    // Render to each output
    for (const auto& name : names) {
        auto& surface = surfaces_.at(name);
        if (!surface->isInitialized()) {
            continue;
        }
        
        // Begin frame
        if (!surface->beginFrame()) {
            continue;
        }
        
        // Set viewport for renderer (critical for aspect ratio calculations)
        if (renderer_) {
            renderer_->setViewport(0, 0, surface->getWidth(), surface->getHeight());
        }
        
        // Clear
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        
        // Render layers (use getLayersSortedByZOrder like X11/Wayland backends do)
        if (renderer_ && layerManager) {
            auto layers = layerManager->getLayersSortedByZOrder();
            
            for (size_t i = 0; i < layers.size(); ++i) {
                VideoLayer* layer = layers[i];
                if (layer) {
                    bool visible = layer->properties().visible;
                    bool ready = layer->isReady();
                    
                    if (visible && ready) {
                        renderer_->renderLayer(layer);
                    }
                }
            }
        }
        
        // End frame
        surface->endFrame();
        
        // Wait for pending flip before scheduling a new one
        // (can only have one flip pending at a time)
        if (surface->isFlipPending()) {
            surface->waitForFlip();
        }
        
        // Schedule page flip (non-blocking)
        surface->schedulePageFlip();
    }

    // Drop removed layers' cached textures, then delete what the renderer
    // deferred this frame, after the swaps. Only with a context current: if no
    // surface rendered, nothing was bound.
    if (renderer_ && eglGetCurrentContext() != EGL_NO_CONTEXT) {
        if (layerManager) {
            auto layers = layerManager->getLayersSortedByZOrder();
            std::vector<const VideoLayer*> liveLayers(layers.begin(), layers.end());
            renderer_->evictRemovedLayerTextures(liveLayers);
        }
        renderer_->cleanupDeferredTextures();
    }
}

void DRMBackend::handleEvents() {
    // Poll for hotplug events
    if (outputManager_) {
        outputManager_->pollHotplug();
    }
}

void DRMBackend::resize(unsigned int width, unsigned int height) {
    // DRM doesn't resize windows - mode must be changed
    LOG_WARNING << "DRMBackend: resize() not supported - use setOutputMode()";
}

void DRMBackend::getWindowSize(unsigned int* width, unsigned int* height) const {
    DRMSurface* primary = const_cast<DRMBackend*>(this)->getPrimarySurface();
    if (primary) {
        *width = primary->getWidth();
        *height = primary->getHeight();
    } else {
        *width = 0;
        *height = 0;
    }
}

void DRMBackend::setPosition(int x, int y) {
    // DRM doesn't support window positioning
    (void)x;
    (void)y;
}

void DRMBackend::getWindowPos(int* x, int* y) const {
    *x = 0;
    *y = 0;
}

void DRMBackend::setFullscreen(int action) {
    // DRM is always fullscreen
    (void)action;
}

bool DRMBackend::getFullscreen() const {
    return true;  // Always fullscreen
}

void DRMBackend::setOnTop(int action) {
    // DRM is always on top (no compositor)
    (void)action;
}

bool DRMBackend::getOnTop() const {
    return true;
}

void* DRMBackend::getContext() {
    DRMSurface* primary = getPrimarySurface();
    return primary ? primary->getContext() : nullptr;
}

void DRMBackend::makeCurrent() {
    DRMSurface* primary = getPrimarySurface();
    if (primary) {
        primary->makeCurrent();
    }
}

void DRMBackend::clearCurrent() {
    DRMSurface* primary = getPrimarySurface();
    if (primary) {
        primary->releaseCurrent();
    }
}

OpenGLRenderer* DRMBackend::getRenderer() {
    // Virtual Canvas mode has no renderer_ of its own: the canvas renderer is
    // the one that draws, so master commands must reach it. Returning null here
    // sent them to VideoComposerApplication's static dummy (1amfwm7fp88).
    if (useVirtualCanvas_ && multiRenderer_) {
        return multiRenderer_->getRenderer();
    }
    return renderer_.get();
}

#ifdef HAVE_EGL
EGLDisplay DRMBackend::getEGLDisplay() const {
    DRMSurface* primary = const_cast<DRMBackend*>(this)->getPrimarySurface();
    return primary ? primary->getDisplay() : EGL_NO_DISPLAY;
}

PFNEGLCREATEIMAGEKHRPROC DRMBackend::getEglCreateImageKHR() const {
    return eglCreateImageKHR_;
}

PFNEGLDESTROYIMAGEKHRPROC DRMBackend::getEglDestroyImageKHR() const {
    return eglDestroyImageKHR_;
}

PFNGLEGLIMAGETARGETTEXTURE2DOESPROC DRMBackend::getGlEGLImageTargetTexture2DOES() const {
    return glEGLImageTargetTexture2DOES_;
}

PFNGLEGLIMAGETARGETTEXSTORAGEEXTPROC DRMBackend::getGlEGLImageTargetTexStorageEXT() const {
    return glEGLImageTargetTexStorageEXT_;
}
#endif

#ifdef HAVE_VAAPI_INTEROP
VADisplay DRMBackend::getVADisplay() const {
    return vaDisplay_;
}
#endif

std::vector<OutputInfo> DRMBackend::getOutputs() const {
    return outputManager_->getOutputs();
}

bool DRMBackend::getCanvasSize(int& width, int& height) const {
    if (multiRenderer_ && multiRenderer_->getCanvasWidth() > 0 && multiRenderer_->getCanvasHeight() > 0) {
        width = multiRenderer_->getCanvasWidth();
        height = multiRenderer_->getCanvasHeight();
        return true;
    }
    // Canvas not allocated yet: what it will be sized to (the same rule as the renderer, 1amfwm7hrv0)
    std::vector<canvas::Driven> driven;
    for (const auto& region : outputRegions_) {
        driven.push_back(canvas::Driven{
            region.name, canvas::Rect{region.canvasX, region.canvasY, region.canvasWidth, region.canvasHeight}});
    }
    // The same choice as the renderer's, with an allocation that always succeeds: a declared canvas past the
    // GPU's limit reports the driven size here too (change review of 2026-11-17)
    const int limit = multiRenderer_ ? multiRenderer_->canvasSizeLimit() : 0;
    const canvas::CanvasChoice choice = canvas::canvasToConfigure(
        declaredLayout_ ? &*declaredLayout_ : nullptr, driven, limit, [](int, int) { return true; });
    width = choice.size.width;
    height = choice.size.height;
    return choice.size.valid();
}

size_t DRMBackend::getOutputCount() const {
    return surfaces_.size();
}

bool DRMBackend::hasFatalError() const {
    for (const auto& [name, surface] : surfaces_) {
        if (surface && surface->hasFatalModesetError()) {
            return true;
        }
    }
    return false;
}

bool DRMBackend::configureOutputRegion(const std::string& outputName, 
                                        int canvasX, int canvasY,
                                        int canvasWidth, int canvasHeight) {
    contractDirty_ = true;  // the contract re-reads state on the next frame
    // Find the output region by name
    OutputRegion* region = nullptr;
    for (auto& r : outputRegions_) {
        if (r.name == outputName) {
            region = &r;
            break;
        }
    }
    
    if (!region) {
        LOG_ERROR << "DRMBackend::configureOutputRegion: Unknown output " << outputName;
        return false;
    }
    
    // Get output native dimensions if not specified
    if (canvasWidth <= 0 || canvasHeight <= 0) {
        auto it = surfaces_.find(outputName);
        if (it != surfaces_.end()) {
            const auto& info = it->second->getOutputInfo();
            if (canvasWidth <= 0) canvasWidth = info.width;
            if (canvasHeight <= 0) canvasHeight = info.height;
        }
    }
    
    // Update the output region
    region->canvasX = canvasX;
    region->canvasY = canvasY;
    region->canvasWidth = canvasWidth;
    region->canvasHeight = canvasHeight;
    
    LOG_INFO << "DRMBackend: Configured " << outputName
             << " region: " << canvasX << "," << canvasY
             << " " << canvasWidth << "x" << canvasHeight;

    // canvasX may have changed — restore canonical left-to-right ordering
    // before any downstream iterator (MultiOutputRenderer, computeIterationOrder)
    // reads the vector.
    sortOutputRegionsByCanvas();

    // Update MultiOutputRenderer if initialized
    if (multiRenderer_) {
        // Make GL context current before any GL operations (FBO creation, etc.)
        if (!surfaces_.empty()) {
            surfaces_.begin()->second->makeCurrent();
        }
        
        std::vector<OutputSurface*> surfacePtrs;
        for (const auto& reg : outputRegions_) {
            surfacePtrs.push_back(surfaces_.at(reg.name).get());
        }
        multiRenderer_->configureOutputs(outputRegions_, surfacePtrs);
    }

    // Region geometry just changed — re-derive iteration order so renders
    // continue to follow the operator's intended physical layout.
    regionsFromUserConfig_ = true;  // explicit per-output configuration
    computeIterationOrder();

    return true;
}

bool DRMBackend::configureOutputBlend(const std::string& outputName,
                                       float left, float right,
                                       float top, float bottom, float gamma) {
    contractDirty_ = true;  // the contract re-reads state on the next frame
    // Find the output region by name
    OutputRegion* region = nullptr;
    for (auto& r : outputRegions_) {
        if (r.name == outputName) {
            region = &r;
            break;
        }
    }
    
    if (!region) {
        LOG_ERROR << "DRMBackend::configureOutputBlend: Unknown output " << outputName;
        return false;
    }
    
    // Update blend configuration
    region->blend.left = left;
    region->blend.right = right;
    region->blend.top = top;
    region->blend.bottom = bottom;
    region->blend.gamma = gamma;
    
    LOG_INFO << "DRMBackend: Configured " << outputName 
             << " blend: L=" << left << " R=" << right
             << " T=" << top << " B=" << bottom << " gamma=" << gamma;
    
    // Update MultiOutputRenderer if initialized
    if (multiRenderer_) {
        // Make GL context current before any GL operations (FBO creation, etc.)
        if (!surfaces_.empty()) {
            surfaces_.begin()->second->makeCurrent();
        }
        
        std::vector<OutputSurface*> surfacePtrs;
        for (const auto& reg : outputRegions_) {
            surfacePtrs.push_back(surfaces_.at(reg.name).get());
        }
        multiRenderer_->configureOutputs(outputRegions_, surfacePtrs);
    }
    
    return true;
}

DRMSurface* DRMBackend::getSurface(const std::string& name) {
    auto it = surfaces_.find(name);
    if (it != surfaces_.end()) {
        return it->second.get();
    }
    return nullptr;
}

DRMSurface* DRMBackend::getPrimarySurface() {
    // Return first surface in map (consistent ordering)
    if (!surfaces_.empty()) {
        return surfaces_.begin()->second.get();
    }
    return nullptr;
}

bool DRMBackend::setOutputMode(const std::string& outputName, int width, int height, double refresh) {
    contractDirty_ = true;  // the contract re-reads state on the next frame
    LOG_INFO << "DRMBackend::setOutputMode called: " << outputName 
             << " width=" << width << " height=" << height << " refresh=" << refresh;
    
    auto it = surfaces_.find(outputName);
    if (it == surfaces_.end()) {
        LOG_ERROR << "DRMBackend::setOutputMode: No surface for output " << outputName;
        return false;
    }
    
    DRMSurface* surface = it->second.get();
    if (!surface) {
        LOG_ERROR << "DRMBackend::setOutputMode: Null surface for " << outputName;
        return false;
    }
    
    // Check if resolution is actually changing
    int oldWidth = static_cast<int>(surface->getWidth());
    int oldHeight = static_cast<int>(surface->getHeight());
    
    LOG_INFO << "  Current surface size: " << oldWidth << "x" << oldHeight;
    
    if (width == oldWidth && height == oldHeight) {
        // Refresh-only changes never reach prepareMode()/resize(), so nothing
        // happens and the caller is still told it succeeded. Say so instead of
        // reporting a silent success -- switching a projector between 50 and
        // 60 Hz at the same resolution has to go through display.conf and a
        // service restart.
        const double currentRefresh = surface->getOutputInfo().refreshRate;
        if (refresh > 0.0 && std::abs(refresh - currentRefresh) > 0.5) {
            LOG_WARNING << "DRMBackend::setOutputMode: " << outputName << " already at "
                        << width << "x" << height << " -- refresh-only change to "
                        << refresh << "Hz (currently " << currentRefresh
                        << "Hz) is NOT applied; set refresh= in display.conf and "
                        << "restart the service";
        } else {
            LOG_INFO << "DRMBackend::setOutputMode: Already at " << width << "x" << height;
        }
        return true;
    }
    
    LOG_INFO << "DRMBackend: Changing " << outputName << " from "
             << oldWidth << "x" << oldHeight << " to " << width << "x" << height;
    
    // Get connector index for DRMOutputManager
    const DRMConnector* conn = outputManager_->getConnectorByName(outputName);
    if (!conn) {
        LOG_ERROR << "DRMBackend::setOutputMode: Unknown connector " << outputName;
        return false;
    }
    int connectorIndex = conn->info.index;
    
    // Step 1: Update the mode in DRMOutputManager (stores mode for later use)
    if (!outputManager_->prepareMode(connectorIndex, width, height, refresh)) {
        LOG_ERROR << "DRMBackend::setOutputMode: Mode not available";
        return false;
    }
    
    // Step 2: Resize the GBM/EGL surface (creates new buffers, resets modeSet_=false)
    if (!surface->resize(width, height)) {
        LOG_ERROR << "DRMBackend::setOutputMode: Failed to resize surface";
        return false;
    }
    
    // Step 3: Update output region by name
    for (auto& region : outputRegions_) {
        if (region.name == outputName) {
            region.physicalWidth = width;
            region.physicalHeight = height;
            if (region.canvasWidth == oldWidth) region.canvasWidth = width;
            if (region.canvasHeight == oldHeight) region.canvasHeight = height;
            break;
        }
    }
    
    // Step 4: Recalculate canvas size and reconfigure renderer
    if (multiRenderer_) {
        // Make GL context current before any GL operations
        if (!surfaces_.empty()) {
            surfaces_.begin()->second->makeCurrent();
        }
        
        // Reconfigure renderer with new regions (matching order). configureOutputs() sizes the canvas through the
        // one rule (MultiOutputRenderer::reconfigureCanvas, 1amfwm7hrv0): the declared canvas stays the floor.
        std::vector<OutputSurface*> surfacePtrs;
        for (const auto& reg : outputRegions_) {
            surfacePtrs.push_back(surfaces_.at(reg.name).get());
        }
        multiRenderer_->configureOutputs(outputRegions_, surfacePtrs);
    }
    
    LOG_INFO << "DRMBackend: " << outputName << " successfully changed to "
             << width << "x" << height;
    
    warnIfMixedRefreshRates("setOutputMode");

    return true;
}

void DRMBackend::setCaptureEnabled(bool enabled, int width, int height) {
    if (!multiRenderer_) {
        LOG_WARNING << "DRMBackend::setCaptureEnabled: No MultiOutputRenderer";
        return;
    }
    
    multiRenderer_->setCaptureEnabled(enabled, width, height);
    
    LOG_INFO << "DRMBackend: Capture " << (enabled ? "enabled" : "disabled");
    if (enabled && width > 0 && height > 0) {
        LOG_INFO << "  Resolution: " << width << "x" << height;
    }
}

bool DRMBackend::isCaptureEnabled() const {
    if (!multiRenderer_) {
        return false;
    }
    return multiRenderer_->isCaptureEnabled();
}

void DRMBackend::setOutputSinkManager(OutputSinkManager* sinkManager) {
    if (multiRenderer_) {
        multiRenderer_->setOutputSinkManager(sinkManager);
        LOG_INFO << "DRMBackend: Output sink manager " 
                 << (sinkManager ? "connected" : "disconnected");
    }
}

bool DRMBackend::setResolutionMode(const std::string& mode) {
    contractDirty_ = true;  // the contract re-reads state on the next frame
    if (!configManager_) {
        return false;
    }
    
    // Use config manager to parse and store the mode
    if (!configManager_->setResolutionPolicyFromString(mode)) {
        return false;
    }
    
    // If not initialized yet, just store the mode - it will be applied in openWindow()
    if (!initialized_ || !outputManager_ || surfaces_.empty()) {
        LOG_INFO << "Resolution mode set to: " << mode << " (will be applied when display is initialized)";
        return true;
    }
    
    LOG_INFO << "Resolution mode: " << mode;
    
    // Map to DRMOutputManager's ResolutionMode
    ResolutionPolicy policy = configManager_->getResolutionPolicy();
    ResolutionMode resMode;
    
    switch (policy) {
        case ResolutionPolicy::NATIVE:
            resMode = ResolutionMode::NATIVE;
            break;
        case ResolutionPolicy::MAXIMUM:
            resMode = ResolutionMode::MAXIMUM;
            break;
        case ResolutionPolicy::HD_1080P:
            resMode = ResolutionMode::HD_1080P;
            break;
        case ResolutionPolicy::HD_720P:
            resMode = ResolutionMode::HD_720P;
            break;
        case ResolutionPolicy::UHD_4K:
            resMode = ResolutionMode::UHD_4K;
            break;
        default:
            resMode = ResolutionMode::HD_1080P;
            break;
    }
    
    // Set the mode in output manager (updates internal state)
    outputManager_->setResolutionMode(resMode);
    
    // Apply mode to determine target resolutions for each output
    outputManager_->applyResolutionMode();
    
    // Now actually change each surface to its target resolution
    bool success = true;
    auto outputs = outputManager_->getOutputs();
    
    for (auto& [surfName, surface] : surfaces_) {
        if (!surface) continue;
        
        // Find the matching output info by name
        const OutputInfo* info = nullptr;
        for (const auto& out : outputs) {
            if (out.name == surfName) {
                info = &out;
                break;
            }
        }
        
        if (!info || !info->connected || !info->enabled) {
            continue;
        }
        
        int currentW = static_cast<int>(surface->getWidth());
        int currentH = static_cast<int>(surface->getHeight());
        
        // If the target resolution differs, apply the change
        if (info->width != currentW || info->height != currentH) {
            LOG_INFO << "Applying resolution mode to " << surfName << ": "
                     << currentW << "x" << currentH << " -> " 
                     << info->width << "x" << info->height;
            
            if (!setOutputMode(surfName, info->width, info->height, info->refreshRate)) {
                LOG_ERROR << "Failed to apply resolution mode to " << surfName;
                success = false;
            }
        }
    }
    
    // After the whole batch: the per-output calls above may pass through a
    // transient mix, and the signature dedup keeps this to one report.
    warnIfMixedRefreshRates("setResolutionMode");

    return success;
}

bool DRMBackend::saveConfiguration(const std::string& path) {
    if (!configManager_) {
        return false;
    }
    
    std::string configPath = path.empty() ? 
        DisplayConfigurationManager::getDefaultConfigPath() : path;
    
    return configManager_->saveToFile(configPath);
}

bool DRMBackend::loadConfiguration(const std::string& path) {
    contractDirty_ = true;  // the contract re-reads state on the next frame
    if (!configManager_) {
        return false;
    }
    
    std::string configPath = path.empty() ? 
        DisplayConfigurationManager::getDefaultConfigPath() : path;
    
    if (!configManager_->loadFromFile(configPath)) {
        return false;
    }
    
    // Apply loaded configuration
    return setResolutionMode(configManager_->getResolutionPolicyString());
}

void DRMBackend::initEGLExtensions() {
#ifdef HAVE_EGL
    DRMSurface* primary = getPrimarySurface();
    if (!primary) {
        return;
    }
    
    EGLDisplay display = primary->getDisplay();
    if (display == EGL_NO_DISPLAY) {
        return;
    }
    
    // Get extension function pointers
    eglCreateImageKHR_ = (PFNEGLCREATEIMAGEKHRPROC)
        eglGetProcAddress("eglCreateImageKHR");
    eglDestroyImageKHR_ = (PFNEGLDESTROYIMAGEKHRPROC)
        eglGetProcAddress("eglDestroyImageKHR");
    glEGLImageTargetTexture2DOES_ = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)
        eglGetProcAddress("glEGLImageTargetTexture2DOES");
    // Desktop GL extension for EGL image binding (mpv approach for DRM/KMS)
    glEGLImageTargetTexStorageEXT_ = (PFNGLEGLIMAGETARGETTEXSTORAGEEXTPROC)
        eglGetProcAddress("glEGLImageTargetTexStorageEXT");
    
    if (eglCreateImageKHR_ && eglDestroyImageKHR_) {
        if (glEGLImageTargetTexStorageEXT_) {
            LOG_INFO << "DRMBackend: EGL image extensions available (TexStorageEXT for Desktop GL)";
        } else if (glEGLImageTargetTexture2DOES_) {
            LOG_INFO << "DRMBackend: EGL image extensions available (Texture2DOES fallback)";
        } else {
            LOG_WARNING << "DRMBackend: No EGL image target function available";
        }
    } else {
        LOG_WARNING << "DRMBackend: EGL image extensions not available";
    }
#endif
}

void DRMBackend::initVAAPI() {
#ifdef HAVE_VAAPI_INTEROP
    if (!outputManager_) {
        return;
    }
    
    int fd = outputManager_->getFd();
    if (fd < 0) {
        return;
    }
    
    vaDisplay_ = vaGetDisplayDRM(fd);
    if (!vaDisplay_) {
        LOG_WARNING << "DRMBackend: Failed to get VAAPI display";
        return;
    }
    
    int major, minor;
    VAStatus status = vaInitialize(vaDisplay_, &major, &minor);
    if (status != VA_STATUS_SUCCESS) {
        LOG_WARNING << "DRMBackend: Failed to initialize VAAPI: " << vaErrorStr(status);
        vaDisplay_ = nullptr;
        return;
    }
    
    LOG_INFO << "DRMBackend: VAAPI initialized (version " << major << "." << minor << ")";
#endif
}

void DRMBackend::switchOffOutputsWithoutSurface() {
    // D6 of 1amfwm7hrv0: a connected output that gets no surface (enabled=false, or unlisted under D4) is otherwise
    // left as the kernel had it, which on a box with a framebuffer console is the text console (test2 node01,
    // 2026-11-17: HDMI-A-2 scanning out an fb "allocated by [fbcon]"). Ask the kernel which CRTC each one is on now
    // and switch those CRTCs off, except one a driven output uses (its own modeset takes it over).
    const int fd = outputManager_->getFd();
    std::vector<canvas::ConnectorCrtc> withoutSurface;
    std::vector<std::string> names = surfacePlan_.disabled;
    names.insert(names.end(), surfacePlan_.unlisted.begin(), surfacePlan_.unlisted.end());
    for (const auto& name : names) {
        const DRMConnector* conn = outputManager_->getConnectorByName(name);
        uint32_t crtcId = 0;
        if (conn) {
            if (drmModeConnector* c = drmModeGetConnector(fd, conn->connectorId)) {
                if (c->encoder_id) {
                    if (drmModeEncoder* e = drmModeGetEncoder(fd, c->encoder_id)) {
                        crtcId = e->crtc_id;
                        drmModeFreeEncoder(e);
                    }
                }
                drmModeFreeConnector(c);
            }
        }
        withoutSurface.push_back(canvas::ConnectorCrtc{name, crtcId});
    }
    std::vector<uint32_t> drivenCrtcs;
    for (const auto& [name, surface] : surfaces_) {
        drivenCrtcs.push_back(surface->getCrtcId());
    }
    for (uint32_t crtcId : canvas::crtcsToSwitchOff(withoutSurface, drivenCrtcs)) {
        std::string who;
        for (const auto& w : withoutSurface) {
            if (w.crtcId == crtcId) {
                who += (who.empty() ? "" : ", ") + w.name;
            }
        }
        const int ret = drmModeSetCrtc(fd, crtcId, 0, 0, 0, nullptr, 0, nullptr);
        if (ret == 0) {
            LOG_INFO << "DRMBackend: " << who << " switched off (CRTC " << crtcId << "): no surface, kept dark";
        } else {
            LOG_WARNING << "DRMBackend: could not switch off " << who << " (CRTC " << crtcId
                        << "): " << std::strerror(errno) << " (" << ret << ") - it keeps what the kernel shows there";
        }
    }
}

bool DRMBackend::initVirtualCanvas() {
    if (surfaces_.empty()) {
        LOG_ERROR << "DRMBackend: No surfaces for Virtual Canvas";
        return false;
    }
    
    DRMSurface* primary = getPrimarySurface();
    if (!primary) {
        LOG_ERROR << "DRMBackend: No primary surface for Virtual Canvas";
        return false;
    }
    
    // Create MultiOutputRenderer with EGL context
    multiRenderer_ = std::make_unique<MultiOutputRenderer>();
    
#ifdef HAVE_EGL
    if (!multiRenderer_->init(primary->getDisplay(), primary->getContext())) {
        LOG_ERROR << "DRMBackend: Failed to initialize MultiOutputRenderer";
        multiRenderer_.reset();
        return false;
    }
#else
    LOG_ERROR << "DRMBackend: Virtual Canvas requires EGL";
    multiRenderer_.reset();
    return false;
#endif
    
    // The canvas follows display.conf, connected or not (1amfwm7hrv0): when this videocomposer uses the file's
    // layout, the renderer gets the file's sections before the first configureOutputs(), including the ones a
    // per-output mode request below reaches through setOutputMode().
    if (configManager_ && configManager_->getCanvasLayout() == CanvasLayout::CUSTOM) {
        declaredLayout_ = canvas::plainSections(configManager_->lastLoadedText());
    } else {
        declaredLayout_.reset();
    }
    multiRenderer_->setDeclaredLayout(declaredLayout_);
    
    // Build default output regions based on kernel enumeration order.
    buildOutputRegions();
    
    // Try to load a startup display config. If present, it defines the
    // canvas layout (connector → region + per-output resolution) used
    // from the very first frame — no engine re-send needed. If absent,
    // buildOutputRegions() above already populated DRM-detected defaults
    // (side-by-side, kernel enumeration order).
    //
    // Producers: cuems-common's cuems-generate-display-conf (ExecStartPre of this service) writes it at every start,
    // copying /etc/cuems/display.conf when that exists (written by cuems-display-setup or by hand) and otherwise
    // generating it from default_mappings.xml for this node. The node engine reads the same file and places every
    // cue by the canvas it declares, so the canvas below follows the file's sections, connected or not
    // (1amfwm7hrv0).
    // display.conf was already parsed once in openWindow(); reuse that state here
    // (regions need surfaces, which exist now) instead of re-parsing the file.
    static const std::string startupConfPath = kStartupDisplayConf;
    if (configManager_ && configManager_->getCanvasLayout() == CanvasLayout::CUSTOM) {
        std::vector<OutputInfo> outputInfos;
        for (const auto& name : getSortedOutputNames()) {
            outputInfos.push_back(surfaces_.at(name)->getOutputInfo());
        }
        auto loadedRegions = configManager_->generateOutputRegions(outputInfos);
        if (!loadedRegions.empty()) {
            outputRegions_ = loadedRegions;
            regionsFromUserConfig_ = true;  // operator intent applied
            sortOutputRegionsByCanvas();
            LOG_INFO << "DRMBackend: Applied startup display config from " << startupConfPath;
        }
    }
    
    // Apply per-output resolution overrides from display.conf on top of the global
    // policy (applies whether the global came from --resolution or resolution_policy).
    if (configManager_) {
        for (const auto& name : getSortedOutputNames()) {
            const auto* outConf = configManager_->getOutputConfig(name);
            if (outConf && outConf->width > 0 && outConf->height > 0) {
                auto& surface = surfaces_.at(name);
                int curW = static_cast<int>(surface->getWidth());
                int curH = static_cast<int>(surface->getHeight());
                if (outConf->width != curW || outConf->height != curH) {
                    LOG_INFO << "DRMBackend: Per-output resolution for " << name
                             << ": " << curW << "x" << curH
                             << " -> " << outConf->width << "x" << outConf->height;
                    setOutputMode(name, outConf->width, outConf->height,
                                  outConf->refreshRate);
                }
            }
        }
    }

    // Where the engine's canvas and this one can still differ, said once at start (W1 to W6 of 1amfwm7hrv0)
    {
        std::vector<canvas::Driven> driven;
        for (const auto& region : outputRegions_) {
            driven.push_back(canvas::Driven{
                region.name, canvas::Rect{region.canvasX, region.canvasY, region.canvasWidth, region.canvasHeight}});
        }
        const bool customLayout = configManager_ && configManager_->getCanvasLayout() == CanvasLayout::CUSTOM;
        const canvas::DeclaredFile file =
            configManager_ ? canvas::plainSections(configManager_->lastLoadedText()) : canvas::DeclaredFile{};
        for (const auto& note : canvas::layoutNotes(file, customLayout, driven, surfacePlan_)) {
            if (note.level == canvas::LayoutNote::Level::Error) {
                LOG_ERROR << "DRMBackend: display.conf: " << note.text;
            } else {
                LOG_WARNING << "DRMBackend: display.conf: " << note.text;
            }
        }
    }

    // outputRegions_ is final: per-output color goes onto it now, under every
    // canvas_layout (blend= above only reaches a region under custom), so the
    // configureOutputs() below hands the renderer regions that already carry it.
    applyOutputColorFromConfig();

    // Configure MultiOutputRenderer with surfaces and regions (matching order)
    std::vector<OutputSurface*> surfacePtrs;
    for (const auto& region : outputRegions_) {
        surfacePtrs.push_back(surfaces_.at(region.name).get());
    }

    multiRenderer_->configureOutputs(outputRegions_, surfacePtrs);

    LOG_INFO << "DRMBackend: Virtual Canvas initialized with "
             << outputRegions_.size() << " output(s)";

    // outputRegions_ is finalized — derive the operator-intuitive iteration
    // order (physical canvas-x ascending, alphabetical fallback) so all
    // subsequent modeset / render / cleanup loops follow it.
    computeIterationOrder();

    return true;
}

void DRMBackend::applyOutputColorFromConfig() {
    if (!configManager_) {
        return;
    }

    // A connector with color in display.conf but no region (declared, not
    // connected, or renamed: a monitor moved to another port) gets nothing, as for
    // every other per-output key - but color says so, once per section, because a
    // calibration that silently stops applying is invisible on a projector until
    // someone compares. enabled=false sections are skipped: that output is dark
    // and has no region by design.
    std::string connected;
    for (const auto& region : outputRegions_) {
        if (!connected.empty()) {
            connected += ", ";
        }
        connected += region.name;
    }
    for (const auto& outConfig : configManager_->getConfiguration().outputs) {
        if (!outConfig.hasColor() || !outConfig.enabled) {
            continue;
        }
        const bool hasRegion = std::any_of(outputRegions_.begin(), outputRegions_.end(),
            [&](const OutputRegion& r) { return r.name == outConfig.name; });
        if (!hasRegion) {
            LOG_WARNING << "OutputColor: [output:" << outConfig.name << "] has color_* keys"
                        << " but no such output is connected — not applied (connected: "
                        << (connected.empty() ? std::string("none") : connected) << ")";
        }
    }

    if (configManager_->applyColorToRegions(outputRegions_) == 0) {
        return;   // no color configured on any connected output
    }

    const bool programAvailable = multiRenderer_ && multiRenderer_->colorProgramAvailable();
    const bool contextCurrent = eglGetCurrentContext() != EGL_NO_CONTEXT;

    for (auto& region : outputRegions_) {
        OutputColor& color = region.color;
        if (!color.trimsActive() && !color.lutConfigured()) {
            continue;
        }

        std::string lutNote;    // "(...)" after color_lut= on the INFO line
        std::string lutError;   // reason for the NOT APPLIED line
        std::size_t clamped = 0;
        if (color.lutConfigured()) {
            if (!programAvailable) {
                lutNote = "not loaded";
            } else if (!contextCurrent) {
                color.lutStatus = LutStatus::Invalid;
                lutNote = lutStatusName(color.lutStatus);
                lutError = "no GL context current to upload it";
            } else {
                CubeLut cube;
                const CubeLoadResult loaded = loadCubeLutFile(color.lutPath, cube);
                if (!loaded.ok) {
                    color.lutStatus = loaded.notFound ? LutStatus::Missing : LutStatus::Invalid;
                    lutNote = lutStatusName(color.lutStatus);
                    lutError = color.lutPath + ": " + loaded.error;
                } else {
                    std::string uploadError;
                    auto texture = OutputLutTexture::create(cube, uploadError);
                    if (!texture) {
                        color.lutStatus = LutStatus::Invalid;
                        lutNote = lutStatusName(color.lutStatus);
                        lutError = color.lutPath + ": " + uploadError;
                    } else {
                        region.lut = std::move(texture);
                        color.lutStatus = LutStatus::Ok;
                        clamped = cube.clampedValues;
                        std::ostringstream note;
                        note << "ok, " << cube.size << "^3, parsed in "
                             << std::lround(loaded.parseMs) << " ms";
                        lutNote = note.str();
                    }
                }
            }
        }

        // Paste-ready: the keys off their default, as display.conf takes them
        std::ostringstream line;
        line << "OutputColor: " << region.name << " " << colorConfigLine(color);
        if (!lutNote.empty()) {
            line << " (" << lutNote << ")";
        }
        LOG_INFO << line.str();

        if (!programAvailable) {
            LOG_ERROR << "OutputColor: " << region.name
                      << " color configured but the color program is unavailable"
                      << " — running without color";
            continue;
        }
        if (!lutError.empty()) {
            LOG_ERROR << "OutputColor: " << region.name << " color_lut=" << color.lutValue
                      << " NOT APPLIED: " << lutError << " — output runs with trims only";
        }
        if (clamped > 0) {
            LOG_WARNING << "OutputColor: " << region.name << " color_lut=" << color.lutValue
                        << ": " << clamped << " data value(s) outside [0, 1] clamped"
                        << " (an HDR-authored LUT? the outputs are SDR)";
        }
    }
}

void DRMBackend::logConfiguredColorUnsupported(const char* why) const {
    if (!configManager_) {
        return;
    }
    for (const auto& outConfig : configManager_->getConfiguration().outputs) {
        if (!outConfig.hasColor() || !outConfig.enabled) {
            continue;   // enabled=false: the output stays dark anyway
        }
        LOG_ERROR << "OutputColor: " << outConfig.name << " color configured but " << why
                  << " — running without color";
    }
}

// ===== Hot per-output color (display/color, programme phase 3 plan 2.6) =====
//
// Single owner (M1): every call below writes outputRegions_ first and then pushes
// the same color, LUT and draw state to the renderer's two copies without a
// reconfigure. configureOutputRegion, configureOutputBlend and setOutputMode (and
// through it setResolutionMode / loadConfiguration) rebuild the renderer from
// outputRegions_ wholesale, so a color set here survives them. The handler has
// already checked the show lock; these run on the main (render) thread, between
// frames, like every OSC command.

OutputColorStatus DRMBackend::findColorRegion(const std::string& outputName, OutputRegion*& region) {
    region = nullptr;
    if (!useVirtualCanvas_ || !multiRenderer_) {
        return OutputColorStatus::Unsupported;   // legacy mode: no output blit pass
    }
    for (auto& r : outputRegions_) {
        if (r.name == outputName) {
            region = &r;
            return OutputColorStatus::Applied;
        }
    }
    return OutputColorStatus::UnknownOutput;
}

void DRMBackend::pushOutputColor(const OutputRegion& region) {
    multiRenderer_->setOutputColor(region.name, region.color, region.lut, region.colorDraw);
    // Every hot color change (trims, LUT, lut none, reset) passes through this
    // push: the contract re-reads state on the next frame.
    contractDirty_ = true;
}

OutputColorStatus DRMBackend::configureOutputColor(const std::string& outputName,
                                                   const OutputColor& trims) {
    OutputRegion* region = nullptr;
    const OutputColorStatus found = findColorRegion(outputName, region);
    if (found != OutputColorStatus::Applied) {
        return found;
    }

    // The handler clamps; this refuses whatever still is not storable as given,
    // before anything changes.
    OutputColor next = region->color;   // keeps the LUT fields
    for (const auto& spec : kColorTrimSpecs) {
        const float value = trims.get(spec.trim);
        if (!std::isfinite(value) || !next.set(spec.trim, value)) {
            return OutputColorStatus::BadValue;
        }
    }

    region->color = next;
    // A new color: the one-shot draw check runs again on its first draw
    region->colorDraw = std::make_shared<ColorDrawState>();
    pushOutputColor(*region);
    return multiRenderer_->colorProgramAvailable() ? OutputColorStatus::Applied
                                                   : OutputColorStatus::ProgramUnavailable;
}

OutputColorStatus DRMBackend::configureOutputLut(const std::string& outputName,
                                                 const std::string& resolvedPath,
                                                 const std::string& displayValue,
                                                 OutputLutLoadInfo& info) {
    info = OutputLutLoadInfo{};
    OutputRegion* region = nullptr;
    const OutputColorStatus found = findColorRegion(outputName, region);
    if (found != OutputColorStatus::Applied) {
        return found;
    }

    if (!multiRenderer_->colorProgramAvailable()) {
        // As at start: stored on the owner, not loaded (nothing could draw it)
        region->color.lutPath = resolvedPath;
        region->color.lutValue = displayValue;
        region->color.lutStatus = LutStatus::None;
        region->lut.reset();
        region->colorDraw = std::make_shared<ColorDrawState>();
        pushOutputColor(*region);
        return OutputColorStatus::ProgramUnavailable;
    }

    // Context current before any GL call, as configureOutputBlend does: render()
    // releases it after every frame.
    makeCurrent();
    if (eglGetCurrentContext() == EGL_NO_CONTEXT) {
        info.error = "no GL context current to upload it";
        return OutputColorStatus::LutFailed;
    }

    // Parsed here, on the render thread: tens of ms once (80 ms for 65^3 on an N97),
    // only possible with no project loaded. The previous LUT stays until the new
    // one is uploaded.
    CubeLut cube;
    const CubeLoadResult loaded = loadCubeLutFile(resolvedPath, cube);
    info.parseMs = loaded.parseMs;
    if (!loaded.ok) {
        info.error = resolvedPath + ": " + loaded.error;
        return OutputColorStatus::LutFailed;
    }
    std::string uploadError;
    auto texture = OutputLutTexture::create(cube, uploadError);
    if (!texture) {
        info.error = resolvedPath + ": " + uploadError;
        return OutputColorStatus::LutFailed;
    }
    info.size = cube.size;
    info.clampedValues = cube.clampedValues;

    region->lut = std::move(texture);   // the old texture is queued for delete with its last copy
    region->color.lutPath = resolvedPath;
    region->color.lutValue = displayValue;
    region->color.lutStatus = LutStatus::Ok;
    region->colorDraw = std::make_shared<ColorDrawState>();
    pushOutputColor(*region);
    return OutputColorStatus::Applied;
}

OutputColorStatus DRMBackend::clearOutputLut(const std::string& outputName) {
    OutputRegion* region = nullptr;
    const OutputColorStatus found = findColorRegion(outputName, region);
    if (found != OutputColorStatus::Applied) {
        return found;
    }
    region->lut.reset();
    region->color.lutPath.clear();
    region->color.lutValue.clear();
    region->color.lutStatus = LutStatus::None;
    region->colorDraw = std::make_shared<ColorDrawState>();
    pushOutputColor(*region);
    return OutputColorStatus::Applied;
}

OutputColorStatus DRMBackend::resetOutputColor(const std::string& outputName) {
    OutputRegion* region = nullptr;
    const OutputColorStatus found = findColorRegion(outputName, region);
    if (found != OutputColorStatus::Applied) {
        return found;
    }
    region->color.resetTrims();
    region->lut.reset();
    region->color.lutPath.clear();
    region->color.lutValue.clear();
    region->color.lutStatus = LutStatus::None;
    region->colorDraw = std::make_shared<ColorDrawState>();
    pushOutputColor(*region);
    return OutputColorStatus::Applied;
}

OutputColorStatus DRMBackend::getOutputColors(std::vector<OutputColorReport>& out) const {
    out.clear();
    if (!useVirtualCanvas_ || !multiRenderer_) {
        return OutputColorStatus::Unsupported;
    }
    const bool programAvailable = multiRenderer_->colorProgramAvailable();
    for (const auto& region : outputRegions_) {
        OutputColorReport report;
        report.name = region.name;
        report.color = region.color;
        // The draw state is shared with the renderer's copies, so a failed first
        // draw (set there) shows here.
        report.applied = programAvailable && !(region.colorDraw && region.colorDraw->failed);
        out.push_back(std::move(report));
    }
    return OutputColorStatus::Applied;
}

std::vector<std::string> DRMBackend::getSortedOutputNames() const {
    // Return outputs in kernel enumeration order so that auto-detected canvas
    // regions match the order returned by getOutputs() (which the engine sees).
    // This makes output ordering consistent and predictable across machines;
    // the mappings file mapped_to fields can then be adjusted when connector
    // names differ between machines.
    return outputOrder_;
}

void DRMBackend::sortOutputRegionsByCanvas() {
    std::sort(outputRegions_.begin(), outputRegions_.end(),
              [](const OutputRegion& a, const OutputRegion& b) {
                  if (a.canvasX != b.canvasX) return a.canvasX < b.canvasX;
                  return a.name < b.name;
              });
}

void DRMBackend::computeIterationOrder() {
    iterationOrder_.clear();

    std::vector<std::string> names;
    names.reserve(surfaces_.size());
    for (const auto& [name, _] : surfaces_) names.push_back(name);

    if (!regionsFromUserConfig_) {
        // No operator intent recorded — outputRegions_ either is empty or
        // holds buildOutputRegions auto-defaults whose canvas-x values track
        // kernel enumeration order rather than the physical layout. Fall back
        // to alphabetical so the order is stable, predictable, and independent
        // of i915 DDI registration quirks.
        std::sort(names.begin(), names.end());
        iterationOrder_ = std::move(names);

        std::ostringstream oss;
        for (size_t i = 0; i < iterationOrder_.size(); ++i) {
            if (i) oss << ", ";
            oss << iterationOrder_[i];
        }
        LOG_INFO << "DRMBackend: surface iteration order (alphabetical fallback —"
                 << " no operator-configured regions): " << oss.str();
        return;
    }

    // Operator intent present. Map each surface to its canvas-x. Outputs
    // missing from outputRegions_ (partial coverage) get sentinel INT_MAX so
    // they sort to the end, then alphabetically among themselves.
    std::map<std::string, int> nameToCanvasX;
    std::vector<std::string> uncovered;
    for (const auto& name : names) {
        bool found = false;
        for (const auto& reg : outputRegions_) {
            if (reg.name == name && reg.canvasWidth > 0) {
                nameToCanvasX[name] = reg.canvasX;
                found = true;
                break;
            }
        }
        if (!found) {
            nameToCanvasX[name] = std::numeric_limits<int>::max();
            uncovered.push_back(name);
        }
    }

    std::sort(names.begin(), names.end(), [&](const std::string& a, const std::string& b) {
        int xa = nameToCanvasX[a];
        int xb = nameToCanvasX[b];
        if (xa != xb) return xa < xb;
        return a < b;  // alphabetical tiebreak (and full ordering for uncovered group)
    });

    iterationOrder_ = std::move(names);

    if (!uncovered.empty()) {
        std::ostringstream oss;
        for (size_t i = 0; i < uncovered.size(); ++i) {
            if (i) oss << ", ";
            oss << uncovered[i];
        }
        LOG_WARNING << "DRMBackend: " << uncovered.size() << " output(s) not covered by"
                    << " display.conf, falling back to alphabetical for those: "
                    << oss.str();
    }

    std::ostringstream oss;
    for (size_t i = 0; i < iterationOrder_.size(); ++i) {
        if (i) oss << ", ";
        oss << iterationOrder_[i];
        int x = nameToCanvasX[iterationOrder_[i]];
        if (x != std::numeric_limits<int>::max()) {
            oss << "@x=" << x;
        } else {
            oss << "@alpha";
        }
    }
    LOG_INFO << "DRMBackend: surface iteration order (modeset/render/cleanup): " << oss.str();
}

std::vector<std::string> DRMBackend::orderedSurfaceNames() const {
    if (!iterationOrder_.empty()) return iterationOrder_;
    // Fallback: alphabetical (std::map iteration order). Used before
    // computeIterationOrder has run, e.g. during early openWindow stages.
    std::vector<std::string> names;
    names.reserve(surfaces_.size());
    for (const auto& [name, _] : surfaces_) names.push_back(name);
    return names;
}

void DRMBackend::buildOutputRegions() {
    outputRegions_.clear();
    regionsFromUserConfig_ = false;  // auto-defaults are not operator intent
    int canvasX = 0;
    
    for (const auto& outputName : getSortedOutputNames()) {
        const OutputInfo& info = surfaces_.at(outputName)->getOutputInfo();
        
        OutputRegion region = OutputRegion::createDefault(
            info.name,
            info.width,
            info.height,
            canvasX,
            0  // All outputs at Y=0 (horizontal arrangement)
        );
        
        outputRegions_.push_back(region);

        // Next output starts after this one
        canvasX += info.width;

        LOG_INFO << "DRMBackend: Output region (" << info.name << "): "
                 << region.canvasX << "," << region.canvasY << " "
                 << region.canvasWidth << "x" << region.canvasHeight;
    }

    // No sortOutputRegionsByCanvas() here on purpose: getSortedOutputNames()
    // returns kernel enumeration order, and we assign canvasX cumulatively in
    // that same order, so the vector is already monotonic by construction.
    // More importantly, regionsFromUserConfig_ stays false here — those
    // canvasX values reflect kernel enumeration, not operator-intended layout,
    // and computeIterationOrder() deliberately falls back to alphabetical
    // ordering for that case rather than trusting these canvasX values.
}


// NOTE (per-output color, programme phase 3): no caller today. It rebuilds every
// region from scratch, so wiring it up as-is would silently drop each output's
// color, LUT and draw state (OutputRegion::color/lut/colorDraw), which only
// survive because every live rebuild copies outputRegions_ wholesale. Carry them
// over from the old regions before calling this from anywhere.
void DRMBackend::autoConfigureOutputs(const std::string& arrangement, int overlap) {
    outputRegions_.clear();
    
    int canvasX = 0;
    int canvasY = 0;
    
    for (const auto& outputName : getSortedOutputNames()) {
        const OutputInfo& info = surfaces_.at(outputName)->getOutputInfo();
        
        OutputRegion region;
        region.name = info.name;
        region.canvasWidth = info.width;
        region.canvasHeight = info.height;
        region.physicalWidth = info.width;
        region.physicalHeight = info.height;
        region.enabled = true;
        
        if (arrangement == "vertical") {
            region.canvasX = 0;
            region.canvasY = canvasY;
            
            // Blend with previous output
            if (!outputRegions_.empty() && overlap > 0) {
                region.canvasY -= overlap;
                // canvas y counts from the bottom of the picture: this output is above the previous one
                region.blend.bottom = static_cast<float>(overlap);
                outputRegions_.back().blend.top = static_cast<float>(overlap);
            }
            
            canvasY += info.height;
        } else {
            // Default: horizontal
            region.canvasX = canvasX;
            region.canvasY = 0;
            
            // Blend with previous output
            if (!outputRegions_.empty() && overlap > 0) {
                region.canvasX -= overlap;
                region.blend.left = static_cast<float>(overlap);
                outputRegions_.back().blend.right = static_cast<float>(overlap);
            }
            
            canvasX += info.width;
        }
        
        outputRegions_.push_back(region);
    }

    // No sortOutputRegionsByCanvas() here on purpose: canvasX/canvasY are
    // assigned cumulatively in this loop, so the vector is already monotonic
    // by construction. The blend-zone block above also relies on
    // outputRegions_.back() being the *physical* predecessor of the region
    // being pushed — that invariant only holds while construction order ==
    // canvas order. Sorting after the fact would still leave the vector
    // unchanged today (no-op), but if anyone ever changes the iteration
    // source so canvasX is no longer monotonic, both the sort and the blend-
    // zone logic would need to be reworked together: do positions first, sort,
    // then do blend zones in a second pass walking the sorted vector pairwise.

    // Reconfigure if already initialized
    if (multiRenderer_ && multiRenderer_->isInitialized()) {
        // Make GL context current before any GL operations (FBO creation, etc.)
        if (!surfaces_.empty()) {
            surfaces_.begin()->second->makeCurrent();
        }

        std::vector<OutputSurface*> surfacePtrs;
        for (const auto& region : outputRegions_) {
            surfacePtrs.push_back(surfaces_.at(region.name).get());
        }
        multiRenderer_->configureOutputs(outputRegions_, surfacePtrs);
    }

    LOG_INFO << "DRMBackend: Auto-configured " << outputRegions_.size()
             << " outputs (" << arrangement << ", overlap=" << overlap << ")";

    regionsFromUserConfig_ = true;  // explicit auto-arrange counts as user intent
    computeIterationOrder();
}

// NOTE (per-output color, programme phase 3): no caller today. `r = region`
// replaces the owner's region wholesale, so a caller passing a region it built
// itself would silently drop that output's color, LUT and draw state
// (OutputRegion::color/lut/colorDraw). Start from a copy of the current region
// before wiring this up.
bool DRMBackend::configureOutputRegion(const std::string& outputName, const OutputRegion& region) {
    contractDirty_ = true;  // the contract re-reads state on the next frame
    // Find the output
    for (auto& r : outputRegions_) {
        if (r.name == outputName) {
            r = region;
            r.name = outputName;  // Preserve name

            // canvasX may have changed — restore canonical left-to-right ordering
            // before any downstream iterator (MultiOutputRenderer,
            // computeIterationOrder) reads the vector.
            sortOutputRegionsByCanvas();

            // Reconfigure if initialized
            if (multiRenderer_ && multiRenderer_->isInitialized()) {
                // Make GL context current before any GL operations (FBO creation, etc.)
                if (!surfaces_.empty()) {
                    surfaces_.begin()->second->makeCurrent();
                }

                std::vector<OutputSurface*> surfacePtrs;
                for (const auto& reg : outputRegions_) {
                    surfacePtrs.push_back(surfaces_.at(reg.name).get());
                }
                multiRenderer_->configureOutputs(outputRegions_, surfacePtrs);
            }

            LOG_INFO << "DRMBackend: Configured output region " << outputName;
            regionsFromUserConfig_ = true;  // explicit per-output configuration
            computeIterationOrder();
            return true;
        }
    }

    LOG_WARNING << "DRMBackend: Output not found: " << outputName;
    return false;
}

int DRMBackend::measureDisplayLatencyMs(int warmupFrames, int sampleFrames,
                                        StartupSplash* splash) {
    constexpr int kPanelResponseMs = 5;
    constexpr int kFallbackMs = 33;
    constexpr double kWallClockTimeoutSec = 5.0;
    constexpr int64_t kVsyncP95MultiplierLimit = 6;
    constexpr size_t kMinAcceptableSamples = 30;
    constexpr int kMaxPreFill = 6;

    if (surfaces_.empty()) {
        LOG_INFO << "DisplayLatency: no surfaces, falling back to " << kFallbackMs << " ms";
        return kFallbackMs;
    }

    // Helper: 2 × vsync derived from a surface's actual refresh rate.
    auto refreshFallbackMs = [](const DRMSurface* s) -> int {
        if (!s) {
            return kFallbackMs;
        }
        double hz = s->getOutputInfo().refreshRate;
        if (hz <= 0.0) {
            return kFallbackMs;
        }
        return static_cast<int>(2.0 * (1000.0 / hz) + 0.5);
    };

    DRMSurface* primary = getPrimarySurface();
    if (primary) {
        primary->makeCurrent();
    }

    if (splash) {
        splash->loadFromEmbedded();  // safe to call repeatedly
    }

    // Reset & enable capture per-surface
    for (auto& [name, surface] : surfaces_) {
        if (!surface || !surface->isInitialized()) {
            continue;
        }
        auto& pt = surface->getPresentationTiming();
        pt.reset();
        // Capacity = warmup + pre-fill + steady-state + drain (generous)
        pt.enableLatencyCapture(static_cast<size_t>(warmupFrames + kMaxPreFill + sampleFrames + 8));
    }

    const int totalFrames = warmupFrames + sampleFrames;
    auto loopStart = std::chrono::steady_clock::now();

    auto wallClockExceeded = [&]() -> bool {
        return std::chrono::steady_clock::now() - loopStart >
               std::chrono::duration<double>(kWallClockTimeoutSec);
    };

    auto renderOne = [&](DRMSurface* s, int frameIdx) -> void {
        int w = static_cast<int>(s->getWidth());
        int h = static_cast<int>(s->getHeight());
        if (splash) {
            splash->renderMeasurementFrame(w, h, frameIdx, totalFrames);
        } else {
            float t = static_cast<float>(frameIdx) / static_cast<float>(std::max(1, totalFrames));
            glViewport(0, 0, w, h);
            glClearColor(0.5f + 0.5f * std::sin(t * 6.28318f),
                         0.5f + 0.5f * std::sin(t * 6.28318f + 2.094f),
                         0.5f + 0.5f * std::sin(t * 6.28318f + 4.188f),
                         1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
        }
    };

    // ===== Phase A — Warmup (synchronous, frame-outer; unchanged from Phase 1) =====
    bool extendedWarmupApplied = false;
    int extraWarmup = 0;
    int frame = 0;
    while (frame < warmupFrames + extraWarmup) {
        if (wallClockExceeded()) {
            LOG_WARNING << "DisplayLatency: wall-clock timeout in warmup at frame " << frame;
            break;
        }
        for (auto& [name, surface] : surfaces_) {
            if (!surface || !surface->isInitialized()) continue;
            if (!surface->beginFrame()) continue;
            renderOne(surface.get(), frame);
            surface->endFrame();
            if (surface->isFlipPending()) surface->waitForFlip();
            surface->schedulePageFlip();
        }
        for (auto& [name, surface] : surfaces_) {
            if (surface && surface->isFlipPending()) surface->waitForFlip();
        }

        // Extended-warmup detection: at the end of warmup, if any surface
        // has produced zero captured submit→flip pairings, we're stuck in
        // SetCrtc-path. Extend warmup once. Lives here (frame-outer warmup
        // phase) and uses the global frame counter — semantics preserved
        // from Phase 1.
        if (frame == warmupFrames - 1 && !extendedWarmupApplied) {
            bool anyEmpty = false;
            for (auto& [name, surface] : surfaces_) {
                if (!surface || !surface->isInitialized()) continue;
                auto stats = surface->getPresentationTiming().getSwapChainLatencyStats();
                if (stats.sampleCount == 0) {
                    anyEmpty = true;
                    break;
                }
            }
            if (anyEmpty) {
                LOG_INFO << "DisplayLatency: no real page-flip events after "
                         << warmupFrames << " warmup frames, extending warmup once";
                extraWarmup = warmupFrames;
                extendedWarmupApplied = true;
            }
        }
        ++frame;
    }

    // ===== Phase B — Pre-fill (per-surface, capped, async tryAsyncFlip) =====
    // KMS only allows ONE in-flight flip per CRTC — submitting another while
    // one is pending returns EBUSY at the kernel layer (or -EINVAL via our
    // own flipPending_ guard). So in practice the pre-fill exits after the
    // first successful submit on most drivers. That's fine: the steady-state
    // phase still measures swap_chain + kernel-queue latency correctly,
    // since waitForFlip → render → tryAsyncFlip cycles through GBM buffers
    // exactly as production rendering does.
    int preFillFrameIdx = warmupFrames;
    for (auto& [name, surface] : surfaces_) {
        if (!surface || !surface->isInitialized()) continue;
        if (wallClockExceeded()) break;
        int submitted = 0;
        while (submitted < kMaxPreFill) {
            if (!surface->beginFrame()) break;
            renderOne(surface.get(), preFillFrameIdx);
            surface->endFrame();
            int ret = surface->tryAsyncFlip();
            if (ret == 0) {
                ++submitted;
                ++preFillFrameIdx;
            } else {
                // Any non-zero ret (EBUSY/ENOSPC/EINVAL/etc.) ⇒ done pre-filling.
                // Steady-state will resume from a known one-in-flight state.
                break;
            }
        }
    }

    // ===== Phase C — Steady-state (frame-outer, sampleFrames iterations) =====
    int steadyFrameIdx = preFillFrameIdx;
    for (int s_frame = 0; s_frame < sampleFrames; ++s_frame) {
        if (wallClockExceeded()) {
            LOG_WARNING << "DisplayLatency: wall-clock timeout in steady-state at frame " << s_frame;
            break;
        }
        for (auto& [name, surface] : surfaces_) {
            if (!surface || !surface->isInitialized()) continue;
            // Block for the oldest pending flip — submit→flip delta = the
            // measurement we want.
            if (surface->isFlipPending()) surface->waitForFlip();
            if (!surface->beginFrame()) continue;
            renderOne(surface.get(), steadyFrameIdx);
            surface->endFrame();
            int ret = surface->tryAsyncFlip();
            if (ret != 0 && ret != EBUSY && ret != ENOSPC) {
                LOG_DEBUG << "DisplayLatency[" << name << "]: tryAsyncFlip mid-steady-state errno="
                          << ret << " — skipping frame";
            }
            ++steadyFrameIdx;
        }
    }

    // ===== Phase D — Drain (let all in-flight flips complete) =====
    for (auto& [name, surface] : surfaces_) {
        if (!surface || !surface->isInitialized()) continue;
        if (wallClockExceeded()) break;
        while (surface->isFlipPending()) {
            surface->waitForFlip();
        }
    }

    // ===== Phase E — Fade-out (synchronous, production schedulePageFlip path) =====
    // Smoothly fade the aura + logo to black over kFadeFrames so the
    // measurement window doesn't cut hard to the engine's first cue.
    // The compensation value is already known by this point — this phase
    // is presentation-only and never affects the returned latency.
    constexpr int kFadeFrames = 60;  // ~1.0 s at 60 Hz
    int fadeBaseFrame = steadyFrameIdx;
    for (int f = 0; f < kFadeFrames; ++f) {
        if (wallClockExceeded()) {
            LOG_WARNING << "DisplayLatency: wall-clock timeout in fade phase at frame " << f;
            break;
        }
        float intensity = 1.0f - static_cast<float>(f + 1) / static_cast<float>(kFadeFrames);
        if (intensity < 0.0f) intensity = 0.0f;
        for (auto& [name, surface] : surfaces_) {
            (void)name;
            if (!surface || !surface->isInitialized()) continue;
            if (!surface->beginFrame()) continue;
            if (splash) {
                int w = static_cast<int>(surface->getWidth());
                int h = static_cast<int>(surface->getHeight());
                splash->renderMeasurementFrame(w, h, fadeBaseFrame + f, totalFrames, intensity);
            } else {
                glViewport(0, 0, static_cast<int>(surface->getWidth()),
                           static_cast<int>(surface->getHeight()));
                glClearColor(intensity * 0.3f, intensity * 0.2f, intensity * 0.4f, 1.0f);
                glClear(GL_COLOR_BUFFER_BIT);
            }
            surface->endFrame();
            if (surface->isFlipPending()) surface->waitForFlip();
            surface->schedulePageFlip();
        }
        for (auto& [name, surface] : surfaces_) {
            if (surface && surface->isFlipPending()) surface->waitForFlip();
        }
    }

    // ===== Aggregate: per-surface stats → per-surface total → max across surfaces =====
    int appliedMs = 0;
    int validSurfaces = 0;
    int fallbackMaxMs = 0;
    for (auto& [name, surface] : surfaces_) {
        if (!surface || !surface->isInitialized()) {
            continue;
        }
        auto& pt = surface->getPresentationTiming();
        auto stats = pt.getSwapChainLatencyStats();
        double hz = surface->getOutputInfo().refreshRate;
        if (hz <= 0.0) {
            hz = 60.0;
        }
        int64_t expectedVsyncNs = static_cast<int64_t>(1e9 / hz);
        int scanoutMs = static_cast<int>((expectedVsyncNs / 1e6) + 0.5);
        int derivedFallback = refreshFallbackMs(surface.get());
        if (derivedFallback > fallbackMaxMs) {
            fallbackMaxMs = derivedFallback;
        }

        if (!stats.valid || stats.sampleCount < kMinAcceptableSamples ||
            stats.p95Ns > kVsyncP95MultiplierLimit * expectedVsyncNs) {
            LOG_WARNING << "DisplayLatency[" << name << "]: measurement noisy (n="
                        << stats.sampleCount << ", p95="
                        << (stats.p95Ns / 1e6) << "ms / 6×vsync="
                        << (kVsyncP95MultiplierLimit * expectedVsyncNs / 1e6)
                        << "ms) — using refresh-derived fallback " << derivedFallback << "ms";
            pt.disableLatencyCapture();
            continue;
        }

        int swapChainMs = static_cast<int>((stats.medianNs / 1e6) + 0.5);
        int totalMs = swapChainMs + scanoutMs + kPanelResponseMs;
        LOG_INFO << "DisplayLatency[" << name << "]: swap_chain=median "
                 << (stats.medianNs / 1e6) << "ms (p95 " << (stats.p95Ns / 1e6)
                 << ", n=" << stats.sampleCount
                 << " / expected_vsync " << (expectedVsyncNs / 1e6)
                 << "ms) refresh=" << hz
                 << "Hz scanout=" << scanoutMs
                 << "ms panel=" << kPanelResponseMs
                 << "ms => " << totalMs << "ms";
        if (totalMs > appliedMs) {
            appliedMs = totalMs;
        }
        ++validSurfaces;
        pt.disableLatencyCapture();
    }

    if (validSurfaces == 0) {
        int derived = (fallbackMaxMs > 0) ? fallbackMaxMs : kFallbackMs;
        LOG_INFO << "DisplayLatency: applied = " << derived
                 << "ms (refresh-rate-derived fallback)";
        return derived;
    }
    LOG_INFO << "DisplayLatency: applied = " << appliedMs << "ms (auto)";
    return appliedMs;
}


#ifdef HAVE_CONTRACT
namespace {
ContractModeTiming toContractTiming(const drmModeModeInfo& m) {
    ContractModeTiming t;
    t.clockKhz = m.clock;
    t.hdisplay = m.hdisplay; t.hsyncStart = m.hsync_start; t.hsyncEnd = m.hsync_end; t.htotal = m.htotal;
    t.vdisplay = m.vdisplay; t.vsyncStart = m.vsync_start; t.vsyncEnd = m.vsync_end; t.vtotal = m.vtotal;
    t.flags = m.flags;
    t.type = m.type;
    return t;
}
// PCI address of the GPU behind a DRM fd, "" when the device is not on PCI
// (or libdrm cannot tell). The hardware manager keys video ports on it.
std::string pciAddressOfDrmFd(int fd) {
    drmDevicePtr dev = nullptr;
    if (fd < 0 || drmGetDevice2(fd, 0, &dev) != 0 || !dev) {
        return {};
    }
    std::string address;
    if (dev->bustype == DRM_BUS_PCI && dev->businfo.pci) {
        const auto* p = dev->businfo.pci;
        address = formatPciAddress(p->domain, p->bus, p->dev, p->func);
    }
    drmFreeDevice(&dev);
    return address;
}
bool sameTiming(const ContractModeTiming& a, const ContractModeTiming& b) {
    return a.clockKhz == b.clockKhz && a.hdisplay == b.hdisplay && a.hsyncStart == b.hsyncStart &&
           a.hsyncEnd == b.hsyncEnd && a.htotal == b.htotal && a.vdisplay == b.vdisplay &&
           a.vsyncStart == b.vsyncStart && a.vsyncEnd == b.vsyncEnd && a.vtotal == b.vtotal &&
           (a.flags == b.flags);
}
}  // namespace

void DRMBackend::startContract() {
    ContractProtocol::Identity id;
#ifdef CUEMS_DEB_VERSION
    id.vcVersion = CUEMS_DEB_VERSION;
#else
    id.vcVersion = "unknown";
#endif
    char host[256] = {0};
    if (gethostname(host, sizeof(host) - 1) == 0) {
        id.hostname = host;
    }
    id.pid = static_cast<int64_t>(getpid());
    // output_color only when the virtual canvas is up and program B linked
    // (plan 2.7 r9). Both are settled by now (initVirtualCanvas ran inside
    // openWindow) and do not change until closeWindow stops this server.
    id.caps = ContractProtocol::caps(useVirtualCanvas_ && multiRenderer_ &&
                                     multiRenderer_->colorProgramAvailable());
    contractGpuPci_ = outputManager_ ? pciAddressOfDrmFd(outputManager_->getFd()) : std::string();
    LOG_INFO << "Contract: GPU PCI address "
             << (contractGpuPci_.empty() ? std::string("unknown (not a PCI device)") : contractGpuPci_);
    contractServer_ = std::make_unique<ContractServer>(contractSnapshot_, id);
    publishContractSnapshot(false);
    if (!contractServer_->start()) {
        contractServer_.reset();
    }
}

void DRMBackend::publishContractSnapshot(bool announce) {
    if (!contractServer_ || !outputManager_) {
        return;
    }
    ContractSnapshot snap;
    std::map<std::string, std::string> currentIdByConnector;
    for (const auto& r : outputManager_->getConnectorReports()) {
        ContractOutputHardware hw;
        hw.connector = r.info.name;
        hw.connection = r.connection == 1 ? "connected" : (r.connection == 2 ? "disconnected" : "unknown");
        hw.gpuPci = contractGpuPci_;
        hw.make = r.info.make;
        hw.model = r.info.model;
        hw.serial = r.info.serialNumber;
        hw.physicalWidthMm = r.info.physicalWidthMM;
        hw.physicalHeightMm = r.info.physicalHeightMM;
        for (const auto& m : r.modes) {
            hw.modes.push_back(ContractMode::fromTiming(toContractTiming(m)));
        }
        assignModeIds(hw.modes);
        const bool driven = surfaces_.count(r.info.name) && surfaces_.at(r.info.name) && r.hasCurrentMode;
        if (driven) {
            hw.current = ContractMode::fromTiming(toContractTiming(r.currentMode));
            hw.current.modeId = baseModeId(hw.current);
            for (const auto& m : hw.modes) {
                if (sameTiming(m.timing, hw.current.timing)) {
                    hw.current.modeId = m.modeId;
                    break;
                }
            }
            hw.hasCurrent = true;
            currentIdByConnector[hw.connector] = contractModeId(hw.current);
        }
        snap.hardware.push_back(std::move(hw));
    }

    snap.state.pacing = coupledPacing_ ? "coupled" : "per_surface";
    int cw = 0, ch = 0;
    if (getCanvasSize(cw, ch)) {
        snap.state.canvasWidth = cw;
        snap.state.canvasHeight = ch;
    }
    snap.state.configSource = access(kStartupDisplayConf, R_OK) == 0 ? kStartupDisplayConf : "drm_defaults";
    // Per-output color: the same report as output/list's output_color lines, so
    // `applied` has one definition (program linked, this output's draw not
    // failed). Empty in legacy mode: identity values, applied=false.
    std::vector<OutputColorReport> colors;
    getOutputColors(colors);
    contractColorDrawFailures_ = countColorDrawFailures();
    for (const auto& region : outputRegions_) {
        ContractOutputState o;
        o.connector = region.name;
        o.enabled = region.enabled && surfaces_.count(region.name) > 0;
        o.x = region.canvasX;
        o.y = region.canvasY;
        o.width = region.canvasWidth;
        o.height = region.canvasHeight;
        o.blendLeft = region.blend.left;
        o.blendRight = region.blend.right;
        o.blendTop = region.blend.top;
        o.blendBottom = region.blend.bottom;
        o.blendGamma = region.blend.gamma;
        auto it = currentIdByConnector.find(region.name);
        if (it != currentIdByConnector.end()) {
            o.modeId = it->second;
        }
        for (const auto& report : colors) {
            if (report.name != region.name) {
                continue;
            }
            o.color.brightness = report.color.brightness;
            o.color.contrast = report.color.contrast;
            o.color.saturation = report.color.saturation;
            o.color.hue = report.color.hue;
            o.color.gamma = report.color.gamma;
            o.color.lut = report.color.lutPath;
            o.color.lutStatus = lutStatusName(report.color.lutStatus);
            o.color.applied = report.applied;
            break;
        }
        snap.state.outputs.push_back(std::move(o));
    }
    contractSnapshot_.set(std::move(snap));
    if (announce) {
        contractServer_->publish(ContractProtocol::eventStateChanged(contractServer_->nextSeq(),
                                                                     contractServer_->pid()));
    }
}

std::size_t DRMBackend::countColorDrawFailures() const {
    // The flag is set on the renderer's copy during a draw and shared with the
    // owner (ColorDrawState); it only goes false -> true until a color change
    // replaces it, and that change marks the contract dirty anyway.
    std::size_t failures = 0;
    for (const auto& region : outputRegions_) {
        if (region.colorDraw && region.colorDraw->failed) {
            ++failures;
        }
    }
    return failures;
}

void DRMBackend::publishContractWarning(const std::string& kind, const std::string& detail) {
    if (contractServer_) {
        contractServer_->publish(ContractProtocol::eventModeWarning(contractServer_->nextSeq(),
                                                                    contractServer_->pid(), kind, detail));
    }
}
#endif  // HAVE_CONTRACT

} // namespace videocomposer

