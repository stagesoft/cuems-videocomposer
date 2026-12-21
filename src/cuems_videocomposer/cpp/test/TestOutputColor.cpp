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
 * TestOutputColor.cpp - per-output color: trims, number parsing, the .cube parser
 * and its file safety (programme phase 3, plan S1); the blit programs' text and the
 * region fields that carry color (S2).
 *
 * Everything here is GL-free. The properties that matter most are the ones that
 * fail silently on a rig: a LUT read with its axes transposed looks plausible, a
 * hue that loops hangs the render thread, and a FIFO on the LUT path blocks it.
 */

#include "display/ColorMatrix.h"
#include "display/CubeLut.h"
#include "display/OutputBlitGlsl.h"
#include "display/OutputColor.h"
#include "display/OutputRegion.h"
#include "display/VideoShaders.h"
#include "TestFramework.h"

#include <algorithm>
#include <chrono>
#include <clocale>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <limits>
#include <memory>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

using namespace videocomposer;

namespace {

bool near(float a, float b, float eps = 1e-6f) { return std::fabs(a - b) <= eps; }

// An identity LUT of size n, red fastest
std::string identityCube(int n, const std::string& header = "") {
    std::ostringstream s;
    s << header << "LUT_3D_SIZE " << n << "\n";
    for (int b = 0; b < n; ++b)
        for (int g = 0; g < n; ++g)
            for (int r = 0; r < n; ++r)
                s << float(r) / (n - 1) << " " << float(g) / (n - 1) << " " << float(b) / (n - 1) << "\n";
    return s.str();
}

bool parses(const std::string& text, CubeLut& lut) {
    std::string err;
    const bool ok = parseCubeLut(text, lut, err);
    if (!ok) std::cerr << "  parse error: " << err << "\n";
    return ok;
}

bool refused(const std::string& text, const std::string& needle = "") {
    CubeLut lut;
    std::string err;
    if (parseCubeLut(text, lut, err)) return false;
    if (!needle.empty() && err.find(needle) == std::string::npos) {
        std::cerr << "  refused, but the reason '" << err << "' lacks '" << needle << "'\n";
        return false;
    }
    return true;
}

// A private temp directory, removed by the caller
std::string makeTempDir() {
    char tmpl[] = "/tmp/vc-outputcolor-XXXXXX";
    const char* d = ::mkdtemp(tmpl);
    return d ? std::string(d) : std::string();
}

bool writeFile(const std::string& path, const std::string& text) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
    return std::fclose(f) == 0 && ok;
}

}  // namespace

// ---- .cube parser ---------------------------------------------------------

bool test_CubeLut_ParsesHeaderAndData() {
    CubeLut lut;
    TEST_ASSERT(parses("TITLE \"warm tint\"\n# a comment\n\n" + identityCube(2), lut));
    TEST_ASSERT_EQ(lut.size, 2);
    TEST_ASSERT_EQ(lut.title, std::string("\"warm tint\""));
    TEST_ASSERT_EQ(lut.rgb.size(), std::size_t(2 * 2 * 2 * 3));
    TEST_ASSERT_EQ(lut.clampedValues, std::size_t(0));
    for (int c = 0; c < 3; ++c) {
        TEST_ASSERT(lut.domainMin[c] == 0.0f);
        TEST_ASSERT(lut.domainMax[c] == 1.0f);
    }
    return true;
}

// The .cube order is red fastest: entry (r, g, b) is line r + N*(g + N*b). A transposed
// read gives a plausible-looking LUT that swaps red and blue, so pin it with values that
// are different on every axis.
bool test_CubeLut_RedVariesFastest() {
    std::ostringstream s;
    s << "LUT_3D_SIZE 2\n";
    for (int i = 0; i < 8; ++i) s << 0.1f * i << " " << 0.01f * i << " " << 0.001f * i << "\n";
    CubeLut lut;
    TEST_ASSERT(parses(s.str(), lut));
    auto at = [&](int r, int g, int b, int c) { return lut.rgb[(r + 2 * (g + 2 * b)) * 3 + c]; };
    // line index of (r=1, g=0, b=0) is 1; of (0,1,0) is 2; of (0,0,1) is 4
    TEST_ASSERT(near(at(1, 0, 0, 0), 0.1f));
    TEST_ASSERT(near(at(0, 1, 0, 0), 0.2f));
    TEST_ASSERT(near(at(0, 0, 1, 0), 0.4f));
    TEST_ASSERT(near(at(1, 1, 1, 2), 0.007f));
    return true;
}

bool test_CubeLut_DomainMinMax() {
    CubeLut lut;
    TEST_ASSERT(parses(identityCube(2, "DOMAIN_MIN -0.1 0 0.2\nDOMAIN_MAX 1.1 1 1.5\n"), lut));
    TEST_ASSERT(near(lut.domainMin[0], -0.1f));
    TEST_ASSERT(near(lut.domainMin[2], 0.2f));
    TEST_ASSERT(near(lut.domainMax[0], 1.1f));
    TEST_ASSERT(near(lut.domainMax[2], 1.5f));
    return true;
}

bool test_CubeLut_InputRangeMapsToDomain() {
    CubeLut lut;
    TEST_ASSERT(parses(identityCube(2, "LUT_3D_INPUT_RANGE -0.05 1.05\n"), lut));
    for (int c = 0; c < 3; ++c) {
        TEST_ASSERT(near(lut.domainMin[c], -0.05f));
        TEST_ASSERT(near(lut.domainMax[c], 1.05f));
    }
    // Both spellings, agreeing: accepted
    TEST_ASSERT(parses(identityCube(2, "LUT_3D_INPUT_RANGE 0 1\nDOMAIN_MIN 0 0 0\nDOMAIN_MAX 1 1 1\n"), lut));
    return true;
}

bool test_CubeLut_RejectsDomainAndInputRangeDisagree() {
    TEST_ASSERT(refused(identityCube(2, "LUT_3D_INPUT_RANGE 0 1\nDOMAIN_MAX 1 1 2\n"), "ambiguous"));
    return true;
}

bool test_CubeLut_RejectsDomainMaxNotAboveMin() {
    TEST_ASSERT(refused(identityCube(2, "DOMAIN_MIN 0 0.5 0\nDOMAIN_MAX 1 0.5 1\n"), "DOMAIN_MAX"));
    TEST_ASSERT(refused(identityCube(2, "LUT_3D_INPUT_RANGE 1 0\n"), "DOMAIN_MAX"));
    return true;
}

