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

#include "RemoteCommandRouter.h"
#include "../VideoComposerApplication.h"
#include "../layer/LayerManager.h"
#include "../layer/VideoLayer.h"
#include "../input/VideoFileInput.h"
#include "../sync/MIDISyncSource.h"
#include "../osd/OSDManager.h"
#include "../display/OpenGLRenderer.h"
#include "../display/DisplayBackend.h"
#include "../display/OutputColor.h"  // parseHueDegrees
#include "../display/ShowLock.h"
#include "OutputColorCommands.h"
#include "../utils/Logger.h"  // For LOG_INFO, LOG_WARNING
#include "../layer/OutputFit.h"
#include "../input/NdiExtraIps.h"
#include "JournalContract.h"
#include "../utils/SMPTEUtils.h"
#include <sstream>
#include <algorithm>
#include <cstdlib>
#include <iostream>

namespace videocomposer {

RemoteCommandRouter::RemoteCommandRouter(VideoComposerApplication* app, LayerManager* layerManager)
    : app_(app)
    , layerManager_(layerManager)
{
    // Register app-level commands
    registerAppCommand("quit", [this](const std::vector<std::string>& args) {
        return handleQuit(args);
    });
    registerAppCommand("load", [this](const std::vector<std::string>& args) {
        return handleLoad(args);
    });
    registerAppCommand("seek", [this](const std::vector<std::string>& args) {
        return handleSeek(args);
    });
    registerAppCommand("fps", [this](const std::vector<std::string>& args) {
        return handleFPS(args);
    });
    registerAppCommand("offset", [this](const std::vector<std::string>& args) {
        return handleOffset(args);
    });
    registerAppCommand("layer/add", [this](const std::vector<std::string>& args) {
        return handleLayerAdd(args);
    });
    registerAppCommand("layer/remove", [this](const std::vector<std::string>& args) {
        return handleLayerRemove(args);
    });
    registerAppCommand("layer/duplicate", [this](const std::vector<std::string>& args) {
        return handleLayerDuplicate(args);
    });
    registerAppCommand("layer/reorder", [this](const std::vector<std::string>& args) {
        return handleLayerReorder(args);
    });
    registerAppCommand("layer/list", [this](const std::vector<std::string>& args) {
        return handleLayerList(args);
    });
    registerAppCommand("osd/frame", [this](const std::vector<std::string>& args) {
        return handleOSDFrame(args);
    });
    registerAppCommand("osd/smpte", [this](const std::vector<std::string>& args) {
        return handleOSDSMPTE(args);
    });
    registerAppCommand("osd/text", [this](const std::vector<std::string>& args) {
        return handleOSDText(args);
    });
    registerAppCommand("osd/box", [this](const std::vector<std::string>& args) {
        return handleOSDBox(args);
    });
    registerAppCommand("osd/font", [this](const std::vector<std::string>& args) {
        return handleOSDFont(args);
    });
    registerAppCommand("osd/pos", [this](const std::vector<std::string>& args) {
        return handleOSDPos(args);
    });
    registerAppCommand("art/timescale", [this](const std::vector<std::string>& args) {
        if (args.size() >= 2) {
            return handleTimeScale2(args);  // timescale + offset
        } else {
            return handleTimeScale(args);   // timescale only
        }
    });
    registerAppCommand("art/loop", [this](const std::vector<std::string>& args) {
        return handleLoop(args);
    });
    registerAppCommand("art/reverse", [this](const std::vector<std::string>& args) {
        return handleReverse(args);
    });
    registerAppCommand("art/pan", [this](const std::vector<std::string>& args) {
        return handlePan(args);
    });

    // Register layer-level commands
    registerLayerCommand("seek", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerSeek(layer, args);
    });
    registerLayerCommand("play", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerPlay(layer, args);
    });
    registerLayerCommand("pause", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerPause(layer, args);
    });
    registerLayerCommand("position", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerPosition(layer, args);
    });
    registerLayerCommand("opacity", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerOpacity(layer, args);
    });
    registerLayerCommand("visible", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerVisible(layer, args);
    });
    registerLayerCommand("visible_at", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerVisibleAt(layer, args);
    });
    registerLayerCommand("zorder", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerZOrder(layer, args);
    });
    registerLayerCommand("timescale", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        if (args.size() >= 2) {
            return handleLayerTimeScale2(layer, args);  // timescale + offset
        } else {
            return handleLayerTimeScale(layer, args);   // timescale only
        }
    });
    registerLayerCommand("loop", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerLoop(layer, args);
    });
    registerLayerCommand("reverse", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerReverse(layer, args);
    });
    registerLayerCommand("pan", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerPan(layer, args);
    });
    registerLayerCommand("crop", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerCrop(layer, args);
    });
    registerLayerCommand("crop/disable", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerCropDisable(layer, args);
    });
    registerLayerCommand("panorama", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerPanorama(layer, args);
    });
    // Debug-only: hot-swap file on an existing layer. Not used by engine cue lifecycle.
    registerLayerCommand("file", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerFile(layer, args);
    });
    registerLayerCommand("autounload", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerAutoUnload(layer, args);
    });
    registerLayerCommand("loop/period", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerLoopPeriod(layer, args);
    });
    registerLayerCommand("loop/region", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerLoopRegion(layer, args);
    });
    registerLayerCommand("loop/region/disable", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerLoopRegionDisable(layer, args);
    });
    registerLayerCommand("offset", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerOffset(layer, args);
    });
    registerLayerCommand("mtcfollow", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerMtcFollow(layer, args);
    });
    registerLayerCommand("scale", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerScale(layer, args);
    });
    registerLayerCommand("xscale", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerXScale(layer, args);
    });
    registerLayerCommand("yscale", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerYScale(layer, args);
    });
    registerLayerCommand("fit_output", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerFitOutput(layer, args);
    });
    registerLayerCommand("rotation", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerRotation(layer, args);
    });
    registerLayerCommand("corner_deform", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerCornerDeform(layer, args);
    });
    registerLayerCommand("corner_deform_enable", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerCornerDeformEnable(layer, args);
    });
    registerLayerCommand("corner_deform_hq", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerCornerDeformHQ(layer, args);
    });
    registerLayerCommand("corners", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerCorners(layer, args);
    });
    registerLayerCommand("corner1", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerCorner1(layer, args);
    });
    registerLayerCommand("corner2", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerCorner2(layer, args);
    });
    registerLayerCommand("corner3", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerCorner3(layer, args);
    });
    registerLayerCommand("corner4", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerCorner4(layer, args);
    });
    registerLayerCommand("blendmode", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerBlendMode(layer, args);
    });
    
    // Layer color correction commands
    registerLayerCommand("brightness", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerBrightness(layer, args);
    });
    registerLayerCommand("contrast", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerContrast(layer, args);
    });
    registerLayerCommand("saturation", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerSaturation(layer, args);
    });
    registerLayerCommand("hue", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerHue(layer, args);
    });
    registerLayerCommand("gamma", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerGamma(layer, args);
    });
    registerLayerCommand("color/reset", [this](VideoLayer* layer, const std::vector<std::string>& args) {
        return handleLayerColorReset(layer, args);
    });
    
    // Register master layer commands (composite transforms)
    registerAppCommand("master/opacity", [this](const std::vector<std::string>& args) {
        return handleMasterOpacity(args);
    });
    registerAppCommand("master/position", [this](const std::vector<std::string>& args) {
        return handleMasterPosition(args);
    });
    registerAppCommand("master/scale", [this](const std::vector<std::string>& args) {
        return handleMasterScale(args);
    });
    registerAppCommand("master/xscale", [this](const std::vector<std::string>& args) {
        return handleMasterXScale(args);
    });
    registerAppCommand("master/yscale", [this](const std::vector<std::string>& args) {
        return handleMasterYScale(args);
    });
    registerAppCommand("master/rotation", [this](const std::vector<std::string>& args) {
        return handleMasterRotation(args);
    });
    registerAppCommand("master/corners", [this](const std::vector<std::string>& args) {
        return handleMasterCorners(args);
    });
    registerAppCommand("master/corner1", [this](const std::vector<std::string>& args) {
        return handleMasterCorner1(args);
    });
    registerAppCommand("master/corner2", [this](const std::vector<std::string>& args) {
        return handleMasterCorner2(args);
    });
    registerAppCommand("master/corner3", [this](const std::vector<std::string>& args) {
        return handleMasterCorner3(args);
    });
    registerAppCommand("master/corner4", [this](const std::vector<std::string>& args) {
        return handleMasterCorner4(args);
    });
    registerAppCommand("reset", [this](const std::vector<std::string>& args) {
        if (!app_) return false;
        app_->resetAll();
        return true;
    });

    registerAppCommand("master/reset", [this](const std::vector<std::string>& args) {
        return handleMasterReset(args);
    });
    
    // Master color correction commands
    registerAppCommand("master/brightness", [this](const std::vector<std::string>& args) {
        return handleMasterBrightness(args);
    });
    registerAppCommand("master/contrast", [this](const std::vector<std::string>& args) {
        return handleMasterContrast(args);
    });
    registerAppCommand("master/saturation", [this](const std::vector<std::string>& args) {
        return handleMasterSaturation(args);
    });
    registerAppCommand("master/hue", [this](const std::vector<std::string>& args) {
        return handleMasterHue(args);
    });
    registerAppCommand("master/gamma", [this](const std::vector<std::string>& args) {
        return handleMasterGamma(args);
    });
    registerAppCommand("master/color/reset", [this](const std::vector<std::string>& args) {
        return handleMasterColorReset(args);
    });
    
    // Display configuration commands (Phase 4)
    registerAppCommand("display/list", [this](const std::vector<std::string>& args) {
        return handleDisplayList(args);
    });
    registerAppCommand("display/modes", [this](const std::vector<std::string>& args) {
        return handleDisplayModes(args);
    });
    registerAppCommand("display/mode", [this](const std::vector<std::string>& args) {
        return handleDisplayMode(args);
    });
    registerAppCommand("display/resolution_mode", [this](const std::vector<std::string>& args) {
        return handleDisplayResolutionMode(args);
    });
    registerAppCommand("display/region", [this](const std::vector<std::string>& args) {
        return handleDisplayRegion(args);
    });
    registerAppCommand("display/assign", [this](const std::vector<std::string>& args) {
        return handleDisplayAssign(args);
    });
    registerAppCommand("display/blend", [this](const std::vector<std::string>& args) {
        return handleDisplayBlend(args);
    });
    registerAppCommand("display/color", [this](const std::vector<std::string>& args) {
        return handleDisplayColorCommand(app_->getDisplayBackend(), args);
    });
    registerAppCommand("display/save", [this](const std::vector<std::string>& args) {
        return handleDisplaySave(args);
    });
    registerAppCommand("display/load", [this](const std::vector<std::string>& args) {
        return handleDisplayLoad(args);
    });
    
    // Virtual output commands (NDI, streaming, capture)
    registerAppCommand("output/capture", [this](const std::vector<std::string>& args) {
        return handleOutputCapture(args);
    });
    registerAppCommand("output/list", [this](const std::vector<std::string>& args) {
        return handleOutputList(args);
    });
    registerAppCommand("ndi/discover", [this](const std::vector<std::string>& args) {
        return handleNdiDiscover(args);
    });
}

