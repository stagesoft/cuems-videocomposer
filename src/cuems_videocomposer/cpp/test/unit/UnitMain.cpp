/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// Runs the extended unit tests.  Usage: cuems_videocomposer_unit [name-substring ...]
// VC_UNIT_NO_SKIP=1 makes a skipped test a failure, so that a coverage figure cannot silently lose a group.
#include "UnitTest.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

int main(int argc, char** argv) {
    using namespace videocomposer::unit;
    // Mesa's software renderer (llvmpipe 22.3) with several threads sometimes loses the first draw after a clear:
    // a capture test failed about 1 run in 8. One thread is deterministic. Set LP_NUM_THREADS to override.
    setenv("LP_NUM_THREADS", "0", 0);
    const bool noSkip = std::getenv("VC_UNIT_NO_SKIP") != nullptr;
    std::vector<Case> all = cases();
    std::sort(all.begin(), all.end(), [](const Case& a, const Case& b) { return std::strcmp(a.name, b.name) < 0; });

    int passed = 0, failed = 0, expected = 0, skipped = 0;
    for (const Case& test : all) {
        bool selected = argc < 2;
        for (int i = 1; i < argc; ++i) selected = selected || std::strstr(test.name, argv[i]) != nullptr;
        if (!selected) continue;

        std::printf("Test: %s ... ", test.name);
        std::fflush(stdout);
        bool ok = false;
        try {
            ok = test.run();
        } catch (const Skip& skip) {
            std::printf("SKIPPED (%s)\n", skip.reason.c_str());
            ++skipped;
            continue;
        } catch (const std::exception& e) {
            std::printf("(exception: %s) ", e.what());
        }
        if (test.expectedFailure) {
            std::printf(ok ? "UNEXPECTED PASS (%s)\n" : "EXPECTED FAILURE (%s)\n", test.expectedFailure);
            ok ? ++failed : ++expected;
        } else {
            std::printf(ok ? "PASSED\n" : "FAILED\n");
            ok ? ++passed : ++failed;
        }
    }
    std::printf("\nResults: %d passed, %d failed, %d expected failures, %d skipped\n", passed, failed, expected,
                skipped);
    return failed > 0 || (noSkip && skipped > 0) ? 1 : 0;
}