bool test_CubeLut_RejectsSizeOutOfRange() {
    TEST_ASSERT(refused("LUT_3D_SIZE 1\n0 0 0\n", "out of range"));
    TEST_ASSERT(refused("LUT_3D_SIZE 66\n", "out of range"));
    TEST_ASSERT(refused("LUT_3D_SIZE 2.5\n", "integer"));
    TEST_ASSERT(refused("0 0 0\n", "before LUT_3D_SIZE"));
    TEST_ASSERT(refused("# nothing\n", "no LUT_3D_SIZE"));
    return true;
}

// The whole file is read: too few lines and any line after the N^3-th are both refused
bool test_CubeLut_RejectsShortOrLongData() {
    std::string full = identityCube(2);
    std::string shortText = full.substr(0, full.rfind('\n', full.size() - 2) + 1);
    TEST_ASSERT(refused(shortText, "expected 8"));
    TEST_ASSERT(refused(full + "0 0 0\n", "more than 8"));
    // Trailing blank lines and comments after the data are fine
    CubeLut lut;
    TEST_ASSERT(parses(full + "\n# end\n\n", lut));
    return true;
}

bool test_CubeLut_RejectsFourTokenLine() {
    std::string text = identityCube(2);
    text.replace(text.find("0 0 0\n"), 6, "0 0 0 1\n");
    TEST_ASSERT(refused(text, "expected 3"));
    TEST_ASSERT(refused("LUT_3D_SIZE 2\n0 0\n", "expected 3"));
    return true;
}

bool test_CubeLut_Rejects1D() {
    TEST_ASSERT(refused("LUT_1D_SIZE 1024\n", "1D"));
    return true;
}

bool test_CubeLut_RejectsUnknownKeyword() {
    TEST_ASSERT(refused(identityCube(2, "LUT_IN_VIDEO_RANGE\n"), "unknown keyword 'LUT_IN_VIDEO_RANGE'"));
    // A keyword between the data lines is not data
    std::string text = identityCube(2);
    text.insert(text.find('\n', text.find("0 0 0")) + 1, "DOMAIN_MIN 0 0 0\n");
    TEST_ASSERT(refused(text, "after the data"));
    return true;
}

// from_chars accepts "inf" and "nan"; the finite check is what refuses them
bool test_CubeLut_RejectsNonFinite() {
    std::string text = identityCube(2);
    std::string a = text, b = text, c = text;
    a.replace(a.find("0 0 0\n"), 6, "inf 0 0\n");
    b.replace(b.find("0 0 0\n"), 6, "0 nan 0\n");
    c.replace(c.find("0 0 0\n"), 6, "0 0 1e999\n");
    TEST_ASSERT(refused(a, "non-finite"));
    TEST_ASSERT(refused(b, "non-finite"));
    TEST_ASSERT(refused(c, "non-finite"));
    TEST_ASSERT(refused(identityCube(2, "DOMAIN_MIN nan 0 0\n"), "DOMAIN_MIN"));
    return true;
}

bool test_CubeLut_AcceptsBomTabsScientificCrlf() {
    std::string body = "\xEF\xBB\xBFTITLE \"x\"\r\nLUT_3D_SIZE\t2\r\n";
    for (int i = 0; i < 8; ++i) body += "  5e-1\t\t+1.0E0  0.25 \r\n";
    CubeLut lut;
    TEST_ASSERT(parses(body, lut));
    TEST_ASSERT_EQ(lut.size, 2);
    TEST_ASSERT(near(lut.rgb[0], 0.5f));
    TEST_ASSERT(near(lut.rgb[1], 1.0f));
    TEST_ASSERT(near(lut.rgb[2], 0.25f));
    return true;
}

// HDR-authored values are clamped to [0, 1] and counted (the outputs are SDR scanout)
bool test_CubeLut_ClampsOutOfRangeAndCounts() {
    std::string text = identityCube(2);
    text.replace(text.find("0 0 0\n"), 6, "-0.5 1.25 0\n");
    CubeLut lut;
    TEST_ASSERT(parses(text, lut));
    TEST_ASSERT_EQ(lut.clampedValues, std::size_t(2));
    TEST_ASSERT(lut.rgb[0] == 0.0f);
    TEST_ASSERT(lut.rgb[1] == 1.0f);
    return true;
}

// A FIFO would block a plain open() and /dev/zero has st_size 0 and never ends:
// both are refused by type, before a byte is read
bool test_CubeLut_RefusesNonRegularFile() {
    const std::string dir = makeTempDir();
    TEST_ASSERT(!dir.empty());
    const std::string fifo = dir + "/lut.cube";
    TEST_ASSERT(::mkfifo(fifo.c_str(), 0600) == 0);
    CubeLut lut;
    const auto t0 = std::chrono::steady_clock::now();
    CubeLoadResult r = loadCubeLutFile(fifo, lut);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    ::unlink(fifo.c_str());
    ::rmdir(dir.c_str());
    TEST_ASSERT(!r.ok);
    TEST_ASSERT(!r.notFound);
    TEST_ASSERT(r.error.find("not a regular file") != std::string::npos);
    TEST_ASSERT(ms < 1000.0);

    r = loadCubeLutFile("/dev/zero", lut);
    TEST_ASSERT(!r.ok);
    TEST_ASSERT(r.error.find("not a regular file") != std::string::npos);

    r = loadCubeLutFile("/nonexistent-dir-vc/x.cube", lut);
    TEST_ASSERT(!r.ok);
    TEST_ASSERT(r.notFound);
    return true;
}

bool test_CubeLut_RejectsDotDotRelativePath() {
    std::string out, err;
    TEST_ASSERT(resolveConfigLutPath("p2.cube", out, err));
    TEST_ASSERT_EQ(out, std::string("/etc/cuems/luts/p2.cube"));
    TEST_ASSERT(resolveConfigLutPath("site/p2.cube", out, err));
    TEST_ASSERT_EQ(out, std::string("/etc/cuems/luts/site/p2.cube"));
    TEST_ASSERT(resolveConfigLutPath("/srv/luts/p2.cube", out, err));
    TEST_ASSERT_EQ(out, std::string("/srv/luts/p2.cube"));
    TEST_ASSERT_FALSE(resolveConfigLutPath("../p2.cube", out, err));
    TEST_ASSERT_FALSE(resolveConfigLutPath("site/../../etc/shadow", out, err));
    TEST_ASSERT_FALSE(resolveConfigLutPath("site/..", out, err));
    TEST_ASSERT_FALSE(resolveConfigLutPath("", out, err));
    TEST_ASSERT(resolveConfigLutPath("a..b.cube", out, err));  // not a ".." component

    // OSC: bare names only
    TEST_ASSERT(resolveOscLutName("p2-christie.cube", out, err));
    TEST_ASSERT_EQ(out, std::string("/etc/cuems/luts/p2-christie.cube"));
    TEST_ASSERT_FALSE(resolveOscLutName("/etc/shadow", out, err));
    TEST_ASSERT_FALSE(resolveOscLutName("site/p2.cube", out, err));
    TEST_ASSERT_FALSE(resolveOscLutName("..cube", out, err));
    TEST_ASSERT_FALSE(resolveOscLutName("p2.txt", out, err));
    TEST_ASSERT_FALSE(resolveOscLutName(".cube", out, err));
    TEST_ASSERT_FALSE(resolveOscLutName(std::string("p2\n.cube"), out, err));
    return true;
}

