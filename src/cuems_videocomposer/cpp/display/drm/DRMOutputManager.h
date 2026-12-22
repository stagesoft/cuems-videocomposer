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
 * DRMOutputManager.h - DRM/KMS output enumeration and management
 * 
 * Part of the Multi-Display Implementation for cuems-videocomposer.
 * Provides low-level access to display outputs via Linux DRM/KMS API.
 * 
 * Features:
 * - Enumerate all connected displays
 * - Parse EDID for monitor identification
 * - Mode setting (resolution/refresh rate)
 * - Atomic modesetting support
 * - CRTC allocation for multi-output
 */

#ifndef VIDEOCOMPOSER_DRMOUTPUTMANAGER_H
#define VIDEOCOMPOSER_DRMOUTPUTMANAGER_H

#include "../OutputInfo.h"
#include "SeatManager.h"
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <vector>
#include <map>
#include <string>
#include <functional>
#include <memory>

namespace videocomposer {

/**
 * ResolutionMode - How to select display resolution
 */
enum class ResolutionMode {
    NATIVE,         // Use EDID preferred mode (panel's true pixels)
    MAXIMUM,        // Use highest available resolution
    HD_1080P,       // Force 1920x1080 (or closest)
    HD_720P,        // Force 1280x720 (or closest)
    UHD_4K,         // Force 3840x2160 (or closest)
    CUSTOM          // Use custom per-output settings
};

/**
 * DRMPlane - Internal representation of a DRM plane
 * Used for atomic modesetting (FB_ID is a plane property, not CRTC)
 */
struct DRMPlane {
    uint32_t planeId = 0;           // DRM plane ID
    uint32_t possibleCrtcs = 0;     // Bitmask of CRTCs this plane can work with
    uint32_t type = 0;              // DRM_PLANE_TYPE_PRIMARY/OVERLAY/CURSOR
    
    // Property IDs (cached for atomic commits)
    uint32_t propFbId = 0;          // FB_ID property
    uint32_t propCrtcId = 0;        // CRTC_ID property
    uint32_t propSrcX = 0;          // SRC_X property
    uint32_t propSrcY = 0;          // SRC_Y property
    uint32_t propSrcW = 0;          // SRC_W property
    uint32_t propSrcH = 0;          // SRC_H property
    uint32_t propCrtcX = 0;         // CRTC_X property
    uint32_t propCrtcY = 0;         // CRTC_Y property
    uint32_t propCrtcW = 0;         // CRTC_W property
    uint32_t propCrtcH = 0;         // CRTC_H property
    
    bool propertiesLoaded = false;  // True if property IDs are cached
};

/**
 * DRMConnector - Internal representation of a DRM connector
 */
struct DRMConnector {
    uint32_t connectorId = 0;     // DRM connector ID
    uint32_t encoderId = 0;        // Associated encoder ID
    uint32_t crtcId = 0;           // Associated CRTC ID
    drmModeConnector* connector = nullptr;  // DRM connector (owned, must free)
    drmModeCrtc* savedCrtc = nullptr;       // Original mode for restore
    drmModeModeInfo currentMode = {};       // Current active mode (updated on mode change)
    bool hasCurrentMode = false;            // True if currentMode is valid
    OutputInfo info;               // Parsed output information
    bool acquired = false;         // Have we acquired this connector?
    
    // DRM property IDs (for atomic modesetting)
    uint32_t propCrtcId = 0;
    uint32_t propDpms = 0;
};

/**
 * DRMOutputManager - Manages DRM device and output enumeration
 * 
 * Handles:
 * - Opening DRM device (GPU)
 * - Enumerating connectors and CRTCs
 * - Reading EDID data
 * - Mode setting operations
 * - Atomic commit support
 */
class DRMOutputManager {
public:
    DRMOutputManager();
    ~DRMOutputManager();
    
    // ===== Initialization =====
    
    /**
     * Initialize with DRM device
     * @param devicePath Path to DRM device (e.g., "/dev/dri/card0")
     *                   Empty string = auto-detect
     * @return true on success
     */
    bool init(const std::string& devicePath = "");
    
    /**
     * Cleanup and release DRM resources
     */
    void cleanup();
    
    /**
     * Check if initialized
     */
    bool isInitialized() const { return drmFd_ >= 0; }
    
    // ===== DRM Device Access =====
    
    /**
     * Get DRM file descriptor (for GBM, EGL, etc.)
     */
    int getFd() const { return drmFd_; }
    
