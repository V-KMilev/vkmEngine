// What the GPU holds follows what draws with it: an asset removed lets go of its copy, and a feature turned off, a bake done, the stand-ins' round drawn or a scene with no water or fog lets go of what only they draw with, a texture a frame. What it holds that no frame draws with is still copied from, so that no driver finds it unused.

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/buffer/in_use_ring.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/shader_sources.h"
#include "vkm_opengl/texture/texture.h"

#include "core/clock.h"
#include "ecs/component/landscape/water.h"
#include "ecs/component/light/reflection_probe.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "ecs/settings/environment.h"
#include "gl_backend.h"
#include "gl_screen_triangle.h"
#include "gl_shader_constants.h"
#include "asset/gl_asset_programs.h"
#include "asset/gl_spent_textures.h"
#include "asset/gl_upload_sizes.h"
#include "frame/gl_stand_ins.h"
#include "io/project/render_settings.h"
#include "offline/capture/gl_cube_convolver.h"
#include "offline/gl_sky.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "storage/light/gl_ibl.h"
#include "system/render/render_view.h"

#include "harness/check.h"
#include "render/opengl/arrival.h"
#include "render/opengl/gpu.h"
#include "render/opengl/live_textures.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr int MOST = 3000;  // The most frames a test plays; it only stops a hang.

// The textures under some labels, counted after each frame as a world arrives in another's place.
struct Counted {
    uint32_t most        = 0;  // The most held at once.
    uint32_t mostCovered = 0;  // The most let go of in one covered frame.
    uint32_t afterLift   = 0;  // What was let go of from the lift on.
    int      lifted      = 0;  // The frame the loading screen lifted in, from the arrival.
};

Counted countedAcross(
    const std::set<std::string>& labels,
    const std::function<void(Screen&)>& first,
    const std::function<void(Screen&)>& next
) {
    // One walk of the names the driver hands out, as one for each label would slow every frame.
    const auto held = [&labels] {
        uint32_t count = 0;
        for (GLuint name = 1; name < OBJECT_NAMES; ++name) {
            if (glIsTexture(name)) count += labels.count(labelOf(GL_TEXTURE, name)) > 0 ? 1u : 0u;
        }
        return count;
    };
    constexpr int PLAYED = 60;  // Frames watched after the lift.
    Arriving arrival;
    Counted seen;
    uint32_t last = 0;
    arrival.play([&] { first(arrival.screen); }, [&] {
        next(arrival.screen);
        last = held();
    }, [&](int after) {
        const uint32_t now   = held();
        const uint32_t letGo = last - std::min(last, now);
        last      = now;
        seen.most = std::max(seen.most, now);
        if (seen.lifted == 0 && !arrival.covered()) seen.lifted = after;
        if (seen.lifted == 0) seen.mostCovered = std::max(seen.mostCovered, letGo);
        else seen.afterLift += letGo;
        return seen.lifted != 0 && after >= seen.lifted + PLAYED;
    });
    std::printf(
        "  %u held at most, %u let go of in a covered frame at most, %u after the lift\n",
        seen.most,
        seen.mostCovered,
        seen.afterLift
    );
    return seen;
}

} // namespace

TEST("a texture out of use is freed once no frame in flight reads it, the oldest first and one a frame, and those let go of by a moment are owed till the last of them is freed, whatever is let go of since") {
    const Device device;
    GLSpentTextures spent;
    const auto letGo = [&spent] {
        Vkm::OpenGL::Texture texture("test:spent", Vkm::OpenGL::TextureShape{GL_TEXTURE_2D, GL_R8, 4, 4});
        const GLuint name = texture.id();
        spent.add(std::move(texture));
        return name;
    };
    // A frame as the backend's: the job that frees, all it would do, then the frame's end.
    const auto frame = [&spent] {
        uint32_t freed = 0;
        for (; spent.next(); ++freed) spent.run(UINT64_MAX);
        spent.endFrame();
        return freed;
    };
    const GLuint first  = letGo();
    const GLuint second = letGo();
    const uint64_t mark = spent.added();
    // One more let go of in every frame from then on.
    for (uint32_t ended = 0; ended < RETIRE_FRAMES; ++ended) {
        CHECK(frame() == 0u);
        CHECK(spent.leftUpTo(mark) == 2u);
        letGo();
    }
    CHECK(glIsTexture(first) == GL_TRUE);
    CHECK(frame() == 1u);
    CHECK(glIsTexture(first) == GL_FALSE);
    CHECK(glIsTexture(second) == GL_TRUE);
    CHECK(spent.leftUpTo(mark) == 1u);
    letGo();
    CHECK(frame() == 1u);
    CHECK(glIsTexture(second) == GL_FALSE);
    CHECK(spent.leftUpTo(mark) == 0u);
    CHECK(spent.count() == RETIRE_FRAMES + 1u);
}