RemoteCommandRouter::~RemoteCommandRouter() {
}

bool RemoteCommandRouter::routeCommand(const std::string& path, const std::vector<std::string>& args) {
    // Handle /videocomposer/cmd - remote command interface (takes a string command)
    if (path == "/videocomposer/cmd" && !args.empty()) {
        // Parse the command string (e.g., "osd smpte 89")
        std::string cmd = args[0];
        size_t firstSpace = cmd.find(' ');
        std::string cmdPath = (firstSpace != std::string::npos) ? cmd.substr(0, firstSpace) : cmd;
        std::vector<std::string> cmdArgs;
        
        // Parse remaining arguments
        size_t pos = firstSpace;
        while (pos != std::string::npos && pos < cmd.length()) {
            pos = cmd.find_first_not_of(' ', pos);
            if (pos == std::string::npos) break;
            size_t end = cmd.find(' ', pos);
            if (end == std::string::npos) {
                cmdArgs.push_back(cmd.substr(pos));
                break;
            } else {
                cmdArgs.push_back(cmd.substr(pos, end - pos));
                pos = end;
            }
        }
        
        // Route the parsed command
        return routeCommand(cmdPath, cmdArgs);
    }
    
    // Remove leading /videocomposer/ if present. Only with its separator: "/videocomposerreset" is not "reset"
    std::string cleanPath = path;
    if (cleanPath.find("/videocomposer/") == 0) {
        cleanPath = cleanPath.substr(15); // Remove "/videocomposer/"
    } else if (cleanPath == "/videocomposer") {
        cleanPath.clear();
    }
    
    // Log only in verbose mode to avoid blocking on high message rates
    // LOG_VERBOSE << "OSC: Routing command: path='" << path << "' cleanPath='" << cleanPath << "' args.size()=" << args.size();

    // Check if it's a layer-level command
    if (cleanPath.find("layer/") == 0) {
        std::string remaining = cleanPath.substr(6); // Remove "layer/"
        
        // Check for special commands: load, load_shared, unload
        if (remaining == "load") {
            // /videocomposer/layer/load s s (filepath, cueId)
            return handleLayerLoad(args);
        } else if (remaining == "load_shared") {
            // /videocomposer/layer/load_shared s s s (filepath, layerId, driverLayerId)
            return handleLayerLoadShared(args);
        } else if (remaining == "unload") {
            // /videocomposer/layer/unload s (cueId)
            return handleLayerUnload(args);
        }
        
        // Parse layer ID (UUID string) and command
        std::string cueId;
        std::string command;
        
        size_t slashPos = remaining.find('/');
        if (slashPos != std::string::npos) {
            cueId = remaining.substr(0, slashPos);
            command = remaining.substr(slashPos + 1);
            
            // Cue ID (UUID) first, then an all-digit integer layer ID for
            // manual use. A cue UUID whose layer is gone resolves to nothing:
            // atoi("2ac1fe93-...") is 2, the live layer 2 (869f8j1ja).
            VideoLayer* layer = layerManager_->getLayer(layerManager_->resolveLayerAddress(cueId));
            if (layer) {
                auto it = layerCommands_.find(command);
                if (it != layerCommands_.end()) {
                    return it->second(layer, args);
                }
                return false;
            }
            reportUnknownLayer(cueId, command);
        } else {
            // No layer ID specified - treat as app-level layer command
            command = remaining;
            auto it = appCommands_.find("layer/" + command);
            if (it != appCommands_.end()) {
                return it->second(args);
            }
        }
    } else {
        // App-level command
        auto it = appCommands_.find(cleanPath);
        if (it != appCommands_.end()) {
            return it->second(args);
        }
    }

    return false;
}

void RemoteCommandRouter::reportUnknownLayer(const std::string& id, const std::string& command) {
    // Bounded: engine layer ids are "<cue-uuid>_<n>", one per cue output.
    if (unknownLayerMisses_.size() >= 4096 && !unknownLayerMisses_.count(id)) {
        unknownLayerMisses_.clear();
    }
    const uint64_t misses = ++unknownLayerMisses_[id];
    // WARNING at 1, 10, 100, ... so a recurring miss stays visible at INFO
    // level without flooding the journal.
    uint64_t decade = 1;
    while (decade * 10 <= misses) {
        decade *= 10;
    }
    if (misses == decade) {
        LOG_WARNING << "Layer not found for command '" << command << "' (cue ID: " << id
                    << "): ignored (" << misses << (misses == 1 ? " miss" : " misses")
                    << " for this ID)";
    } else {
        LOG_VERBOSE << "Layer not found for command '" << command << "' (cue ID: " << id
                    << "): ignored (" << misses << " misses)";
    }
}

void RemoteCommandRouter::registerAppCommand(const std::string& path,
                                             std::function<bool(const std::vector<std::string>&)> handler) {
    appCommands_[path] = handler;
}

void RemoteCommandRouter::registerLayerCommand(const std::string& path,
                                               std::function<bool(VideoLayer*, const std::vector<std::string>&)> handler) {
    layerCommands_[path] = handler;
}

bool RemoteCommandRouter::parsePath(const std::string& path, std::string& command, int& layerId) {
    // This is handled in routeCommand now
    return false;
}

// App-level command handlers
bool RemoteCommandRouter::handleQuit(const std::vector<std::string>& args) {
    if (app_) {
        app_->quit();
    }
    return true;
}

bool RemoteCommandRouter::handleLoad(const std::vector<std::string>& args) {
    if (args.empty()) {
        return false;
    }

    // Create new layer with video file
    // This would be implemented to create a layer via VideoComposerApplication
    // For now, placeholder
    return true;
}

bool RemoteCommandRouter::handleSeek(const std::vector<std::string>& args) {
    if (args.empty()) {
        return false;
    }

    int64_t frame = std::atoll(args[0].c_str());
    
    // Seek all layers or first layer
    if (layerManager_) {
        auto layers = layerManager_->getLayers();
        if (!layers.empty() && layers[0]) {
            return layers[0]->seek(frame);
        }
    }
    
    return false;
}

bool RemoteCommandRouter::handleFPS(const std::vector<std::string>& args) {
    if (args.empty() || !app_) {
        return false;
    }
    
    double fps = std::atof(args[0].c_str());
    return app_->setFPS(fps);
}

bool RemoteCommandRouter::handleOffset(const std::vector<std::string>& args) {
    if (args.empty() || !app_) {
        return false;
    }
    
    int64_t offset = std::atoll(args[0].c_str());
    return app_->setTimeOffset(offset);
}

