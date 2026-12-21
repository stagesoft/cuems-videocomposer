/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// ShaderProgram: building from source, the values its uniform setters leave in the program, and its errors.
#include "RenderFixture.h"

#include "../../../display/ShaderProgram.h"

#include <iostream>
#include <sstream>

using namespace videocomposer;
using namespace videocomposer::unit;
using namespace videocomposer::unit::render;

namespace {

const char* kVertex = R"(#version 330 core
layout(location = 0) in vec2 aPos;
uniform mat4 uMVP;
void main() { gl_Position = uMVP * vec4(aPos, 0.0, 1.0); }
)";

const char* kFragment = R"(#version 330 core
uniform int uInt;
uniform float uFloat;
uniform vec2 uVec2;
uniform vec3 uVec3;
uniform vec4 uVec4;
uniform mat3 uMat3;
out vec4 colour;
void main() {
    colour = vec4(uMat3 * uVec3, uFloat) + uVec4 + vec4(uVec2, float(uInt), 0.0);
}
)";

std::vector<float> read(const ShaderProgram& program, const char* name, int count) {
    std::vector<float> values(16, -1.0f);
    glGetUniformfv(program.getProgramId(), glGetUniformLocation(program.getProgramId(), name), values.data());
    values.resize(count);
    return values;
}

GLuint current() {
    GLint id = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &id);
    return static_cast<GLuint>(id);
}

// What a failed build writes to stderr.
std::string errorsOf(ShaderProgram& program, const std::string& vertex, const std::string& fragment, bool& built) {
    std::ostringstream log;
    std::streambuf* err = std::cerr.rdbuf(log.rdbuf());
    built = program.createFromSource(vertex, fragment);
    std::cerr.rdbuf(err);
    return log.str();
}

}  // namespace

UNIT_TEST(render_shader_builds_and_can_be_bound) {
    RENDER_REQUIRE_GL();
    drainGlErrors();
    ShaderProgram program;
    TEST_ASSERT(!program.isValid());
    program.use();  // nothing to bind
    TEST_ASSERT(current() == 0);
    TEST_ASSERT(program.createFromSource(kVertex, kFragment));
    TEST_ASSERT(program.isValid() && glIsProgram(program.getProgramId()));
    program.use();
    TEST_ASSERT(current() == program.getProgramId());
    program.unbind();
    TEST_ASSERT(current() == 0);
    TEST_ASSERT(program.getAttribLocation("aPos") == 0);
    TEST_ASSERT(program.getAttribLocation("aMissing") == -1);
    TEST_ASSERT(glGetError() == GL_NO_ERROR);
    return true;
}

UNIT_TEST(render_shader_uniform_setters_store_the_values) {
    RENDER_REQUIRE_GL();
    drainGlErrors();
    ShaderProgram program;
    TEST_ASSERT(program.createFromSource(kVertex, kFragment));
    program.use();
    float m3[9], m4[16];
    for (int i = 0; i < 9; ++i) m3[i] = static_cast<float>(i + 1);
    for (int i = 0; i < 16; ++i) m4[i] = static_cast<float>(i + 20);
    program.setUniform("uInt", 7);
    program.setUniform("uFloat", 0.25f);
    program.setUniform("uVec2", 1.0f, 2.0f);
    program.setUniform("uVec3", 3.0f, 4.0f, 5.0f);
    program.setUniform("uVec4", 6.0f, 7.0f, 8.0f, 9.0f);
    program.setUniformMatrix3fv("uMat3", m3);
    program.setUniformMatrix4fv("uMVP", m4);
    GLint value = 0;
    glGetUniformiv(program.getProgramId(), program.getUniformLocation("uInt"), &value);
    TEST_ASSERT(value == 7);
    TEST_ASSERT(read(program, "uFloat", 1) == std::vector<float>({0.25f}));
    TEST_ASSERT(read(program, "uVec2", 2) == std::vector<float>({1, 2}));
    TEST_ASSERT(read(program, "uVec3", 3) == std::vector<float>({3, 4, 5}));
    TEST_ASSERT(read(program, "uVec4", 4) == std::vector<float>({6, 7, 8, 9}));
    TEST_ASSERT(read(program, "uMat3", 9) == std::vector<float>(m3, m3 + 9));
    TEST_ASSERT(read(program, "uMVP", 16) == std::vector<float>(m4, m4 + 16));
    TEST_ASSERT(glGetError() == GL_NO_ERROR);
    program.unbind();
    return true;
}

