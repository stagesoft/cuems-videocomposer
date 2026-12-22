/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/*
 * Harness of the extended unit tests (cuems_videocomposer_unit). One file per topic, self-registering, so that no
 * shared list has to be edited. Assertions are the TEST_ASSERT* macros of ../TestFramework.h: they return false.
 *
 *   UNIT_TEST(router_visible_shows_the_layer) { ...; TEST_ASSERT(...); return true; }
 *   UNIT_XFAIL(config_negative_size_is_rejected, "parser accepts it") { ... }   // a defect found; keep the assertion
 *   UNIT_SKIP("no EGL device");                                                 // inside a test
 *
 * Tests share one process and run in no guaranteed order: each must set up and leave its own state.
 * A crash loses the coverage of the whole run, so a test that would crash is not allowed in.
 */
#ifndef VIDEOCOMPOSER_UNITTEST_H
#define VIDEOCOMPOSER_UNITTEST_H

#include "../TestFramework.h"

#include <string>
#include <vector>

namespace videocomposer {
namespace unit {

struct Case {
    const char* name;
    bool (*run)();
    const char* expectedFailure;  // nullptr: must pass
};

inline std::vector<Case>& cases() {
    static std::vector<Case> all;
    return all;
}

struct Registrar {
    Registrar(const char* name, bool (*run)(), const char* expectedFailure) {
        cases().push_back({name, run, expectedFailure});
    }
};

struct Skip {
    std::string reason;
};

}  // namespace unit
}  // namespace videocomposer

#define UNIT_CASE_(name, why)                                                            \
    static bool name();                                                                  \
    static const videocomposer::unit::Registrar registrar_##name(#name, name, why);      \
    static bool name()
#define UNIT_TEST(name) UNIT_CASE_(name, nullptr)
#define UNIT_XFAIL(name, why) UNIT_CASE_(name, why)
#define UNIT_SKIP(why) throw videocomposer::unit::Skip{why}

#endif  // VIDEOCOMPOSER_UNITTEST_H
