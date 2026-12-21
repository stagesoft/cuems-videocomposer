/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// Worked example, and proof that the offscreen context draws what the tests think it draws.
#include "../UnitTest.h"
#include "GLTestContext.h"

using namespace videocomposer::unit;

UNIT_TEST(harness_offscreen_clear_reads_back) {
    if (!GLTestContext::get()) UNIT_SKIP("no offscreen OpenGL");
    Target target(16, 8);
    TEST_ASSERT(target.ok());
    target.clear(1.0f, 0.5f, 0.0f, 1.0f);
    TEST_ASSERT(nearRgb(target.pixel(3, 4), 255, 128, 0));

    // bottom-left quarter only, to pin the direction of y
    glEnable(GL_SCISSOR_TEST);
    glScissor(0, 0, 8, 4);
    target.clear(0.0f, 0.0f, 1.0f, 1.0f);
    glDisable(GL_SCISSOR_TEST);
    TEST_ASSERT(nearRgb(target.pixel(1, 1), 0, 0, 255));
    TEST_ASSERT(nearRgb(target.pixel(1, 6), 255, 128, 0));
    return true;
}
