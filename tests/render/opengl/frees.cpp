// What the GPU holds follows what draws with it: an asset removed lets go of its copy, and a feature turned off, a bake done, the stand-ins' round drawn, a world without a sun or a scene with no water or fog lets go of what only they draw with, a texture a frame. What it holds that no frame draws with is still copied from, so that no driver finds it unused.

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <set>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/buffer/in_use_ring.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/shader_sources.h"
#include "vkm_opengl/texture/texture.h"

#include "core/clock.h"
#include "ecs/component/landscape/water.h"
#include "ecs/component/light/irradiance_volume.h"
#include "ecs/component/render/mesh.h"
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

// Textures by their labels: what each effect draws into, what only a bake draws with, and what only water or fog does.
constexpr const char* EFFECTS[] = {"gtao_depth", "reflection_chain", "bloom_chain"};
constexpr const char* BAKING[]  = {"capture_shadow", "lamp_cubes", "probe_env", "probe_depth"};
constexpr const char* WEATHER[] = {
    "water_ripples", "water_ripple_rows", "water_shore", "fog_scatter", "cloud_cover", "cloud_domes",
    "weather_shelters", "shadow_open_sky", "shadow_open_sky_movers", "snow_heights", "snow_tracks", "snow_tops"
};

constexpr const char* SUN_LAYERS = "shadow_sun_layers";

// A floor that never moves, which the sun's shadow map holds, and an eye over it.
void addFixedFloor(Screen& screen) {
    const Shapes shapes(screen.resources());
    const MaterialHandle look = material(screen.resources(), "test:floor", {0.5f, 0.5f, 0.5f}, 0.2f);
    screen.scene().get<Mesh>(addFloor(screen.scene(), shapes, look)).movable = false;
    addEye(screen.scene(), {0.0f, 2.0f, 6.0f}, {0.0f, 0.0f, 0.0f});
}

template <size_t N>
std::vector<uint32_t> heldOf(const char* const (&labels)[N]) {
    std::vector<uint32_t> held;
    for (const char* label : labels) held.push_back(texturesOf(label));
    return held;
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

TEST("what an effect draws into is held only while the effect is on") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    addFloor(scene, shapes, material(r, "test:floor", {0.5f, 0.5f, 0.5f}, 0.2f));
    addSun(scene);
    addEye(scene, {0.0f, 2.0f, 6.0f}, {0.0f, 0.0f, 0.0f});

    RenderSettings on = screen.graphics().settings();
    on.gtao        = true;
    on.ssr         = true;
    on.bloom       = true;
    on.renderScale = 1.0f;
    RenderSettings off = on;
    off.gtao  = false;
    off.ssr   = false;
    off.bloom = false;
    RenderSettings smaller = off;
    smaller.renderScale = 0.5f;
    // The smaller first: what the frame keeps from its first use on is then there before anything is counted.
    const RenderSettings settings[] = {smaller, on, off, on, smaller};
    screen.graphics().set(smaller);
    std::vector<uint32_t> held[std::size(settings)];
    uint32_t colors[std::size(settings)] = {};
    screen.play(static_cast<int>(std::size(settings)), [&](int frame) {
        held[frame - 1]   = heldOf(EFFECTS);
        colors[frame - 1] = texturesOf("target_color");
        if (frame < static_cast<int>(std::size(settings))) screen.graphics().set(settings[frame]);
    });
    for (size_t effect = 0; effect < std::size(EFFECTS); ++effect) {
        std::printf("  %s\n", EFFECTS[effect]);
        CHECK(held[1][effect] == 1u);
        CHECK(held[2][effect] == 0u);
        CHECK(held[3][effect] == 1u);
    }
    // The scene has color targets of its own at any scale. One more is drawn up to the window's size.
    CHECK(colors[4] == colors[2] + 1);
}

TEST("a world at rest holds only what it draws with") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Room room = bakedRoom(scene, r);
    scene.get<IrradianceVolume>(room.volume).spacing = 2.0f;
    REQUIRE(scene.environment().weather == WeatherSettings{});

    std::vector<uint32_t> scratch;
    std::vector<uint32_t> dry;
    std::vector<uint32_t> wet;
    std::vector<uint32_t> after;
    uint32_t surfels = 0;
    std::vector<EntityId> added;
    const auto become = [&](WeatherPreset weather) {
        scene.environment().weather.set(weather);
        scene.environment().weather.ice = 0.0f;  // A frozen water maps no shore.
        screen.freezeUntilReady();
    };
    screen.play(MOST, [&](int) {
        // At rest nothing let go of is still to be freed, and nothing asked for is still to be made.
        if (!screen.readiness().rests) return;
        if (!wet.empty()) {
            after = heldOf(WEATHER);
            screen.finish();
            return;
        }
        if (!added.empty()) {
            wet = heldOf(WEATHER);
            for (const EntityId one : added) scene.destroyEntity(one);
            become(WeatherPreset::Clear);
            return;
        }
        scratch = heldOf(BAKING);
        surfels = texturesOf("irradiance_surfels");
        dry     = heldOf(WEATHER);
        // Without a waterline it maps no shore.
        Water water;
        water.waterline = 1.0f;
        const MaterialHandle look = material(r, "test:water", {0.1f, 0.3f, 0.35f}, 0.05f);
        const Shapes shapes(r);
        added = {
            place(scene, shapes.cube, look, {0.0f, 0.0f, 0.0f}, {4.0f, 0.1f, 4.0f}),
            place(scene, shapes.cube, look, {3.0f, 0.0f, 0.0f}, glm::vec3(0.5f))
        };
        scene.add(added.front(), water);
        become(WeatherPreset::Blizzard);
    });
    REQUIRE(!after.empty());
    for (size_t map = 0; map < std::size(BAKING); ++map) {
        std::printf("  %s\n", BAKING[map]);
        CHECK(scratch[map] == 0u);
    }
    // The volume relights from them.
    CHECK(surfels == 1u);
    for (size_t map = 0; map < std::size(WEATHER); ++map) {
        std::printf("  %s\n", WEATHER[map]);
        CHECK(dry[map] == 0u);
        CHECK(wet[map] > 0u);
        CHECK(after[map] == 0u);
    }
}

TEST("a world without a sun that takes a sunny one's place holds no shadow map of a sun, until it is given one") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    uint32_t before  = 0;
    uint32_t without = 0;
    uint32_t given   = 0;
    bool sunny = false;
    arrival.play(
        [&] {
            addFixedFloor(screen);
            addSun(screen.scene());
        },
        [&] {
            before = texturesOf(SUN_LAYERS);
            addFixedFloor(screen);
        },
        [&](int) {
            // At rest nothing let go of is still to be freed, and nothing asked for is still to be made.
            if (arrival.covered() || !screen.readiness().rests) return false;
            if (sunny) {
                given = texturesOf(SUN_LAYERS);
                return true;
            }
            without = texturesOf(SUN_LAYERS);
            addSun(screen.scene());
            sunny = true;
            return false;
        }
    );
    CHECK(before == 1u);
    CHECK(without == 0u);
    CHECK(given == 1u);
}

TEST("a sunny world that takes another's place goes on with its shadow map of the sun, and never holds two") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    const auto sunny = [&] {
        addFixedFloor(screen);
        addSun(screen.scene());
    };
    uint32_t least = 1;
    uint32_t most  = 1;
    arrival.play(sunny, sunny, [&](int) {
        const uint32_t held = texturesOf(SUN_LAYERS);
        least = std::min(least, held);
        most  = std::max(most, held);
        return !arrival.covered() && screen.readiness().rests;
    });
    CHECK(least == 1u);
    CHECK(most == 1u);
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
