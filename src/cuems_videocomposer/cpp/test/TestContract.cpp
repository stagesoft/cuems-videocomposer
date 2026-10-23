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

#ifdef HAVE_CONTRACT_TESTS

#include "TestFramework.h"
#include "../remote/ContractProtocol.h"
#include "../remote/ContractServer.h"
#include "../remote/ContractTypes.h"

#include <nlohmann/json.hpp>
#include <nng/nng.h>
#include <nng/protocol/pubsub0/sub.h>
#include <nng/protocol/reqrep0/req.h>

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <sys/socket.h>
#include <sys/un.h>
#include <cstdio>
#include <string>
#include <thread>
#include <unistd.h>

using namespace videocomposer;
using namespace videocomposer::test;
using json = nlohmann::json;

namespace {

ContractModeTiming timing(uint32_t clock, uint32_t hd, uint32_t ht, uint32_t vd, uint32_t vt,
                          uint32_t flags = 0, uint32_t type = 0) {
    ContractModeTiming t;
    t.clockKhz = clock;
    t.hdisplay = hd; t.hsyncStart = hd + 88; t.hsyncEnd = hd + 132; t.htotal = ht;
    t.vdisplay = vd; t.vsyncStart = vd + 4; t.vsyncEnd = vd + 9; t.vtotal = vt;
    t.flags = flags;
    t.type = type;
    return t;
}

ContractSnapshot sampleSnapshot() {
    ContractSnapshot s;
    ContractOutputHardware a;
    a.connector = "HDMI-A-1";
    a.connection = "connected";
    a.make = "GSM"; a.model = "LG UltraFine"; a.serial = "EXAMPLE0001";
    a.physicalWidthMm = 600; a.physicalHeightMm = 340;
    a.gpuPci = "0000:00:02.0";
    a.modes.push_back(ContractMode::fromTiming(timing(148500, 1920, 2200, 1080, 1125, 0, 1u << 3)));
    a.modes.push_back(ContractMode::fromTiming(timing(74250, 1920, 2200, 1080, 1125, 1u << 4)));
    assignModeIds(a.modes);
    a.hasCurrent = true;
    a.current = a.modes[0];
    ContractOutputHardware b;
    b.connector = "HDMI-A-2";
    b.connection = "disconnected";
    s.hardware = {a, b};
    s.state.pacing = "coupled";
    s.state.canvasWidth = 1920; s.state.canvasHeight = 1080;
    s.state.configSource = "/run/cuems/display.conf";
    ContractOutputState o;
    o.connector = "HDMI-A-1"; o.enabled = true; o.width = 1920; o.height = 1080;
    o.modeId = contractModeId(a.modes[0]);
    s.state.outputs = {o};
    return s;
}

ContractProtocol::Identity identity(const std::string& lockPath = "/nonexistent/cuems.show.lock") {
    ContractProtocol::Identity id;
    id.vcVersion = "test";
    id.hostname = "node01";
    id.pid = 4242;
    id.caps = {"report_v1"};
    id.showLockPath = lockPath;
    return id;
}

json call(const std::string& req, const std::string& lock = "/nonexistent/cuems.show.lock") {
    return json::parse(ContractProtocol::handle(req, sampleSnapshot(), identity(lock)));
}

std::string tmpUrl(const char* tag) {
    return "ipc:///tmp/vc-contract-test-" + std::to_string(getpid()) + "-" + tag + ".ipc";
}

bool requestOnce(const std::string& url, const std::string& body, std::string& reply, int timeoutMs = 2000) {
    nng_socket req;
    if (nng_req0_open(&req) != 0) return false;
    nng_socket_set_ms(req, NNG_OPT_RECVTIMEO, timeoutMs);
    nng_socket_set_ms(req, NNG_OPT_SENDTIMEO, timeoutMs);
    bool ok = nng_dial(req, url.c_str(), nullptr, 0) == 0 &&
              nng_send(req, const_cast<char*>(body.data()), body.size(), 0) == 0;
    if (ok) {
        char* buf = nullptr;
        size_t sz = 0;
        ok = nng_recv(req, &buf, &sz, NNG_FLAG_ALLOC) == 0;
        if (ok) {
            reply.assign(buf, sz);
            nng_free(buf, sz);
        }
    }
    nng_close(req);
    return ok;
}

// Connects to an ipc:// REP socket without nng, does the SP handshake as a REQ
// peer and announces a message of `bytes` (IPC frame: type 0x01 + 64-bit
// big-endian length). Returns true when the server drops the connection
// (EOF/reset) instead of reading the payload, i.e. NNG_OPT_RECVMAXSZ applied.
bool sendOversizedRaw(const std::string& url, uint64_t bytes) {
    const std::string prefix = "ipc://";
    if (url.compare(0, prefix.size(), prefix) != 0) return false;
    const std::string path = url.substr(prefix.size());
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (path.size() >= sizeof(addr.sun_path)) return false;
    std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);

    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return false;
    timeval tv{1, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    bool dropped = false;
    if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0) {
        const unsigned char hello[8] = {0x00, 'S', 'P', 0x00, 0x00, 0x30, 0x00, 0x00};  // REQ0 = 0x0030
        unsigned char peer[8];
        unsigned char frame[9] = {0x01};
        for (int i = 0; i < 8; ++i) frame[1 + i] = static_cast<unsigned char>(bytes >> (56 - 8 * i));
        if (::send(fd, hello, sizeof(hello), MSG_NOSIGNAL) == sizeof(hello) &&
            ::recv(fd, peer, sizeof(peer), MSG_WAITALL) == sizeof(peer) &&
            ::send(fd, frame, sizeof(frame), MSG_NOSIGNAL) == sizeof(frame)) {
            // The server should close as soon as it reads the length; a few KB of
            // payload is enough to show it never reads the rest.
            const std::string chunk(4096, '{');
            ::send(fd, chunk.data(), chunk.size(), MSG_NOSIGNAL);
            char c;
            const ssize_t n = ::recv(fd, &c, 1, 0);
            dropped = n == 0 || (n < 0 && (errno == ECONNRESET || errno == EPIPE));
        }
    }
    ::close(fd);
    if (!dropped) std::cerr << "[server did not drop the oversized request] ";
    return dropped;
}

}  // namespace

