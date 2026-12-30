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

#include "ConfigurationManager.h"
#include "../display/DisplayBackendChoice.h"
#include <iostream>
#include <fstream>
#include <sstream>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <cctype>
#include <charconv>

namespace videocomposer {

ConfigurationManager::ConfigurationManager() {
    loadDefaults();
}

ConfigurationManager::~ConfigurationManager() {
}

void ConfigurationManager::loadDefaults() {
    // Set default values
    setInt("osc_port", 7000); // Default OSC port
    setBool("remote_en", false);
    setBool("mq_en", false);
    setBool("want_quiet", false);
    setBool("want_verbose", false);
    setDouble("fps", 0.0); // 0 = use file framerate
    setInt("offset", 0);
    setString("midi_port", "-1"); // -1 = autodetect
    setBool("midi_clkadj", false); // MIDI clock adjustment
    setDouble("delay", -1.0); // Frame delay (1.0/fps, or -1 to use file framerate)
    setBool("want_letterbox", true);
    setBool("start_fullscreen", false);
    setBool("start_ontop", false);
    setBool("want_noindex", false); // Index frames by default for frame-accurate seeking
    setString("hardware_decoder", "auto");
    setString("resolution_mode", "1080p"); // Default resolution mode
    setBool("no_splash", false); // Show startup splash by default
}

bool ConfigurationManager::loadFromFile(const std::string& filename) {
    std::ifstream file(filename);
    if (!file.is_open()) {
        return false;
    }

    std::string line;
    while (std::getline(file, line)) {
        // Skip comments and empty lines
        if (line.empty() || line[0] == '#') {
            continue;
        }

        // Parse key=value pairs
        size_t pos = line.find('=');
        if (pos != std::string::npos) {
            std::string key = line.substr(0, pos);
            std::string value = line.substr(pos + 1);
            
            // Trim whitespace, including the '\r' getline leaves on a CRLF line
            key.erase(0, key.find_first_not_of(" \t\r"));
            key.erase(key.find_last_not_of(" \t\r") + 1);
            value.erase(0, value.find_first_not_of(" \t\r"));
            value.erase(value.find_last_not_of(" \t\r") + 1);
            
            config_[key] = value;
        }
    }

    return true;
}

bool ConfigurationManager::saveToFile(const std::string& filename) const {
    std::ofstream file(filename);
    if (!file.is_open()) {
        return false;
    }

    file << "# videocomposer configuration file\n";
    file << "# Generated automatically\n\n";

    for (const auto& pair : config_) {
        file << pair.first << "=" << pair.second << "\n";
    }

    file.flush();
    return static_cast<bool>(file);
}

int ConfigurationManager::parseCommandLine(int argc, char** argv) {
    arguments_.clear();
    movieFile_.clear();

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        arguments_.push_back(arg);

        if (arg == "--help" || arg == "-h") {
            printUsage();
            return 1; // Signal to exit
        } else if (arg == "--version" || arg == "-V") {
            printVersion();
            return 1; // Signal to exit
        } else if (arg == "--osc" || arg == "-O") {
            if (i + 1 < argc && argv[i + 1][0] != '-') {  // the port is optional: leave a following option alone
                setInt("osc_port", std::atoi(argv[++i]));
            } else {
                setInt("osc_port", 7000); // Default port
            }
        } else if (arg == "--remote" || arg == "-R") {
            setBool("remote_en", true);
        } else if (arg == "--mq" || arg == "-Q") {
            setBool("mq_en", true);
        } else if (arg == "--quiet" || arg == "-q") {
            setBool("want_quiet", true);
        } else if (arg == "--verbose" || arg == "-v") {
            setBool("want_verbose", true);
        } else if (arg == "--fps" || arg == "-f") {
            if (i + 1 < argc) {
                setDouble("fps", std::atof(argv[++i]));
            }
        } else if (arg == "--offset" || arg == "-o") {
            if (i + 1 < argc) {
                setInt("offset", std::atoi(argv[++i]));
            }
        } else if (arg == "--output-latency-ms") {
            if (i + 1 < argc) {
                setInt("output_latency_ms", std::atoi(argv[++i]));
            }
        } else if (arg == "--midi" || arg == "-m") {
            if (i + 1 < argc) {
                setString("midi_port", argv[++i]);
            }
        } else if (arg == "--midi-clkadj" || arg == "--midi-clk") {
            setBool("midi_clkadj", true);
        } else if (arg == "--fullscreen" || arg == "-s") {
            setBool("start_fullscreen", true);
        } else if (arg == "--ontop" || arg == "-a") {
            setBool("start_ontop", true);
        } else if (arg == "--noindex" || arg == "-n") {
            setBool("want_noindex", true);
        } else if (arg == "--hw-decoder" || arg == "--hw-decode" || arg == "--hw" || arg == "--decode") {
            if (i + 1 < argc) {
                std::string value = argv[++i];
                // store lowercase to simplify comparisons
                std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return std::tolower(c); });
                setString("hardware_decoder", value);
            }
        } else if (arg == "--discover-ndi" || arg == "--list-ndi") {
            setBool("discover_ndi", true);
            if (i + 1 < argc && argv[i + 1][0] != '-') {
                // Optional timeout argument
                setInt("ndi_discovery_timeout", std::atoi(argv[++i]));
            }
        } else if (arg == "--resolution" || arg == "--res" || arg == "-r") {
            if (i + 1 < argc) {
                std::string value = argv[++i];
                // Store lowercase for consistency
                std::transform(value.begin(), value.end(), value.begin(), 
                              [](unsigned char c) { return std::tolower(c); });
                setString("resolution_mode", value);
                resolutionExplicit_ = true;
            }
        } else if (arg == "--no-splash" || arg == "--nosplash") {
            setBool("no_splash", true);
        } else if (arg == "--display-backend" || arg.rfind("--display-backend=", 0) == 0) {
            // 1amfwm7hjze: DRM unless this asks for a desktop backend. The
            // environment (DISPLAY, WAYLAND_DISPLAY) no longer chooses. A bad
            // value stops the start here, like --hang-guard=<bad>: left to
            // unrecognizedOptions_ it would only be WARNed about and the VC
            // would come up on a backend the operator did not pick.
            std::string value;
            bool haveValue = false;
            const size_t eq = arg.find('=');
            if (eq != std::string::npos) {
                value = arg.substr(eq + 1);
                haveValue = true;
            } else if (i + 1 < argc && argv[i + 1][0] != '-') {
                value = argv[++i];
                haveValue = true;
            }
            displaybackend::Kind kind;
            if (!haveValue || !displaybackend::parse(value, kind)) {
                std::cerr << "videocomposer: --display-backend"
                          << (haveValue ? "=" + value + " is not a valid value" : std::string(" needs a value"))
                          << " (expected one of: " << displaybackend::acceptedValues() << ")"
                          << std::endl;
                return 2;
            }
            setString("display_backend", displaybackend::name(kind));
        } else if (arg == "--disk-reserve" || arg.rfind("--disk-reserve=", 0) == 0) {
            // Seconds of compressed video read ahead for each file
            // (1amfwm7q13a). A bad value stops the start, like --hang-guard=<bad>.
            std::string value;
            const size_t eq = arg.find('=');
            if (eq != std::string::npos) {
                value = arg.substr(eq + 1);
            } else if (i + 1 < argc && argv[i + 1][0] != '-') {
                value = argv[++i];
            }
            double seconds = -1.0;
            const char* end = value.data() + value.size();
            const auto parsed = std::from_chars(value.data(), end, seconds);
            if (parsed.ec != std::errc() || parsed.ptr != end || !(seconds >= 0.0 && seconds <= 10.0)) {
                std::cerr << "videocomposer: --disk-reserve=" << value
                          << " is not a valid value (expected seconds, 0 to 10; 0 is off)"
                          << std::endl;
                return 2;
            }
            setDouble("disk_reserve", seconds);
        } else if (arg.rfind("--hang-guard", 0) == 0 || arg.rfind("--vc-profile", 0) == 0
                   || arg.rfind("--saturation-monitor", 0) == 0) {
            // Operator flags for the hang guard, delivered through
            // OPERATOR_FLAGS in the unit's environment file.
            //
            // These take --flag=value, which nothing else in this parser does -
            // every other option compares the whole argument - so the split is
            // written out rather than pattern-matched onto the existing style.
            // A separate-word form (--flag value) is accepted too, because an
            // operator editing an env file by hand will eventually type it.
            const size_t eq = arg.find('=');
            std::string name = (eq == std::string::npos) ? arg : arg.substr(0, eq);
            std::string value;
            if (eq != std::string::npos) {
                value = arg.substr(eq + 1);
            } else if (i + 1 < argc && argv[i + 1][0] != '-') {
                value = argv[++i];
            }
            std::transform(value.begin(), value.end(), value.begin(),
                           [](unsigned char c) { return std::tolower(c); });

            if (name == "--hang-guard") {
                // Validated here rather than where it is used, so a typo stops
                // the operator at startup instead of silently leaving a safety
                // feature in a state they did not choose.
                // Two keys, because "not off" is no longer "on": the guard
                // refuses nothing unless --hang-guard=on asked for it.
                if (value == "off" || value == "0" || value == "false") {
                    setBool("hang_guard_off", true);
                    setBool("hang_guard_on", false);
                } else if (value == "on" || value == "1" || value == "true" || value.empty()) {
                    setBool("hang_guard_off", false);
                    setBool("hang_guard_on", true);
                } else {
                    std::cerr << "videocomposer: --hang-guard=" << value
                              << " is not a valid value (expected on or off)"
                              << std::endl;
                    return 2;
                }
            } else if (name == "--saturation-monitor") {
                // Exists so the monitor's own cost can be measured against
                // itself: same binary, same build, one flag apart. An A/B
                // between two separately-built binaries measures the build as
                // much as the change, which is why this is a runtime switch
                // and not a compile-time one.
                if (value == "off" || value == "0" || value == "false") {
                    setBool("saturation_monitor_off", true);
                } else if (value == "on" || value == "1" || value == "true" || value.empty()) {
                    setBool("saturation_monitor_off", false);
                } else {
                    std::cerr << "videocomposer: --saturation-monitor=" << value
                              << " is not a valid value (expected on or off)"
                              << std::endl;
                    return 2;
                }
            } else if (name == "--vc-profile") {
                if (value.empty()) {
                    std::cerr << "videocomposer: --vc-profile needs a profile name"
                              << std::endl;
                    return 2;
                }
                setString("vc_profile", value);
            } else {
                // e.g. --hang-guardian: close enough to match the prefix, not
                // close enough to mean anything.
                std::cerr << "videocomposer: unrecognized option '" << name << "'"
                          << std::endl;
                return 2;
            }
        } else if (arg[0] != '-') {
            // Assume it's a movie file
            if (movieFile_.empty()) {
                movieFile_ = arg;
            }
        } else {
            // Every unknown -flag used to be swallowed in silence, so
            // --hang-gaurd=off looked exactly like a working command line while
            // leaving the guard armed. Name it: a misspelled flag is a
            // configuration bug, and in a safety path it must not be quiet.
            unrecognizedOptions_.push_back(arg);
        }
    }

    return 0;
}

