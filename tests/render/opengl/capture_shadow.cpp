// The sun map that captures are lit by (GLCaptureShadow), and when a change in what shades a capture changes its light (FollowedLight).

#include <algorithm>
#include <cstdint>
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
#include "frame/light/gl_lights.h"
#include "frame/light/gl_shadow_programs.h"
#include "offline/capture/gl_caster_depth.h"
#include "offline/capture/gl_capture_shadow.h"
#include "offline/gl_bake_frame.h"
#include "offline/gl_capture_lighting.h"
#include "offline/gl_capture_settle.h"
#include "offline/gl_fixed_world.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"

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
    GLLights                lights;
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
        buffer.upload(objects, false, false, ring);
        fixed.follow(objects, mirror);
        RenderView view = lit.view();
        view.frameSeconds = frameSeconds;
        use({view, mirror, buffer, ring, fixed, spent, covered});
        ring.endFrame();
    }

    bool stands(const ListedWorld& world) {
        g_draws = 0;
        inFrame(world, false, [&](const GLBakeFrame& frame) {
            const DrawHook hook{countDraw};
            shadow.bind(frame, region, lights);
        });
        return g_draws == 0;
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

TEST("the captures' sun map is drawn again as a fixed caster goes or is cut otherwise, and stands as the caster comes back to a map still kept, as one that may move does or as a color changes") {
    Captures captures;
    ListedWorld world;
    const Listed roofing{captures.shapes.cube, captures.leaf, true};
    const uint32_t roof  = world.add(roofing);
    const uint32_t mover = world.add({captures.shapes.sphere, captures.solid});
    CHECK(!captures.stands(world));
    world.next();
    CHECK(captures.stands(world));

    world.set(roof, {captures.shapes.cube, captures.leaf, true, false});
    world.next({roof});
    CHECK(!captures.stands(world));
    // Back as it was: the map drawn with it is still kept, beside the one without.
    world.set(roof, roofing);
    world.next({roof});
    CHECK(captures.stands(world));
    captures.edit(captures.leaf, [](MaterialAsset& look) { look.alphaCutoff *= 0.5f; });
    world.next();
    CHECK(!captures.stands(world));

    captures.edit(captures.leaf, [](MaterialAsset& look) { look.albedo.x *= 0.5f; });
    world.move(mover, {0.0f, 3.0f, 0.0f});
    world.next({}, {mover});
    CHECK(captures.stands(world));

    // Another world, with other casters that may move.
    captures.shadow.forget();
    CHECK(!captures.stands(world));
}

TEST("the captures' sun map is drawn again as a fixed caster far above its region that shades it moves, is cut otherwise or goes, and stands as one beside it or beneath it does") {
    Captures captures;
    ListedWorld world;
    const uint32_t tower   = world.add({captures.shapes.cube, captures.leaf, true});
    const uint32_t beside  = world.add({captures.shapes.cube, captures.solid, true});
    const uint32_t beneath = world.add({captures.shapes.cube, captures.solid, true});
    const uint32_t mover   = world.add({captures.shapes.sphere, captures.solid});
    // Up and down the sun's ray through the region's middle.
    world.move(tower, {-12.0f, 40.0f, -8.0f});
    world.move(beneath, {12.0f, -40.0f, 8.0f});
    world.move(beside, {40.0f, 40.0f, 0.0f});
    world.move(mover, glm::vec3(0.0f));
    CHECK(!captures.stands(world));
    const std::vector<float> shaded = Captures::map();

    world.move(beneath, {13.0f, -40.0f, 8.0f});
    world.move(beside, {41.0f, 40.0f, 0.0f});
    world.next({beside, beneath});
    CHECK(captures.stands(world));

    world.move(tower, {-13.0f, 40.0f, -8.0f});
    world.next({tower});
    CHECK(!captures.stands(world));
    CHECK(Captures::map() != shaded);
    captures.edit(captures.leaf, [](MaterialAsset& look) { look.alphaCutoff *= 0.5f; });
    world.next();
    CHECK(!captures.stands(world));
    const std::vector<float> moved = Captures::map();
    world.set(tower, {captures.shapes.cube, captures.leaf, true, false});
    world.next({tower});
    CHECK(!captures.stands(world));
    CHECK(Captures::map() != moved);
}

TEST("a box of no size has no captures' sun map drawn for it") {
    Captures captures;
    captures.region = {glm::vec3(0.0f), glm::vec3(0.0f)};
    ListedWorld world(1, {captures.shapes.cube, captures.solid, true});
    world.move(0, glm::vec3(0.0f));
    CHECK(captures.stands(world));
}

TEST("the captures' sun map is drawn from the meshes the objects were given, whatever level of detail the eye picked") {
    Captures captures;
    ListedWorld world(1, {captures.shapes.cube, captures.solid, true});
    world.move(0, glm::vec3(0.0f));
    captures.stands(world);
    const std::vector<float> given = Captures::map();
    REQUIRE(!given.empty());
    REQUIRE(std::any_of(given.begin(), given.end(), [&](float depth) { return depth != given.front(); }));

    world.drawLevel(0, captures.shapes.sphere);
    world.next({0});
    captures.shadow.forget();
    captures.stands(world);
    CHECK(Captures::map() == given);
}

TEST("the captures' sun map draws a fixed caster whose mesh was replaced as its old copy stands, till the new one is up") {
    Captures captures;
    const auto shaped = [](float height) {
        MeshAsset made = engineShape(EngineShapes::CUBE);
        for (auto& vertex : made.vertices) vertex.position.y *= height;
        made.computeAndSetBounds();
        return made;
    };
    const MeshHandle pillar = captures.resources.add(shaped(20.0f), "test:pillar");
    raise(captures.mirror, captures.resources);
    ListedWorld world;
    const uint32_t stood = world.add({pillar, captures.solid, true});
    const auto stand = [&] {
        world.move(stood, glm::vec3(0.0f));
        const Math::AABB& shape = captures.resources.get(pillar).bounds;
        world.objects.bounds[stood] = Math::transform(world.objects.models[stood], shape);
        world.next({stood});
    };
    stand();
    captures.stands(world);
    const std::vector<float> tall = Captures::map();

    captures.resources.edit(pillar) = shaped(1.0f);
    captures.resources.commit(pillar);
    stand();
    captures.shadow.forget();
    captures.stands(world);
    CHECK(Captures::map() == tall);
    raise(captures.mirror, captures.resources);
    world.next();
    CHECK(!captures.stands(world));
    CHECK(Captures::map() != tall);
}

TEST("a change of what shades a capture is one of its light once it has rested, at once behind the loading screen, and of no account while another light differs, as the capture is begun with it") {
    Captures captures;
    ListedWorld world;
    const uint32_t tower = world.add({captures.shapes.cube, captures.leaf, true});
    world.move(tower, {-12.0f, 40.0f, -8.0f});
    CaptureAmbient everywhere;
    FollowedLight light;
    // Whether the next frame leaves it lit as it was.
    const auto holds = [&](bool covered = false) {
        world.next();
        captures.inFrame(world, covered, [&](const GLBakeFrame& frame) {
            light.follow(frame, everywhere, captures.region);
        });
        return light.isCurrent();
    };
    const auto begin = [&] {
        captures.inFrame(world, false, [&](const GLBakeFrame& frame) {
            light.setLitBy(lightOver(frame, light.now().ambient, captures.region));
        });
    };
    const auto fade = [&] {
        captures.edit(captures.leaf, [](MaterialAsset& look) { look.alphaCutoff *= 0.95f; });
    };
    CHECK(!holds());
    begin();
    REQUIRE(light.now() != CaptureLighting{});
    CHECK(holds());
    CHECK(light.isResting());

    // Quarters of the rest, which add up to it exactly.
    constexpr int REST = 4;
    captures.frameSeconds = CAPTURE_REST / REST;
    for (int frame = 0; frame < 2 * REST; ++frame) {
        fade();
        CHECK(holds());
        CHECK(!light.isResting());
    }
    for (int frame = 1; frame < REST; ++frame) CHECK(holds());
    CHECK(!holds());
    begin();
    CHECK(holds());
    CHECK(light.isResting());

    fade();
    const bool covered = true;
    CHECK(!holds(covered));
    begin();
    CHECK(holds());

    fade();
    everywhere.sky = 1;
    CHECK(!holds());
    begin();
    for (int frame = 0; frame < 2 * REST; ++frame) CHECK(holds());
    CHECK(light.isResting());
}
