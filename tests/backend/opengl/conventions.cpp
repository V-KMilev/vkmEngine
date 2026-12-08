// The backend's conventions: the one depth remap, and how far a mip chain halves.

#include <cstdint>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "convention/gl_depth.h"
#include "convention/gl_mip_levels.h"
#include "pass/post/gl_bloom_pass.h"

#include "harness/check.h"

using namespace Vkm::Engine;

namespace {

float depthAhead(const glm::mat4& projection, float distance) {
    const glm::vec4 clip = projection * glm::vec4(0.0f, 0.0f, -distance, 1.0f);
    return clip.z / clip.w;
}

} // namespace

TEST("the eye's depth is 1 at its near plane and 0 at its far, a shadow map's 0 and 1, by the one remap") {
    const glm::mat4 eye = glm::perspective(glm::radians(60.0f), 16.0f / 9.0f, 0.05f, 4000.0f);
    CHECK_NEAR(depthAhead(GLDepth::eyeProjection(eye), 0.05f), GLDepth::EYE_NEAR, 1e-6f);
    CHECK_NEAR(depthAhead(GLDepth::eyeProjection(eye), 4000.0f), GLDepth::EYE_CLEAR, 1e-6f);

    const glm::mat4 sun = glm::ortho(-10.0f, 10.0f, -10.0f, 10.0f, 0.5f, 300.0f);
    CHECK_NEAR(depthAhead(GLDepth::shadowProjection(sun), 0.5f), 0.0f, 1e-6f);
    CHECK_NEAR(depthAhead(GLDepth::shadowProjection(sun), 300.0f), GLDepth::SHADOW_CLEAR, 1e-6f);

    // Clip z alone is remapped, from w and z by the shares given.
    const glm::mat4 remapped = GLDepth::remapClipZ(eye, 0.25, 0.75);
    for (int column = 0; column < 4; ++column) {
        CHECK_NEAR(remapped[column][2], 0.25f * eye[column][3] + 0.75f * eye[column][2], 1e-6f);
        for (const int row : {0, 1, 3}) CHECK(remapped[column][row] == eye[column][row]);
    }
}

TEST("a mip chain halves while its shorter edge is the texels asked or more, so bloom's last level is one share of any screen") {
    struct Case {
        uint32_t width;
        uint32_t height;
        uint32_t shortest;
        uint32_t levels;
    };
    const Case cases[] = {
        {1920, 1080, 2, 10},   // 1080 halved 9 times is 2
        {1080, 1920, 2, 10},   // either edge may be the shorter
        {1920, 1080, 270, 3},  // down to 270 exactly
        {2, 2, 2, 1},          // a level of 1 is under two
        {3, 512, 2, 1},
        {4, 4, 2, 2},
        {1, 1, 2, 1},
        {0, 0, 2, 1},          // never no level
    };
    for (const Case& c : cases) CHECK(mipLevelsDownTo(c.width, c.height, c.shortest) == c.levels);

    // Bloom's chain starts at half the scene and gains a level each time the height doubles.
    const auto bloomLevels = [](uint32_t height) {
        return mipLevelsDownTo(height * 16 / 9 / 2, height / 2, GLBloomPass::LAST_LEVEL_TEXELS);
    };
    CHECK(bloomLevels(2160) == bloomLevels(1080) + 1);
    CHECK(bloomLevels(1080) == bloomLevels(540) + 1);
}