    /**
     * Get device path
     */
    const std::string& getDevicePath() const { return devicePath_; }

    /**
     * Get the SeatManager (for pre-flight checks before in-process modeset retries).
     * Returns nullptr if init() has not run.
     */
    SeatManager* getSeatManager() const { return seatManager_.get(); }

    // ===== Output Enumeration =====
    
    /**
     * Get all connected outputs (builds list from connectors)
     */
    std::vector<OutputInfo> getOutputs() const;

    /**
     * Every connector the card has (connected or not), with its raw DRM modes
     * and the mode currently driven, for the hardware-configuration contract
     * (remote/ContractTypes.h). Reads cached state only -- no probe.
     */
    struct ConnectorReport {
        OutputInfo info;
        int connection = 0;                    // drmModeConnection: 1 connected, 2 disconnected, 3 unknown
        std::vector<drmModeModeInfo> modes;
        bool hasCurrentMode = false;
        drmModeModeInfo currentMode = {};
    };
    std::vector<ConnectorReport> getConnectorReports() const;
    
    /**
     * Get connected output count
     */
    size_t getOutputCount() const;
    
    /**
     * Get DRM connector by index
     */
    const DRMConnector* getConnector(int index) const;
    
    /**
     * Get DRM connector by name
     */
    const DRMConnector* getConnectorByName(const std::string& name) const;
    
    /**
     * Get DRM connector (mutable)
     */
    DRMConnector* getConnector(int index);
    DRMConnector* getConnectorByName(const std::string& name);
    
    /**
     * Refresh output detection (hotplug handling)
     */
    bool refreshOutputs();
    
    // ===== Mode Setting =====
    
    /**
     * Set display mode for an output
     * @param index Output index
     * @param width Desired width
     * @param height Desired height
     * @param refreshRate Desired refresh rate (0 = any)
     * @return true on success
     */
    bool setMode(int index, int width, int height, double refreshRate = 0.0);
    
    /**
     * Set display mode by output name
     */
    bool setMode(const std::string& name, int width, int height, double refreshRate = 0.0);
    
    /**
     * Prepare mode change (store mode without calling drmModeSetCrtc)
     * The actual modeset happens when schedulePageFlip renders with modeSet_=false
     * @return true if mode is valid and available
     */
    bool prepareMode(int index, int width, int height, double refreshRate = 0.0);

    /**
     * Verify that drmModeGetCrtc reports a CRTC whose mode hdisplay/vdisplay
     * matches the requested mode. Compares resolution only — tolerant of kernel
     * timing normalization (clock/htotal/vtotal/flags differences).
     *
     * Caveat: the kernel's own readback can disagree with what the panel is
     * actually scanning out (e.g. cold-boot HDMI PHY race where SetCrtc returns
     * 0 and GetCrtc reports the requested mode but the link is still in 4K).
     * A "true" return means the kernel agrees with us, not that the sink does.
     *
     * @param fd        Open DRM fd (must be DRM master).
     * @param crtcId    The CRTC to read back.
     * @param requested The mode we asked drmModeSetCrtc to apply.
     * @return true iff drmModeGetCrtc succeeds AND actual.hdisplay == requested.hdisplay
     *         AND actual.vdisplay == requested.vdisplay. Returns false (and logs
     *         at LOG_ERROR) if drmModeGetCrtc returns nullptr or the comparison
     *         fails.
     */
    static bool verifyCrtcMode(int fd, uint32_t crtcId, const drmModeModeInfo& requested);

    /**
     * Read the connector's "link-status" DRM property. Kernels >=4.10 set this
     * to BAD when DP/HDMI link training failed after a successful modeset
     * ioctl (i.e. the kernel programmed the pipe but the actual link never
     * came up). Userspace is expected to either retry the modeset or surface
     * the failure.
     *
     * Returns:
     *   1  -> link-status property reads GOOD (the link trained successfully,
     *         or the property is absent — older kernel, treat as GOOD).
     *   0  -> link-status reads BAD (link training failed; caller should
     *         retry or escalate).
     *  -1  -> property API call failed (errno set). Treat as inconclusive.
     */
    static int readConnectorLinkStatus(int fd, uint32_t connectorId);