bool RemoteCommandRouter::handleLayerAdd(const std::vector<std::string>& args) {
    if (args.empty()) {
        return false;
    }

    // Create new layer
    // This would be implemented via VideoComposerApplication
    return true;
}

bool RemoteCommandRouter::handleLayerRemove(const std::vector<std::string>& args) {
    if (args.empty()) {
        return false;
    }

    if (!layerManager_) {
        return false;
    }
    const int layerId = layerManager_->resolveLayerAddress(args[0]);
    if (layerId == 0) {
        reportUnknownLayer(args[0], "remove");
        return false;
    }
    // A layer never disappears without a line in the log.
    const std::string cueId = layerManager_->getCueIdFromLayer(layerManager_->getLayer(layerId));
    if (!layerManager_->removeLayer(layerId)) {
        return false;
    }
    LOG_INFO << "Removed layer " << layerId << " (cue ID: " << (cueId.empty() ? "none" : cueId)
             << ") via /layer/remove";
    return true;
}

bool RemoteCommandRouter::handleLayerDuplicate(const std::vector<std::string>& args) {
    if (args.empty()) {
        return false;
    }

    if (!layerManager_) {
        return false;
    }
    const int layerId = layerManager_->resolveLayerAddress(args[0]);
    if (layerId == 0) {
        reportUnknownLayer(args[0], "duplicate");
        return false;
    }
    int newLayerId = -1;
    // Could send response with new layer ID
    return layerManager_->duplicateLayer(layerId, &newLayerId);
}

bool RemoteCommandRouter::handleLayerReorder(const std::vector<std::string>& args) {
    if (args.size() < 2) {
        return false;
    }

    if (!layerManager_) {
        return false;
    }
    const int layerId = layerManager_->resolveLayerAddress(args[0]);
    if (layerId == 0) {
        reportUnknownLayer(args[0], "reorder");
        return false;
    }
    std::string action = args[1];

    if (action == "top" || action == "front") {
        return layerManager_->moveLayerToTop(layerId);
    } else if (action == "bottom" || action == "back") {
        return layerManager_->moveLayerToBottom(layerId);
    } else if (action == "up") {
        return layerManager_->moveLayerUp(layerId);
    } else if (action == "down") {
        return layerManager_->moveLayerDown(layerId);
    } else {
        // Try to set specific z-order; any other word is refused, not read as 0
        char* end = nullptr;
        const long zOrder = std::strtol(action.c_str(), &end, 10);
        if (end == action.c_str() || (*end != '\0' && *end != '.')) {
            return false;
        }
        return layerManager_->setLayerZOrder(layerId, static_cast<int>(zOrder));
    }
}

bool RemoteCommandRouter::handleLayerList(const std::vector<std::string>& args) {
    if (!layerManager_) {
        return false;
    }

    // Get all layers sorted by z-order
    auto layers = layerManager_->getLayersSortedByZOrder();
    
    // Output layer list (for now, just return success)
    // In a full implementation, this would send OSC responses or use a callback
    // to report layer information
    
    return true;
}

// Layer-level command handlers
bool RemoteCommandRouter::handleLayerSeek(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.empty()) {
        return false;
    }

    int64_t frame = std::atoll(args[0].c_str());
    return layer->seek(frame);
}

bool RemoteCommandRouter::handleLayerPlay(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer) {
        return false;
    }
    return layer->play();
}

bool RemoteCommandRouter::handleLayerPause(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer) {
        return false;
    }
    return layer->pause();
}

bool RemoteCommandRouter::handleLayerPosition(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.size() < 2) {
        return false;
    }

    auto& props = layer->properties();
    // Support both integer and float positions for smooth movement
    // Try parsing as float first (for smooth sub-pixel positioning)
    float x = std::atof(args[0].c_str());
    float y = std::atof(args[1].c_str());
    layer->clearOutputFit();  // an explicit position wins over fit_output
    props.x = static_cast<int>(x);
    props.y = static_cast<int>(y);
    // Store sub-pixel precision if needed (for future interpolation)
    // For now, we use integer positions but accept float input for smooth updates
    return true;
}

bool RemoteCommandRouter::handleLayerOpacity(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.empty()) {
        return false;
    }

    float opacity = std::atof(args[0].c_str());
    opacity = std::max(0.0f, std::min(1.0f, opacity)); // Clamp to 0-1
    layer->properties().opacity = opacity;
    return true;
}

bool RemoteCommandRouter::handleLayerVisible(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.empty()) {
        return false;
    }

    // 0->1 sets awaitingFrame (no stale frame flash); a pending visible_at
    // gate covers a 1 and is dropped by a 0 (VideoLayer::setVisible).
    layer->setVisible(std::atoi(args[0].c_str()) != 0);
    return true;
}

bool RemoteCommandRouter::handleLayerVisibleAt(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.empty()) {
        return false;
    }
    // 869feynrj §4.6: 1 = reveal on the first presented frame with content
    // time >= 0; 0 = cancel (logged by the layer).
    layer->setVisibleAt(std::atoi(args[0].c_str()) != 0);
    return true;
}

bool RemoteCommandRouter::handleLayerZOrder(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.empty()) {
        return false;
    }

    int zOrder = std::atoi(args[0].c_str());
    if (layerManager_) {
        return layerManager_->setLayerZOrder(layer->getLayerId(), zOrder);
    }
    return false;
}

bool RemoteCommandRouter::handleOSDFrame(const std::vector<std::string>& args) {
    if (!app_) {
        return false;
    }
    
    OSDManager* osd = app_->getOSDManager();
    if (!osd) {
        return false;
    }
    
    if (args.empty()) {
        // Toggle frame display
        if (osd->isModeEnabled(OSDManager::FRAME)) {
            osd->disableMode(OSDManager::FRAME);
        } else {
            osd->enableMode(OSDManager::FRAME);
        }
    } else {
        int yPos = std::atoi(args[0].c_str());
        if (yPos < 0) {
            osd->disableMode(OSDManager::FRAME);
        } else if (yPos <= 100) {
            osd->enableMode(OSDManager::FRAME);
            // Note: BOX is not automatically enabled (matches xjadeo behavior - BOX is independent toggle)
            osd->setFramePosition(1, yPos); // Center aligned by default
        } else {
            return false;
        }
    }
    return true;
}

bool RemoteCommandRouter::handleOSDSMPTE(const std::vector<std::string>& args) {
    if (!app_) {
        return false;
    }
    
    OSDManager* osd = app_->getOSDManager();
    if (!osd) {
        return false;
    }
    
    if (args.empty()) {
        // Toggle SMPTE display
        if (osd->isModeEnabled(OSDManager::SMPTE)) {
            osd->disableMode(OSDManager::SMPTE);
        } else {
            osd->enableMode(OSDManager::SMPTE);
        }
    } else {
        int yPos = std::atoi(args[0].c_str());
        if (yPos < 0) {
            osd->disableMode(OSDManager::SMPTE);
        } else if (yPos <= 100) {
            osd->enableMode(OSDManager::SMPTE);
            // Note: BOX is not automatically enabled (matches xjadeo behavior - BOX is independent toggle)
            osd->setSMPTEPosition(1, yPos); // Center aligned by default
        } else {
            return false;
        }
    }
    return true;
}

bool RemoteCommandRouter::handleOSDText(const std::vector<std::string>& args) {
    if (!app_) {
        return false;
    }
    
    OSDManager* osd = app_->getOSDManager();
    if (!osd) {
        return false;
    }
    
    if (args.empty()) {
        // Toggle text display
        if (osd->isModeEnabled(OSDManager::TEXT)) {
            osd->disableMode(OSDManager::TEXT);
            LOG_INFO << "OSD: TEXT disabled";
        } else {
            osd->enableMode(OSDManager::TEXT);
            LOG_INFO << "OSD: TEXT enabled (text: '" << osd->getText() << "')";
        }
    } else {
        // Set text
        std::string text;
        for (size_t i = 0; i < args.size(); ++i) {
            if (i > 0) text += " ";
            text += args[i];
        }
        osd->setText(text);
        LOG_INFO << "OSD: Text set to: '" << text << "'";
    }
    return true;
}

bool RemoteCommandRouter::handleOSDBox(const std::vector<std::string>& args) {
    if (!app_) {
        return false;
    }
    
    OSDManager* osd = app_->getOSDManager();
    if (!osd) {
        return false;
    }
    
    if (args.empty()) {
        // Toggle box
        if (osd->isModeEnabled(OSDManager::BOX)) {
            osd->disableMode(OSDManager::BOX);
            LOG_INFO << "OSD: BOX disabled";
        } else {
            osd->enableMode(OSDManager::BOX);
            LOG_INFO << "OSD: BOX enabled";
        }
    } else {
        int enable = std::atoi(args[0].c_str());
        if (enable) {
            osd->enableMode(OSDManager::BOX);
            LOG_INFO << "OSD: BOX enabled (via arg)";
        } else {
            osd->disableMode(OSDManager::BOX);
            LOG_INFO << "OSD: BOX disabled (via arg)";
        }
    }
    return true;
}