// A file over the cap is refused from fstat, without reading it
bool test_CubeLut_SizeCap16MiB() {
    const std::string dir = makeTempDir();
    TEST_ASSERT(!dir.empty());
    const std::string path = dir + "/big.cube";
    const int fd = ::open(path.c_str(), O_CREAT | O_WRONLY | O_CLOEXEC, 0600);
    TEST_ASSERT(fd >= 0);
    const bool sized = ::ftruncate(fd, off_t(CubeLut::kMaxFileBytes) + 1) == 0;
    ::close(fd);
    CubeLut lut;
    const CubeLoadResult r = loadCubeLutFile(path, lut);
    ::unlink(path.c_str());
    ::rmdir(dir.c_str());
    TEST_ASSERT(sized);
    TEST_ASSERT(!r.ok);
    TEST_ASSERT(r.error.find("16 MiB") != std::string::npos);
    return true;
}

// Measured, not asserted: a 65^3 LUT is the worst case a LUT change costs the render thread
bool test_CubeLut_ParseTime65() {
    const std::string dir = makeTempDir();
    TEST_ASSERT(!dir.empty());
    const std::string path = dir + "/id65.cube";
    const std::string text = identityCube(65, "TITLE \"identity 65\"\n");
    TEST_ASSERT(writeFile(path, text));
    CubeLut lut;
    const CubeLoadResult r = loadCubeLutFile(path, lut);
    ::unlink(path.c_str());
    ::rmdir(dir.c_str());
    TEST_ASSERT(r.ok);
    TEST_ASSERT_EQ(lut.entryCount(), std::size_t(65 * 65 * 65));
    std::cout << "[65^3: " << text.size() / 1024 << " KiB, load+parse " << r.parseMs << " ms] ";
    return true;
}

// ---- trims and numbers ----------------------------------------------------

bool test_OutputColor_DefaultsAreIdentity() {
    OutputColor c;
    TEST_ASSERT_FALSE(c.trimsActive());
    TEST_ASSERT_FALSE(c.lutConfigured());
    TEST_ASSERT(c.lutStatus == LutStatus::None);
    float r = 0.25f, g = 0.5f, b = 0.75f;
    c.apply(r, g, b);
    TEST_ASSERT(near(r, 0.25f) && near(g, 0.5f) && near(b, 0.75f));
    for (const auto& spec : kColorTrimSpecs) TEST_ASSERT(c.get(spec.trim) == spec.identity);
    return true;
}

// The same ranges as RemoteCommandRouter::handleLayerBrightness/Contrast/Saturation/Gamma
bool test_OutputColor_ClampsMatchLayerHandlers() {
    OutputColor c;
    TEST_ASSERT_FALSE(c.set(ColorTrim::Brightness, 1.5f));
    TEST_ASSERT(c.brightness == 1.0f);
    TEST_ASSERT_FALSE(c.set(ColorTrim::Brightness, -2.0f));
    TEST_ASSERT(c.brightness == -1.0f);
    TEST_ASSERT_FALSE(c.set(ColorTrim::Contrast, 2.5f));
    TEST_ASSERT(c.contrast == 2.0f);
    TEST_ASSERT_FALSE(c.set(ColorTrim::Saturation, -0.1f));
    TEST_ASSERT(c.saturation == 0.0f);
    TEST_ASSERT_FALSE(c.set(ColorTrim::Gamma, 0.05f));
    TEST_ASSERT(c.gamma == 0.1f);
    TEST_ASSERT_FALSE(c.set(ColorTrim::Gamma, 3.5f));
    TEST_ASSERT(c.gamma == 3.0f);
    TEST_ASSERT(c.set(ColorTrim::Contrast, 1.08f));
    TEST_ASSERT(c.contrast == 1.08f);
    TEST_ASSERT(c.trimsActive());
    c.resetTrims();
    TEST_ASSERT_FALSE(c.trimsActive());
    TEST_ASSERT(findColorTrim("gamma") && findColorTrim("gamma")->trim == ColorTrim::Gamma);
    TEST_ASSERT(findColorTrim("lut") == nullptr);
    return true;
}

// The layer loop `while (hue > 180) hue -= 360` never ends for huge values; the fold is
// O(1) and agrees with the loop wherever the loop was exact (180 stays 180, -180 stays -180)
bool test_OutputColor_HueFoldNeverLoops() {
    TEST_ASSERT(foldHue(540.0f) == 180.0f);
    TEST_ASSERT(foldHue(900.0f) == 180.0f);
    TEST_ASSERT(foldHue(-540.0f) == -180.0f);
    TEST_ASSERT(foldHue(-200.0f) == 160.0f);
    TEST_ASSERT(foldHue(180.0f) == 180.0f);
    TEST_ASSERT(foldHue(-180.0f) == -180.0f);
    TEST_ASSERT(foldHue(370.0f) == 10.0f);
    const float big = foldHue(1e30f);
    TEST_ASSERT(std::isfinite(big) && big >= -180.0f && big <= 180.0f);
    const float bigNeg = foldHue(-1e30f);
    TEST_ASSERT(std::isfinite(bigNeg) && bigNeg >= -180.0f && bigNeg <= 180.0f);
    // Non-finite never reaches the fold: the parser refuses it
    float v = 0.0f;
    TEST_ASSERT_FALSE(parseFiniteFloat("inf", v));
    TEST_ASSERT_FALSE(parseFiniteFloat("NaN", v));
    return true;
}

// ---- The hue argument of /layer/<id>/hue and /master/hue (1amfwm7eyq5) ----

