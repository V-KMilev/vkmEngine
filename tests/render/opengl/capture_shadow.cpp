// What captures are lit by (GLCaptureShadow): the sun's map, and the cubes round the lamps.

#include <algorithm>
#include <functional>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/buffer/stream_ring.h"
#include "vkm_opengl/core/gl.h"

#include "asset/gl_spent_textures.h"
#include "base/math/aabb.h"
#include "convention/gl_bindings.h"
#include "core/frame/render_objects.h"
#include "frame/gl_object_buffer.h"
#include "frame/light/gl_shadow_programs.h"
#include "offline/capture/gl_caster_depth.h"
#include "offline/capture/gl_capture_shadow.h"
#include "offline/gl_bake_frame.h"
#include "offline/gl_capture_lighting.h"
#include "offline/gl_fixed_world.h"
#include "resource/asset/material_asset.h"

#include "harness/check.h"
#include "render/opengl/draw_hook.h"
#include "render/opengl/listed_world.h"
#include "render/opengl/shadow_plans.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

int g_draws = 0;

void countDraw() {
    ++g_draws;
}

struct Captures : Stage {
    Lit                     lit;
    GLShadowPrograms        programs;
    GLCasterDepth           depth{programs};
    GLCaptureShadow         shadow{depth};
    GLObjectBuffer          buffer;
    GLFixedWorld            fixed;
    Vkm::OpenGL::StreamRing ring;
    GLSpentTextures         spent;
    float                   frameSeconds = 0.0f;

    Math::AABB region{glm::vec3(-8.0f), glm::vec3(8.0f)};

    void inFrame(
        const ListedWorld& world,
        bool covered,
        const std::function<void(const GLBakeFrame& frame)>& use
    ) {
        const RenderObjects& objects = world.objects;
        lit.show(objects);
        buffer.upload(objects, false, ring);
        fixed.follow(objects, mirror);
        RenderView view = lit.view();
        view.frameSeconds = frameSeconds;
        use({view, mirror, buffer, ring, fixed, spent, covered});
        ring.endFrame();
    }

    // The draws that @p use makes in a frame.
    int drawsIn(const ListedWorld& world, const std::function<void(const GLBakeFrame& frame)>& use) {
        g_draws = 0;
        inFrame(world, false, [&](const GLBakeFrame& frame) {
            const DrawHook hook{countDraw};
            use(frame);
        });
        return g_draws;
    }

    void bindSun(const ListedWorld& world) {
        inFrame(world, false, [&](const GLBakeFrame& frame) {
            shadow.setLights(frame, region);
            while (shadow.nextStep()) shadow.step(frame);
            shadow.bind(frame);
        });
    }

    static std::vector<float> map() {
        GLint texture = 0;
        glActiveTexture(GL_TEXTURE0 + GLBindings::ShadowTextureSlots::ATLAS_2D);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
        GLint side = 0;
        glGetTextureLevelParameteriv(static_cast<GLuint>(texture), 0, GL_TEXTURE_WIDTH, &side);
        std::vector<float> depths(static_cast<size_t>(side) * static_cast<size_t>(side));
        const auto bytes = static_cast<GLsizei>(depths.size() * sizeof(float));
        glGetTextureImage(static_cast<GLuint>(texture), 0, GL_DEPTH_COMPONENT, GL_FLOAT, bytes, depths.data());
        return depths;
    }
};

} // namespace

TEST("the captures' sun map is drawn from the meshes the objects were given, whatever level of detail the eye picked") {
    Captures captures;
    ListedWorld world(1, {captures.shapes.cube, captures.solid, true});
    world.move(0, glm::vec3(0.0f));
    captures.bindSun(world);
    const std::vector<float> given = Captures::map();
    REQUIRE(!given.empty());
    REQUIRE(std::any_of(given.begin(), given.end(), [&](float depth) { return depth != given.front(); }));

    world.drawLevel(0, captures.shapes.sphere);
    world.next({0});
    captures.shadow.forget();
    captures.bindSun(world);
    CHECK(Captures::map() == given);
}

TEST("the lamps of a capture have their cubes drawn one a step, and while the capture goes on a lamp that is carried asks for no other") {
    Captures captures;
    const ListedWorld world(6, {captures.shapes.cube, captures.solid, true});
    // The sun's map is drawn as a capture is bound, so only the lamps are left.
    std::vector<LightData>& lights = captures.lit.lights();
    lights.erase(lights.begin());
    LightData lamp = lights.back();
    for (int i = 0; i < 3; ++i) {
        lamp.position.x -= 1.0f;
        lights.push_back(lamp);
    }

    // The draws of each step, and then of the bind.
    const auto capture = [&](bool begins) {
        std::vector<int> draws;
        if (begins) captures.drawsIn(world, [&](const GLBakeFrame& frame) { captures.shadow.setLights(frame, captures.region); });
        while (captures.shadow.nextStep() && draws.size() < 100) {
            draws.push_back(captures.drawsIn(world, [&](const GLBakeFrame& frame) { captures.shadow.step(frame); }));
        }
        CHECK(captures.drawsIn(world, [&](const GLBakeFrame& frame) { captures.shadow.bind(frame); }) == 0);
        return draws;
    };
    const std::vector<int> first = capture(true);
    REQUIRE(first.size() == lights.size() + 1);
    CHECK(first.front() == 0);  // The array is made.
    for (size_t step = 1; step < first.size(); ++step) CHECK(first[step] > 0);

    lights.back().position.y += 1.0f;
    CHECK(capture(false).empty());
    CHECK(captures.shadow.lights().back().position == lamp.position);
    CHECK(capture(true).size() == 1u);

    // One that is switched off leaves the others theirs.
    lights.erase(lights.begin());
    CHECK(capture(true).empty());
}