TEST("a texture the graph lets go of lets go of its GPU copy, and the one it keeps keeps its copy") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    const auto white = [](uint32_t, uint32_t) { return glm::vec4(1.0f); };
    const TextureHandle kept = texture(r, "test:kept", 4, TextureUsage::Color, white);
    const TextureHandle gone = texture(r, "test:gone", 4, TextureUsage::Color, white);
    MaterialAsset look;
    look.albedoTexture = kept;
    addFloor(scene, shapes, r.add(std::move(look), "test:look"));
    addEye(scene, {0.0f, 2.0f, 6.0f}, {0.0f, 0.0f, 0.0f});

    // Both go up once the world is ready: the one the floor draws, and the one only the graph holds, ahead of need.
    const uint64_t keptVersion = r.get(kept).version();
    const uint64_t goneVersion = r.get(gone).version();
    bool heldBoth  = false;
    bool keptAfter = false;
    bool goneAfter = true;
    screen.play(4, [&](int frame) {
        if (frame == 1) {
            heldBoth = screen.backend().isUploaded(kept, keptVersion)
                && screen.backend().isUploaded(gone, goneVersion);
            r.remove(gone);
        }
        if (frame == 4) {
            keptAfter = screen.backend().isUploaded(kept, keptVersion);
            goneAfter = screen.backend().isUploaded(gone, goneVersion);
        }
    });
    CHECK(heldBoth);
    CHECK(keptAfter);
    CHECK(!goneAfter);
}

TEST("ambient occlusion, reflections and bloom hold their targets only while they are on, and make them again once turned on") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    addFloor(scene, shapes, material(r, "test:floor", {0.5f, 0.5f, 0.5f}, 0.2f));
    addSun(scene);
    addEye(scene, {0.0f, 2.0f, 6.0f}, {0.0f, 0.0f, 0.0f});

    RenderSettings on = screen.graphics().settings();
    on.gtao  = true;
    on.ssr   = true;
    on.bloom = true;
    RenderSettings off = on;
    off.gtao  = false;
    off.ssr   = false;
    off.bloom = false;
    screen.graphics().set(on);
    const auto held = [] {
        return std::array{
            texturesOf("gtao_depth"),
            texturesOf("reflection_chain"),
            texturesOf("bloom_chain")
        };
    };
    std::array<std::array<uint32_t, 3>, 3> seen{};
    screen.play(3, [&](int frame) {
        seen[static_cast<size_t>(frame - 1)] = held();
        screen.graphics().set(frame == 1 ? off : on);
    });
    for (size_t feature = 0; feature < seen[0].size(); ++feature) {
        CHECK(seen[0][feature] == 1u);
        CHECK(seen[1][feature] == 0u);
        CHECK(seen[2][feature] == 1u);
    }
}

TEST("a frame drawn smaller than the window holds the upscale's target, and one drawn at its size none") {
    Screen screen;
    addEye(screen.scene(), {0.0f, 2.0f, 6.0f}, {0.0f, 0.0f, 0.0f});

    RenderSettings whole = screen.graphics().settings();
    whole.renderScale = 1.0f;
    RenderSettings smaller = whole;
    smaller.renderScale = 0.5f;
    screen.graphics().set(smaller);
    // The scene's own targets stand at any scale, so only the upscale's comes and goes.
    std::array<uint32_t, 3> held{};
    screen.play(3, [&](int frame) {
        held[static_cast<size_t>(frame - 1)] = texturesOf("target_color");
        screen.graphics().set(frame == 1 ? whole : smaller);
    });
    CHECK(held[1] + 1 == held[0]);
    CHECK(held[2] == held[0]);
}