bool RemoteCommandRouter::handleOSDFont(const std::vector<std::string>& args) {
    if (!app_ || args.empty()) {
        return false;
    }
    
    OSDManager* osd = app_->getOSDManager();
    if (!osd) {
        return false;
    }
    
    osd->setFontFile(args[0]);
    return true;
}

bool RemoteCommandRouter::handleOSDPos(const std::vector<std::string>& args) {
    if (!app_ || args.size() < 2) {
        return false;
    }
    
    OSDManager* osd = app_->getOSDManager();
    if (!osd) {
        return false;
    }
    
    int xAlign = std::atoi(args[0].c_str()); // 0=left, 1=center, 2=right
    int yPos = std::atoi(args[1].c_str());    // 0-100
    
    if (xAlign < 0 || xAlign > 2 || yPos < 0 || yPos > 100) {
        return false;
    }
    
    osd->setTextPosition(xAlign, yPos);
    return true;
}

bool RemoteCommandRouter::handleTimeScale(const std::vector<std::string>& args) {
    if (!app_ || args.empty()) {
        return false;
    }
    
    // Apply to first layer (app-level command)
    if (layerManager_ && layerManager_->getLayerCount() > 0) {
        auto layers = layerManager_->getLayers();
        if (!layers.empty() && layers[0]) {
            double scale = std::atof(args[0].c_str());
            layers[0]->setTimeScale(scale);
            return true;
        }
    }
    return false;
}

bool RemoteCommandRouter::handleTimeScale2(const std::vector<std::string>& args) {
    if (!app_ || args.size() < 2) {
        return false;
    }
    
    // Apply to first layer (app-level command)
    if (layerManager_ && layerManager_->getLayerCount() > 0) {
        auto layers = layerManager_->getLayers();
        if (!layers.empty() && layers[0]) {
            double scale = std::atof(args[0].c_str());
            int64_t offset = std::atoll(args[1].c_str());
            layers[0]->setTimeScale(scale);
            layers[0]->setTimeOffset(offset);
            return true;
        }
    }
    return false;
}

bool RemoteCommandRouter::handleLoop(const std::vector<std::string>& args) {
    if (!app_) {
        return false;
    }
    
    // Apply to first layer (app-level command)
    if (layerManager_ && layerManager_->getLayerCount() > 0) {
        auto layers = layerManager_->getLayers();
        if (!layers.empty() && layers[0]) {
            bool enabled = false;
            if (!args.empty()) {
                int val = std::atoi(args[0].c_str());
                enabled = (val != 0);
            }
            layers[0]->setWraparound(enabled);
            return true;
        }
    }
    return false;
}

bool RemoteCommandRouter::handleReverse(const std::vector<std::string>& args) {
    if (!app_) {
        return false;
    }
    
    // Apply to first layer (app-level command)
    if (layerManager_ && layerManager_->getLayerCount() > 0) {
        auto layers = layerManager_->getLayers();
        if (!layers.empty() && layers[0]) {
            layers[0]->reverse();
            return true;
        }
    }
    return false;
}

bool RemoteCommandRouter::handleLayerTimeScale(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.empty()) {
        return false;
    }
    
    double scale = std::atof(args[0].c_str());
    layer->setTimeScale(scale);
    return true;
}

bool RemoteCommandRouter::handleLayerTimeScale2(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.size() < 2) {
        return false;
    }
    
    double scale = std::atof(args[0].c_str());
    int64_t offset = std::atoll(args[1].c_str());
    layer->setTimeScale(scale);
    layer->setTimeOffset(offset);
    return true;
}

bool RemoteCommandRouter::handleLayerLoop(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.empty()) {
        return false;  // without the enable argument there is nothing to do (not the same as "loop 0")
    }
    
    auto& props = layer->properties();
    const bool enabled = (std::atoi(args[0].c_str()) != 0);
    
    // The second argument is the number of passes; none, or <= 0, means forever
    int passes = args.size() >= 2 ? std::atoi(args[1].c_str()) : -1;
    if (passes <= 0) {
        passes = -1;
    }
    props.fullFileLoopCount = passes;
    props.currentFullFileLoopCount = passes;
    // The pass count a loop period wraps against (869ejxng3)
    layer->setLoopPasses(passes);
    layer->setWraparound(enabled);
    
    // If disabling, also reset loop counts (and the engine's loop period)
    if (!enabled) {
        props.fullFileLoopCount = 0;
        props.currentFullFileLoopCount = -1;
        layer->clearLoopPeriod();
    }
    
    return true;
}

bool RemoteCommandRouter::handleLayerLoopPeriod(VideoLayer* layer, const std::vector<std::string>& args) {
    // /videocomposer/layer/<id>/loop/period num den [frames] (869ejxng3
    // section 4.2): 0 0 [0] clears; with two ints the layer uses its own
    // frame count (J12). Re-sent every pass, idempotent.
    if (!layer || args.size() < 2) {
        return false;
    }
    const int64_t num = std::atoll(args[0].c_str());
    const int64_t den = std::atoll(args[1].c_str());
    const int64_t frames = args.size() >= 3 ? std::atoll(args[2].c_str()) : 0;
    layer->setLoopPeriod(num, den, frames);
    return true;
}

bool RemoteCommandRouter::handleLayerReverse(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer) {
        return false;
    }
    
    layer->reverse();
    return true;
}

bool RemoteCommandRouter::handlePan(const std::vector<std::string>& args) {
    if (!app_ || args.empty()) {
        return false;
    }
    
    // Apply to first layer (app-level command)
    if (layerManager_ && layerManager_->getLayerCount() > 0) {
        auto layers = layerManager_->getLayers();
        if (!layers.empty() && layers[0]) {
            int panOffset = std::atoi(args[0].c_str());
            auto& props = layers[0]->properties();
            
            // Enable panorama mode if not already enabled
            if (!props.panoramaMode) {
                props.panoramaMode = true;
            }
            
            // Clamp pan offset to valid range
            FrameInfo info = layers[0]->getFrameInfo();
            int maxOffset = info.width / 2; // 50% of width in panorama mode
            if (panOffset < 0) panOffset = 0;
            if (info.width > 0 && panOffset > info.width - maxOffset) panOffset = info.width - maxOffset;
            
            props.panOffset = panOffset;
            return true;
        }
    }
    return false;
}

bool RemoteCommandRouter::handleLayerPan(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.empty()) {
        return false;
    }
    
    int panOffset = std::atoi(args[0].c_str());
    auto& props = layer->properties();
    
    // Enable panorama mode if not already enabled
    if (!props.panoramaMode) {
        props.panoramaMode = true;
    }
    
    // Clamp pan offset to valid range
    FrameInfo info = layer->getFrameInfo();
    int maxOffset = info.width / 2; // 50% of width in panorama mode
    if (panOffset < 0) panOffset = 0;
    if (info.width > 0 && panOffset > info.width - maxOffset) panOffset = info.width - maxOffset;
    
    props.panOffset = panOffset;
    return true;
}

bool RemoteCommandRouter::handleLayerCrop(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer) {
        return false;
    }
    
    auto& props = layer->properties();
    
    if (args.empty()) {
        // Toggle crop
        props.crop.enabled = !props.crop.enabled;
    } else if (args.size() >= 4) {
        // Set crop rectangle: x, y, width, height
        props.crop.x = std::atoi(args[0].c_str());
        props.crop.y = std::atoi(args[1].c_str());
        props.crop.width = std::atoi(args[2].c_str());
        props.crop.height = std::atoi(args[3].c_str());
        props.crop.enabled = true;
    } else {
        return false;
    }
    
    return true;
}

bool RemoteCommandRouter::handleLayerCropDisable(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer) {
        return false;
    }
    
    layer->properties().crop.enabled = false;
    return true;
}

bool RemoteCommandRouter::handleLayerPanorama(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer) {
        return false;
    }
    
    auto& props = layer->properties();
    
    if (args.empty()) {
        // Toggle panorama mode
        props.panoramaMode = !props.panoramaMode;
    } else {
        // Enable/disable based on argument
        int enabled = std::atoi(args[0].c_str());
        props.panoramaMode = (enabled != 0);
    }
    
    return true;
}

bool RemoteCommandRouter::handleLayerLoad(const std::vector<std::string>& args) {
    if (!app_ || args.size() < 2) {
        return false;
    }
    
    std::string filepath = args[0];
    std::string cueId = args[1];
    
    return app_->createLayerWithFile(cueId, filepath);
}

bool RemoteCommandRouter::handleLayerLoadShared(const std::vector<std::string>& args) {
    if (!app_ || args.size() < 3) {
        return false;
    }

    std::string filepath = args[0];
    std::string layerId = args[1];
    std::string driverLayerId = args[2];

    return app_->createSharedLayer(layerId, driverLayerId, filepath);
}