bool test_Contract_ModeFromTimingAndIds() {
    auto p = ContractMode::fromTiming(timing(148500, 1920, 2200, 1080, 1125, 0, 1u << 3));
    auto i = ContractMode::fromTiming(timing(74250, 1920, 2200, 1080, 1125, 1u << 4));
    if (p.interlaced || !p.preferred || std::abs(p.refreshHz - 60.0) > 1e-6) return false;
    // 1080i60: the VC's formula gives the frame rate; the field rate is double.
    if (!i.interlaced || std::abs(i.refreshHz - 30.0) > 1e-6 || std::abs(i.fieldRateHz - 60.0) > 1e-6) return false;
    std::vector<ContractMode> modes = {
        p, i,
        ContractMode::fromTiming(timing(297000, 1920, 4400, 1080, 1125)),  // also 60.00p, other clock
        p,                                                                  // exact duplicate
    };
    assignModeIds(modes);
    return modes[0].modeId == "1920x1080@60.00p/148500#1" && modes[3].modeId == "1920x1080@60.00p/148500#2" &&
           modes[1].modeId == "1920x1080@30.00i" && modes[2].modeId == "1920x1080@60.00p/297000";
}

bool test_Contract_HelloIgnoresVersion() {
    auto r = call(R"({"v":2,"id":"a","op":"hello"})");
    return r["ok"] == true && r["id"] == "a" && r["result"]["contract_versions"] == json::array({1}) &&
           r["result"]["pid"] == 4242 && r["result"]["hostname"] == "node01";
}

bool test_Contract_Errors() {
    auto bad = call("not json");
    auto noV = call(R"({"id":1,"op":"get_state"})");
    auto newer = call(R"({"v":2,"id":2,"op":"get_hardware"})");
    auto unknown = call(R"({"v":1,"id":3,"op":"apply"})");
    return bad["ok"] == false && bad["error"]["code"] == "bad_request" && bad["id"].is_null() &&
           noV["error"]["code"] == "bad_request" && noV["id"] == 1 &&
           newer["error"]["code"] == "version_unsupported" && newer["error"]["max_v"] == 1 &&
           unknown["error"]["code"] == "unsupported_op";
}

