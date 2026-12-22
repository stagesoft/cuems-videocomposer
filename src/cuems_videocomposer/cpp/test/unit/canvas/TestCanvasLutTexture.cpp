/*
 * SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
// OutputLutTexture: the 3D texture of one output's LUT, its state-safe upload and deferred deletion
// (display/OutputLutTexture.h).
#include "canvas_support.h"

using namespace videocomposer;
using namespace canvastest;

namespace {

std::shared_ptr<OutputLutTexture> upload(const CubeLut& lut) {
    std::string error;
    return OutputLutTexture::create(lut, error);
}

GLint level(GLenum what) {
    GLint v = 0;
    glGetTexLevelParameteriv(GL_TEXTURE_3D, 0, what, &v);
    return v;
}

GLint parameter(GLenum what) {
    GLint v = 0;
    glGetTexParameteriv(GL_TEXTURE_3D, what, &v);
    return v;
}

}  // namespace

UNIT_TEST(canvas_lut_texture_holds_the_table_red_fastest) {
    CANVAS_REQUIRE_GL();
    const CubeLut lut = makeLut(3, [](float r, float g, float b, float* o) {
        o[0] = r * 0.25f;
        o[1] = g * 0.5f;
        o[2] = b;
    });
    std::string error;
    const auto texture = OutputLutTexture::create(lut, error);
    TEST_ASSERT(texture != nullptr);
    TEST_ASSERT(error.empty());
    TEST_ASSERT_EQ(texture->size(), 3);
    glBindTexture(GL_TEXTURE_3D, texture->texture());
    TEST_ASSERT_EQ(level(GL_TEXTURE_WIDTH), 3);
    TEST_ASSERT_EQ(level(GL_TEXTURE_HEIGHT), 3);
    TEST_ASSERT_EQ(level(GL_TEXTURE_DEPTH), 3);
    TEST_ASSERT_EQ(level(GL_TEXTURE_INTERNAL_FORMAT), GL_RGBA16F);
    TEST_ASSERT_EQ(parameter(GL_TEXTURE_MIN_FILTER), GL_LINEAR);
    TEST_ASSERT_EQ(parameter(GL_TEXTURE_MAG_FILTER), GL_LINEAR);
    TEST_ASSERT_EQ(parameter(GL_TEXTURE_WRAP_S), GL_CLAMP_TO_EDGE);
    TEST_ASSERT_EQ(parameter(GL_TEXTURE_WRAP_T), GL_CLAMP_TO_EDGE);
    TEST_ASSERT_EQ(parameter(GL_TEXTURE_WRAP_R), GL_CLAMP_TO_EDGE);
    std::vector<float> texels(27 * 3);
    glGetTexImage(GL_TEXTURE_3D, 0, GL_RGB, GL_FLOAT, texels.data());
    glBindTexture(GL_TEXTURE_3D, 0);
    for (size_t i = 0; i < texels.size(); ++i) {
        TEST_ASSERT(std::fabs(texels[i] - lut.rgb[i]) < 0.001f);
    }
    return true;
}

UNIT_TEST(canvas_lut_texture_reports_domain_and_texel_centre_transform) {
    CANVAS_REQUIRE_GL();
    CubeLut lut = identityLut(5);
    lut.domainMin[0] = -1.0f;
    lut.domainMax[0] = 3.0f;
    lut.domainMin[1] = 0.25f;
    lut.domainMax[1] = 0.75f;
    const auto texture = upload(lut);
    TEST_ASSERT(texture != nullptr);
    for (int c = 0; c < 3; ++c) {
        TEST_ASSERT_EQ(texture->domainMin()[c], lut.domainMin[c]);
        TEST_ASSERT_EQ(texture->domainMax()[c], lut.domainMax[c]);
        // the ends of the domain must land on the centres of the first and last of the 5 texels
        TEST_ASSERT(std::fabs(texture->transform().coord(c, lut.domainMin[c]) - 0.5f / 5) < 1e-6f);
        TEST_ASSERT(std::fabs(texture->transform().coord(c, lut.domainMax[c]) - 4.5f / 5) < 1e-6f);
    }
    return true;
}

UNIT_TEST(canvas_lut_texture_refuses_malformed_tables) {
    CANVAS_REQUIRE_GL();
    CubeLut tooSmall;
    tooSmall.size = 1;
    tooSmall.rgb.assign(3, 0.0f);
    CubeLut tooBig;
    tooBig.size = CubeLut::kMaxSize + 1;
    tooBig.rgb.assign(tooBig.entryCount() * 3, 0.0f);
    CubeLut shortData = identityLut(3);
    shortData.rgb.pop_back();
    CubeLut longData = identityLut(3);
    longData.rgb.push_back(0.0f);
    CubeLut empty;
    for (const CubeLut* lut : {&tooSmall, &tooBig, &shortData, &longData, &empty}) {
        std::string error;
        TEST_ASSERT(OutputLutTexture::create(*lut, error) == nullptr);
        TEST_ASSERT(!error.empty());
    }
    TEST_ASSERT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
    return true;
}

UNIT_TEST(canvas_lut_texture_upload_restores_the_callers_state) {
    CANVAS_REQUIRE_GL();
    GLuint mine = 0, unpack = 0;
    glGenTextures(1, &mine);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_3D, mine);
    glActiveTexture(GL_TEXTURE5);
    glGenBuffers(1, &unpack);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, unpack);
    glBufferData(GL_PIXEL_UNPACK_BUFFER, 16, nullptr, GL_STREAM_DRAW);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 8);

    const CubeLut lut = invertLut(4);
    const auto texture = upload(lut);

    GLint active = 0, buffer = 0, alignment = 0, unit2 = 0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &buffer);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &alignment);
    glActiveTexture(GL_TEXTURE2);
    glGetIntegerv(GL_TEXTURE_BINDING_3D, &unit2);
    glBindTexture(GL_TEXTURE_3D, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glDeleteBuffers(1, &unpack);
    glDeleteTextures(1, &mine);

    TEST_ASSERT(texture != nullptr);
    TEST_ASSERT_EQ(active, GL_TEXTURE5);
    TEST_ASSERT_EQ(buffer, static_cast<GLint>(unpack));
    TEST_ASSERT_EQ(alignment, 8);
    TEST_ASSERT_EQ(unit2, static_cast<GLint>(mine));
    // and the upload came from the table, not from the caller's unpack buffer
    std::vector<float> texels(64 * 3);
    glBindTexture(GL_TEXTURE_3D, texture->texture());
    glGetTexImage(GL_TEXTURE_3D, 0, GL_RGB, GL_FLOAT, texels.data());
    glBindTexture(GL_TEXTURE_3D, 0);
    TEST_ASSERT(std::fabs(texels[0] - 1.0f) < 0.001f);
    TEST_ASSERT(std::fabs(texels[texels.size() - 1]) < 0.001f);
    return true;
}

UNIT_TEST(canvas_lut_texture_is_deleted_by_the_drain_not_the_destructor) {
    CANVAS_REQUIRE_GL();
    OutputLutTexture::drainDeferred(true);
    auto texture = upload(identityLut(2));
    TEST_ASSERT(texture != nullptr);
    const GLuint name = texture->texture();
    auto copy = texture;
    texture.reset();
    OutputLutTexture::drainDeferred(true);
    TEST_ASSERT(glIsTexture(name));  // another holder is left
    copy.reset();
    TEST_ASSERT(glIsTexture(name));  // the destructor makes no GL call
    OutputLutTexture::drainDeferred(true);
    TEST_ASSERT(!glIsTexture(name));
    return true;
}

UNIT_TEST(canvas_lut_drain_without_a_context_only_forgets_the_names) {
    CANVAS_REQUIRE_GL();
    OutputLutTexture::drainDeferred(true);
    auto texture = upload(identityLut(2));
    TEST_ASSERT(texture != nullptr);
    GLuint name = texture->texture();
    texture.reset();
    OutputLutTexture::drainDeferred(false);
    OutputLutTexture::drainDeferred(true);  // nothing left to delete
    TEST_ASSERT(glIsTexture(name));
    glDeleteTextures(1, &name);
    return true;
}

UNIT_TEST(canvas_lut_names_of_an_ended_context_are_never_deleted_later) {
    CANVAS_REQUIRE_GL();
    OutputLutTexture::drainDeferred(true);
    auto old = upload(identityLut(2));
    TEST_ASSERT(old != nullptr);
    GLuint name = old->texture();
    OutputLutTexture::endContext();
    OutputLutTexture::drainDeferred(false);
    old.reset();  // destroyed after its context "ended"
    OutputLutTexture::drainDeferred(true);
    TEST_ASSERT(glIsTexture(name));  // a later drain must not take a name it does not own
    glDeleteTextures(1, &name);

    auto fresh = upload(identityLut(2));  // the next context's textures are managed again
    TEST_ASSERT(fresh != nullptr);
    const GLuint freshName = fresh->texture();
    fresh.reset();
    OutputLutTexture::drainDeferred(true);
    TEST_ASSERT(!glIsTexture(freshName));
    return true;
}

UNIT_TEST(canvas_lut_placeholder_is_one_black_texel_per_context) {
    CANVAS_REQUIRE_GL();
    const GLuint first = OutputLutTexture::placeholderTexture();
    TEST_ASSERT(first != 0u);
    TEST_ASSERT_EQ(OutputLutTexture::placeholderTexture(), first);
    glBindTexture(GL_TEXTURE_3D, first);
    TEST_ASSERT_EQ(level(GL_TEXTURE_WIDTH), 1);
    TEST_ASSERT_EQ(level(GL_TEXTURE_HEIGHT), 1);
    TEST_ASSERT_EQ(level(GL_TEXTURE_DEPTH), 1);
    float texel[3] = {9, 9, 9};
    glGetTexImage(GL_TEXTURE_3D, 0, GL_RGB, GL_FLOAT, texel);
    glBindTexture(GL_TEXTURE_3D, 0);
    TEST_ASSERT_EQ(texel[0] + texel[1] + texel[2], 0.0f);

    OutputLutTexture::endContext();
    const GLuint second = OutputLutTexture::placeholderTexture();
    TEST_ASSERT(second != 0u);
    TEST_ASSERT(second != first);  // the old one is queued, not reused
    OutputLutTexture::drainDeferred(true);
    TEST_ASSERT(!glIsTexture(first));
    TEST_ASSERT(glIsTexture(second));
    return true;
}