bool RemoteCommandRouter::handleLayerFile(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || !app_ || args.empty()) {
        return false;
    }

    // NOTE: /file is a debug-only command for manual testing. Not part of normal
    // cue lifecycle (arm→load→run→unload). Engine never sends this.
    if (layer->playback().isSharedLayer()) {
        LOG_WARNING << "Cannot change file on shared layer — unload and reload the cue instead";
        return false;
    }

    std::string filepath = args[0];

    // Get cue ID from layer manager
    std::string cueId = layerManager_->getCueIdFromLayer(layer);
    if (cueId.empty()) {
        LOG_WARNING << "Could not find cue ID for layer";
        return false;
    }

    return app_->loadFileIntoLayer(cueId, filepath);
}

bool RemoteCommandRouter::handleLayerUnload(const std::vector<std::string>& args) {
    if (!app_ || args.empty()) {
        return false;
    }
    
    std::string cueId = args[0];
    return app_->unloadFileFromLayer(cueId);
}

bool RemoteCommandRouter::handleLayerAutoUnload(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.empty()) {
        return false;
    }
    
    int enabled = std::atoi(args[0].c_str());
    layer->properties().autoUnload = (enabled != 0);
    return true;
}

bool RemoteCommandRouter::handleLayerLoopRegion(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.size() < 2) {
        return false;
    }
    
    auto& props = layer->properties();
    props.loopRegion.startFrame = std::atoll(args[0].c_str());
    props.loopRegion.endFrame = std::atoll(args[1].c_str());
    props.loopRegion.enabled = true;
    
    // Set loop count if provided (third argument)
    if (args.size() >= 3) {
        props.loopRegion.loopCount = std::atoi(args[2].c_str());
    } else {
        props.loopRegion.loopCount = -1; // Infinite
    }
    
    // Initialize current loop count
    props.loopRegion.currentLoopCount = props.loopRegion.loopCount;
    
    return true;
}

bool RemoteCommandRouter::handleLayerLoopRegionDisable(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer) {
        return false;
    }
    
    layer->properties().loopRegion.enabled = false;
    return true;
}


bool RemoteCommandRouter::handleLayerOffset(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.empty()) {
        return false;
    }
    
    // Check if it's SMPTE timecode string or integer frame
    std::string offsetStr = args[0];
    int64_t offset = 0;
    
    if (offsetStr.find(':') != std::string::npos || offsetStr.find(';') != std::string::npos) {
        // SMPTE timecode string - convert to frames
        FrameInfo info = layer->getFrameInfo();
        double framerate = info.framerate;
        if (framerate <= 0) {
            framerate = 25.0; // Default framerate if unknown
        }
        
        // Detect drop-frame from separator
        bool haveDropframes = (offsetStr.find(';') != std::string::npos);
        
        // The sign applies to the whole timecode: read per field it is lost on "-00"
        const bool negative = offsetStr[0] == '-';
        offset = SMPTEUtils::smpteStringToFrame(negative ? offsetStr.substr(1) : offsetStr,
                                                framerate, haveDropframes, false, true);
        if (negative) offset = -offset;
    } else {
        // Integer frame offset: the engine path (25 fps MTC frames in the
        // engine's MTC day). Day-aligned by the layer before it is used.
        layer->setEngineTimeOffset(std::atoll(offsetStr.c_str()));
        return true;
    }
    
    layer->setTimeOffset(offset);
    return true;
}

bool RemoteCommandRouter::handleLayerMtcFollow(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.empty()) {
        return false;
    }
    
    // Engine sends the MIDI port name (e.g. "Midi Through Port-0") to enable,
    // or "0" / empty string to disable.
    const std::string& val = args[0];
    bool enabled = !val.empty() && val != "0";

    // This is the moment a loaded layer becomes a decoding one, so it is where
    // the hang guard gets its only say. A refusal leaves the layer loaded and
    // held and touches nothing that is already playing - the show continues
    // one layer short, rather than the ring wedging and taking every output
    // with it.
    const bool admitted = layer->setMtcFollow(enabled);

    if (!admitted && layerManager_) {
        // Record it where F9 will look. The refusal is already in the journal;
        // this is what survives for the health ping to answer with.
        layerManager_->recordLoadOutcome(
            layer->getCueId(), LoadOutcome::Result::refused,
            "hang guard: cap on concurrent 4K-class decode sessions reached");
    }
    return true;
}

bool RemoteCommandRouter::handleLayerScale(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.size() < 2) {
        return false;
    }
    
    auto& props = layer->properties();
    layer->clearOutputFit();  // an explicit scale wins over fit_output
    props.scaleX = std::atof(args[0].c_str());
    props.scaleY = std::atof(args[1].c_str());
    return true;
}

bool RemoteCommandRouter::handleLayerXScale(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.empty()) {
        return false;
    }
    
    layer->clearOutputFit();
    layer->properties().scaleX = std::atof(args[0].c_str());
    return true;
}

bool RemoteCommandRouter::handleLayerYScale(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.empty()) {
        return false;
    }
    
    layer->clearOutputFit();
    layer->properties().scaleY = std::atof(args[0].c_str());
    return true;
}

bool RemoteCommandRouter::handleLayerFitOutput(VideoLayer* layer, const std::vector<std::string>& args) {
    // /videocomposer/layer/<id>/fit_output [connector] [fill|native]
    // Places the layer on one output of this videocomposer, so a caller that
    // does not know the node's canvas (the controller's NDI preview tool) can
    // still say "show it on HDMI-A-2". No connector: the leftmost output.
    if (!layer || !app_) {
        return false;
    }
    auto* backend = app_->getDisplayBackend();
    int canvasWidth = 0, canvasHeight = 0;
    if (!backend || !backend->getCanvasSize(canvasWidth, canvasHeight)) {
        LOG_WARNING << "fit_output: no canvas on this display backend";
        return false;
    }

    std::string name;
    FitMode mode = FitMode::Fill;
    for (const auto& arg : args) {
        if (arg == "fill") {
            mode = FitMode::Fill;
        } else if (arg == "native") {
            mode = FitMode::Native;
        } else if (name.empty()) {
            name = arg;
        } else {
            LOG_WARNING << "fit_output: ignoring extra argument '" << arg << "'";
        }
    }

    std::vector<OutputRegion> regions;
    for (const auto& region : backend->getCanvasRegions()) {
        if (region.enabled && region.canvasWidth > 0 && region.canvasHeight > 0) {
            regions.push_back(region);
        }
    }
    std::stable_sort(regions.begin(), regions.end(), [](const OutputRegion& a, const OutputRegion& b) {
        return a.canvasX < b.canvasX;
    });
    if (regions.empty()) {
        LOG_WARNING << "fit_output: no output regions on this display backend";
        return false;
    }

    const OutputRegion* chosen = nullptr;
    if (name.empty()) {
        chosen = &regions.front();
    } else {
        for (const auto& region : regions) {
            if (region.name == name) {
                chosen = &region;
                break;
            }
        }
    }
    if (!chosen) {
        std::vector<std::string> have;
        for (const auto& region : regions) {
            have.push_back(region.name);
        }
        LOG_WARNING << journal::fitOutputUnknown(name, have);
        return false;
    }

    std::string label = layerManager_ ? layerManager_->getCueIdFromLayer(layer) : std::string();
    if (label.empty()) {
        label = std::to_string(layer->getLayerId());
    }
    FitRegion region;
    region.name = chosen->name;
    region.x = chosen->canvasX;
    region.y = chosen->canvasY;
    region.width = chosen->canvasWidth;
    region.height = chosen->canvasHeight;
    layer->setOutputFit(label, region, canvasWidth, canvasHeight, mode);
    return true;
}

bool RemoteCommandRouter::handleLayerRotation(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.empty()) {
        return false;
    }
    
    layer->properties().rotation = std::atof(args[0].c_str());
    return true;
}

bool RemoteCommandRouter::handleLayerCornerDeform(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.size() < 8) {
        return false;
    }
    
    auto& props = layer->properties();
    // Corner deform expects 8 float values: 4 corners * (x_offset, y_offset)
    // Format: corner0_x, corner0_y, corner1_x, corner1_y, corner2_x, corner2_y, corner3_x, corner3_y
    for (int i = 0; i < 8; i++) {
        props.cornerDeform.corners[i] = std::atof(args[i].c_str());
    }
    return true;
}

bool RemoteCommandRouter::handleLayerCornerDeformEnable(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.empty()) {
        return false;
    }
    
    layer->properties().cornerDeform.enabled = (std::atoi(args[0].c_str()) != 0);
    return true;
}

bool RemoteCommandRouter::handleLayerCornerDeformHQ(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.empty()) {
        return false;
    }
    
    layer->properties().cornerDeform.highQuality = (std::atoi(args[0].c_str()) != 0);
    return true;
}