    /**
     * Clamp the connector's "max bpc" DRM property to maxBpc. No-op if the
     * connector doesn't expose that property (older kernels / non-i915
     * drivers don't always have it).
     *
     * Why this exists: on Intel TC-port DP connectors (Tiger/Alder Lake +
     * USB-C/Thunderbolt DDIs), the kernel auto-selects 12 bpc whenever the
     * monitor advertises max_bpc=12. Link training at 12 bpc is racy on
     * these ports — the modeset ioctl reports success, but the link drops
     * silently and the panel goes dark intermittently (one good restart,
     * one bad, with streaks). Our framebuffers are 8-bit (DRM_FORMAT_AR24
     * etc.), so 12 bpc only adds dither — it doesn't gain us color depth
     * but it does cost link reliability.
     *
     * Clamping to 8 bpc before drmModeSetCrtc removes the failure surface.
     * Returns true on success or when the property is absent (treated as
     * not applicable); false on a real error.
     */
    static bool setConnectorMaxBpc(int fd, uint32_t connectorId, uint64_t maxBpc);

    // ===== Resolution Mode Selection =====
    
    /**
     * Set global resolution mode policy
     * @param mode Resolution selection mode
     */
    void setResolutionMode(ResolutionMode mode);
    
    /**
     * Get current resolution mode
     */
    ResolutionMode getResolutionMode() const { return resolutionMode_; }
    
    /**
     * Apply resolution mode to all outputs
     * Call after init() to apply the configured resolution policy.
     * @return true if all outputs were configured successfully
     */
    bool applyResolutionMode();
    
    /**
     * Apply resolution mode to a specific output
     * @param index Output index
     * @return true on success
     */
    bool applyResolutionModeToOutput(int index);
    
    /**
     * Find best mode matching resolution criteria
     * @param connector The connector to search
     * @param targetWidth Target width (0 = any)
     * @param targetHeight Target height (0 = any)
     * @param preferHighest If true, prefer highest resolution when multiple match
     * @return Pointer to best mode, or nullptr if none found
     */
    const drmModeModeInfo* findBestMode(const DRMConnector& connector,
                                        int targetWidth = 0, int targetHeight = 0,
                                        bool preferHighest = false) const;
    
    /**
     * Restore original mode for all outputs
     */
    void restoreOriginalModes();

    /**
     * Per-output mode request coming from the operator's display.conf.
     *
     * The resolution policy is global, so before this there was no way to ask a
     * single output for a specific mode: display.conf's per-output `resolution=`
     * and `refresh=` were parsed into OutputConfiguration and then never read
     * (ClickUp 869efhv04). An output carrying an explicit refresh is "pinned" —
     * harmonizeRefreshRates() then leaves it alone, because otherwise it would
     * immediately raise it back to the highest rate every output supports, which
     * is what made 2x4K30 impossible to request.
     */
    struct OutputModeOverride {
        int width = 0;             // 0 = follow the global resolution policy
        int height = 0;
        double refreshRate = 0.0;  // >0 = pinned, excluded from harmonization
        bool interlaced = false;   // refresh=<field rate>i: an interlaced mode was asked for explicitly
    };

    /**
     * Install per-output overrides. Outputs with no entry keep policy behaviour.
     * Must be called before applyResolutionMode() to have any effect.
     */
    void setOutputModeOverrides(const std::map<std::string, OutputModeOverride>& overrides) {
        modeOverrides_ = overrides;
    }

    /** Override for an output, or nullptr when it has none. */
    const OutputModeOverride* getOutputModeOverride(const std::string& name) const {
        auto it = modeOverrides_.find(name);
        return it == modeOverrides_.end() ? nullptr : &it->second;
    }

    /**
     * Harmonize refresh rates across all connected outputs.
     * Called once from applyResolutionMode() after all outputs are configured.
     * Finds the highest refresh rate that all outputs support at their selected resolution.
     */
    void harmonizeRefreshRates();
    
    // ===== Atomic Modesetting =====
    
    /**
     * Check if atomic modesetting is supported
     */
    bool supportsAtomic() const { return atomicSupported_; }
    
    /**
     * Create an atomic request
     * @return Atomic request pointer (caller must free)
     */
    drmModeAtomicReq* createAtomicRequest();
    
    /**
     * Commit an atomic request
     * @param request Atomic request to commit
     * @param flags Commit flags (e.g., DRM_MODE_ATOMIC_NONBLOCK)
     * @return true on success
     */
    bool commitAtomic(drmModeAtomicReq* request, uint32_t flags);
    
    // ===== Plane Management =====
    