TEST("a sky's bake holds a second set of cubes only while it is under way or another follows it, lets go of the set it replaced and a scene that asks for no sky of both, and holds none once those are freed") {
    const Probes probes;
    const GLUnitCube cube;
    GLCubeConvolver convolver(cube);
    GLIBL ibl;
    GLSpentTextures spent;
    GLSky sky(convolver, ibl, spent);
    Environment env;
    const auto sets = [] { return texturesOf("ibl_env"); };
    // What the sky let go of, freed as the backend's frames free it once none in flight reads it.
    const auto freeSpent = [&spent] {
        for (uint32_t frame = 0; frame < RETIRE_FRAMES; ++frame) spent.endFrame();
        for (; spent.next(); spent.endFrame()) spent.run(UINT64_MAX);
    };
    // The most sets held during a bake, a piece a frame; the sun moves to @p elevation after the first piece.
    const auto bake = [&](std::optional<float> elevation) {
        uint32_t most = 0;
        sky.follow(env, {});
        while (const std::optional<FrameJob::Piece> piece = sky.next()) {
            sky.run(piece->least);
            most = std::max(most, sets());
            if (elevation) env.sky.sunElevation = *std::exchange(elevation, std::nullopt);
            sky.follow(env, {});
        }
        return most;
    };

    env.sky.sunElevation = 20.0f;
    CHECK(bake(std::nullopt) == 1u);
    REQUIRE(ibl.isReady());
    CHECK(sets() == 1u);
    CHECK(spent.count() == 0u);

    // The set it replaced, a cube of each kind, is held till no frame in flight reads it.
    env.sky.sunElevation = 40.0f;
    CHECK(bake(std::nullopt) == 2u);
    CHECK(spent.count() == 3u);
    freeSpent();
    CHECK(sets() == 1u);

    // The sun moves during a bake: the bake after it fills the set the first let go of as the front.
    env.sky.sunElevation = 60.0f;
    CHECK(bake(70.0f) == 2u);
    CHECK(spent.count() == 3u);
    freeSpent();
    CHECK(sets() == 1u);

    env.sky.procedural = false;
    env.sky.hdrPath.clear();
    sky.follow(env, {});
    CHECK(!ibl.isReady());
    CHECK(spent.count() == 3u);
    freeSpent();
    CHECK(sets() == 0u);
}

TEST("what only the bakes draw with is freed once they rest and no frame in flight reads it: the captures' depth, sun maps and blocks and the probe's capture, though the volume keeps what it relights from") {
    Screen screen;
    plainRoom(screen);
    const auto counted = [] {
        return std::array<uint32_t, 5>{
            texturesOf("irradiance_capture_depth"),
            texturesOf("capture_shadow"),
            texturesOf("probe_env"),
            texturesOf("probe_depth"),
            texturesOf("irradiance_surfels")
        };
    };
    std::array<uint32_t, 5> held{};
    bool rested = false;  // As the first frame was drawn.
    int  bound  = 0;      // The frame all of it is freed by.
    int  freed  = 0;      // The frame it was.
    screen.play(MOST, [&](int frame) {
        if (frame == 1) {
            rested = screen.gl().bakesRest();
            held   = counted();
            // Each is freed RETIRE_FRAMES frame ends after it was let go of, a texture a frame.
            bound = static_cast<int>(RETIRE_FRAMES + screen.gl().spent().count());
        }
        if (!screen.gl().readiness().rests) return;
        freed = frame;
        held  = counted();
        screen.finish();
    });
    REQUIRE(rested);
    REQUIRE(freed > 0);
    CHECK(freed <= bound);
    CHECK(held[0] == 0u);
    CHECK(held[1] == 0u);
    CHECK(held[2] == 0u);
    CHECK(held[3] == 0u);
    CHECK(held[4] == 1u);
}

TEST("behind the loading screen the bakes let go of what only they draw with a texture a frame at most, and of none of it once the screen lifts") {
    // A texture's deletion may hold the driver for a frame: one a frame keeps the screen moving, and the world's first frames free none.
    Room room;
    const Counted scratch = countedAcross(
        {
            "irradiance_capture_depth",
            "capture_shadow",
            "probe_env",
            "probe_depth",
            "lightmap_bake_position",
            "lightmap_bake_normal",
            "lightmap_bake_maps",
            "lightmap_bake_sky",
        },
        [&](Screen& screen) { litRoom(screen, room, glm::vec3(1.0f), false); },
        [&](Screen& screen) { litRoom(screen, room, glm::vec3(1.0f), true); }
    );
    REQUIRE(scratch.lifted > 0);
    REQUIRE(scratch.most >= 3u);
    CHECK(scratch.mostCovered <= 1u);
    CHECK(scratch.afterLift == 0u);
}