bool RemoteCommandRouter::handleLayerCorners(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.size() < 8) {
        return false;
    }
    
    auto& props = layer->properties();
    for (int i = 0; i < 8; ++i) {
        props.cornerDeform.corners[i] = std::atof(args[i].c_str());
    }
    props.cornerDeform.enabled = true;
    return true;
}

bool RemoteCommandRouter::handleLayerCorner1(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.size() < 2) {
        return false;
    }
    
    auto& props = layer->properties();
    props.cornerDeform.corners[0] = std::atof(args[0].c_str());
    props.cornerDeform.corners[1] = std::atof(args[1].c_str());
    props.cornerDeform.enabled = true;
    return true;
}

bool RemoteCommandRouter::handleLayerCorner2(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.size() < 2) {
        return false;
    }
    
    auto& props = layer->properties();
    props.cornerDeform.corners[2] = std::atof(args[0].c_str());
    props.cornerDeform.corners[3] = std::atof(args[1].c_str());
    props.cornerDeform.enabled = true;
    return true;
}

bool RemoteCommandRouter::handleLayerCorner3(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.size() < 2) {
        return false;
    }
    
    auto& props = layer->properties();
    props.cornerDeform.corners[4] = std::atof(args[0].c_str());
    props.cornerDeform.corners[5] = std::atof(args[1].c_str());
    props.cornerDeform.enabled = true;
    return true;
}

bool RemoteCommandRouter::handleLayerCorner4(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.size() < 2) {
        return false;
    }
    
    auto& props = layer->properties();
    props.cornerDeform.corners[6] = std::atof(args[0].c_str());
    props.cornerDeform.corners[7] = std::atof(args[1].c_str());
    props.cornerDeform.enabled = true;
    return true;
}

bool RemoteCommandRouter::handleLayerBlendMode(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.empty()) {
        return false;
    }
    
    int mode = std::atoi(args[0].c_str());
    auto& props = layer->properties();
    
    switch (mode) {
        case 0:
            props.blendMode = LayerProperties::NORMAL;
            break;
        case 1:
            props.blendMode = LayerProperties::MULTIPLY;
            break;
        case 2:
            props.blendMode = LayerProperties::SCREEN;
            break;
        case 3:
            props.blendMode = LayerProperties::OVERLAY;
            break;
        default:
            return false;
    }
    
    return true;
}

// Master layer handlers (composite transforms)
bool RemoteCommandRouter::handleMasterOpacity(const std::vector<std::string>& args) {
    if (args.empty() || !app_) {
        return false;
    }
    
    float opacity = std::atof(args[0].c_str());
    app_->renderer().masterProperties().opacity = std::max(0.0f, std::min(1.0f, opacity));
    return true;
}

bool RemoteCommandRouter::handleMasterPosition(const std::vector<std::string>& args) {
    if (args.size() < 2 || !app_) {
        return false;
    }
    
    auto& props = app_->renderer().masterProperties();
    props.x = std::atof(args[0].c_str());
    props.y = std::atof(args[1].c_str());
    return true;
}

bool RemoteCommandRouter::handleMasterScale(const std::vector<std::string>& args) {
    if (args.size() < 2 || !app_) {
        return false;
    }
    
    auto& props = app_->renderer().masterProperties();
    props.scaleX = std::atof(args[0].c_str());
    props.scaleY = std::atof(args[1].c_str());
    return true;
}

bool RemoteCommandRouter::handleMasterXScale(const std::vector<std::string>& args) {
    if (args.empty() || !app_) {
        return false;
    }
    
    app_->renderer().masterProperties().scaleX = std::atof(args[0].c_str());
    return true;
}

bool RemoteCommandRouter::handleMasterYScale(const std::vector<std::string>& args) {
    if (args.empty() || !app_) {
        return false;
    }
    
    app_->renderer().masterProperties().scaleY = std::atof(args[0].c_str());
    return true;
}

bool RemoteCommandRouter::handleMasterRotation(const std::vector<std::string>& args) {
    if (args.empty() || !app_) {
        return false;
    }
    
    app_->renderer().masterProperties().rotation = std::atof(args[0].c_str());
    return true;
}

bool RemoteCommandRouter::handleMasterCorners(const std::vector<std::string>& args) {
    if (args.size() < 8 || !app_) {
        return false;
    }
    
    auto& props = app_->renderer().masterProperties();
    for (int i = 0; i < 8; ++i) {
        props.cornerDeform.corners[i] = std::atof(args[i].c_str());
    }
    props.cornerDeform.enabled = true;
    return true;
}

bool RemoteCommandRouter::handleMasterCorner1(const std::vector<std::string>& args) {
    if (args.size() < 2 || !app_) {
        return false;
    }
    
    auto& props = app_->renderer().masterProperties();
    props.cornerDeform.corners[0] = std::atof(args[0].c_str());
    props.cornerDeform.corners[1] = std::atof(args[1].c_str());
    props.cornerDeform.enabled = true;
    return true;
}

bool RemoteCommandRouter::handleMasterCorner2(const std::vector<std::string>& args) {
    if (args.size() < 2 || !app_) {
        return false;
    }
    
    auto& props = app_->renderer().masterProperties();
    props.cornerDeform.corners[2] = std::atof(args[0].c_str());
    props.cornerDeform.corners[3] = std::atof(args[1].c_str());
    props.cornerDeform.enabled = true;
    return true;
}

bool RemoteCommandRouter::handleMasterCorner3(const std::vector<std::string>& args) {
    if (args.size() < 2 || !app_) {
        return false;
    }
    
    auto& props = app_->renderer().masterProperties();
    props.cornerDeform.corners[4] = std::atof(args[0].c_str());
    props.cornerDeform.corners[5] = std::atof(args[1].c_str());
    props.cornerDeform.enabled = true;
    return true;
}

bool RemoteCommandRouter::handleMasterCorner4(const std::vector<std::string>& args) {
    if (args.size() < 2 || !app_) {
        return false;
    }
    
    auto& props = app_->renderer().masterProperties();
    props.cornerDeform.corners[6] = std::atof(args[0].c_str());
    props.cornerDeform.corners[7] = std::atof(args[1].c_str());
    props.cornerDeform.enabled = true;
    return true;
}

bool RemoteCommandRouter::handleMasterReset(const std::vector<std::string>& args) {
    if (!app_) {
        return false;
    }
    
    app_->renderer().masterProperties().reset();
    return true;
}

// Layer color correction handlers
bool RemoteCommandRouter::handleLayerBrightness(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.empty()) {
        return false;
    }
    
    float brightness = std::atof(args[0].c_str());
    brightness = std::max(-1.0f, std::min(1.0f, brightness));  // Clamp to -1 to 1
    layer->properties().colorAdjust.brightness = brightness;
    return true;
}

bool RemoteCommandRouter::handleLayerContrast(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.empty()) {
        return false;
    }
    
    float contrast = std::atof(args[0].c_str());
    contrast = std::max(0.0f, std::min(2.0f, contrast));  // Clamp to 0 to 2
    layer->properties().colorAdjust.contrast = contrast;
    return true;
}

bool RemoteCommandRouter::handleLayerSaturation(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.empty()) {
        return false;
    }
    
    float saturation = std::atof(args[0].c_str());
    saturation = std::max(0.0f, std::min(2.0f, saturation));  // Clamp to 0 to 2
    layer->properties().colorAdjust.saturation = saturation;
    return true;
}

bool RemoteCommandRouter::handleLayerHue(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.empty()) {
        return false;
    }
    
    // Folded into -180 .. 180 in constant time; a value that is not a finite number is
    // refused, where the old loop never ended for inf and hung the render thread (1amfwm7eyq5)
    float hue = 0.0f;
    if (!parseHueDegrees(args[0], hue)) {
        LOG_WARNING << "layer hue: '" << ndiSanitizeForLog(args[0])
                    << "' is not a finite number: ignored, hue unchanged (layer "
                    << layer->getLayerId() << ", cue ID: "
                    << ndiSanitizeForLog(layer->getCueId()) << ")";
        return false;
    }
    layer->properties().colorAdjust.hue = hue;
    return true;
}

bool RemoteCommandRouter::handleLayerGamma(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer || args.empty()) {
        return false;
    }
    
    float gamma = std::atof(args[0].c_str());
    gamma = std::max(0.1f, std::min(3.0f, gamma));  // Clamp to 0.1 to 3
    layer->properties().colorAdjust.gamma = gamma;
    return true;
}

bool RemoteCommandRouter::handleLayerColorReset(VideoLayer* layer, const std::vector<std::string>& args) {
    if (!layer) {
        return false;
    }
    
    layer->properties().colorAdjust.reset();
    return true;
}

// Master color correction handlers
bool RemoteCommandRouter::handleMasterBrightness(const std::vector<std::string>& args) {
    if (args.empty() || !app_) {
        return false;
    }
    
    float brightness = std::atof(args[0].c_str());
    brightness = std::max(-1.0f, std::min(1.0f, brightness));
    app_->renderer().masterProperties().colorAdjust.brightness = brightness;
    return true;
}