    /**
     * Get primary plane for a CRTC
     * @param crtcId CRTC ID
     * @return Pointer to plane, or nullptr if not found
     */
    DRMPlane* getPrimaryPlaneForCrtc(uint32_t crtcId);
    
    /**
     * Get all planes
     */
    const std::vector<DRMPlane>& getPlanes() const { return planes_; }
    
    // ===== CRTC Management =====
    
    /**
     * Get CRTC ID for an output
     */
    uint32_t getCrtcId(int index) const;
    
    /**
     * Find a free CRTC for a connector
     */
    uint32_t findCrtcForConnector(const drmModeConnector* connector);
    
    // ===== Property Access =====
    
    /**
     * Get property ID by name
     * @param objectId DRM object ID (connector, CRTC, etc.)
     * @param objectType Object type (DRM_MODE_OBJECT_*)
     * @param name Property name
     * @return Property ID, or 0 if not found
     */
    uint32_t getPropertyId(uint32_t objectId, uint32_t objectType, 
                           const std::string& name);
    
    /**
     * Get property value
     */
    uint64_t getPropertyValue(uint32_t objectId, uint32_t objectType,
                              const std::string& name);
    
    // ===== Hotplug Notification =====
    
    using HotplugCallback = std::function<void(const OutputInfo&, bool connected)>;
    
    /**
     * Set hotplug callback
     */
    void setHotplugCallback(HotplugCallback callback) { hotplugCallback_ = std::move(callback); }
    
    /**
     * Poll for hotplug events
     * Call periodically or when udev events indicate DRM changes
     */
    void pollHotplug();
    
private:
    // Seat management (for user-space DRM master)
    std::unique_ptr<SeatManager> seatManager_;
    
    // DRM device
    int drmFd_ = -1;
    std::string devicePath_;
    bool atomicSupported_ = false;
    ResolutionMode resolutionMode_ = ResolutionMode::HD_1080P;  // Default to 1080p

    // Per-output overrides from display.conf, keyed by connector name. Empty by
    // default, so an installation that sets nothing keeps the previous behaviour.
    std::map<std::string, OutputModeOverride> modeOverrides_;
    
    // DRM resources
    drmModeRes* resources_ = nullptr;
    
    // Connectors (single source of truth for output info)
    std::vector<DRMConnector> connectors_;
    
    // Planes (for atomic modesetting)
    std::vector<DRMPlane> planes_;
    
    // CRTC allocation tracking
    std::map<uint32_t, uint32_t> crtcToConnector_;  // crtcId -> connectorId
    
    // Hotplug
    HotplugCallback hotplugCallback_;
    
    // ===== Private Methods =====
    
    /**
     * Open DRM device
     */
    bool openDRMDevice(const std::string& path);
    
    /**
     * Auto-detect DRM device
     */
    std::string autoDetectDevice();
    
    /**
     * Detect all outputs
     */
    bool detectOutputs();
    
    /**
     * Get connector type name (HDMI, DP, VGA, etc.)
     */
    std::string getConnectorTypeName(uint32_t type) const;
    
    /**
     * Build connector name (e.g., "HDMI-A-1")
     */
    std::string getConnectorName(const drmModeConnector* conn) const;
    
    /**
     * Read and parse EDID data
     */
    void readEDID(DRMConnector& connector);
    
    /**
     * Parse modes from connector
     */
    void parseModes(DRMConnector& connector);
    
    /**
     * Find matching mode
     */
    drmModeModeInfo* findMode(drmModeConnector* conn, int width, int height,
                               double refreshRate, bool wantInterlaced = false,
                               const std::string& logName = std::string());
    
    /**
     * Get connector properties
     */
    void getConnectorProperties(DRMConnector& connector);
    
    /**
     * Allocate CRTC for connector
     */
    bool allocateCrtc(DRMConnector& connector);
    
    /**
     * Check if CRTC is available
     */
    bool isCrtcAvailable(uint32_t crtcId) const;
    
    /**
     * Enable atomic modesetting if supported
     */
    void enableAtomic();
    
    /**
     * Discover planes and their properties
     */
    void discoverPlanes();
    
    /**
     * Load property IDs for a plane
     */
    void loadPlaneProperties(DRMPlane& plane);
    
    /**
     * Get CRTC index in resources array
     */
    int getCrtcIndex(uint32_t crtcId) const;
};

} // namespace videocomposer

#endif // VIDEOCOMPOSER_DRMOUTPUTMANAGER_H