UNIT_TEST(render_shader_unknown_uniform_is_reported_once_and_ignored) {
    RENDER_REQUIRE_GL();
    drainGlErrors();
    ShaderProgram program;
    TEST_ASSERT(program.createFromSource(kVertex, kFragment));
    program.use();
    float m[16] = {};
    std::ostringstream log;
    std::streambuf* err = std::cerr.rdbuf(log.rdbuf());
    const GLint location = program.getUniformLocation("uMissing");
    program.setUniform("uMissing", 1);
    program.setUniform("uMissing", 1.0f);
    program.setUniform("uMissing", 1.0f, 2.0f);
    program.setUniform("uMissing", 1.0f, 2.0f, 3.0f);
    program.setUniform("uMissing", 1.0f, 2.0f, 3.0f, 4.0f);
    program.setUniformMatrix3fv("uMissing", m);
    program.setUniformMatrix4fv("uMissing", m);
    std::cerr.rdbuf(err);
    const std::string text = log.str();
    TEST_ASSERT(location == -1);
    TEST_ASSERT(glGetError() == GL_NO_ERROR);
    if (logCanBeCaptured()) {
        TEST_ASSERT(text.find("uMissing") != std::string::npos);
        TEST_ASSERT(text.find("uMissing") == text.rfind("uMissing"));
    }
    program.unbind();
    return true;
}

UNIT_TEST(render_shader_compile_and_link_errors_are_refused_and_logged) {
    RENDER_REQUIRE_GL();
    drainGlErrors();
    bool built = true;
    ShaderProgram program;
    std::string log = errorsOf(program, "#version 330 core\nvoid main() { nonsense }", kFragment, built);
    TEST_ASSERT(!built && !program.isValid());
    TEST_ASSERT(!logCanBeCaptured() || log.find("vertex") != std::string::npos);
    log = errorsOf(program, kVertex, "#version 330 core\nvoid main() { nonsense }", built);
    TEST_ASSERT(!built && !program.isValid());
    TEST_ASSERT(!logCanBeCaptured() || log.find("fragment") != std::string::npos);
    // each stage compiles, but they disagree on the type of what passes between them
    log = errorsOf(program,
                   "#version 330 core\nout float vValue;\nvoid main() { vValue = 1.0; gl_Position = vec4(0); }",
                   "#version 330 core\nin vec2 vValue;\nout vec4 c;\nvoid main() { c = vec4(vValue, 0, 1); }", built);
    TEST_ASSERT(!built && !program.isValid());
    TEST_ASSERT(!logCanBeCaptured() || log.find("link") != std::string::npos);
    drainGlErrors();
    return true;
}

UNIT_TEST(render_shader_rebuilding_replaces_the_program_and_its_locations) {
    RENDER_REQUIRE_GL();
    drainGlErrors();
    ShaderProgram program;
    TEST_ASSERT(program.createFromSource(kVertex, kFragment));
    const GLuint first = program.getProgramId();
    TEST_ASSERT(program.getUniformLocation("uFloat") >= 0);
    TEST_ASSERT(program.createFromSource(
        kVertex, "#version 330 core\nuniform float uOther;\nout vec4 c;\nvoid main() { c = vec4(uOther); }"));
    TEST_ASSERT(!glIsProgram(first));
    std::ostringstream log;
    std::streambuf* err = std::cerr.rdbuf(log.rdbuf());
    const GLint stale = program.getUniformLocation("uFloat");
    std::cerr.rdbuf(err);
    TEST_ASSERT(stale == -1);
    program.use();
    program.setUniform("uOther", 0.5f);
    TEST_ASSERT(read(program, "uOther", 1) == std::vector<float>({0.5f}));
    program.unbind();
    TEST_ASSERT(glGetError() == GL_NO_ERROR);
    return true;
}

UNIT_TEST(render_shader_destruction_deletes_the_program) {
    RENDER_REQUIRE_GL();
    GLuint id = 0;
    {
        ShaderProgram program;
        TEST_ASSERT(program.createFromSource(kVertex, kFragment));
        id = program.getProgramId();
        TEST_ASSERT(glIsProgram(id));
    }
    TEST_ASSERT(!glIsProgram(id));
    return true;
}
