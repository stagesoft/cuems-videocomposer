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
 * DRMOutputManager.cpp - DRM/KMS output enumeration implementation
 */

#include "DRMOutputManager.h"
#include <vector>
#include <sstream>
#include <limits>
#include "../ModeSelect.h"
#include "../../utils/Logger.h"

#include <fcntl.h>
#include <unistd.h>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <algorithm>
#include <cmath>
#include <iomanip>

// For EDID parsing
#include <libdrm/drm_mode.h>

namespace videocomposer {

// DRM connector type names
static const char* connectorTypeNames[] = {
    "Unknown",
    "VGA",
    "DVII",
    "DVID",
    "DVIA",
    "Composite",
    "SVIDEO",
    "LVDS",
    "Component",
    "9PinDIN",
    "DisplayPort",
    "HDMIA",
    "HDMIB",
    "TV",
    "eDP",
    "VIRTUAL",
    "DSI",
    "DPI",
    "WRITEBACK",
    "SPI",
    "USB"
};

DRMOutputManager::DRMOutputManager() {
}

DRMOutputManager::~DRMOutputManager() {
    cleanup();
}

bool DRMOutputManager::init(const std::string& devicePath) {
    // Initialize seat manager (for user-space DRM master access)
    seatManager_ = std::make_unique<SeatManager>();
    if (!seatManager_->init()) {
        LOG_WARNING << "DRMOutputManager: Failed to initialize seat manager";
        LOG_WARNING << "DRMOutputManager: Possible reasons:";
        LOG_WARNING << "  - seatd not running (try: sudo systemctl start seatd)";
        LOG_WARNING << "  - Another session (X11/Wayland) is active and holding the seat";
        LOG_WARNING << "  - User doesn't have permission (check logind session)";
        LOG_WARNING << "DRMOutputManager: Will attempt direct device access (may require root)";
        // Continue anyway - might work with root or proper permissions
    } else {
        LOG_INFO << "DRMOutputManager: Seat manager initialized successfully";
    }
    
    // Determine device path
    std::string path = devicePath;
    if (path.empty()) {
        path = autoDetectDevice();
        if (path.empty()) {
            LOG_ERROR << "DRMOutputManager: No DRM device found";
            return false;
        }
    }
    
    // Open DRM device
    if (!openDRMDevice(path)) {
        return false;
    }
    
    // Enable atomic modesetting if available
    enableAtomic();
    
    // TODO: Implement plane enumeration for format/modifier probing.
    // Currently we only enumerate connectors/CRTCs. For full mpv-style support:
    //   1. Call drmModeGetPlaneResources() to get all planes
    //   2. For each CRTC, find associated primary/overlay planes via drmModeGetPlane()
    //   3. Store plane IDs in DRMConnector structure for later use
    //   4. This enables format/modifier probing in DRMSurface (see TODOs there)
    // See mpv's drm_atomic_create_context() in video/out/drm_atomic.c:145
    
    // Get DRM resources
    resources_ = drmModeGetResources(drmFd_);
    if (!resources_) {
        LOG_ERROR << "DRMOutputManager: Failed to get DRM resources";
        
        // Check if this is an NVIDIA card and provide helpful hint
        drmVersion* version = drmGetVersion(drmFd_);
        if (version) {
            std::string driverName(version->name, version->name_len);
            drmFreeVersion(version);
            
            if (driverName == "nvidia-drm" || driverName.find("nvidia") != std::string::npos) {
                LOG_ERROR << "DRMOutputManager: NVIDIA driver detected without KMS support";
                LOG_ERROR << "DRMOutputManager: To fix, enable modesetting:";
                LOG_ERROR << "DRMOutputManager:   1. Add 'nvidia-drm.modeset=1' to kernel parameters, or";
                LOG_ERROR << "DRMOutputManager:   2. Run: echo 'options nvidia-drm modeset=1' | sudo tee /etc/modprobe.d/nvidia-drm.conf";
                LOG_ERROR << "DRMOutputManager:   3. Then: sudo update-initramfs -u && sudo reboot";
            } else {
                LOG_ERROR << "DRMOutputManager: Driver '" << driverName << "' may not support KMS";
                LOG_ERROR << "DRMOutputManager: Ensure no other process (compositor/X11) holds DRM master";
            }
        }
        
        cleanup();
        return false;
    }
    
    LOG_INFO << "DRMOutputManager: Device " << devicePath_ 
             << " has " << resources_->count_connectors << " connectors, "
             << resources_->count_crtcs << " CRTCs";
    
    // Discover planes (for atomic modesetting)
    if (atomicSupported_) {
        discoverPlanes();
    }
    
    // Detect outputs
    if (!detectOutputs()) {
        LOG_ERROR << "DRMOutputManager: Failed to detect outputs";
        cleanup();
        return false;
    }
    
    LOG_INFO << "DRMOutputManager: Detected " << getOutputCount() << " connected outputs";
    
    return true;
}

void DRMOutputManager::cleanup() {
    // Restore original modes
    restoreOriginalModes();
    
    // Free connectors
    for (auto& conn : connectors_) {
        if (conn.savedCrtc) {
            drmModeFreeCrtc(conn.savedCrtc);
            conn.savedCrtc = nullptr;
        }
        if (conn.connector) {
            drmModeFreeConnector(conn.connector);
            conn.connector = nullptr;
        }
    }
    connectors_.clear();
    crtcToConnector_.clear();
    
    // Free resources
    if (resources_) {
        drmModeFreeResources(resources_);
        resources_ = nullptr;
    }
    
    // Close device (via seat manager if available)
    if (drmFd_ >= 0) {
        if (seatManager_ && seatManager_->isInitialized()) {
            seatManager_->disableDevice(drmFd_);
            seatManager_->closeDevice(drmFd_);
        } else {
            close(drmFd_);
        }
        drmFd_ = -1;
    }
    
    // Cleanup seat manager
    if (seatManager_) {
        seatManager_->cleanup();
        seatManager_.reset();
    }
    
    devicePath_.clear();
}

std::string DRMOutputManager::autoDetectDevice() {
    // Try to find a DRM device with connected outputs
    DIR* dir = opendir("/dev/dri");
    if (!dir) {
        LOG_ERROR << "DRMOutputManager: Cannot open /dev/dri";
        return "";
    }
    
    std::string bestDevice;
    int bestConnected = 0;
    
    struct dirent* entry;
    while ((entry = readdir(dir)) != nullptr) {
        // Look for card* devices (not renderD*)
        if (strncmp(entry->d_name, "card", 4) != 0) {
            continue;
        }
        
        std::string path = std::string("/dev/dri/") + entry->d_name;
        
        // Try to open device
        int fd = open(path.c_str(), O_RDWR | O_CLOEXEC);
        if (fd < 0) {
            continue;
        }
        
        // Check for connected outputs
        drmModeRes* res = drmModeGetResources(fd);
        if (res) {
            int connected = 0;
            for (int i = 0; i < res->count_connectors; ++i) {
                drmModeConnector* conn = drmModeGetConnector(fd, res->connectors[i]);
                if (conn) {
                    if (conn->connection == DRM_MODE_CONNECTED) {
                        connected++;
                    }
                    drmModeFreeConnector(conn);
                }
            }
            
            if (connected > bestConnected) {
                bestConnected = connected;
                bestDevice = path;
            }
            
            drmModeFreeResources(res);
        }
        
        close(fd);
    }
    
    closedir(dir);
    
    if (bestDevice.empty()) {
        // Fallback to card0
        struct stat st;
        if (stat("/dev/dri/card0", &st) == 0) {
            bestDevice = "/dev/dri/card0";
        }
    }
    
    if (!bestDevice.empty()) {
        LOG_INFO << "DRMOutputManager: Auto-detected device: " << bestDevice;
    }
    
    return bestDevice;
}

bool DRMOutputManager::openDRMDevice(const std::string& path) {
    // Open device via seat manager if available, otherwise direct open
    if (seatManager_ && seatManager_->isInitialized()) {
        drmFd_ = seatManager_->openDevice(path);
        if (drmFd_ < 0) {
            LOG_ERROR << "DRMOutputManager: Cannot open " << path << " via seat manager";
            return false;
        }
        
        // Enable device (acquire DRM master)
        if (!seatManager_->enableDevice(drmFd_)) {
            LOG_WARNING << "DRMOutputManager: Could not acquire DRM master via seat manager";
            LOG_WARNING << "DRMOutputManager: Modesetting may fail, but rendering might work";
        }
    } else {
        // Fallback: direct open (requires root or proper permissions)
        drmFd_ = open(path.c_str(), O_RDWR | O_CLOEXEC);
        if (drmFd_ < 0) {
            LOG_ERROR << "DRMOutputManager: Cannot open " << path 
                      << ": " << strerror(errno);
            LOG_ERROR << "Ensure user is in 'video' group or running as root";
            LOG_ERROR << "Or install libseat-dev for user-space DRM master access";
            return false;
        }
        
        // Try to become master (may fail if another process holds it)
        if (drmSetMaster(drmFd_) != 0) {
            LOG_WARNING << "DRMOutputManager: Could not become DRM master";
            LOG_WARNING << "DRMOutputManager: Modesetting may fail, but rendering might work";
        }
    }
    
    devicePath_ = path;
    LOG_INFO << "DRMOutputManager: Opened " << path << " (fd=" << drmFd_ << ")";
    
    return true;
}

void DRMOutputManager::enableAtomic() {
    // Try to enable atomic modesetting
    if (drmSetClientCap(drmFd_, DRM_CLIENT_CAP_ATOMIC, 1) == 0) {
        atomicSupported_ = true;
        LOG_INFO << "DRMOutputManager: Atomic modesetting enabled";
    } else {
        atomicSupported_ = false;
        LOG_INFO << "DRMOutputManager: Atomic modesetting not available";
    }
    
    // Enable universal planes (needed for atomic)
    drmSetClientCap(drmFd_, DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1);
}

bool DRMOutputManager::detectOutputs() {
    if (!resources_) {
        return false;
    }
    
    connectors_.clear();
    
    // Iterate through all connectors
    for (int i = 0; i < resources_->count_connectors; ++i) {
        drmModeConnector* conn = drmModeGetConnector(drmFd_, resources_->connectors[i]);
        if (!conn) {
            continue;
        }
        
        DRMConnector drmConn;
        drmConn.connectorId = conn->connector_id;
        drmConn.connector = conn;
        drmConn.info.connected = (conn->connection == DRM_MODE_CONNECTED);
        drmConn.info.index = static_cast<int32_t>(connectors_.size());
        
        // Build connector name
        drmConn.info.name = getConnectorName(conn);
        
        // Only process connected outputs
        if (drmConn.info.connected) {
            // Parse modes
            parseModes(drmConn);
            
            // Read EDID
            readEDID(drmConn);
            
            // Get connector properties
            getConnectorProperties(drmConn);
            
            // Allocate CRTC
            if (allocateCrtc(drmConn)) {
                drmConn.info.enabled = true;
                
                // Save original CRTC state
                drmConn.savedCrtc = drmModeGetCrtc(drmFd_, drmConn.crtcId);
                if (drmConn.savedCrtc && drmConn.savedCrtc->mode_valid) {
                    // Use current mode from CRTC
                    drmConn.info.width = drmConn.savedCrtc->width;
                    drmConn.info.height = drmConn.savedCrtc->height;
                    drmConn.info.x = drmConn.savedCrtc->x;
                    drmConn.info.y = drmConn.savedCrtc->y;
                    
                    // Initialize currentMode from savedCrtc
                    drmConn.currentMode = drmConn.savedCrtc->mode;
                    drmConn.hasCurrentMode = true;
                    
                    // Get refresh rate from current mode
                    drmModeModeInfo* mode = &drmConn.savedCrtc->mode;
                    if (mode->htotal && mode->vtotal) {
                        drmConn.info.refreshRate = static_cast<double>(mode->clock * 1000) /
                                                   (mode->htotal * mode->vtotal);
                    }
                } else {
                    // No current mode set (no compositor running) - use preferred or first available mode
                    drmModeModeInfo* bestMode = nullptr;
                    
                    // Find preferred mode first
                    for (int m = 0; m < conn->count_modes; ++m) {
                        if (conn->modes[m].type & DRM_MODE_TYPE_PREFERRED) {
                            bestMode = &conn->modes[m];
                            break;
                        }
                    }
                    
                    // Fall back to first mode if no preferred
                    if (!bestMode && conn->count_modes > 0) {
                        bestMode = &conn->modes[0];
                    }
                    
                    if (bestMode) {
                        drmConn.info.width = bestMode->hdisplay;
                        drmConn.info.height = bestMode->vdisplay;
                        drmConn.info.x = 0;
                        drmConn.info.y = 0;
                        
                        // Initialize currentMode from bestMode
                        drmConn.currentMode = *bestMode;
                        drmConn.hasCurrentMode = true;
                        
                        if (bestMode->htotal && bestMode->vtotal) {
                            drmConn.info.refreshRate = static_cast<double>(bestMode->clock * 1000) /
                                                       (bestMode->htotal * bestMode->vtotal);
                        }
                        
                        LOG_INFO << "DRMOutputManager: No active mode on " << drmConn.info.name 
                                 << ", will use " << bestMode->hdisplay << "x" << bestMode->vdisplay
                                 << (bestMode->type & DRM_MODE_TYPE_PREFERRED ? " (preferred)" : "");
                    } else {
                        LOG_WARNING << "DRMOutputManager: No modes available for " << drmConn.info.name;
                    }
                }
            }
            
            LOG_INFO << "DRMOutputManager: Found output " << drmConn.info.name
                     << " (" << drmConn.info.getDisplayName() << ")"
                     << " " << drmConn.info.width << "x" << drmConn.info.height
                     << "@" << drmConn.info.refreshRate << "Hz";
        } else {
            // Disconnected connector - still track it
            drmConn.info.enabled = false;
        }
        
        connectors_.push_back(std::move(drmConn));
    }
    
    return getOutputCount() > 0;
}

std::string DRMOutputManager::getConnectorTypeName(uint32_t type) const {
    if (type < sizeof(connectorTypeNames) / sizeof(connectorTypeNames[0])) {
        return connectorTypeNames[type];
    }
    return "Unknown";
}

std::string DRMOutputManager::getConnectorName(const drmModeConnector* conn) const {
    std::string typeName;
    
    switch (conn->connector_type) {
        case DRM_MODE_CONNECTOR_VGA:
            typeName = "VGA";
            break;
        case DRM_MODE_CONNECTOR_DVII:
        case DRM_MODE_CONNECTOR_DVID:
        case DRM_MODE_CONNECTOR_DVIA:
            typeName = "DVI";
            break;
        case DRM_MODE_CONNECTOR_HDMIA:
        case DRM_MODE_CONNECTOR_HDMIB:
            typeName = "HDMI-A";
            break;
        case DRM_MODE_CONNECTOR_DisplayPort:
            typeName = "DP";
            break;
        case DRM_MODE_CONNECTOR_eDP:
            typeName = "eDP";
            break;
        case DRM_MODE_CONNECTOR_LVDS:
            typeName = "LVDS";
            break;
        case DRM_MODE_CONNECTOR_DSI:
            typeName = "DSI";
            break;
        default:
            typeName = getConnectorTypeName(conn->connector_type);
            break;
    }
    
    return typeName + "-" + std::to_string(conn->connector_type_id);
}

void DRMOutputManager::parseModes(DRMConnector& connector) {
    if (!connector.connector) {
        return;
    }
    
    connector.info.modes.clear();
    
    for (int i = 0; i < connector.connector->count_modes; ++i) {
        const drmModeModeInfo& mode = connector.connector->modes[i];
        
        OutputMode outMode;
        outMode.width = mode.hdisplay;
        outMode.height = mode.vdisplay;
        
        // Calculate refresh rate
        if (mode.htotal && mode.vtotal) {
            outMode.refreshRate = static_cast<double>(mode.clock * 1000) /
                                  (mode.htotal * mode.vtotal);
        }
        
        outMode.preferred = (mode.type & DRM_MODE_TYPE_PREFERRED) != 0;
        outMode.interlaced = (mode.flags & DRM_MODE_FLAG_INTERLACE) != 0;
        
        connector.info.modes.push_back(outMode);
    }
}

void DRMOutputManager::readEDID(DRMConnector& connector) {
    if (!connector.connector) {
        return;
    }
    
    // Find EDID property
    drmModeObjectProperties* props = drmModeObjectGetProperties(
        drmFd_, connector.connectorId, DRM_MODE_OBJECT_CONNECTOR);
    
    if (!props) {
        return;
    }
    
    for (uint32_t i = 0; i < props->count_props; ++i) {
        drmModePropertyPtr prop = drmModeGetProperty(drmFd_, props->props[i]);
        if (!prop) {
            continue;
        }
        
        if (strcmp(prop->name, "EDID") == 0 && props->prop_values[i]) {
            drmModePropertyBlobPtr blob = drmModeGetPropertyBlob(
                drmFd_, static_cast<uint32_t>(props->prop_values[i]));
            
            if (blob && blob->length >= 128) {
                const uint8_t* edid = static_cast<const uint8_t*>(blob->data);
                
                // Parse EDID header (bytes 0-7 should be 00 FF FF FF FF FF FF 00)
                if (edid[0] == 0x00 && edid[1] == 0xFF) {
                    // Manufacturer ID (bytes 8-9)
                    uint16_t mfgId = (edid[8] << 8) | edid[9];
                    char mfg[4];
                    mfg[0] = ((mfgId >> 10) & 0x1F) + 'A' - 1;
                    mfg[1] = ((mfgId >> 5) & 0x1F) + 'A' - 1;
                    mfg[2] = (mfgId & 0x1F) + 'A' - 1;
                    mfg[3] = '\0';
                    connector.info.make = mfg;
                    
                    // Physical size (bytes 21-22) - in cm, convert to mm
                    connector.info.physicalWidthMM = edid[21] * 10;
                    connector.info.physicalHeightMM = edid[22] * 10;
                    
                    // Look for descriptor blocks for monitor name
                    for (int desc = 0; desc < 4; ++desc) {
                        int offset = 54 + desc * 18;
                        if (offset + 18 > static_cast<int>(blob->length)) break;
                        
                        // Monitor name descriptor: 00 00 00 FC 00
                        if (edid[offset] == 0x00 && edid[offset + 1] == 0x00 &&
                            edid[offset + 2] == 0x00 && edid[offset + 3] == 0xFC) {
                            
                            char name[14];
                            memcpy(name, &edid[offset + 5], 13);
                            name[13] = '\0';
                            
                            // Remove trailing whitespace/newlines
                            for (int j = 12; j >= 0; --j) {
                                if (name[j] == ' ' || name[j] == '\n' || name[j] == '\r') {
                                    name[j] = '\0';
                                } else {
                                    break;
                                }
                            }
                            
                            connector.info.model = name;
                        }
                        
                        // Serial number descriptor: 00 00 00 FF 00
                        if (edid[offset] == 0x00 && edid[offset + 1] == 0x00 &&
                            edid[offset + 2] == 0x00 && edid[offset + 3] == 0xFF) {
                            
                            char serial[14];
                            memcpy(serial, &edid[offset + 5], 13);
                            serial[13] = '\0';
                            
                            for (int j = 12; j >= 0; --j) {
                                if (serial[j] == ' ' || serial[j] == '\n' || serial[j] == '\r') {
                                    serial[j] = '\0';
                                } else {
                                    break;
                                }
                            }
                            
                            connector.info.serialNumber = serial;
                        }
                    }
                }
                
                drmModeFreePropertyBlob(blob);
            }
        }
        
        drmModeFreeProperty(prop);
    }
    
    drmModeFreeObjectProperties(props);
}

void DRMOutputManager::getConnectorProperties(DRMConnector& connector) {
    drmModeObjectProperties* props = drmModeObjectGetProperties(
        drmFd_, connector.connectorId, DRM_MODE_OBJECT_CONNECTOR);
    
    if (!props) {
        return;
    }
    
    for (uint32_t i = 0; i < props->count_props; ++i) {
        drmModePropertyPtr prop = drmModeGetProperty(drmFd_, props->props[i]);
        if (!prop) {
            continue;
        }
        
        if (strcmp(prop->name, "CRTC_ID") == 0) {
            connector.propCrtcId = prop->prop_id;
        } else if (strcmp(prop->name, "DPMS") == 0) {
            connector.propDpms = prop->prop_id;
        }
        
        drmModeFreeProperty(prop);
    }
    
    drmModeFreeObjectProperties(props);
}

bool DRMOutputManager::allocateCrtc(DRMConnector& connector) {
    if (!connector.connector || !resources_) {
        return false;
    }
    
    // First, try the currently connected encoder's CRTC
    if (connector.connector->encoder_id) {
        drmModeEncoder* encoder = drmModeGetEncoder(drmFd_, connector.connector->encoder_id);
        if (encoder) {
            if (encoder->crtc_id && isCrtcAvailable(encoder->crtc_id)) {
                connector.encoderId = encoder->encoder_id;
                connector.crtcId = encoder->crtc_id;
                crtcToConnector_[connector.crtcId] = connector.connectorId;
                drmModeFreeEncoder(encoder);
                return true;
            }
            drmModeFreeEncoder(encoder);
        }
    }
    
    // Try all encoders for this connector
    for (int i = 0; i < connector.connector->count_encoders; ++i) {
        drmModeEncoder* encoder = drmModeGetEncoder(
            drmFd_, connector.connector->encoders[i]);
        
        if (!encoder) {
            continue;
        }
        
        // Try each CRTC this encoder can use
        for (int j = 0; j < resources_->count_crtcs; ++j) {
            if (!(encoder->possible_crtcs & (1 << j))) {
                continue;
            }
            
            uint32_t crtcId = resources_->crtcs[j];
            if (isCrtcAvailable(crtcId)) {
                connector.encoderId = encoder->encoder_id;
                connector.crtcId = crtcId;
                crtcToConnector_[crtcId] = connector.connectorId;
                drmModeFreeEncoder(encoder);
                return true;
            }
        }
        
        drmModeFreeEncoder(encoder);
    }
    
    LOG_WARNING << "DRMOutputManager: No available CRTC for " << connector.info.name;
    return false;
}

bool DRMOutputManager::isCrtcAvailable(uint32_t crtcId) const {
    return crtcToConnector_.find(crtcId) == crtcToConnector_.end();
}

const DRMConnector* DRMOutputManager::getConnector(int index) const {
    if (index < 0 || index >= static_cast<int>(connectors_.size())) {
        return nullptr;
    }
    return &connectors_[index];
}

const DRMConnector* DRMOutputManager::getConnectorByName(const std::string& name) const {
    for (const auto& conn : connectors_) {
        if (conn.info.name == name) {
            return &conn;
        }
    }
    return nullptr;
}

DRMConnector* DRMOutputManager::getConnector(int index) {
    if (index < 0 || index >= static_cast<int>(connectors_.size())) {
        return nullptr;
    }
    return &connectors_[index];
}

DRMConnector* DRMOutputManager::getConnectorByName(const std::string& name) {
    for (auto& conn : connectors_) {
        if (conn.info.name == name) {
            return &conn;
        }
    }
    return nullptr;
}

// ============================================================================
// Output Access (builds from connectors_ - single source of truth)
// ============================================================================

std::vector<OutputInfo> DRMOutputManager::getOutputs() const {
    std::vector<OutputInfo> result;
    for (const auto& conn : connectors_) {
        if (conn.info.connected && conn.info.enabled) {
            result.push_back(conn.info);
        }
    }
    return result;
}

std::vector<DRMOutputManager::ConnectorReport> DRMOutputManager::getConnectorReports() const {
    std::vector<ConnectorReport> result;
    for (const auto& conn : connectors_) {
        ConnectorReport r;
        r.info = conn.info;
        if (conn.connector) {
            r.connection = static_cast<int>(conn.connector->connection);
            for (int m = 0; m < conn.connector->count_modes; ++m) {
                r.modes.push_back(conn.connector->modes[m]);
            }
        }
        r.hasCurrentMode = conn.hasCurrentMode;
        r.currentMode = conn.currentMode;
        result.push_back(std::move(r));
    }
    return result;
}

size_t DRMOutputManager::getOutputCount() const {
    size_t count = 0;
    for (const auto& conn : connectors_) {
        if (conn.info.connected && conn.info.enabled) {
            ++count;
        }
    }
    return count;
}

bool DRMOutputManager::refreshOutputs() {
    // Re-probe connectors for hotplug changes
    bool changed = false;
    
    for (auto& conn : connectors_) {
        if (!conn.connector) {
            continue;
        }
        
        // Get fresh connector state
        drmModeConnector* fresh = drmModeGetConnector(drmFd_, conn.connectorId);
        if (!fresh) {
            continue;
        }
        
        bool wasConnected = conn.info.connected;
        bool isConnected = (fresh->connection == DRM_MODE_CONNECTED);
        
        if (wasConnected != isConnected) {
            changed = true;
            conn.info.connected = isConnected;
            
            if (isConnected) {
                // Update connector info
                drmModeFreeConnector(conn.connector);
                conn.connector = fresh;
                parseModes(conn);
                readEDID(conn);
                
                if (hotplugCallback_) {
                    hotplugCallback_(conn.info, true);
                }
            } else {
                drmModeFreeConnector(fresh);
                
                // Release CRTC
                auto it = crtcToConnector_.find(conn.crtcId);
                if (it != crtcToConnector_.end()) {
                    crtcToConnector_.erase(it);
                }
                conn.crtcId = 0;
                conn.info.enabled = false;
                
                if (hotplugCallback_) {
                    hotplugCallback_(conn.info, false);
                }
            }
        } else {
            drmModeFreeConnector(fresh);
        }
    }
    
    // No need to rebuild - getOutputs() builds from connectors_ dynamically
    
    return changed;
}

namespace {

double modeHz(const drmModeModeInfo* m) {
    return (m && m->htotal && m->vtotal)
        ? static_cast<double>(m->clock) * 1000.0 / (static_cast<double>(m->htotal) * static_cast<double>(m->vtotal))
        : 0.0;
}

/// A pinned refresh differs from the mode's by more than this = not honoured (plan 1amfwm7gq3y §4.3). Tight on
/// purpose: `refresh=60` answered with 59.95 (1920x1200 CVT-RB) or 59.94 (a TV) is the trap the warning exists for,
/// and `refresh=59.94` against a 59.9402 Hz mode (integer-kHz clock) must still pass.
constexpr double kRefreshHonouredTolHz = 0.005;

ModeView viewOf(const drmModeModeInfo& m) {
    ModeView v;
    v.width = m.hdisplay;
    v.height = m.vdisplay;
    v.frameHz = modeHz(&m);
    v.interlaced = (m.flags & DRM_MODE_FLAG_INTERLACE) != 0;
    v.preferred = (m.type & DRM_MODE_TYPE_PREFERRED) != 0;
    return v;
}

std::vector<ModeView> viewsOf(const drmModeConnector* conn) {
    std::vector<ModeView> views;
    views.reserve(conn->count_modes);
    for (int i = 0; i < conn->count_modes; ++i) {
        views.push_back(viewOf(conn->modes[i]));
    }
    return views;
}

/// The plan's WARNING: the operator pinned a refresh the sink does not offer at that resolution; findMode() took
/// another one, and the cadence of every layer on that output follows the mode, not the request. The decision and the
/// list of rates are refreshPinNotHonoured() and offeredRefreshRates() (display/ModeSelect.h).
void warnIfRefreshNotHonoured(const std::string& name, drmModeConnector* conn, double asked, bool askedInterlaced,
                              const drmModeModeInfo* mode, const char* via) {
    if (!conn || !mode || asked <= 0.0) {
        return;
    }
    const ModeView chosen = viewOf(*mode);
    if (!refreshPinNotHonoured(asked, askedInterlaced, chosen, kRefreshHonouredTolHz)) {
        return;
    }
    const std::vector<double> rates = offeredRefreshRates(viewsOf(conn), mode->hdisplay, mode->vdisplay);
    std::ostringstream offer;
    offer << std::fixed << std::setprecision(3);
    for (size_t i = 0; i < rates.size(); ++i) {
        offer << (i ? ", " : "") << rates[i];
    }
    std::ostringstream line;
    line << std::fixed << std::setprecision(3) << "display: [output:" << name << "] refresh=" << asked
         << (askedInterlaced ? "i" : "") << " not available at " << mode->hdisplay << "x" << mode->vdisplay
         << ": using " << mode->hdisplay << "x" << mode->vdisplay << "@" << chosen.frameHz << " Hz; the sink offers "
         << offer.str() << " Hz" << (askedInterlaced ? " progressive" : "") << " at that resolution (" << via << ")";
    LOG_WARNING << line.str();
}

}  // namespace

drmModeModeInfo* DRMOutputManager::findMode(drmModeConnector* conn,
                                            int width, int height,
                                            double refreshRate, bool wantInterlaced,
                                            const std::string& logName) {
    if (!conn) {
        return nullptr;
    }
    const std::vector<ModeView> views = viewsOf(conn);
    const ModePick pick = pickModeForRefresh(views, width, height, refreshRate, wantInterlaced);
    if (pick.index < 0) {
        return nullptr;
    }
    const ModeView& chosen = views[pick.index];
    const std::string who = logName.empty() ? std::string("output") : logName;
    if (pick.kind == ModePick::Kind::NativeProgressive) {
        LOG_ERROR << "DRMOutputManager: " << who << ": " << width << "x" << height << "@"
                  << refreshRate << (wantInterlaced ? "i" : "") << " does not exist as "
                  << (wantInterlaced ? "an interlaced" : "a progressive") << " mode on this monitor; using the native "
                  << "progressive " << chosen.width << "x" << chosen.height << "@" << chosen.frameHz
                  << "Hz instead (interlaced modes are used only when asked for, e.g. refresh=60i)";
    } else if (pick.kind == ModePick::Kind::OnlyInterlaced) {
        LOG_WARNING << "DRMOutputManager: " << who << ": no progressive " << width << "x" << height
                    << " mode exists; using INTERLACED " << chosen.width << "x" << chosen.height
                    << "i (field rate " << fieldRateHz(chosen) << "Hz)";
    } else if (chosen.interlaced) {
        LOG_INFO << "DRMOutputManager: " << who << ": interlaced mode as requested, field rate "
                 << fieldRateHz(chosen) << "Hz";
    }
    return &conn->modes[pick.index];
}

bool DRMOutputManager::setMode(int index, int width, int height, double refreshRate) {
    LOG_INFO << "DRMOutputManager::setMode called: index=" << index 
             << " " << width << "x" << height << "@" << refreshRate;
    
    DRMConnector* conn = getConnector(index);
    if (!conn || !conn->connector || !conn->crtcId) {
        LOG_ERROR << "DRMOutputManager: Invalid output index " << index;
        return false;
    }
    
    LOG_INFO << "  Connector: " << conn->info.name << " crtcId=" << conn->crtcId;
    
    drmModeModeInfo* mode = findMode(conn->connector, width, height, refreshRate, false, conn->info.name);
    if (!mode) {
        LOG_ERROR << "DRMOutputManager: Mode not found: " 
                  << width << "x" << height << "@" << refreshRate;
        return false;
    }
    
    LOG_INFO << "  Found mode: " << mode->hdisplay << "x" << mode->vdisplay 
             << " clock=" << mode->clock;
    warnIfRefreshNotHonoured(conn->info.name, conn->connector, refreshRate, false, mode, "/output/mode");
    
    // Clamp connector max bpc to 8 — our framebuffers are 8-bit (AR24), and
    // 12 bpc on Intel TC-port DP makes link training intermittently fail
    // (see setConnectorMaxBpc docstring).
    setConnectorMaxBpc(drmFd_, conn->connectorId, 8);

    // Set mode (with fb_id=0 to just configure mode, actual framebuffer set in schedulePageFlip)
    LOG_INFO << "  Calling drmModeSetCrtc...";
    int ret = drmModeSetCrtc(drmFd_, conn->crtcId, 0, 0, 0,
                             &conn->connectorId, 1, mode);

    if (ret != 0) {
        LOG_ERROR << "DRMOutputManager: drmModeSetCrtc failed: " << strerror(-ret);
        return false;
    }

    if (!verifyCrtcMode(drmFd_, conn->crtcId, *mode)) {
        return false;
    }
    if (readConnectorLinkStatus(drmFd_, conn->connectorId) == 0) {
        LOG_ERROR << "DRMOutputManager::setMode: link-status=BAD on connectorId="
                  << conn->connectorId << " after mode change — failing the call";
        return false;
    }

    // Save the new current mode (for use in schedulePageFlip after resize)
    conn->currentMode = *mode;
    conn->hasCurrentMode = true;
    
    // Update stored info
    conn->info.width = mode->hdisplay;
    conn->info.height = mode->vdisplay;
    if (mode->htotal && mode->vtotal) {
        conn->info.refreshRate = static_cast<double>(mode->clock * 1000) /
                                 (mode->htotal * mode->vtotal);
    }
    
    LOG_INFO << "DRMOutputManager: Set mode " << conn->info.name << " to "
             << conn->info.width << "x" << conn->info.height 
             << "@" << conn->info.refreshRate << "Hz";
    
    return true;
}

bool DRMOutputManager::prepareMode(int index, int width, int height, double refreshRate) {
    LOG_INFO << "DRMOutputManager::prepareMode: index=" << index 
             << " " << width << "x" << height << "@" << refreshRate;
    
    DRMConnector* conn = getConnector(index);
    if (!conn || !conn->connector || !conn->crtcId) {
        LOG_ERROR << "DRMOutputManager::prepareMode: Invalid output index " << index;
        return false;
    }
    
    drmModeModeInfo* mode = findMode(conn->connector, width, height, refreshRate, false, conn->info.name);
    if (!mode) {
        LOG_WARNING << "=== MODE NOT AVAILABLE ===";
        LOG_WARNING << "  Output: " << conn->info.name;
        LOG_WARNING << "  Requested: " << width << "x" << height << "@" << refreshRate << "Hz";
        LOG_WARNING << "  Available modes for " << conn->info.name << ":";
        
        // List all available modes
        for (int i = 0; i < conn->connector->count_modes; ++i) {
            drmModeModeInfo* m = &conn->connector->modes[i];
            double refresh = 0.0;
            if (m->htotal && m->vtotal) {
                refresh = static_cast<double>(m->clock * 1000) / (m->htotal * m->vtotal);
            }
            LOG_WARNING << "    - " << m->hdisplay << "x" << m->vdisplay 
                       << "@" << std::fixed << std::setprecision(1) << refresh << "Hz"
                       << (m->type & DRM_MODE_TYPE_PREFERRED ? " (preferred)" : "");
        }
        LOG_WARNING << "==========================";
        return false;
    }
    
    LOG_INFO << "DRMOutputManager::prepareMode: Found mode " << mode->hdisplay << "x" << mode->vdisplay;
    
    // Store the new mode (will be applied in schedulePageFlip when modeSet_=false)
    conn->currentMode = *mode;
    conn->hasCurrentMode = true;
    
    // Update stored info
    conn->info.width = mode->hdisplay;
    conn->info.height = mode->vdisplay;
    if (mode->htotal && mode->vtotal) {
        conn->info.refreshRate = static_cast<double>(mode->clock * 1000) /
                                 (mode->htotal * mode->vtotal);
    }
    
    LOG_INFO << "DRMOutputManager::prepareMode: Prepared " << conn->info.name << " for "
             << conn->info.width << "x" << conn->info.height 
             << "@" << conn->info.refreshRate << "Hz (modeset pending)";
    
    return true;
}

bool DRMOutputManager::setMode(const std::string& name, int width, int height, double refreshRate) {
    DRMConnector* conn = getConnectorByName(name);
    if (!conn) {
        LOG_ERROR << "DRMOutputManager: Output not found: " << name;
        return false;
    }
    
    return setMode(conn->info.index, width, height, refreshRate);
}

// ============================================================================
// Resolution Mode Selection
// ============================================================================

void DRMOutputManager::setResolutionMode(ResolutionMode mode) {
    resolutionMode_ = mode;
}

bool DRMOutputManager::applyResolutionMode() {
    bool allSuccess = true;

    for (size_t i = 0; i < connectors_.size(); ++i) {
        if (connectors_[i].info.connected) {
            if (!applyResolutionModeToOutput(static_cast<int>(i))) {
                allSuccess = false;
            }
        }
    }

    // Harmonize refresh rates once after all outputs are configured
    harmonizeRefreshRates();

    // No need to rebuild - getOutputs() builds from connectors_ dynamically

    return allSuccess;
}

bool DRMOutputManager::applyResolutionModeToOutput(int index) {
    DRMConnector* conn = getConnector(index);
    if (!conn || !conn->connector) {
        return false;
    }
    
    const drmModeModeInfo* bestMode = nullptr;

    // An explicit per-output request in display.conf outranks the global policy.
    // Without this the operator's `resolution=` / `refresh=` were parsed, stored,
    // written back on save and never consulted (ClickUp 869efhv04).
    const OutputModeOverride* ovr = getOutputModeOverride(conn->info.name);
    if (ovr && (ovr->width > 0 || ovr->refreshRate > 0.0)) {
        // Whichever half of the request was left unspecified keeps what the policy
        // would have chosen, so `refresh=` alone preserves the resolution and
        // `resolution=` alone preserves the rate.
        int wantW = ovr->width;
        int wantH = ovr->height;
        if (wantW <= 0 || wantH <= 0) {
            wantW = conn->info.width;
            wantH = conn->info.height;
        }

        const drmModeModeInfo* requested =
            findMode(conn->connector, wantW, wantH, ovr->refreshRate, ovr->interlaced, conn->info.name);
        if (!requested) {
            // Fail loudly. Silently dropping to the preferred mode is what kept the
            // original bug invisible: the operator had no way to tell that the mode
            // they asked for did not exist.
            LOG_ERROR << "DRMOutputManager: " << conn->info.name
                      << " requested " << wantW << "x" << wantH << "@"
                      << (ovr->refreshRate > 0.0 ? std::to_string(ovr->refreshRate) : std::string("any"))
                      << " in display.conf, but the connector has no such mode - "
                      << "falling back to the resolution policy";
        } else {
            conn->info.width = requested->hdisplay;
            conn->info.height = requested->vdisplay;
            if (requested->htotal && requested->vtotal) {
                conn->info.refreshRate = (double)requested->clock * 1000.0 /
                                         ((double)requested->htotal * (double)requested->vtotal);
            }
            conn->currentMode = *requested;
            conn->hasCurrentMode = true;
            warnIfRefreshNotHonoured(conn->info.name, conn->connector, ovr->refreshRate, ovr->interlaced, requested,
                                     "display.conf");

            LOG_INFO << "DRMOutputManager: " << conn->info.name
                     << " configured from display.conf to "
                     << requested->hdisplay << "x" << requested->vdisplay
                     << "@" << conn->info.refreshRate << "Hz"
                     << (ovr->refreshRate > 0.0 ? " (refresh pinned)" : "");
            return true;
        }
    }

    switch (resolutionMode_) {
        case ResolutionMode::NATIVE:
            bestMode = findBestMode(*conn, 0, 0, false);  // Use EDID preferred (panel's native)
            break;
            
        case ResolutionMode::MAXIMUM:
            bestMode = findBestMode(*conn, 0, 0, true);   // Use highest available
            break;
            
        case ResolutionMode::HD_1080P:
            bestMode = findBestMode(*conn, 1920, 1080, false);
            if (!bestMode) {
                // Fallback to any 1080-height mode
                bestMode = findBestMode(*conn, 0, 1080, false);
            }
            break;
            
        case ResolutionMode::HD_720P:
            bestMode = findBestMode(*conn, 1280, 720, false);
            if (!bestMode) {
                bestMode = findBestMode(*conn, 0, 720, false);
            }
            break;
            
        case ResolutionMode::UHD_4K:
            bestMode = findBestMode(*conn, 3840, 2160, false);
            if (!bestMode) {
                // Try other 4K variants
                bestMode = findBestMode(*conn, 4096, 2160, false);
            }
            break;
            
        case ResolutionMode::CUSTOM:
            // Custom mode - don't change, use existing
            return true;
    }
    
    if (!bestMode) {
        LOG_WARNING << "DRMOutputManager: No suitable mode found for " << conn->info.name
                    << ", using current mode";
        return false;
    }
    
    // Update connector info with selected mode
    conn->info.width = bestMode->hdisplay;
    conn->info.height = bestMode->vdisplay;
    if (bestMode->htotal && bestMode->vtotal) {
        conn->info.refreshRate = (double)bestMode->clock * 1000.0 / 
                                 ((double)bestMode->htotal * (double)bestMode->vtotal);
    }
    
    // Store the current mode for schedulePageFlip
    conn->currentMode = *bestMode;
    conn->hasCurrentMode = true;
    
    LOG_INFO << "DRMOutputManager: " << conn->info.name << " configured to "
             << bestMode->hdisplay << "x" << bestMode->vdisplay
             << "@" << conn->info.refreshRate << "Hz";
    
    return true;
}

const drmModeModeInfo* DRMOutputManager::findBestMode(const DRMConnector& connector,
                                                       int targetWidth, int targetHeight,
                                                       bool preferHighest) const {
    if (!connector.connector) {
        return nullptr;
    }
    
    const drmModeModeInfo* bestMode = nullptr;
    // Lowest possible: the interlaced penalty below makes a score negative, and a sink with interlaced modes only
    // must still get one of them.
    int bestScore = std::numeric_limits<int>::min();
    
    for (int i = 0; i < connector.connector->count_modes; ++i) {
        const drmModeModeInfo* mode = &connector.connector->modes[i];
        int score = 0;
        
        // Check if this mode matches target (if specified)
        if (targetWidth > 0 && mode->hdisplay != static_cast<uint16_t>(targetWidth)) {
            continue;
        }
        if (targetHeight > 0 && mode->vdisplay != static_cast<uint16_t>(targetHeight)) {
            continue;
        }
        
        // Calculate score
        if (preferHighest) {
            // Score based on total pixels
            score = mode->hdisplay * mode->vdisplay;
        } else {
            // Prefer modes marked as preferred
            if (mode->type & DRM_MODE_TYPE_PREFERRED) {
                score = 1000000;  // High priority for preferred
            }
            // Add resolution as secondary factor
            score += mode->hdisplay * mode->vdisplay / 1000;
        }
        
        // Interlaced only when nothing progressive qualifies (R11): outweighs
        // even the preferred bonus.
        if (mode->flags & DRM_MODE_FLAG_INTERLACE) {
            score -= 2000000;
        }

        // Prefer higher refresh rate as tiebreaker
        if (mode->htotal && mode->vtotal) {
            double refresh = (double)mode->clock * 1000.0 / 
                            ((double)mode->htotal * (double)mode->vtotal);
            score += static_cast<int>(refresh);
        }
        
        if (score > bestScore) {
            bestScore = score;
            bestMode = mode;
        }
    }
    
    return bestMode;
}

void DRMOutputManager::restoreOriginalModes() {
    for (auto& conn : connectors_) {
        if (conn.savedCrtc && conn.crtcId) {
            int ret = drmModeSetCrtc(drmFd_,
                          conn.savedCrtc->crtc_id,
                          conn.savedCrtc->buffer_id,
                          conn.savedCrtc->x, conn.savedCrtc->y,
                          &conn.connectorId, 1,
                          &conn.savedCrtc->mode);
            if (ret != 0) {
                LOG_WARNING << "DRMOutputManager: restoreOriginalModes drmModeSetCrtc"
                            << " failed for " << conn.info.name
                            << ": " << strerror(-ret);
                continue;
            }
            // Cleanup path: verify but do not block teardown on mismatch.
            (void)verifyCrtcMode(drmFd_, conn.crtcId, conn.savedCrtc->mode);
        }
    }
}

bool DRMOutputManager::setConnectorMaxBpc(int fd, uint32_t connectorId,
                                          uint64_t maxBpc) {
    drmModeObjectProperties* props =
        drmModeObjectGetProperties(fd, connectorId, DRM_MODE_OBJECT_CONNECTOR);
    if (!props) {
        LOG_WARNING << "DRMOutputManager: setConnectorMaxBpc: drmModeObjectGetProperties"
                    << " failed for connectorId=" << connectorId
                    << ": " << strerror(errno);
        return false;
    }

    bool found = false;
    bool ok = true;
    for (uint32_t i = 0; i < props->count_props; ++i) {
        drmModePropertyRes* p = drmModeGetProperty(fd, props->props[i]);
        if (!p) continue;
        if (std::strcmp(p->name, "max bpc") == 0) {
            found = true;
            uint64_t current = props->prop_values[i];
            if (current != maxBpc) {
                int r = drmModeObjectSetProperty(fd, connectorId,
                                                 DRM_MODE_OBJECT_CONNECTOR,
                                                 p->prop_id, maxBpc);
                if (r != 0) {
                    LOG_WARNING << "DRMOutputManager: setConnectorMaxBpc: failed to set"
                                << " 'max bpc'=" << maxBpc << " on connectorId="
                                << connectorId << ": " << strerror(-r);
                    ok = false;
                } else {
                    LOG_INFO << "DRMOutputManager: clamped 'max bpc' from " << current
                             << " to " << maxBpc << " on connectorId=" << connectorId;
                }
            }
            drmModeFreeProperty(p);
            break;
        }
        drmModeFreeProperty(p);
    }
    drmModeFreeObjectProperties(props);

    if (!found) {
        LOG_DEBUG << "DRMOutputManager: setConnectorMaxBpc: 'max bpc' property absent"
                  << " on connectorId=" << connectorId << " (driver doesn't expose it)";
    }
    return ok;
}

int DRMOutputManager::readConnectorLinkStatus(int fd, uint32_t connectorId) {
    drmModeObjectProperties* props =
        drmModeObjectGetProperties(fd, connectorId, DRM_MODE_OBJECT_CONNECTOR);
    if (!props) {
        LOG_WARNING << "DRMOutputManager: readConnectorLinkStatus:"
                    << " drmModeObjectGetProperties failed for connectorId="
                    << connectorId << ": " << strerror(errno);
        return -1;
    }

    int result = 1;  // default to GOOD if property absent (older kernels)
    bool found = false;
    for (uint32_t i = 0; i < props->count_props; ++i) {
        drmModePropertyRes* p = drmModeGetProperty(fd, props->props[i]);
        if (!p) continue;
        if (std::strcmp(p->name, "link-status") == 0) {
            found = true;
            // DRM_MODE_LINK_STATUS_GOOD = 0, DRM_MODE_LINK_STATUS_BAD = 1
            uint64_t v = props->prop_values[i];
            if (v == 1) {
                LOG_ERROR << "DRMOutputManager: link-status=BAD on connectorId="
                          << connectorId << " (kernel detected DP/HDMI link training failure)";
                result = 0;
            } else {
                LOG_DEBUG << "DRMOutputManager: link-status=GOOD on connectorId="
                          << connectorId;
                result = 1;
            }
            drmModeFreeProperty(p);
            break;
        }
        drmModeFreeProperty(p);
    }
    drmModeFreeObjectProperties(props);

    if (!found) {
        LOG_DEBUG << "DRMOutputManager: link-status property absent on connectorId="
                  << connectorId << " (kernel/driver doesn't expose it; treating as GOOD)";
    }
    return result;
}

bool DRMOutputManager::verifyCrtcMode(int fd, uint32_t crtcId,
                                      const drmModeModeInfo& requested) {
    drmModeCrtc* actual = drmModeGetCrtc(fd, crtcId);
    if (!actual) {
        LOG_ERROR << "DRMOutputManager: verifyCrtcMode: drmModeGetCrtc failed for"
                  << " crtcId=" << crtcId << ": " << strerror(errno);
        return false;
    }

    const bool ok = (actual->mode.hdisplay == requested.hdisplay) &&
                    (actual->mode.vdisplay == requested.vdisplay);

    if (!ok) {
        LOG_ERROR << "DRMOutputManager: verifyCrtcMode MISMATCH on crtcId=" << crtcId
                  << " — requested " << requested.hdisplay << "x" << requested.vdisplay
                  << " (clock=" << requested.clock << " htotal=" << requested.htotal
                  << " vtotal=" << requested.vtotal << ")"
                  << " actual " << actual->mode.hdisplay << "x" << actual->mode.vdisplay
                  << " (clock=" << actual->mode.clock << " htotal=" << actual->mode.htotal
                  << " vtotal=" << actual->mode.vtotal
                  << " mode_valid=" << (actual->mode_valid ? 1 : 0) << ")";
    } else {
        LOG_INFO << "DRMOutputManager: verifyCrtcMode OK on crtcId=" << crtcId
                 << " — " << actual->mode.hdisplay << "x" << actual->mode.vdisplay;
    }

    drmModeFreeCrtc(actual);
    return ok;
}

void DRMOutputManager::harmonizeRefreshRates() {
    // Collect refresh rates from all connected outputs that have a selected mode.
    //
    // An output whose display.conf section pins an explicit refresh= is excluded:
    // harmonization always climbs to the highest rate every output supports, so
    // including a pinned output would immediately undo the operator's request.
    // That is precisely what made 2x4K30 impossible to ask for (ClickUp 869efhv04)
    // — the capacity-relevant configuration on the FP530, where 60Hz drops frames
    // and 30Hz does not. Outputs without a pin still harmonize among themselves.
    std::vector<size_t> connectedIndices;
    std::vector<std::string> pinnedNames;
    for (size_t i = 0; i < connectors_.size(); ++i) {
        if (!connectors_[i].info.connected || !connectors_[i].hasCurrentMode) {
            continue;
        }
        const OutputModeOverride* ovr = getOutputModeOverride(connectors_[i].info.name);
        if (ovr && ovr->refreshRate > 0.0) {
            pinnedNames.push_back(connectors_[i].info.name);
            continue;
        }
        connectedIndices.push_back(i);
    }

    if (!pinnedNames.empty()) {
        std::string names;
        for (const auto& n : pinnedNames) {
            if (!names.empty()) names += ", ";
            names += n;
        }
        LOG_INFO << "DRMOutputManager: refresh rate pinned by display.conf on " << names
                 << " - excluded from harmonization";
    }

    if (connectedIndices.size() < 2) {
        return;  // Nothing to harmonize with 0-1 free outputs
    }

    // Check if all rates already match (within 0.5Hz tolerance)
    double firstRate = connectors_[connectedIndices[0]].info.refreshRate;
    bool allMatch = true;
    for (size_t idx : connectedIndices) {
        if (std::abs(connectors_[idx].info.refreshRate - firstRate) > 0.5) {
            allMatch = false;
            break;
        }
    }
    if (allMatch) {
        LOG_VERBOSE << "DRMOutputManager: All outputs already at " << firstRate << "Hz";
        return;
    }

    // Find the highest refresh rate that ALL outputs support at their selected resolution
    double bestCommonRate = 0.0;
    std::vector<const drmModeModeInfo*> bestCommonModes(connectedIndices.size(), nullptr);

    // For each connected output, build a list of available refresh rates at the selected resolution
    // Then find the highest rate that's available on ALL outputs
    // Start by collecting all rates from the first output
    auto& firstConn = connectors_[connectedIndices[0]];
    for (int m = 0; m < firstConn.connector->count_modes; ++m) {
        const drmModeModeInfo* mode = &firstConn.connector->modes[m];
        if (mode->hdisplay != firstConn.currentMode.hdisplay ||
            mode->vdisplay != firstConn.currentMode.vdisplay) {
            continue;
        }
        if (mode->flags & DRM_MODE_FLAG_INTERLACE) {
            continue;  // never harmonize onto an interlaced mode (R11)
        }
        double rate = (mode->htotal && mode->vtotal)
            ? (double)mode->clock * 1000.0 / ((double)mode->htotal * (double)mode->vtotal)
            : 0.0;
        if (rate <= 0.0) continue;

        // Check if all other outputs support this rate at their resolution
        bool allSupport = true;
        std::vector<const drmModeModeInfo*> matchingModes(connectedIndices.size(), nullptr);
        matchingModes[0] = mode;

        for (size_t j = 1; j < connectedIndices.size(); ++j) {
            auto& conn = connectors_[connectedIndices[j]];
            const drmModeModeInfo* match = nullptr;

            for (int k = 0; k < conn.connector->count_modes; ++k) {
                const drmModeModeInfo* m2 = &conn.connector->modes[k];
                if (m2->hdisplay != conn.currentMode.hdisplay ||
                    m2->vdisplay != conn.currentMode.vdisplay) {
                    continue;
                }
                if (m2->flags & DRM_MODE_FLAG_INTERLACE) {
                    continue;
                }
                double r2 = (m2->htotal && m2->vtotal)
                    ? (double)m2->clock * 1000.0 / ((double)m2->htotal * (double)m2->vtotal)
                    : 0.0;
                if (std::abs(r2 - rate) <= 0.5) {
                    match = m2;
                    break;
                }
            }
            if (!match) {
                allSupport = false;
                break;
            }
            matchingModes[j] = match;
        }

        if (allSupport && rate > bestCommonRate) {
            bestCommonRate = rate;
            for (size_t j = 0; j < connectedIndices.size(); ++j) {
                bestCommonModes[j] = matchingModes[j];
            }
        }
    }

    if (bestCommonRate <= 0.0) {
        // No common rate found — log warning with per-output actual rates
        std::string rateInfo;
        for (size_t idx : connectedIndices) {
            if (!rateInfo.empty()) rateInfo += ", ";
            rateInfo += connectors_[idx].info.name + "=" +
                        std::to_string(connectors_[idx].info.refreshRate) + "Hz";
        }
        LOG_WARNING << "DRMOutputManager: Cannot harmonize refresh rates, no common rate found. "
                    << "Per-output rates: " << rateInfo;
        return;
    }

    // Apply the common rate to each output
    for (size_t j = 0; j < connectedIndices.size(); ++j) {
        size_t idx = connectedIndices[j];
        auto& conn = connectors_[idx];
        double oldRate = conn.info.refreshRate;

        conn.currentMode = *bestCommonModes[j];
        // The matched mode's own rate, never the first output's (plan 1amfwm7gq3y §4.3, D4): the match is within
        // 0.5 Hz, so a 59.94 Hz TV next to a 60.000 Hz panel used to be reported (and later checked) as 60.
        const double newRate = modeHz(bestCommonModes[j]);
        conn.info.refreshRate = newRate > 0.0 ? newRate : bestCommonRate;

        if (std::abs(oldRate - conn.info.refreshRate) > 0.005) {
            LOG_INFO << "DRMOutputManager: " << conn.info.name
                     << " refresh rate harmonized: " << oldRate << "Hz -> " << conn.info.refreshRate << "Hz";
        }
    }

    std::ostringstream perOutput;
    perOutput << std::fixed << std::setprecision(3);
    for (size_t j = 0; j < connectedIndices.size(); ++j) {
        const auto& conn = connectors_[connectedIndices[j]];
        perOutput << (j ? ", " : "") << conn.info.name << "=" << conn.info.refreshRate;
    }
    LOG_INFO << "DRMOutputManager: All outputs harmonized to " << bestCommonRate << "Hz (" << perOutput.str()
             << " Hz)";
}

uint32_t DRMOutputManager::getCrtcId(int index) const {
    const DRMConnector* conn = getConnector(index);
    return conn ? conn->crtcId : 0;
}

uint32_t DRMOutputManager::findCrtcForConnector(const drmModeConnector* connector) {
    if (!connector || !resources_) {
        return 0;
    }
    
    for (int i = 0; i < connector->count_encoders; ++i) {
        drmModeEncoder* encoder = drmModeGetEncoder(drmFd_, connector->encoders[i]);
        if (!encoder) {
            continue;
        }
        
        for (int j = 0; j < resources_->count_crtcs; ++j) {
            if (!(encoder->possible_crtcs & (1 << j))) {
                continue;
            }
            
            uint32_t crtcId = resources_->crtcs[j];
            if (isCrtcAvailable(crtcId)) {
                drmModeFreeEncoder(encoder);
                return crtcId;
            }
        }
        
        drmModeFreeEncoder(encoder);
    }
    
    return 0;
}

drmModeAtomicReq* DRMOutputManager::createAtomicRequest() {
    if (!atomicSupported_) {
        return nullptr;
    }
    return drmModeAtomicAlloc();
}

bool DRMOutputManager::commitAtomic(drmModeAtomicReq* request, uint32_t flags) {
    if (!request || !atomicSupported_) {
        return false;
    }
    
    int ret = drmModeAtomicCommit(drmFd_, request, flags, nullptr);
    if (ret != 0) {
        LOG_ERROR << "DRMOutputManager: Atomic commit failed: " << strerror(-ret);
        return false;
    }
    
    return true;
}

uint32_t DRMOutputManager::getPropertyId(uint32_t objectId, uint32_t objectType,
                                         const std::string& name) {
    drmModeObjectProperties* props = drmModeObjectGetProperties(
        drmFd_, objectId, objectType);
    
    if (!props) {
        return 0;
    }
    
    uint32_t propId = 0;
    
    for (uint32_t i = 0; i < props->count_props; ++i) {
        drmModePropertyPtr prop = drmModeGetProperty(drmFd_, props->props[i]);
        if (prop) {
            if (name == prop->name) {
                propId = prop->prop_id;
                drmModeFreeProperty(prop);
                break;
            }
            drmModeFreeProperty(prop);
        }
    }
    
    drmModeFreeObjectProperties(props);
    return propId;
}

uint64_t DRMOutputManager::getPropertyValue(uint32_t objectId, uint32_t objectType,
                                            const std::string& name) {
    drmModeObjectProperties* props = drmModeObjectGetProperties(
        drmFd_, objectId, objectType);
    
    if (!props) {
        return 0;
    }
    
    uint64_t value = 0;
    
    for (uint32_t i = 0; i < props->count_props; ++i) {
        drmModePropertyPtr prop = drmModeGetProperty(drmFd_, props->props[i]);
        if (prop) {
            if (name == prop->name) {
                value = props->prop_values[i];
                drmModeFreeProperty(prop);
                break;
            }
            drmModeFreeProperty(prop);
        }
    }
    
    drmModeFreeObjectProperties(props);
    return value;
}

void DRMOutputManager::pollHotplug() {
    // NOOP in render loop: drmModeGetConnector() sends I2C probes to each
    // connector (~25ms each), which would stall the render loop causing
    // visible frame drops.  Real hotplug detection should use udev/uevent
    // notifications instead of polling.
}

// ===== Plane Management =====

void DRMOutputManager::discoverPlanes() {
    if (!atomicSupported_ || drmFd_ < 0) {
        return;
    }
    
    drmModePlaneRes* planeRes = drmModeGetPlaneResources(drmFd_);
    if (!planeRes) {
        LOG_WARNING << "DRMOutputManager: Failed to get plane resources: " << strerror(errno);
        return;
    }
    
    LOG_INFO << "DRMOutputManager: Found " << planeRes->count_planes << " planes";
    
    planes_.clear();
    planes_.reserve(planeRes->count_planes);
    
    for (uint32_t i = 0; i < planeRes->count_planes; ++i) {
        drmModePlane* drmPlane = drmModeGetPlane(drmFd_, planeRes->planes[i]);
        if (!drmPlane) {
            continue;
        }
        
        DRMPlane plane;
        plane.planeId = drmPlane->plane_id;
        plane.possibleCrtcs = drmPlane->possible_crtcs;
        
        // Get plane type (PRIMARY, OVERLAY, CURSOR)
        plane.type = static_cast<uint32_t>(getPropertyValue(
            plane.planeId, DRM_MODE_OBJECT_PLANE, "type"));
        
        drmModeFreePlane(drmPlane);
        
        // Load property IDs
        loadPlaneProperties(plane);
        
        const char* typeName = "UNKNOWN";
        switch (plane.type) {
            case DRM_PLANE_TYPE_PRIMARY: typeName = "PRIMARY"; break;
            case DRM_PLANE_TYPE_OVERLAY: typeName = "OVERLAY"; break;
            case DRM_PLANE_TYPE_CURSOR:  typeName = "CURSOR"; break;
        }
        
        LOG_DEBUG << "DRMOutputManager: Plane " << plane.planeId 
                  << " type=" << typeName 
                  << " possible_crtcs=0x" << std::hex << plane.possibleCrtcs << std::dec;
        
        planes_.push_back(plane);
    }
    
    drmModeFreePlaneResources(planeRes);
    
    LOG_INFO << "DRMOutputManager: Discovered " << planes_.size() << " planes for atomic modesetting";
}

void DRMOutputManager::loadPlaneProperties(DRMPlane& plane) {
    plane.propFbId = getPropertyId(plane.planeId, DRM_MODE_OBJECT_PLANE, "FB_ID");
    plane.propCrtcId = getPropertyId(plane.planeId, DRM_MODE_OBJECT_PLANE, "CRTC_ID");
    plane.propSrcX = getPropertyId(plane.planeId, DRM_MODE_OBJECT_PLANE, "SRC_X");
    plane.propSrcY = getPropertyId(plane.planeId, DRM_MODE_OBJECT_PLANE, "SRC_Y");
    plane.propSrcW = getPropertyId(plane.planeId, DRM_MODE_OBJECT_PLANE, "SRC_W");
    plane.propSrcH = getPropertyId(plane.planeId, DRM_MODE_OBJECT_PLANE, "SRC_H");
    plane.propCrtcX = getPropertyId(plane.planeId, DRM_MODE_OBJECT_PLANE, "CRTC_X");
    plane.propCrtcY = getPropertyId(plane.planeId, DRM_MODE_OBJECT_PLANE, "CRTC_Y");
    plane.propCrtcW = getPropertyId(plane.planeId, DRM_MODE_OBJECT_PLANE, "CRTC_W");
    plane.propCrtcH = getPropertyId(plane.planeId, DRM_MODE_OBJECT_PLANE, "CRTC_H");
    
    plane.propertiesLoaded = (plane.propFbId != 0 && plane.propCrtcId != 0);
    
    if (!plane.propertiesLoaded) {
        LOG_WARNING << "DRMOutputManager: Failed to load properties for plane " << plane.planeId;
    }
}

int DRMOutputManager::getCrtcIndex(uint32_t crtcId) const {
    if (!resources_) {
        return -1;
    }
    
    for (int i = 0; i < resources_->count_crtcs; ++i) {
        if (resources_->crtcs[i] == crtcId) {
            return i;
        }
    }
    
    return -1;
}

DRMPlane* DRMOutputManager::getPrimaryPlaneForCrtc(uint32_t crtcId) {
    int crtcIndex = getCrtcIndex(crtcId);
    if (crtcIndex < 0) {
        LOG_WARNING << "DRMOutputManager: CRTC " << crtcId << " not found in resources";
        return nullptr;
    }
    
    uint32_t crtcMask = 1 << crtcIndex;
    
    // Find primary plane that can work with this CRTC
    for (auto& plane : planes_) {
        if ((plane.possibleCrtcs & crtcMask) && 
            plane.type == DRM_PLANE_TYPE_PRIMARY &&
            plane.propertiesLoaded) {
            return &plane;
        }
    }
    
    LOG_WARNING << "DRMOutputManager: No primary plane found for CRTC " << crtcId 
                << " (index=" << crtcIndex << ", mask=0x" << std::hex << crtcMask << std::dec << ")";
    return nullptr;
}

} // namespace videocomposer