bool RemoteCommandRouter::handleMasterContrast(const std::vector<std::string>& args) {
    if (args.empty() || !app_) {
        return false;
    }
    
    float contrast = std::atof(args[0].c_str());
    contrast = std::max(0.0f, std::min(2.0f, contrast));
    app_->renderer().masterProperties().colorAdjust.contrast = contrast;
    return true;
}

bool RemoteCommandRouter::handleMasterSaturation(const std::vector<std::string>& args) {
    if (args.empty() || !app_) {
        return false;
    }
    
    float saturation = std::atof(args[0].c_str());
    saturation = std::max(0.0f, std::min(2.0f, saturation));
    app_->renderer().masterProperties().colorAdjust.saturation = saturation;
    return true;
}

bool RemoteCommandRouter::handleMasterHue(const std::vector<std::string>& args) {
    if (args.empty() || !app_) {
        return false;
    }
    
    // Same rule as the layer hue (1amfwm7eyq5)
    float hue = 0.0f;
    if (!parseHueDegrees(args[0], hue)) {
        LOG_WARNING << "master/hue: '" << ndiSanitizeForLog(args[0])
                    << "' is not a finite number: ignored, hue unchanged";
        return false;
    }
    app_->renderer().masterProperties().colorAdjust.hue = hue;
    return true;
}

bool RemoteCommandRouter::handleMasterGamma(const std::vector<std::string>& args) {
    if (args.empty() || !app_) {
        return false;
    }
    
    float gamma = std::atof(args[0].c_str());
    gamma = std::max(0.1f, std::min(3.0f, gamma));
    app_->renderer().masterProperties().colorAdjust.gamma = gamma;
    return true;
}

bool RemoteCommandRouter::handleMasterColorReset(const std::vector<std::string>& args) {
    if (!app_) {
        return false;
    }
    
    app_->renderer().masterProperties().colorAdjust.reset();
    return true;
}

// ============================================================================
// Display Configuration Handlers (Phase 4)
// ============================================================================

bool RemoteCommandRouter::handleDisplayList(const std::vector<std::string>& args) {
    (void)args;  // No arguments needed
    
    auto* backend = app_->getDisplayBackend();
    if (!backend) {
        LOG_WARNING << "display/list: No display backend available";
        return false;
    }
    
    auto outputs = backend->getOutputs();
    
    LOG_INFO << "=== Connected Displays (" << outputs.size() << ") ===";
    for (size_t i = 0; i < outputs.size(); ++i) {
        const auto& out = outputs[i];
        LOG_INFO << "  [" << i << "] " << out.name 
                 << " (" << out.make << " " << out.model << ")"
                 << " " << out.width << "x" << out.height << "@" << out.refreshRate << "Hz"
                 << (out.connected ? " [connected]" : " [disconnected]");
    }
    
    return true;
}

bool RemoteCommandRouter::handleDisplayModes(const std::vector<std::string>& args) {
    // Expected: /videocomposer/display/modes <outputName>
    if (args.empty()) {
        LOG_WARNING << "display/modes requires: <outputName>";
        return false;
    }
    
    auto* backend = app_->getDisplayBackend();
    if (!backend) {
        LOG_WARNING << "display/modes: No display backend available";
        return false;
    }
    
    std::string outputName = args[0];
    auto outputs = backend->getOutputs();
    
    // Find the output
    const OutputInfo* found = nullptr;
    for (const auto& out : outputs) {
        if (out.name == outputName) {
            found = &out;
            break;
        }
    }
    
    if (!found) {
        LOG_WARNING << "display/modes: Unknown output '" << outputName << "'";
        return false;
    }
    
    LOG_INFO << "=== Available Modes for " << outputName << " ===";
    LOG_INFO << "  Current: " << found->width << "x" << found->height 
             << "@" << found->refreshRate << "Hz";
    
    for (size_t i = 0; i < found->modes.size(); ++i) {
        const auto& mode = found->modes[i];
        LOG_INFO << "  [" << i << "] " << mode.width << "x" << mode.height 
                 << "@" << mode.refreshRate << "Hz"
                 << (mode.preferred ? " (preferred)" : "");
    }
    
    return true;
}

bool RemoteCommandRouter::handleDisplayMode(const std::vector<std::string>& args) {
    // Expected: /videocomposer/display/mode <name> <width> <height> [refresh]
    LOG_INFO << "handleDisplayMode called with " << args.size() << " args";
    for (size_t i = 0; i < args.size(); ++i) {
        LOG_INFO << "  arg[" << i << "] = '" << args[i] << "'";
    }
    
    if (args.size() < 3) {
        LOG_WARNING << "display/mode requires: <name> <width> <height> [refresh]";
        return false;
    }
    if (refuseUnderShowLock("display/mode")) {
        return false;
    }
    
    auto* backend = app_->getDisplayBackend();
    if (!backend) {
        LOG_WARNING << "display/mode: No display backend available";
        return false;
    }
    
    std::string name = args[0];
    int width = std::atoi(args[1].c_str());
    int height = std::atoi(args[2].c_str());
    double refresh = (args.size() > 3) ? std::atof(args[3].c_str()) : 0.0;
    
    LOG_INFO << "Parsed: name=" << name << " width=" << width << " height=" << height << " refresh=" << refresh;
    
    // Validate mode exists
    auto outputs = backend->getOutputs();
    const OutputInfo* found = nullptr;
    for (const auto& out : outputs) {
        if (out.name == name) {
            found = &out;
            break;
        }
    }
    
    if (!found) {
        LOG_WARNING << "display/mode: Unknown output '" << name << "'";
        return false;
    }
    
    // Check if requested mode is available
    const OutputMode* requestedMode = found->findMode(width, height, refresh);
    if (!requestedMode) {
        LOG_WARNING << "=== MODE NOT AVAILABLE ===";
        LOG_WARNING << "  Output: " << name;
        LOG_WARNING << "  Requested: " << width << "x" << height << "@" << refresh << "Hz";
        LOG_WARNING << "  Available modes:";
        for (const auto& mode : found->modes) {
            LOG_WARNING << "    - " << mode.width << "x" << mode.height 
                       << "@" << mode.refreshRate << "Hz"
                       << (mode.interlaced ? " (interlaced, frame rate; not taken by a bare refresh)" : "")
                       << (mode.preferred ? " (preferred)" : "");
        }
        LOG_WARNING << "==========================";
        LOG_INFO << "  Send /videocomposer/display/modes " << name << " to query modes via OSC";
        return false;
    }
    
    LOG_INFO << "Display mode change: " << name 
             << " to " << requestedMode->width << "x" << requestedMode->height
             << "@" << requestedMode->refreshRate << "Hz";
    
    if (backend->setOutputMode(name, width, height, requestedMode->refreshRate)) {
        LOG_INFO << "display/mode: Mode changed successfully";
        return true;
    }
    
    LOG_ERROR << "display/mode: Failed to change mode";
    return false;
}

bool RemoteCommandRouter::handleDisplayResolutionMode(const std::vector<std::string>& args) {
    // Expected: /videocomposer/display/resolution_mode <mode>
    // Modes: preferred, native, 1080p, 720p, 4k
    
    if (args.empty()) {
        LOG_INFO << "=== Resolution Mode Options ===";
        LOG_INFO << "  native    - Use panel's true pixels (EDID preferred)";
        LOG_INFO << "  maximum   - Use highest available resolution";
        LOG_INFO << "  1080p     - Force 1920x1080 (default)";
        LOG_INFO << "  720p      - Force 1280x720";
        LOG_INFO << "  4k        - Force 3840x2160";
        LOG_INFO << "";
        LOG_INFO << "Usage: /videocomposer/display/resolution_mode <mode>";
        return true;
    }
    if (refuseUnderShowLock("display/resolution_mode")) {
        return false;
    }
    
    auto* backend = app_->getDisplayBackend();
    if (!backend) {
        LOG_WARNING << "display/resolution_mode: No display backend available";
        return false;
    }
    
    std::string modeStr = args[0];
    
    if (backend->setResolutionMode(modeStr)) {
        LOG_INFO << "Resolution mode set to: " << modeStr;
        LOG_INFO << "Note: Some changes may require restart to fully apply";
        return true;
    }
    
    LOG_WARNING << "Unknown resolution mode: " << modeStr;
    LOG_INFO << "Valid modes: native, maximum, 1080p, 720p, 4k";
    return false;
}