namespace {

// An OSC float argument as OSCRemoteControl::convertOSCArgs hands it to the handlers
std::string oscFloatText(float f) {
    std::ostringstream oss;
    oss << f;
    return oss.str();
}

// The handlers' loop, with a cap: a wrong input fails the row instead of hanging the suite.
// 2^27 / 360 is under 373 000 steps, the longest run the rows below ask for.
bool oldHueLoop(float hue, float& out) {
    int steps = 0;
    while (hue > 180.0f) {
        hue -= 360.0f;
        if (++steps > 500000) return false;
    }
    while (hue < -180.0f) {
        hue += 360.0f;
        if (++steps > 500000) return false;
    }
    out = hue;
    return true;
}

std::uint32_t floatBits(float f) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &f, sizeof(bits));
    return bits;
}

// Nine significant digits bring a float back exactly
std::string exactFloatText(float f) {
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%.9g", static_cast<double>(f));
    return buf;
}

}  // namespace

// inf and nan hung the render thread (inf) or were stored (nan): the argument is refused
// and the caller's value is left alone
bool test_OutputColor_HueArgRefusesNonFinite() {
    const float inf = std::numeric_limits<float>::infinity();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const std::string texts[] = {
        "inf", "-inf", "+inf", "infinity", "-infinity", "INF", "nan", "NaN", "-nan",
        oscFloatText(inf), oscFloatText(-inf), oscFloatText(nan), oscFloatText(-nan),
        "1e39",    // finite as a double, beyond a float: std::atof made it inf
        "-1e39",
        "1e999",
    };
    for (const auto& text : texts) {
        float hue = 12.5f;
        TEST_ASSERT_FALSE(parseHueDegrees(text, hue));
        TEST_ASSERT(hue == 12.5f);
    }
    return true;
}

// Text is not an angle: std::atof read it as 0, or took a leading number and dropped the rest
bool test_OutputColor_HueArgRefusesUnparseable() {
    const char* texts[] = {"abc", "", " ", "\t\r\n", "12abc", "1,5", "1 2", "--3", "0x10", "1e", "."};
    for (const char* text : texts) {
        float hue = 12.5f;
        TEST_ASSERT_FALSE(parseHueDegrees(text, hue));
        TEST_ASSERT(hue == 12.5f);
    }
    return true;
}

// A finite value of any size is folded at once; ordinary values come out as before
bool test_OutputColor_HueArgFoldsFinite() {
    float hue = 0.0f;
    TEST_ASSERT(parseHueDegrees("0", hue) && hue == 0.0f);
    TEST_ASSERT(parseHueDegrees("90", hue) && hue == 90.0f);
    TEST_ASSERT(parseHueDegrees("-90.5", hue) && hue == -90.5f);
    TEST_ASSERT(parseHueDegrees("180", hue) && hue == 180.0f);
    TEST_ASSERT(parseHueDegrees("-180", hue) && hue == -180.0f);
    TEST_ASSERT(parseHueDegrees("190", hue) && hue == -170.0f);
    TEST_ASSERT(parseHueDegrees("-190", hue) && hue == 170.0f);
    TEST_ASSERT(parseHueDegrees("360", hue) && hue == 0.0f);
    TEST_ASSERT(parseHueDegrees("540", hue) && hue == 180.0f);
    TEST_ASSERT(parseHueDegrees("-540", hue) && hue == -180.0f);
    TEST_ASSERT(parseHueDegrees("900", hue) && hue == 180.0f);
    // Surrounding whitespace and one leading '+' were read before and still are
    TEST_ASSERT(parseHueDegrees(" 90", hue) && hue == 90.0f);
    TEST_ASSERT(parseHueDegrees("90 \r\n", hue) && hue == 90.0f);
    TEST_ASSERT(parseHueDegrees("+90", hue) && hue == 90.0f);

    // The values that never left the loop: above 2^33 (8.59e9) x - 360 == x for a float
    const char* huge[] = {"8.6e9", "-8.6e9", "1e11", "1e30", "-1e30", "3.4e38", "-3.4e38"};
    for (const char* text : huge) {
        hue = 999.0f;
        TEST_ASSERT(parseHueDegrees(text, hue));
        TEST_ASSERT(std::isfinite(hue) && hue >= -180.0f && hue <= 180.0f);
    }
    // 2^33 is a multiple of 360 plus 152 and exact as a float; the next float up is the first stuck one
    TEST_ASSERT(parseHueDegrees("8589934592", hue) && hue == 152.0f);
    TEST_ASSERT(parseHueDegrees("8589935616", hue) && hue == 96.0f);   // 2^33 + 1024

    // The same numbers as an OSC float argument reaches the handlers ("1e+30", "8.6e+09")
    const float sent[] = {0.0f, 90.0f, -90.5f, 180.0f, -180.0f, 540.0f, 8.6e9f, 1e30f, -1e30f};
    for (float f : sent) {
        hue = 999.0f;
        TEST_ASSERT(parseHueDegrees(oscFloatText(f), hue));
        TEST_ASSERT(std::isfinite(hue) && hue >= -180.0f && hue <= 180.0f);
    }
    TEST_ASSERT(parseHueDegrees(oscFloatText(540.0f), hue) && hue == 180.0f);
    TEST_ASSERT(parseHueDegrees(oscFloatText(-90.5f), hue) && hue == -90.5f);
    return true;
}

// Below 2^27 a float step is at most 8, 360 is a multiple of it and the handlers' loop was
// exact: the fold must give the loop's result bit for bit there
bool test_OutputColor_HueArgMatchesTheOldLoop() {
    std::vector<float> values = {
        0.0f, 1.0f, -1.0f, 179.99998f, 180.0f, 180.00002f, -179.99998f, -180.0f, -180.00002f,
        359.99997f, 360.0f, 360.00003f, -360.0f, 539.99994f, 540.0f, 540.00006f, -540.0f,
        720.0f, 1000.1f, -1000.1f, 123456.79f, -123456.79f, 1e6f, -1e6f,
        134217720.0f, -134217720.0f,   // the last float below 2^27
    };
    std::mt19937 rng(20261116u);
    std::uniform_real_distribution<float> small(-2000.0f, 2000.0f);
    std::uniform_real_distribution<float> medium(-1.0e6f, 1.0e6f);
    std::uniform_real_distribution<float> large(67108864.0f, 134217720.0f);   // 2^26 .. 2^27
    for (int i = 0; i < 4000; ++i) values.push_back(small(rng));
    for (int i = 0; i < 4000; ++i) values.push_back(medium(rng));
    for (int i = 0; i < 24; ++i) {
        const float v = large(rng);
        values.push_back(v);
        values.push_back(-v);
    }

    for (float v : values) {
        float expected = 0.0f;
        TEST_ASSERT(oldHueLoop(v, expected));
        float got = 999.0f;
        TEST_ASSERT(parseHueDegrees(exactFloatText(v), got));
        if (floatBits(got) != floatBits(expected)) {
            std::cerr << "hue " << exactFloatText(v) << ": loop " << exactFloatText(expected)
                      << ", fold " << exactFloatText(got) << std::endl;
        }
        TEST_ASSERT(floatBits(got) == floatBits(expected));
    }
    return true;
}