bool test_Contract_HardwareShape() {
    // Default view: typed fields + exact id, interlaced at its field rate, no timings.
    auto r = call(R"({"v":1,"id":"h","op":"get_hardware"})");
    if (r["ok"] != true) return false;
    const auto& outs = r["result"]["outputs"];
    if (outs.size() != 2) return false;
    const auto& a = outs[0];
    const auto& b = outs[1];
    const bool simple = a["connector"] == "HDMI-A-1" && a["connection"] == "connected" &&
        a["edid"]["serial"] == "EXAMPLE0001" && a["current"] == "1920x1080@60.00p" &&
        a["preferred"] == "1920x1080@60.00p" && a["modes"].size() == 2 &&
        a["modes"][1]["id"] == "1920x1080@60.00i" && a["modes"][1]["hz"] == 60.0 &&
        a["modes"][1]["interlaced"] == true && !a["modes"][0].contains("timing") &&
        b["connection"] == "disconnected" && b["current"].is_null() && b["preferred"].is_null() &&
        b["modes"].empty();
    // Full view on request: timings and the unique per-connector mode_id.
    auto f = call(R"({"v":1,"id":"f","op":"get_hardware","detail":"full"})");
    const auto& fa = f["result"]["outputs"][0];
    const bool full = fa["modes"][1]["timing"]["htotal"] == 2200 && fa["modes"][1]["field_rate_hz"] == 60.0 &&
        fa["modes"][1]["id"] == "1920x1080@60.00i" && fa["current"]["mode_id"] == "1920x1080@60.00p";
    return simple && full;
}

bool test_Contract_GpuPciAddress() {
    // The form the kernel and the hardware manager's port ids use (pci-<BDF>).
    const bool fmt = formatPciAddress(0, 0, 2, 0) == "0000:00:02.0" &&
                     formatPciAddress(0, 0xc1, 0, 0) == "0000:c1:00.0" &&
                     formatPciAddress(0x10, 3, 0x1f, 7) == "0010:03:1f.7";
    // Both views: the string when known, null when the device is not on PCI.
    auto r = call(R"({"v":1,"id":"g","op":"get_hardware"})");
    auto f = call(R"({"v":1,"id":"g","op":"get_hardware","detail":"full"})");
    const auto& s = r["result"]["outputs"];
    const auto& d = f["result"]["outputs"];
    return fmt && s[0]["gpu_pci"] == "0000:00:02.0" && s[1].contains("gpu_pci") && s[1]["gpu_pci"].is_null() &&
           d[0]["gpu_pci"] == "0000:00:02.0" && d[1]["gpu_pci"].is_null();
}

bool test_Contract_StateBlendAsWritten() {
    // A real VC served gamma 2.200000047683716 (the float 2.2f widened): blend values go out as written.
    ContractSnapshot s = sampleSnapshot();
    s.state.outputs[0].blendLeft = 0.15f;
    const std::string body = ContractProtocol::stateJson(s, false);
    return body.find("\"gamma\":2.2") != std::string::npos && body.find("2.2000000") == std::string::npos &&
           body.find("\"left\":0.15") != std::string::npos;
}

bool test_Contract_DuplicateModesCollapse() {
    ContractSnapshot s = sampleSnapshot();
    s.hardware[0].modes.push_back(s.hardware[0].modes[0]);  // EDID duplicate
    s.hardware[0].modes.push_back(ContractMode::fromTiming(timing(297000, 1920, 4400, 1080, 1125)));  // other timing, same id
    assignModeIds(s.hardware[0].modes);
    auto r = json::parse(ContractProtocol::handle(R"({"v":1,"id":1,"op":"get_hardware"})", s, identity()));
    return r["result"]["outputs"][0]["modes"].size() == 2;
}

bool test_Contract_CachedHardwareMatches() {
    const auto snap = sampleSnapshot();
    const std::string cached = ContractProtocol::hardwareJson(snap);
    const std::string req = R"({"v":1,"id":{"k":[1,2]},"op":"get_hardware"})";
    auto a = json::parse(ContractProtocol::handle(req, snap, identity()));
    auto b = json::parse(ContractProtocol::handle(req, snap, identity(), &cached));
    return a == b && b["id"] == json{{"k", {1, 2}}};
}

bool test_Contract_StateShowLock() {
    const std::string lock = "/tmp/vc-contract-test-lock-" + std::to_string(getpid());
    std::remove(lock.c_str());
    auto absent = call(R"({"v":1,"id":"s","op":"get_state"})", lock);
    if (FILE* f = std::fopen(lock.c_str(), "w")) {
        std::fputs("1", f);
        std::fclose(f);
    }
    auto present = call(R"({"v":1,"id":"s","op":"get_state"})", lock);
    std::remove(lock.c_str());
    return absent["result"]["show_loaded"] == false && present["result"]["show_loaded"] == true &&
           present["result"]["mode"] == "show" && present["result"]["pacing"] == "coupled" &&
           present["result"]["outputs"][0]["region"] == json::array({0, 0, 1920, 1080}) &&
           present["result"]["outputs"][0]["current"] == "1920x1080@60.00p";
}