bool RemoteCommandRouter::handleDisplayRegion(const std::vector<std::string>& args) {
    // Expected: /videocomposer/display/region <outputName> <canvasX> <canvasY> [width] [height]
    if (refuseUnderShowLock("display/region")) {
        return false;
    }
    if (args.size() < 3) {
        LOG_WARNING << "display/region requires: <outputName> <canvasX> <canvasY> [width] [height]";
        return false;
    }
    
    auto* backend = app_->getDisplayBackend();
    if (!backend) {
        LOG_WARNING << "display/region: No display backend available";
        return false;
    }
    
    std::string outputName = args[0];
    int canvasX = std::atoi(args[1].c_str());
    int canvasY = std::atoi(args[2].c_str());
    int width = (args.size() > 3) ? std::atoi(args[3].c_str()) : 0;
    int height = (args.size() > 4) ? std::atoi(args[4].c_str()) : 0;
    
    if (backend->configureOutputRegion(outputName, canvasX, canvasY, width, height)) {
        LOG_INFO << "Configured region for " << outputName 
                 << " at " << canvasX << "," << canvasY;
        if (width > 0 && height > 0) {
            LOG_INFO << "  size " << width << "x" << height;
        }
        return true;
    }
    
    LOG_WARNING << "display/region: Unknown output '" << outputName << "'";
    return false;
}

bool RemoteCommandRouter::handleDisplayAssign(const std::vector<std::string>& args) {
    // Expected: /videocomposer/display/assign <layerId> <outputName>
    // NOTE: In Virtual Canvas mode, layers render to the canvas, not directly to outputs.
    // This command is a legacy holdover and may be deprecated.
    if (args.size() < 2) {
        LOG_WARNING << "display/assign requires: <layerId> <outputName>";
        return false;
    }
    
    const int layerId = layerManager_ ? layerManager_->resolveLayerAddress(args[0]) : 0;
    if (layerId == 0) {
        reportUnknownLayer(args[0], "display/assign");
        return false;
    }
    std::string outputName = args[1];
    
    LOG_INFO << "Layer " << layerId << " assigned to output " << outputName
             << " - NOTE: In Virtual Canvas mode, use layer position to control which output shows the layer";
    
    return true;
}

bool RemoteCommandRouter::handleDisplayBlend(const std::vector<std::string>& args) {
    // Expected: /videocomposer/display/blend <outputName> <left> <right> <top> <bottom> [gamma]
    if (refuseUnderShowLock("display/blend")) {
        return false;
    }
    if (args.size() < 5) {
        LOG_WARNING << "display/blend requires: <outputName> <left> <right> <top> <bottom> [gamma]";
        return false;
    }
    
    auto* backend = app_->getDisplayBackend();
    if (!backend) {
        LOG_WARNING << "display/blend: No display backend available";
        return false;
    }
    
    std::string outputName = args[0];
    float left = std::atof(args[1].c_str());
    float right = std::atof(args[2].c_str());
    float top = std::atof(args[3].c_str());
    float bottom = std::atof(args[4].c_str());
    float gamma = (args.size() > 5) ? std::atof(args[5].c_str()) : 2.2f;
    
    if (backend->configureOutputBlend(outputName, left, right, top, bottom, gamma)) {
        LOG_INFO << "Configured blend for " << outputName 
                 << ": L=" << left << " R=" << right 
                 << " T=" << top << " B=" << bottom << " gamma=" << gamma;
        return true;
    }
    
    LOG_WARNING << "display/blend: Unknown output '" << outputName << "'";
    return false;
}

bool RemoteCommandRouter::handleDisplaySave(const std::vector<std::string>& args) {
    // Expected: /videocomposer/display/save [path]
    auto* backend = app_->getDisplayBackend();
    if (!backend) {
        LOG_WARNING << "display/save: No display backend available";
        return false;
    }
    
    std::string path = args.empty() ? "" : args[0];
    
    if (backend->saveConfiguration(path)) {
        LOG_INFO << "Display configuration saved" 
                 << (path.empty() ? " to default location" : " to " + path);
        return true;
    }
    
    LOG_ERROR << "display/save: Failed to save configuration";
    return false;
}

bool RemoteCommandRouter::handleDisplayLoad(const std::vector<std::string>& args) {
    // Expected: /videocomposer/display/load [path]
    if (refuseUnderShowLock("display/load")) {
        return false;
    }
    auto* backend = app_->getDisplayBackend();
    if (!backend) {
        LOG_WARNING << "display/load: No display backend available";
        return false;
    }
    
    std::string path = args.empty() ? "" : args[0];
    
    if (backend->loadConfiguration(path)) {
        LOG_INFO << "Display configuration loaded" 
                 << (path.empty() ? " from default location" : " from " + path);
        return true;
    }
    
    LOG_WARNING << "display/load: Failed to load configuration from " 
                << (path.empty() ? "default location" : path);
    return false;
}

// ============================================================================
// Virtual Output Handlers (Phase 6)
// ============================================================================

bool RemoteCommandRouter::handleOutputCapture(const std::vector<std::string>& args) {
    // Expected: /videocomposer/output/capture <enable|disable|status>
    //           /videocomposer/output/capture enable [width] [height]
    if (args.empty()) {
        LOG_WARNING << "output/capture requires: <enable|disable|status> [width] [height]";
        return false;
    }
    
    auto* backend = app_->getDisplayBackend();
    if (!backend) {
        LOG_WARNING << "output/capture: No display backend available";
        return false;
    }
    
    std::string action = args[0];
    
    if (action == "status") {
        bool enabled = backend->isCaptureEnabled();
        LOG_INFO << "Output capture: " << (enabled ? "ENABLED" : "DISABLED");
        return true;
    }
    
    if (action == "enable" || action == "1" || action == "on") {
        int width = (args.size() > 1) ? std::atoi(args[1].c_str()) : 0;
        int height = (args.size() > 2) ? std::atoi(args[2].c_str()) : 0;
        
        backend->setCaptureEnabled(true, width, height);
        LOG_INFO << "Output capture enabled";
        if (width > 0 && height > 0) {
            LOG_INFO << "  Resolution: " << width << "x" << height;
        }
        return true;
    }
    
    if (action == "disable" || action == "0" || action == "off") {
        backend->setCaptureEnabled(false);
        LOG_INFO << "Output capture disabled";
        return true;
    }
    
    LOG_WARNING << "output/capture: Unknown action '" << action << "'";
    return false;
}

bool RemoteCommandRouter::handleNdiDiscover(const std::vector<std::string>& args) {
    // /videocomposer/ndi/discover [seconds] [ips]  (default 3, clamped to 1..10)
    // Results go to the log: journal::ndiDiscoverSource / ndiDiscoverDone.
    // ips (rev 12.2 §3.10): "10.20.0.15,10.20.0.16", also asked directly;
    // a malformed list is refused with a terminal line and nothing searched.
    if (!app_) {
        return false;
    }
    int seconds = args.empty() ? 3 : std::atoi(args[0].c_str());
    std::string ips;
    if (args.size() > 1 && !args[1].empty()) {
        size_t count = 0;
        std::string why;
        if (!parseNdiExtraIps(args[1], ips, count, why)) {
            LOG_INFO << journal::ndiDiscoverBadIps(ndiSanitizeForLog(args[1]), why);
            return true;
        }
    }
    app_->startNdiDiscovery(seconds, ips);
    return true;  // a busy discovery is logged, not an error
}

bool RemoteCommandRouter::handleOutputList(const std::vector<std::string>& args) {
    // Expected: /videocomposer/output/list
    (void)args;
    
    auto* backend = app_->getDisplayBackend();
    if (!backend) {
        LOG_WARNING << "output/list: No display backend available";
        return false;
    }
    
    // List physical outputs
    auto outputs = backend->getOutputs();
    
    LOG_INFO << "=== Physical Outputs (" << outputs.size() << ") ===";
    for (size_t i = 0; i < outputs.size(); ++i) {
        const auto& out = outputs[i];
        LOG_INFO << "  [" << i << "] " << out.name 
                 << " " << out.width << "x" << out.height
                 << "@" << out.refreshRate << "Hz"
                 << (out.enabled ? "" : " (disabled)");
    }
    
    // Canvas regions: where each output reads from on the layer canvas
    // (journal::region lines, parsed by the NDI preview tool)
    for (const auto& region : backend->getCanvasRegions()) {
        LOG_INFO << journal::region(region.name, region.canvasX, region.canvasY,
                                    region.canvasWidth, region.canvasHeight);
    }
    // Per-output color, one output_color line each, after the region lines
    for (const auto& line : outputColorListLines(*backend)) {
        LOG_INFO << line;
    }

    // Capture status
    LOG_INFO << "=== Capture Status ===";
    bool captureEnabled = backend->isCaptureEnabled();
    LOG_INFO << "  Frame capture: " << (captureEnabled ? "ENABLED" : "DISABLED");
    
    // Virtual outputs info
    LOG_INFO << "=== Virtual Outputs ===";
    LOG_INFO << "  NDI: Not configured (use NDI SDK)";
    LOG_INFO << "  Streaming: Not configured";
    LOG_INFO << "";
    LOG_INFO << "Commands:";
    LOG_INFO << "  /videocomposer/output/capture enable [w] [h]";
    LOG_INFO << "  /videocomposer/output/capture disable";
    LOG_INFO << "  /videocomposer/output/capture status";
    
    return true;
}

} // namespace videocomposer