// The sign of zero is the loop's too: -0 was never touched, and 360 - 360 is +0
bool test_OutputColor_HueArgKeepsTheLoopsZeroSign() {
    float hue = 1.0f;
    TEST_ASSERT(parseHueDegrees("-0", hue) && hue == 0.0f && std::signbit(hue));
    TEST_ASSERT(parseHueDegrees("0", hue) && hue == 0.0f && !std::signbit(hue));
    TEST_ASSERT(parseHueDegrees("360", hue) && hue == 0.0f && !std::signbit(hue));
    TEST_ASSERT(parseHueDegrees("-360", hue) && hue == 0.0f && !std::signbit(hue));
    TEST_ASSERT(parseHueDegrees("-720", hue) && hue == 0.0f && !std::signbit(hue));
    return true;
}

bool test_OutputColor_FromCharsWholeToken() {
    float v = 0.0f;
    TEST_ASSERT(parseFiniteFloat("1.08", v) && v == 1.08f);
    TEST_ASSERT(parseFiniteFloat(" 1.08", v) && v == 1.08f);
    TEST_ASSERT(parseFiniteFloat("1.08 \r", v) && v == 1.08f);
    TEST_ASSERT(parseFiniteFloat("+3", v) && v == 3.0f);
    TEST_ASSERT(parseFiniteFloat("-3", v) && v == -3.0f);
    TEST_ASSERT(parseFiniteFloat("5e-1", v) && v == 0.5f);
    TEST_ASSERT_FALSE(parseFiniteFloat("1.2x", v));
    TEST_ASSERT_FALSE(parseFiniteFloat("1,2", v));
    TEST_ASSERT_FALSE(parseFiniteFloat("1 2", v));
    TEST_ASSERT_FALSE(parseFiniteFloat("++3", v));
    TEST_ASSERT_FALSE(parseFiniteFloat("+-3", v));
    TEST_ASSERT_FALSE(parseFiniteFloat("", v));
    TEST_ASSERT_FALSE(parseFiniteFloat("  ", v));
    TEST_ASSERT_FALSE(parseFiniteFloat("inf", v));
    TEST_ASSERT_FALSE(parseFiniteFloat("-infinity", v));
    TEST_ASSERT_FALSE(parseFiniteFloat("nan", v));
    TEST_ASSERT_FALSE(parseFiniteFloat("1e999", v));
    // Locale-independent: a comma-decimal locale changes nothing
    const char* old = std::setlocale(LC_NUMERIC, nullptr);
    const std::string saved = old ? old : "C";
    if (std::setlocale(LC_NUMERIC, "es_ES.UTF-8") || std::setlocale(LC_NUMERIC, "de_DE.UTF-8")) {
        const bool dot = parseFiniteFloat("1.5", v) && v == 1.5f;
        const bool comma = parseFiniteFloat("1,5", v);
        std::setlocale(LC_NUMERIC, saved.c_str());
        TEST_ASSERT(dot);
        TEST_ASSERT_FALSE(comma);
    }
    return true;
}

// The CPU reference follows the layer shader's maths (display/VideoShaders.h)
bool test_OutputColor_ReferenceMatchesLayerSemantics() {
    float r, g, b;
    {
        OutputColor c; c.contrast = 1.2f;
        r = g = b = 0.25f; c.apply(r, g, b);
        TEST_ASSERT(near(r, 0.2f));
    }
    {
        OutputColor c; c.gamma = 2.0f;  // pow(x, 1/g): g > 1 brightens
        r = g = b = 0.25f; c.apply(r, g, b);
        TEST_ASSERT(near(r, 0.5f));
    }
    {
        OutputColor c; c.saturation = 0.0f;  // grayscale = Rec.601 luma
        r = 1.0f; g = 0.0f; b = 0.0f; c.apply(r, g, b);
        TEST_ASSERT(near(r, 0.299f) && near(g, 0.299f) && near(b, 0.299f));
    }
    {
        OutputColor c; c.brightness = 0.1f;
        r = g = b = 0.5f; c.apply(r, g, b);
        TEST_ASSERT(near(r, 0.6f));
    }
    {
        // hue 180 on pure red: (0.213 - 0.787, 0.213 + 0.213, 0.213 + 0.213) -> clamped
        OutputColor c; c.hue = 180.0f;
        r = 1.0f; g = 0.0f; b = 0.0f; c.apply(r, g, b);
        TEST_ASSERT(near(r, 0.0f) && near(g, 0.426f, 1e-5f) && near(b, 0.426f, 1e-5f));
    }
    {
        // hue 120 on pure red moves it to green (the W3C hueRotate matrix the shader uses)
        OutputColor c; c.hue = 120.0f;
        r = 1.0f; g = 0.0f; b = 0.0f; c.apply(r, g, b);
        const float cs = std::cos(120.0f * 3.14159265359f / 180.0f);
        const float sn = std::sin(120.0f * 3.14159265359f / 180.0f);
        TEST_ASSERT(near(r, 0.0f));
        TEST_ASSERT(near(g, 0.213f - cs * 0.213f + sn * 0.143f, 1e-5f));
        TEST_ASSERT(near(b, 0.0f));
        TEST_ASSERT(g > 0.4f);
    }
    {
        // hue 90 on a gray stays gray: rotation preserves the neutral axis
        OutputColor c; c.hue = 90.0f;
        r = g = b = 0.5f; c.apply(r, g, b);
        TEST_ASSERT(near(r, 0.5f, 1e-3f) && near(g, 0.5f, 1e-3f) && near(b, 0.5f, 1e-3f));
    }
    return true;
}

// Texel centres: the domain's ends land on the first and last texel centres
bool test_OutputColor_LutCoordHalfTexel() {
    for (const int n : {33, 65}) {
        const float dmin[3] = {0.0f, 0.0f, 0.0f};
        const float dmax[3] = {1.0f, 1.0f, 1.0f};
        const LutTransform t = LutTransform::make(n, dmin, dmax);
        TEST_ASSERT(near(t.coord(0, 0.0f), 0.5f / n));
        TEST_ASSERT(near(t.coord(1, 1.0f), 1.0f - 0.5f / n));
        TEST_ASSERT(near(t.coord(2, 0.5f), 0.5f));

        const float wmin[3] = {-0.1f, -0.1f, -0.1f};
        const float wmax[3] = {1.1f, 1.1f, 1.1f};
        const LutTransform w = LutTransform::make(n, wmin, wmax);
        TEST_ASSERT(near(w.coord(0, -0.1f), 0.5f / n));
        TEST_ASSERT(near(w.coord(2, 1.1f), 1.0f - 0.5f / n, 1e-5f));
        TEST_ASSERT(near(w.coord(1, 0.5f), 0.5f));
    }
    return true;
}