std::string ConfigurationManager::getString(const std::string& key, const std::string& defaultValue) const {
    auto it = config_.find(key);
    if (it != config_.end()) {
        return it->second;
    }
    return defaultValue;
}

int ConfigurationManager::getInt(const std::string& key, int defaultValue) const {
    auto it = config_.find(key);
    if (it != config_.end()) {
        return std::atoi(it->second.c_str());
    }
    return defaultValue;
}

double ConfigurationManager::getDouble(const std::string& key, double defaultValue) const {
    auto it = config_.find(key);
    if (it != config_.end()) {
        return std::atof(it->second.c_str());
    }
    return defaultValue;
}

bool ConfigurationManager::getBool(const std::string& key, bool defaultValue) const {
    auto it = config_.find(key);
    if (it != config_.end()) {
        const std::string& value = it->second;
        return (value == "1" || value == "true" || value == "yes" || value == "on");
    }
    return defaultValue;
}

void ConfigurationManager::setString(const std::string& key, const std::string& value) {
    config_[key] = value;
}

void ConfigurationManager::setInt(const std::string& key, int value) {
    config_[key] = std::to_string(value);
}

void ConfigurationManager::setDouble(const std::string& key, double value) {
    config_[key] = std::to_string(value);
}

void ConfigurationManager::setBool(const std::string& key, bool value) {
    config_[key] = value ? "1" : "0";
}