TEST("behind the loading screen a world with no probe lets go of the arrays that held the last one's, a texture a frame at most, and of none of them once the screen lifts") {
    const auto addProbe = [](Scene& scene, const glm::vec3& at) {
        const EntityId id = scene.createEntity();
        Transform stands;
        stands.position = at;
        scene.add(id, stands);
        scene.add(id, ReflectionProbe{});
    };
    const Counted arrays = countedAcross(
        {"probe_irradiance", "probe_prefilter"},
        [&](Screen& screen) {
            yard(screen.scene(), screen.resources());
            for (const float x : {-1.0f, 1.0f}) addProbe(screen.scene(), {x, 1.5f, 0.0f});
        },
        [](Screen& screen) { yard(screen.scene(), screen.resources()); }
    );
    REQUIRE(arrays.lifted > 0);
    // The last world's two beside the smaller two made in their place.
    REQUIRE(arrays.most == 4u);
    CHECK(arrays.mostCovered <= 1u);
    CHECK(arrays.afterLift == 0u);
}

TEST("a sky baked again lets go of the cubes it replaced once no frame in flight reads them, as the bakes do") {
    // Deleted at the swap, while frames in flight still read them, they held the driver past a refresh in play.
    Screen screen;
    yard(screen.scene(), screen.resources());
    const GLSky& sky = screen.gl().sky();
    bool changed = false;
    bool asked   = false;
    int      landed  = 0;  // The frame the bake of the changed sky ended in.
    uint32_t held    = 0;  // The env cubes held then.
    int      freed   = 0;  // The frame the one it replaced was gone by.
    screen.play(MOST, [&](int frame) {
        if (!changed) {
            if (sky.baking() || !screen.readiness().ready()) return;
            screen.scene().environment().sky.mie *= 2.0f;
            changed = true;
            return;
        }
        asked = asked || sky.baking();
        if (landed == 0) {
            if (!asked || sky.baking()) return;
            landed = frame;
            held   = texturesOf("ibl_env");
        }
        if (texturesOf("ibl_env") > 1u) return;
        freed = frame;
        screen.finish();
    });
    std::printf("  %u env cubes held as the bake ended, one %d frames after\n", held, freed - landed);
    REQUIRE(landed > 0);
    CHECK(held == 2u);
    CHECK(freed - landed >= static_cast<int>(RETIRE_FRAMES));
}

TEST("a world with no water and no fog holds none of their maps, though the stand-ins drew both before it, and one with water holds its ripples") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    addFloor(scene, shapes, material(r, "test:floor", {0.5f, 0.5f, 0.5f}, 0.6f));
    addSun(scene);
    addEye(scene, {0.0f, 2.0f, 6.0f}, {0.0f, 0.0f, 0.0f});
    REQUIRE(!scene.environment().fog.enabled);

    std::array<uint32_t, 4> dry{};
    bool     added = false;
    uint32_t wet   = 0;
    screen.play(MOST, [&](int) {
        if (added) {
            wet = texturesOf("water_ripples");
            screen.finish();
            return;
        }
        // At rest nothing let go of is still to be freed.
        if (!screen.readiness().rests) return;
        dry = {
            texturesOf("water_ripples"),
            texturesOf("water_ripple_rows"),
            texturesOf("water_shore"),
            texturesOf("fog_scatter")
        };
        const MaterialHandle water = material(r, "test:water", {0.1f, 0.3f, 0.35f}, 0.05f);
        scene.add(place(scene, shapes.cube, water, {0.0f, 0.0f, 0.0f}, {4.0f, 0.1f, 4.0f}), Water{});
        added = true;
    });
    REQUIRE(added);
    for (const uint32_t maps : dry) CHECK(maps == 0u);
    CHECK(wet == 1u);
}

TEST("fog turned off and a scene's last water removed in play keep their maps while frames in flight read them, and then let go of them a texture a frame") {
    // Deleted at once, while frames in flight still read them, they would hold the driver for a frame or more.
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    yard(scene, r);
    scene.environment().fog.enabled = true;
    const MaterialHandle water = material(r, "test:water", {0.1f, 0.3f, 0.35f}, 0.05f);
    const EntityId pond = place(scene, Shapes(r).cube, water, {0.0f, 0.0f, 3.0f}, {4.0f, 0.1f, 2.0f});
    scene.add(pond, Water{});
    const auto held = [] {
        return texturesOf("fog_scatter") + texturesOf("fog_integrated") + texturesOf("water_ripple_rows") + texturesOf("water_ripples");
    };
    uint32_t last = 0;
    int without = 0;         // The frame that both went after.
    int first   = 0;         // The first frame that holds fewer maps.
    uint32_t mostFreed = 0;  // In one frame.
    screen.play(MOST, [&](int frame) {
        if (without == 0) {
            if (!screen.readiness().rests) return;
            last    = held();
            without = frame;
            scene.environment().fog.enabled = false;
            scene.destroyEntity(pond);
            return;
        }
        const uint32_t now = held();
        if (first == 0 && now < last) first = frame;
        mostFreed = std::max(mostFreed, last - std::min(last, now));
        last      = now;
        if (now == 0) screen.finish();
    });
    REQUIRE(first > 0);
    CHECK(first - without > static_cast<int>(RETIRE_FRAMES));
    CHECK(mostFreed == 1u);
    CHECK(last == 0u);
}