// ===== S2: the blit programs' text and the region fields that carry color =====

namespace {

// FNV-1a 64 of a text, to pin it without a second copy of the literal in the test
std::uint64_t fnv1a64(std::string_view text) {
    std::uint64_t h = 0xcbf29ce484222325ull;
    for (const unsigned char c : text) {
        h ^= c;
        h *= 0x100000001b3ull;
    }
    return h;
}

// Program A: pinned from origin/rc_1 e699229 (0.1.2-11), extracted byte for byte
// from the R"(...)" literal of OutputBlitShader.cpp (getFragmentShaderSource).
// Re-pinned DELIBERATELY for the edge-blend fix (the ramp is alpha^(1/gamma), and top/bottom are the edges
// of the picture as seen): the 0.1.2-11 text was FNV 0x0fc4941bb432ca71, 2489 bytes.
constexpr std::uint64_t kFragmentAFnv = 0xec2f29fd49d4c736ull;
constexpr std::size_t kFragmentALength = 2601;
// The shared color text. Re-pinned DELIBERATELY in rev 4 of programme phase 3 (the
// trims as a CPU-composed matrix, applyColorMatrix): the 0.1.2-11 text was FNV
// 0xfb73f10656df2e68, 1912 bytes. A change here changes every layer, the master and
// program B at once, so it must be as deliberate as this one.
constexpr std::uint64_t kColorFunctionsFnv = 0xc6f6a3976618105bull;
constexpr std::size_t kColorFunctionsLength = 315;

} // namespace

// Program A - what every output without color draws with - is pinned: a change to it is
// a change to every output, so it must be as deliberate as the one recorded above
bool test_OutputBlitShader_ProgramATextUnchanged() {
    const std::string_view a(OutputBlitGlsl::fragmentA());
    TEST_ASSERT_EQ(a.size(), kFragmentALength);
    TEST_ASSERT(fnv1a64(a) == kFragmentAFnv);
    return true;
}

// Program B is A plus the shared trims and the LUT stage: the trims are the very
// text the layer shaders use, A's ramp and output survive verbatim, and every new
// uniform is declared exactly once
bool test_OutputBlitShader_ProgramBEmbedsSharedGlsl() {
    const std::string b = OutputBlitGlsl::assembleFragmentB();
    TEST_ASSERT(!b.empty());
    TEST_ASSERT(b.find(kColorCorrectionGlsl) != std::string::npos);
    TEST_ASSERT_EQ(OutputBlitGlsl::countOccurrences(b, kColorCorrectionGlsl), 1u);

    // From the ramp to the end of main(), B is A
    const std::string a(OutputBlitGlsl::fragmentA());
    const std::size_t ramp = a.find(OutputBlitGlsl::kRampMarker);
    TEST_ASSERT(ramp != std::string::npos);
    const std::string rampToEnd = a.substr(ramp);
    TEST_ASSERT(rampToEnd.find("fragColor = vec4(color.rgb * alpha, 1.0);") != std::string::npos);
    TEST_ASSERT(b.size() > rampToEnd.size());
    TEST_ASSERT(b.compare(b.size() - rampToEnd.size(), rampToEnd.size(), rampToEnd) == 0);

    // The part of A before the declarations is B's beginning, A's uniforms included
    const std::size_t decl = a.find(OutputBlitGlsl::kDeclarationAnchor);
    TEST_ASSERT(decl != std::string::npos);
    TEST_ASSERT(b.compare(0, decl, a, 0, decl) == 0);

    for (const char* u : {"uniform int uColorEnabled;", "uniform mat3 uColorMatrix;",
                          "uniform vec3 uColorOffset;", "uniform float uInvGamma;",
                          "uniform int uLutEnabled;", "uniform sampler3D uLutTex;",
                          "uniform vec3 uLutScale;", "uniform vec3 uLutOffset;"}) {
        if (OutputBlitGlsl::countOccurrences(b, u) != 1) {
            std::cerr << "  B does not declare '" << u << "' exactly once\n";
            return false;
        }
    }

    // The stages sit between the canvas sample and the ramp, trims before the LUT
    const std::size_t sample = b.find(OutputBlitGlsl::kSampleAnchor);
    const std::size_t trims = b.find("color.rgb = applyColorMatrix(color.rgb, uColorMatrix, uColorOffset, uInvGamma);");
    const std::size_t lut = b.find("color.rgb = textureLod(uLutTex, color.rgb * uLutScale + uLutOffset, 0.0).rgb;");
    const std::size_t bRamp = b.find(OutputBlitGlsl::kRampMarker);
    TEST_ASSERT(sample != std::string::npos && trims != std::string::npos &&
                lut != std::string::npos && bRamp != std::string::npos);
    TEST_ASSERT(sample < trims && trims < lut && lut < bRamp);

    // A itself is untouched by the assembly and declares none of B's uniforms
    TEST_ASSERT(a.find("uLutTex") == std::string::npos);
    TEST_ASSERT(a.find("uColorEnabled") == std::string::npos);
    return true;
}

// The layer shaders concatenate the pinned shared color text (rev 4), byte for byte
bool test_VideoShaders_ColorFunctionsPinned() {
    TEST_ASSERT_EQ(VideoShaders::COLOR_CORRECTION_FUNCTIONS.size(), kColorFunctionsLength);
    TEST_ASSERT(fnv1a64(VideoShaders::COLOR_CORRECTION_FUNCTIONS) == kColorFunctionsFnv);
    TEST_ASSERT(VideoShaders::COLOR_CORRECTION_FUNCTIONS == std::string(kColorCorrectionGlsl));
    // ...and a layer shader built from it carries it verbatim
    TEST_ASSERT(VideoShaders::FRAGMENT_RGBA.find(kColorCorrectionGlsl) != std::string::npos);
    return true;
}

// ===== Rev 4: the trims as a CPU-composed matrix (ColorMatrix.h) =====

namespace {

struct TrimSet { const char* name; float b, c, s, h, g; };

int to8(float x) { return static_cast<int>(std::lround(std::clamp(x, 0.0f, 1.0f) * 255.0f)); }

} // namespace