bool test_Contract_StateCarriesColor() {
    // Programme phase 3, plan 2.7: per-output color in get_state, GL-free.
    ContractSnapshot s = sampleSnapshot();
    ContractOutputState configured = s.state.outputs[0];
    configured.color.brightness = 0.02f;
    configured.color.contrast = 1.08f;
    configured.color.saturation = 1.0f;
    configured.color.hue = -3.0f;
    configured.color.gamma = 1.05f;
    configured.color.lut = "/etc/cuems/luts/p2-christie.cube";
    configured.color.lutStatus = "ok";
    configured.color.applied = true;
    ContractOutputState plain;                       // unconfigured: identity values
    plain.connector = "HDMI-A-2";
    plain.color.applied = true;
    ContractOutputState failed = configured;         // B failed or its first draw failed
    failed.connector = "HDMI-A-3";
    failed.color.lut = "/etc/cuems/luts/gone.cube";
    failed.color.lutStatus = "missing";
    failed.color.applied = false;
    s.state.outputs = {configured, plain, failed};

    auto r = json::parse(ContractProtocol::handle(R"({"v":1,"id":"c","op":"get_state"})", s, identity()));
    if (r["ok"] != true) { std::cerr << "[get_state not ok] "; return false; }
    const auto& outs = r["result"]["outputs"];
    // Floats come out as the decimal written (1.08, not 1.0800000429153442).
    const json expectConfigured = {
        {"brightness", 0.02}, {"contrast", 1.08}, {"saturation", 1.0}, {"hue", -3.0}, {"gamma", 1.05},
        {"lut", "/etc/cuems/luts/p2-christie.cube"}, {"lut_status", "ok"}, {"applied", true}};
    const json expectPlain = {
        {"brightness", 0.0}, {"contrast", 1.0}, {"saturation", 1.0}, {"hue", 0.0}, {"gamma", 1.0},
        {"lut", nullptr}, {"lut_status", "none"}, {"applied", true}};
    if (outs[0]["color"] != expectConfigured) { std::cerr << "[configured] " << outs[0]["color"].dump() << " "; return false; }
    if (outs[1]["color"] != expectPlain) { std::cerr << "[plain] " << outs[1]["color"].dump() << " "; return false; }
    if (outs[2]["color"]["applied"] != false || outs[2]["color"]["lut_status"] != "missing") {
        std::cerr << "[failed] " << outs[2]["color"].dump() << " ";
        return false;
    }
    // The text, not only the parsed value: no float noise on the wire.
    const std::string text = ContractProtocol::stateJson(s, false);
    if (text.find("\"contrast\":1.08,") == std::string::npos || text.find("1.0800000") != std::string::npos) {
        std::cerr << "[float text] ";
        return false;
    }
    // A default-constructed state (legacy mode: no color report) is identity, not applied.
    ContractOutputState legacy;
    if (legacy.color.applied || legacy.color.lutStatus != "none" || !legacy.color.lut.empty()) {
        std::cerr << "[legacy default] ";
        return false;
    }

    // Caps: the token only when the canvas is up and program B linked.
    const auto with = ContractProtocol::caps(true);
    const auto without = ContractProtocol::caps(false);
    const std::vector<std::string> base = {"report_v1", "mode_timing", "interlace_flag", "gpu_pci"};
    if (without != base) { std::cerr << "[caps without] "; return false; }
    std::vector<std::string> plusColor = base;
    plusColor.push_back("output_color");
    if (with != plusColor) { std::cerr << "[caps with] "; return false; }
    ContractProtocol::Identity id = identity();
    id.caps = with;
    auto c = json::parse(ContractProtocol::handle(R"({"v":1,"id":"k","op":"get_caps"})", s, id));
    id.caps = without;
    auto n = json::parse(ContractProtocol::handle(R"({"v":1,"id":"k","op":"get_caps"})", s, id));
    if (c["result"]["caps"] != json(plusColor) || n["result"]["caps"] != json(base)) {
        std::cerr << "[get_caps] ";
        return false;
    }

    // Identity::showLockPath defaults to the gate's constant (one path, n6).
    return ContractProtocol::Identity{}.showLockPath == std::string(kShowLockPath);
}