std::string ConfigurationManager::getConfigFilePath() const {
    const char* home = std::getenv("HOME");
    if (home) {
        return std::string(home) + "/.videocomposerrc";
    }
    return ".videocomposerrc";
}

void ConfigurationManager::printUsage() const {
    printf("cuems-videocomposer - Video composer for CUEMS\n");
    printf("\n");
    printf("Usage: cuems-videocomposer [OPTIONS] [VIDEO_FILE]\n");
    printf("\n");
    printf("Options:\n");
    printf("  -h, --help              display this help and exit\n");
    printf("  -V, --version           print version information and exit\n");
    printf("  -q, --quiet             suppress non-error messages\n");
    printf("  -v, --verbose           enable verbose output\n");
    printf("  -f, --fps FPS           set playback framerate (overrides file framerate)\n");
    printf("  -o, --offset OFFSET    set time offset in frames\n");
    printf("  -m, --midi PORT        specify MIDI port (ALSA Sequencer port ID or -1 for autodetect)\n");
    printf("                         Default: -1 (autodetect, connects to Midi Through if available)\n");
    printf("  --midi-clkadj           enable MIDI clock adjustment\n");
    printf("  -O, --osc PORT         enable OSC remote control on specified port (default: 7000)\n");
    printf("  -R, --remote            enable text-based remote control (stdin/stdout)\n");
    printf("  -Q, --mq                enable message queue remote control\n");
    printf("  -s, --fullscreen        start in fullscreen mode\n");
    printf("  -a, --ontop             start window on top\n");
    printf("  --hw-decode MODE      select hardware decoder: auto (default), software, vaapi, cuda\n");
    printf("  -r, --resolution MODE set display resolution mode:\n");
    printf("                         native  - use panel's true pixels (EDID preferred)\n");
    printf("                         maximum - use highest available resolution\n");
    printf("                         1080p   - force 1920x1080 (default)\n");
    printf("                         720p    - force 1280x720\n");
    printf("                         4k      - force 3840x2160\n");
#ifdef HAVE_NDI_SDK
    printf("  --discover-ndi [SEC]  discover and list available NDI sources (optional timeout in seconds)\n");
#endif
    printf("  --disk-reserve=SEC     seconds of video read ahead from the disk for each\n");
    printf("                         file, 0 to 10 (default: 3; 0 turns it off)\n");
    printf("  --no-splash            disable startup logo splash\n");
    printf("  --display-backend=drm|x11|wayland\n");
    printf("                         display backend (default: drm, whatever DISPLAY or\n");
    printf("                         WAYLAND_DISPLAY say). x11 and wayland are not maintained\n");
    printf("                         and not for production; if the chosen one fails, the\n");
    printf("                         start fails (no fallback to another backend)\n");
    printf("\n");
    printf("MIDI Sync:\n");
    printf("  The application uses ALSA Sequencer for MIDI Time Code (MTC) synchronization.\n");
    printf("  On startup, it automatically connects to the 'Midi Through' system port if available.\n");
    printf("  Use 'aconnect -l' to list available MIDI ports.\n");
    printf("\n");
    printf("Remote Control:\n");
    printf("  Control the application via OSC (--osc) or text-based remote API (--remote).\n");
    printf("  All functionality is available through remote control interfaces.\n");
    printf("\n");
    printf("Report bugs to: Ion Reguera <ion@stagelab.coop>\n");
    printf("Website: <https://stagelab.coop>\n");
    printf("\n");
}

void ConfigurationManager::printVersion() const {
    printf("cuems-videocomposer version 0.1.1 (beta)\n");
    printf("\n");
    printf("Copyright (C) 2024 stagelab.coop\n");
    printf("Ion Reguera <ion@stagelab.coop>\n");
    printf("\n");
    printf("This program is partially based on xjadeo code.\n");
    printf("See individual source files for xjadeo copyright information.\n");
    printf("\n");
    printf("This program is free software; you can redistribute it and/or modify\n");
    printf("it under the terms of the GNU General Public License as published by\n");
    printf("the Free Software Foundation; either version 3, or (at your option)\n");
    printf("any later version.\n");
    printf("\n");
}

} // namespace videocomposer