TEST("the stand-ins hold their world only while a round is drawn: its first slice makes it, and the round's end lets go of it") {
    const Device device;
    Vkm::OpenGL::setShaderSources(shaderSources());
    GLAssetPrograms programs;
    GLSpentTextures spent;
    GLStandIns standIns{programs, spent};
    RenderSettings settings;
    RenderView frame;
    frame.viewportWidth  = frame.surfaceWidth  = 64;
    frame.viewportHeight = frame.surfaceHeight = 64;
    frame.settings       = &settings;
    const auto live = [] {
        uint32_t count = 0;
        for (GLuint name = 1; name < OBJECT_NAMES; ++name) count += glIsTexture(name) == GL_TRUE;
        return count;
    };
    const uint32_t before = live();
    uint32_t most = 0;
    while (standIns.next(settings)) {
        REQUIRE(standIns.slice(frame, 100) > 0);
        most = std::max(most, live());
        standIns.drawn();
    }
    CHECK(most > before);
    CHECK(live() == before);
}

// Which textures are copied from. One lives at a time.
class CopiedFrom {
    public:
        CopiedFrom() { s_copy = std::exchange(glad_glCopyImageSubData, copy); }

        ~CopiedFrom() {
            glad_glCopyImageSubData = s_copy;
            s_from.clear();
        }

        CopiedFrom(const CopiedFrom& other) = delete;
        CopiedFrom& operator=(const CopiedFrom& other) = delete;

        CopiedFrom(CopiedFrom && other) = delete;
        CopiedFrom& operator=(CopiedFrom && other) = delete;

    public:
        void clear() { s_from.clear(); }
        bool has(GLuint texture) const { return s_from.count(texture) > 0; }

    private:
        static void GLAPIENTRY copy(
            GLuint from, GLenum fromTarget, GLint fromLevel, GLint fromX, GLint fromY, GLint fromZ,
            GLuint into, GLenum intoTarget, GLint intoLevel, GLint intoX, GLint intoY, GLint intoZ,
            GLsizei width, GLsizei height, GLsizei depth
        ) {
            s_from.insert(from);
            s_copy(
                from, fromTarget, fromLevel, fromX, fromY, fromZ,
                into, intoTarget, intoLevel, intoX, intoY, intoZ,
                width, height, depth
            );
        }

    private:
        inline static PFNGLCOPYIMAGESUBDATAPROC s_copy = nullptr;
        inline static std::set<GLuint>          s_from;
};

TEST("the pages of textures, one of them made ahead of need and drawn by no frame, are each copied from within a round of frames, so the driver finds them in use") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    // Only the graph holds it, so its page goes up ahead of need.
    texture(r, "test:ahead", 4, TextureUsage::Color, [](uint32_t, uint32_t) { return glm::vec4(1.0f); });
    addFloor(scene, shapes, material(r, "test:floor", {0.5f, 0.5f, 0.5f}, 0.2f));
    addEye(scene, {0.0f, 2.0f, 6.0f}, {0.0f, 0.0f, 0.0f});

    // Frames of a second each: a round of them, and one more, as a second summed in float may fall short.
    const int second = static_cast<int>(std::lround(1.0f / screen.game().clock().fixedStep()));
    const int frames = static_cast<int>(Vkm::OpenGL::InUseRing::ROUND / std::chrono::seconds(1)) + 1;
    CopiedFrom copied;
    const auto seen = [&copied](GLuint page) { return copied.has(page); };
    std::vector<GLuint> pages;
    bool everyPage = false;
    screen.play(1 + frames, [&](int frame) {
        if (frame == 1) {
            pages = texturesLabeled("texture_page");
            copied.clear();
        }
        if (frame == 1 + frames) everyPage = std::all_of(pages.begin(), pages.end(), seen);
    }, second);
    REQUIRE(!pages.empty());
    CHECK(everyPage);
}