bool test_Contract_ServerRoundTripAndBindFailure() {
    ContractSnapshotHolder holder;
    holder.set(sampleSnapshot());
    ContractServer::Config cfg;
    cfg.repUrl = tmpUrl("rep");
    cfg.pubUrl = tmpUrl("pub");
    ContractServer first(holder, identity(), cfg);
    if (!first.start()) { std::cerr << "[first.start failed] "; return false; }
    std::string reply;
    if (!requestOnce(cfg.repUrl, R"({"v":1,"id":"x","op":"get_hardware"})", reply)) { std::cerr << "[req1 failed] "; return false; }
    if (json::parse(reply)["result"]["outputs"][0]["connector"] != "HDMI-A-1") { std::cerr << "[req1 content] "; return false; }
    // A second instance on the same socket must fail softly; the first keeps serving.
    ContractServer second(holder, identity(), cfg);
    if (second.start()) { std::cerr << "[second.start succeeded] "; return false; }
    reply.clear();
    if (!requestOnce(cfg.repUrl, R"({"v":1,"id":"y","op":"hello"})", reply)) { std::cerr << "[req2 failed] "; return false; }
    first.stop();
    first.stop();  // idempotent
    return json::parse(reply)["id"] == "y" && !first.running();
}

bool test_Contract_ServerLifecycleStress() {
    ContractSnapshotHolder holder;
    holder.set(sampleSnapshot());
    ContractServer::Config cfg;
    cfg.repUrl = tmpUrl("life");
    cfg.pubUrl = tmpUrl("lifepub");
    for (int i = 0; i < 100; ++i) {
        ContractServer s(holder, identity(), cfg);
        if (!s.start()) return false;
        if (i % 10 == 0) {
            // Close with a request in flight: a client sends and the server stops at once.
            std::thread client([&] {
                std::string r;
                requestOnce(cfg.repUrl, R"({"v":1,"id":"z","op":"get_hardware"})", r, 300);
            });
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            s.stop();
            client.join();
        }
    }
    return true;
}

bool test_Contract_OversizedRequestDoesNotKillServer() {
    ContractSnapshotHolder holder;
    holder.set(sampleSnapshot());
    ContractServer::Config cfg;
    cfg.repUrl = tmpUrl("big");
    cfg.pubUrl = tmpUrl("bigpub");
    ContractServer s(holder, identity(), cfg);
    if (!s.start()) return false;
    // The abusive client speaks raw SP-over-IPC instead of using an nng socket:
    // an nng req socket in this process whose 10 MB send never completes blocks
    // nng's process-wide pipe reaper, and with it every later nng_close() here
    // (a ~1-in-5 hang on .111). In the VC the abuser is another process, so only
    // the server side matters: it must drop the connection and keep serving.
    if (!sendOversizedRaw(cfg.repUrl, 10 * 1024 * 1024)) return false;
    std::string reply;
    const bool ok = requestOnce(cfg.repUrl, R"({"v":1,"id":"after","op":"hello"})", reply);
    return ok && json::parse(reply)["id"] == "after";
}

bool test_Contract_PubEventsReachSubscriber() {
    ContractSnapshotHolder holder;
    holder.set(sampleSnapshot());
    ContractServer::Config cfg;
    cfg.repUrl = tmpUrl("evrep");
    cfg.pubUrl = tmpUrl("ev");
    ContractServer s(holder, identity(), cfg);
    if (!s.start()) return false;
    nng_socket sub;
    if (nng_sub0_open(&sub) != 0) return false;
    nng_socket_set(sub, NNG_OPT_SUB_SUBSCRIBE, "", 0);
    nng_socket_set_ms(sub, NNG_OPT_RECVTIMEO, 300);
    nng_dial(sub, cfg.pubUrl.c_str(), nullptr, 0);
    bool got = false;
    for (int attempt = 0; attempt < 10 && !got; ++attempt) {  // pub/sub: the subscription needs a moment
        s.publish(ContractProtocol::eventStateChanged(s.nextSeq(), s.pid()));
        char* buf = nullptr;
        size_t sz = 0;
        if (nng_recv(sub, &buf, &sz, NNG_FLAG_ALLOC) == 0) {
            const std::string ev(buf, sz);
            nng_free(buf, sz);
            got = ev.rfind("state_changed ", 0) == 0 &&
                  json::parse(ev.substr(14))["event"] == "state_changed";
        }
    }
    nng_close(sub);
    return got;
}

#endif  // HAVE_CONTRACT_TESTS