// The matrix path equals the plain-arithmetic reference: the linear part within 1e-5,
// and the 8-bit output within one level (a strong gamma amplifies float reordering
// near black, so that is the honest bound there)
bool test_ColorMatrix_MatchesReference() {
    const TrimSet sets[] = {
        {"identity", 0.0f, 1.0f, 1.0f, 0.0f, 1.0f},
        {"K1", 0.02f, 1.08f, 1.05f, -3.0f, 1.05f},
        {"R2", 0.1f, 1.2f, 1.3f, 25.0f, 1.1f},
        {"brightness -1", -1.0f, 1.0f, 1.0f, 0.0f, 1.0f},
        {"brightness +1", 1.0f, 1.0f, 1.0f, 0.0f, 1.0f},
        {"contrast 0", 0.0f, 0.0f, 1.0f, 0.0f, 1.0f},
        {"contrast 2", 0.0f, 2.0f, 1.0f, 0.0f, 1.0f},
        {"saturation 0", 0.0f, 1.0f, 0.0f, 0.0f, 1.0f},
        {"saturation 2", 0.0f, 1.0f, 2.0f, 0.0f, 1.0f},
        {"hue -180", 0.0f, 1.0f, 1.0f, -180.0f, 1.0f},
        {"hue 180", 0.0f, 1.0f, 1.0f, 180.0f, 1.0f},
        {"hue 90", 0.0f, 1.0f, 1.0f, 90.0f, 1.0f},
        {"gamma 0.1", 0.0f, 1.0f, 1.0f, 0.0f, 0.1f},
        {"gamma 3", 0.0f, 1.0f, 1.0f, 0.0f, 3.0f},
        {"strong gamma A", -0.2f, 1.2f, 1.3f, 40.0f, 2.2f},
        {"strong gamma B", 0.1f, 0.8f, 0.5f, -120.0f, 3.0f},
    };
    std::mt19937 rng(20261027);
    std::uniform_real_distribution<float> u(0.0f, 1.0f);
    for (const TrimSet& t : sets) {
        OutputColor ref;
        ref.brightness = t.b; ref.contrast = t.c; ref.saturation = t.s; ref.hue = t.h; ref.gamma = t.g;
        const ColorMatrix cm = composeColorMatrix(ref);
        float maxLinear = 0.0f;
        int maxLevels = 0;
        for (int i = 0; i < 100000; ++i) {
            const float r0 = u(rng), g0 = u(rng), b0 = u(rng);
            // linear part: the reference chain vs M * c + off
            float lr = r0, lg = g0, lb = b0;
            ref.applyLinear(lr, lg, lb);
            const float lin[3] = {lr, lg, lb};
            for (int k = 0; k < 3; ++k) {
                const float viaM = cm.m[0 * 3 + k] * r0 + cm.m[1 * 3 + k] * g0 + cm.m[2 * 3 + k] * b0 + cm.off[k];
                maxLinear = std::max(maxLinear, std::fabs(viaM - lin[k]));
            }
            // full output, 8-bit
            float er = r0, eg = g0, eb = b0;
            ref.apply(er, eg, eb);
            float mr = r0, mg = g0, mb = b0;
            applyColorMatrixCpu(cm, mr, mg, mb);
            maxLevels = std::max({maxLevels, std::abs(to8(mr) - to8(er)), std::abs(to8(mg) - to8(eg)),
                                  std::abs(to8(mb) - to8(eb))});
        }
        std::cout << "  " << t.name << ": linear max " << maxLinear << ", 8-bit max " << maxLevels << " level(s)\n";
        if (maxLinear > 1e-5f || maxLevels > 1) {
            std::cerr << "  " << t.name << " out of bounds\n";
            return false;
        }
    }
    return true;
}

// Expectations computed by hand, not through applyLinearTrims, so a bug in the line the
// reference and the matrix share cannot hide
bool test_ColorMatrix_KnownValues() {
    auto run = [](float b, float c, float s, float h, float g, float r, float gg, float bb, float out[3]) {
        const ColorMatrix cm = composeColorMatrix(b, c, s, h, g);
        applyColorMatrixCpu(cm, r, gg, bb);
        out[0] = r; out[1] = gg; out[2] = bb;
    };
    float o[3];
    run(0.0f, 1.2f, 1.0f, 0.0f, 1.0f, 0.25f, 0.25f, 0.25f, o);   // (0.25 - 0.5) * 1.2 + 0.5
    TEST_ASSERT(near(o[0], 0.2f) && near(o[1], 0.2f) && near(o[2], 0.2f));
    run(0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, o);      // grayscale = Rec.601 luma
    TEST_ASSERT(near(o[0], 0.299f) && near(o[1], 0.299f) && near(o[2], 0.299f));
    run(0.0f, 1.0f, 1.0f, 180.0f, 1.0f, 1.0f, 0.0f, 0.0f, o);    // first column of the hue mat3, cos -1, sin 0
    TEST_ASSERT(near(o[0], 0.0f) && near(o[1], 0.426f, 1e-5f) && near(o[2], 0.426f, 1e-5f));
    run(0.1f, 2.0f, 1.0f, 0.0f, 1.0f, 0.5f, 0.5f, 0.5f, o);      // (0.5 + 0.1 - 0.5) * 2 + 0.5
    TEST_ASSERT(near(o[0], 0.7f) && near(o[1], 0.7f) && near(o[2], 0.7f));
    run(0.0f, 1.0f, 1.0f, 0.0f, 2.0f, 0.25f, 0.25f, 0.25f, o);   // pow(0.25, 1/2)
    TEST_ASSERT(near(o[0], 0.5f) && near(o[1], 0.5f) && near(o[2], 0.5f));
    return true;
}

// The defaults compose to the identity (within 1e-7: no bit-exactness claim, so an FMA
// contraction cannot fail it) and to an inverse gamma of exactly 1, so the shader skips pow
bool test_ColorMatrix_IdentityIsIdentity() {
    const ColorMatrix cm = composeColorMatrix(OutputColor{});
    for (int j = 0; j < 3; ++j) {
        for (int i = 0; i < 3; ++i) {
            TEST_ASSERT(near(cm.m[j * 3 + i], i == j ? 1.0f : 0.0f, 1e-7f));
        }
        TEST_ASSERT(near(cm.off[j], 0.0f, 1e-7f));
    }
    TEST_ASSERT(cm.invGamma == 1.0f);
    return true;
}

// Hue 0 is skipped, as the shader skipped it: brightness and contrast alone give no
// cross-talk between channels
bool test_ColorMatrix_HueZeroSkipsRotation() {
    const ColorMatrix cm = composeColorMatrix(0.1f, 1.2f, 1.0f, 0.0f, 1.0f);
    for (int j = 0; j < 3; ++j) {
        for (int i = 0; i < 3; ++i) {
            if (i != j) {
                TEST_ASSERT(cm.m[j * 3 + i] == 0.0f);
            }
        }
        TEST_ASSERT(near(cm.m[j * 3 + j], 1.2f, 1e-6f));
        TEST_ASSERT(near(cm.off[j], (0.1f - 0.5f) * 1.2f + 0.5f, 1e-6f));
    }
    return true;
}

// Column-major, as glUniformMatrix3fv(..., GL_FALSE) expects. With saturation 0 every
// output channel is the luma, so column j holds luma weight j three times; a transposed
// layout would hold (0.299, 0.587, 0.114) in each column instead
bool test_ColorMatrix_ColumnMajor() {
    const ColorMatrix cm = composeColorMatrix(0.0f, 1.0f, 0.0f, 0.0f, 1.0f);
    const float w[3] = {0.299f, 0.587f, 0.114f};
    for (int j = 0; j < 3; ++j) {
        for (int i = 0; i < 3; ++i) {
            TEST_ASSERT(near(cm.m[j * 3 + i], w[j], 1e-6f));
        }
    }
    return true;
}

// GLSL's mat3 * vec3 is the column-major product the C++ side composes; c * m would
// transpose it silently
bool test_ColorGlsl_MultiplyOrder() {
    const std::string text(kColorCorrectionGlsl);
    TEST_ASSERT(text.find("vec3 result = m * c + off;") != std::string::npos);
    TEST_ASSERT(text.find("c * m") == std::string::npos);
    TEST_ASSERT(text.find("if (invGamma != 1.0)") != std::string::npos);
    return true;
}

// Every shader that uses the trims declares each uniform the C++ side looks up, by the
// shared name constant, exactly once (a lookup that misses is a silent -1)
bool test_ColorGlsl_UniformNamesDeclared() {
    const std::string decls[] = {
        std::string("uniform mat3 ") + kUniformColorMatrix + ";",
        std::string("uniform vec3 ") + kUniformColorOffset + ";",
        std::string("uniform float ") + kUniformInvGamma + ";",
    };
    const std::string b = OutputBlitGlsl::assembleFragmentB();
    const std::string* shaders[] = {&b, &VideoShaders::FRAGMENT_RGBA, &VideoShaders::FRAGMENT_RGBA_HQ,
                                    &VideoShaders::FRAGMENT_NV12, &VideoShaders::FRAGMENT_YUV420P,
                                    &VideoShaders::MASTER_FRAGMENT_SHADER};
    for (const std::string* s : shaders) {
        for (const std::string& d : decls) {
            if (OutputBlitGlsl::countOccurrences(*s, d) != 1) {
                std::cerr << "  a shader does not declare '" << d << "' exactly once\n";
                return false;
            }
        }
    }
    return true;
}

// The four layer fragments and the master use the matrix and nothing of the old path
bool test_VideoShaders_ColorFragmentsUseMatrix() {
    const std::string* fragments[] = {&VideoShaders::FRAGMENT_RGBA, &VideoShaders::FRAGMENT_RGBA_HQ,
                                      &VideoShaders::FRAGMENT_NV12, &VideoShaders::FRAGMENT_YUV420P,
                                      &VideoShaders::MASTER_FRAGMENT_SHADER};
    for (const std::string* f : fragments) {
        TEST_ASSERT_EQ(OutputBlitGlsl::countOccurrences(*f, kColorCorrectionGlsl), 1u);
        TEST_ASSERT(f->find("rgb = applyColorMatrix(rgb, uColorMatrix, uColorOffset, uInvGamma);") != std::string::npos);
        TEST_ASSERT(f->find("uniform bool uColorCorrectionEnabled;") != std::string::npos);
        for (const char* gone : {"uBrightness", "uContrast", "uSaturation", "uHue", "uGamma", "applyColorCorrection"}) {
            if (f->find(gone) != std::string::npos) {
                std::cerr << "  a fragment still contains '" << gone << "'\n";
                return false;
            }
        }
    }
    return true;
}

// Every rebuild copies the owner's regions wholesale (single owner, plan 2.5), so a
// plain copy must carry the color, the LUT (shared, not duplicated) and the draw state
bool test_OutputRegion_CopyCarriesLut() {
    OutputRegion owner = OutputRegion::createDefault("HDMI-A-2", 1920, 1080);
    TEST_ASSERT(!owner.hasColor());
    TEST_ASSERT(owner.colorDraw != nullptr);

    owner.color.contrast = 1.2f;
    owner.color.lutPath = "/etc/cuems/luts/p2.cube";
    owner.color.lutStatus = LutStatus::Ok;
    // A non-null LUT handle without a GL texture: only pointer identity is checked
    // here and the pointee is never dereferenced (OutputLutTexture needs a context).
    auto anchor = std::make_shared<int>(0);
    owner.lut = std::shared_ptr<OutputLutTexture>(anchor, reinterpret_cast<OutputLutTexture*>(anchor.get()));
    TEST_ASSERT(owner.hasColor());

    OutputRegion copy = owner;
    TEST_ASSERT(near(copy.color.contrast, 1.2f));
    TEST_ASSERT(copy.color.lutPath == owner.color.lutPath);
    TEST_ASSERT(copy.color.lutStatus == LutStatus::Ok);
    TEST_ASSERT(copy.lut == owner.lut);
    TEST_ASSERT(copy.colorDraw == owner.colorDraw);
    TEST_ASSERT(copy.hasColor());

    // A flag set through the renderer's copy is visible through the owner's
    copy.colorDraw->checked = true;
    copy.colorDraw->failed = true;
    TEST_ASSERT(owner.colorDraw->checked && owner.colorDraw->failed);

    // Same through assignment and a vector copy (the renderer's configureOutputs path)
    std::vector<OutputRegion> regions{owner};
    std::vector<OutputRegion> rendererCopy;
    rendererCopy = regions;
    TEST_ASSERT(rendererCopy[0].lut == owner.lut);
    TEST_ASSERT(rendererCopy[0].colorDraw == owner.colorDraw);

    // LUT only (no trims) still counts as color; neither counts as none
    OutputRegion lutOnly = OutputRegion::createDefault("HDMI-A-1", 1920, 1080);
    lutOnly.lut = owner.lut;
    TEST_ASSERT(lutOnly.hasColor());
    lutOnly.lut.reset();
    TEST_ASSERT(!lutOnly.hasColor());
    return true;
}
