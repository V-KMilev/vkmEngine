// How a world that arrives goes up and is drawn behind the loading screen, which covers it until it is ready to show.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <iterator>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "vkm_opengl/core/gl.h"

#include "core/frame/arrival/scene_change.h"
#include "gl_backend.h"
#include "core/frame/arrival/arrival_stages.h"
#include "frame/gl_warming.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/transform.h"
#include "io/asset/asset_names.h"
#include "io/asset/engine_assets.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset/texture_asset.h"
#include "system/loading/loading_system.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "harness/workers.h"
#include "render/opengl/arrival.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

TEST("a world that arrives is covered by the loading screen until it is ready, then shown") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    Scene& scene   = screen.scene();
    // The same yard twice, so it shows at last what it showed before.
    Yard room;
    Picture before, arrived;
    FromTheLift lift;
    bool warmed = false;  // Whether all of it had been drawn as the screen lifted, so its first frame shown builds no program.
    arrival.play([&] { yard(scene, screen.resources()); }, [&] {
        before = screen.picture();
        room   = yard(scene, screen.resources());
    }, [&](int after) {
        if (after == 1) arrived = screen.picture();
        const bool taken = lift.look(arrival, after);
        if (after == lift.lifted) warmed = screen.gl().warming().done() > 0 && screen.gl().warming().left() == 0;
        return taken;
    });

    const Rect red = Rect::around(pixelOf(scene, room.eye, {-1.6f, 0.5f, 0.5f}), 4);
    const auto reddish = [&](const Picture& p) { return p.mean(red).x > 2.0f * p.mean(red).z; };
    std::printf("  covered: %.3f of the frame unlike the world\n", differing(arrived, before));
    REQUIRE(!lift.later.rgb.empty());
    CHECK(reddish(before));
    CHECK(!reddish(arrived));
    CHECK(differing(arrived, before) > 0.5f);
    CHECK(lit(arrived) > 0.5f);
    CHECK(warmed);
    CHECK(reddish(lift.later));
    CHECK(differing(lift.later, before) <= SAME_SHARE);
}

namespace {

// Stands in for a card with no memory left: the driver says so the first time that it is asked.
class FullCard {
    public:
        FullCard() {
            s_asked = 0;
            s_error = std::exchange(glad_glGetError, error);
        }

        ~FullCard() { glad_glGetError = s_error; }

        FullCard(const FullCard& other) = delete;
        FullCard& operator=(const FullCard& other) = delete;

        FullCard(FullCard && other) = delete;
        FullCard& operator=(FullCard && other) = delete;

    public:
        int asked() const { return s_asked; }

    private:
        static GLenum GLAPIENTRY error() { return s_asked++ == 0 ? GL_OUT_OF_MEMORY : GL_NO_ERROR; }

    private:
        inline static int               s_asked = 0;
        inline static PFNGLGETERRORPROC s_error = nullptr;
};

} // namespace

TEST("a world that the graphics card has no memory left for says so in the log, and play never asks the driver again") {
#ifndef NDEBUG
    skip("a Debug build stops at the call that fails (VKM_OPENGL_CHECKS)");
#endif
    Arriving arrival;
    Screen& screen = arrival.screen;
    std::optional<FullCard> card;
    int shown = 0;
    arrival.play([&] { yard(screen.scene(), screen.resources()); }, [&] {
        yard(screen.scene(), screen.resources());
        card.emplace();
    }, [&](int) {
        if (!arrival.covered()) ++shown;
        return shown == 3;
    });
    REQUIRE(shown == 3);
    CHECK(countInLog("The graphics card has no memory left for this world") == 1);
    // For the error, and for the end of the queue.
    CHECK(card->asked() == 2);
}

TEST("a frame the loading screen covers ends its shadow cull with it, before the next rewrites what the cull reads") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    // The second world arrives with the workers held and a texture still decoding, so its frame neither warms nor runs a shadow pass to join the caster cull. The harness then rewrites what that frame drew from: a cull still queued would read the rewrite.
    Picture before, arrived;
    FromTheLift lift;
    std::optional<HeldWorkers> held;
    TextureHandle decoding;
    arrival.play([&] { yard(screen.scene(), screen.resources()); }, [&] {
        before = screen.picture();
        held.emplace();
        yard(screen.scene(), screen.resources());
        TextureAsset texture;
        texture.loading = true;
        decoding        = screen.resources().add(std::move(texture), "test:decoding");
    }, [&](int after) {
        if (after == 1) {
            arrived = screen.picture();
            held->release();
            screen.resources().edit(decoding).loading = false;
        }
        return lift.look(arrival, after);
    });

    REQUIRE(!lift.later.rgb.empty());
    CHECK(differing(arrived, before) > 0.5f);
    CHECK(differing(lift.later, before) <= SAME_SHARE);
}

TEST("the renderer's programs are made ready while the viewport has no pixels, as an editor's previews need them too") {
    Screen screen;
    screen.chrome().viewport = {0, 0, 0, 0};
    const int ready = screen.game().runUntil(30000, [&](int) {
        // For the driver to build them.
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        // None owed once the renderer has found them ready, as a preview's draw asks.
        return screen.readiness().programs == 0;
    }, 0);
    CHECK(ready > 0);
}

TEST("a world emptied and its asset graph replaced is drawn while the next is still to come, with none of the levels it named") {
    Screen screen;
    Scene& scene = screen.scene();
    {
        // A fixed mesh with a level of detail, its level a mesh of the graph about to go.
        const Shapes shapes(screen.resources());
        const EntityId object = place(
            scene,
            leveledCube(screen.resources(), shapes.sphere, 4.0f),
            material(screen.resources(), "test:red", {0.9f, 0.05f, 0.05f}),
            {0.0f, 2.0f, 0.0f},
            glm::vec3(4.0f)
        );
        scene.get<Mesh>(object).movable = false;
        addSun(scene);
        addEye(scene, {0.0f, 2.0f, 8.0f}, {0.0f, 2.0f, 0.0f});
    }

    // As an editor opening another project: the world emptied and its asset graph replaced, while the new world loads off the frame.
    int after = 0;
    screen.play(UNDER_WAY + 3, [&](int frame) {
        if (frame == UNDER_WAY) {
            scene.clear();
            ResourceManager replaced;
            screen.resources().swap(replaced);
        }
        if (frame > UNDER_WAY) ++after;
    });
    CHECK(after == 3);
}

TEST("a world's assets go up behind the loading screen over frames, what it owes never growing, and it shows once all are up") {
    Screen screen;
    Scene& scene = screen.scene();
    screen.game().engine().addSystem<LoadingSystem>(SystemStage::Simulation);
    yard(scene, screen.resources());

    // Another world arrives: the yard, and small textures of a piece each, more than a frame puts up.
    constexpr uint32_t SIDE     = 64;
    constexpr uint32_t TEXTURES = 2000;
    // It only stops a hang: a row goes up every PROGRESS_FRAMES + 1 frames at the least, and a texture's levels hold under twice its rows.
    constexpr int MOST = static_cast<int>(TEXTURES * 2 * SIDE * (FrameWork::PROGRESS_FRAMES + 1));
    const auto white = [](uint32_t, uint32_t) { return glm::vec4(1.0f); };
    std::vector<uint32_t> owed;
    bool coveredWhileOwed = true;
    screen.play(UNDER_WAY + MOST, [&](int frame) {
        const int after = frame - UNDER_WAY;
        if (after == 0) {
            scene.clear();
            screen.game().engine().sceneChange().coverUntilReady();
            yard(scene, screen.resources());
            ResourceManager& r = screen.resources();
            for (uint32_t i = 0; i < TEXTURES; ++i) {
                texture(r, "test:map" + std::to_string(i), SIDE, TextureUsage::Color, white);
            }
        }
        if (after < 1) return;
        const uint32_t left = screen.readiness().uploads;
        owed.push_back(left);
        if (left > 0 && !screen.game().engine().sceneChange().arrival().waiting()) coveredWhileOwed = false;
        if (left == 0) screen.finish();
    }, 16);

    REQUIRE(owed.size() > 2u);
    uint32_t most = 0;
    for (size_t i = 1; i < owed.size(); ++i) {
        CHECK(owed[i] <= owed[i - 1]);
        most = std::max(most, owed[i - 1] - owed[i]);
    }
    // How many a frame takes is what they cost there, said and not checked.
    std::printf("  %u textures: up in %zu frames, %u in one at the most\n", TEXTURES, owed.size(), most);
    CHECK(owed.back() == 0u);
    CHECK(coveredWhileOwed);
}

TEST("a world keeps its loading screen until each mesh and map of it has loaded and is up, its maps in a page made for them all") {
    Arriving arrival;
    Screen& screen     = arrival.screen;
    ResourceManager& r = screen.resources();
    // As the loader names them before their files are decoded: in the graph, with nothing in them.
    const auto decoding = [&](auto asset, const std::string& name) {
        asset.loading = true;
        return r.add(std::move(asset), name);
    };
    const auto color = [] {
        TextureAsset map;
        map.params.internalFormat = inferInternalFormat(4, TextureUsage::Color);
        return map;
    };
    const auto mapped = [&](const std::string& name, TextureHandle map) {
        MaterialAsset look;
        look.albedoTexture = map;
        return r.add(std::move(look), name);
    };
    TextureHandle map, layerMap;
    MeshHandle plant, further;
    const auto dot = [&] {
        TextureAsset texel = color();
        texel.params.width  = 1;
        texel.params.height = 1;
        texel.pixelData.assign(4, 255);
        return texel;
    };
    const auto build = [&] {
        Scene& scene = screen.scene();
        yard(scene, r);
        r.add(dot(), "test:read_first");
        map      = decoding(color(), "test:map");
        layerMap = decoding(color(), "test:layer_map");
        plant    = decoding(MeshAsset{}, "test:plant");
        further  = decoding(MeshAsset{}, AssetName::level("test:plant", 1));
        place(scene, Shapes(r).cube, mapped("test:mapped", map), {2.0f, 0.5f, 0.0f});

        TerrainAsset land;
        land.resolution = TerrainAsset::MIN_RESOLUTION;
        land.size       = 16.0f;
        land.heights.assign(static_cast<size_t>(land.resolution) * land.resolution, -0.5f);
        land.weights.assign(land.heights.size() * TerrainAsset::WEIGHTS_PER_VERTEX, 0);
        for (size_t v = 0; v < land.heights.size(); ++v) land.weights[v * TerrainAsset::WEIGHTS_PER_VERTEX] = 255;
        land.layers[0] = mapped("test:layer", layerMap);
        TerrainFoliage grass;
        grass.parts = {{plant, material(r, "test:leaf", {0.2f, 0.5f, 0.15f}), glm::mat4(1.0f)}};
        grass.density.assign(land.heights.size(), 255);
        land.foliage = {grass};
        const EntityId ground = scene.createEntity();
        scene.add(ground, Transform{});
        scene.add(ground, Terrain{r.add(std::move(land), "test:land"), true});
    };
    const auto fill = [&](TextureHandle texture) {
        TextureAsset read = dot();
        REQUIRE(r.swapValue(texture, read));
    };
    // As the loader lands a mesh, with its levels.
    const auto shape = [&](MeshHandle mesh, const std::vector<MeshHandle>& levels) {
        MeshAsset cube = engineShape(EngineShapes::CUBE);
        cube.levels    = levels;
        cube.drawnFrom = 4.0f;
        REQUIRE(r.swapValue(mesh, cube));
    };
    struct Late {
        const char*           what;
        std::function<void()> land;
    };
    const Late late[] = {
        {"a material's map", [&] { fill(map); }},
        {"a terrain layer's map", [&] { fill(layerMap); }},
        {"a plant's mesh", [&] { shape(plant, {further}); }},
        {"a further level of the plant's mesh", [&] { shape(further, {}); }},
    };
    const auto up = [&](auto handle) { return screen.gl().isUploaded(handle, r.get(handle).version()); };

    // Each lands once all else rests two frames running, as ArrivalStages::miscounted judges: no frame work wanted, no bake or sky's light under way.
    size_t landed = 0;
    int rested = 0;
    bool whole = false;  // Whether each was up as the screen lifted.
    arrival.play([&] { yard(screen.scene(), r); }, build, [&](int) {
        if (!arrival.covered()) {
            whole = up(map) && up(layerMap) && up(plant) && up(further);
            return true;
        }
        if (landed == std::size(late)) return false;
        const bool rests = screen.game().engine().work().rests() && screen.readiness().rests;
        rested = rests ? rested + 1 : 0;
        if (rested < 2) return false;
        const ArrivalStages* arriving = screen.game().engine().sceneChange().arriving();
        REQUIRE(arriving != nullptr);
        std::printf("  the screen waits for %u loads, then %s lands\n", arriving->left(), late[landed].what);
        CHECK(arriving->stage() == ArrivalStages::Stage::Loads);
        CHECK(arriving->left() == std::size(late) - landed);
        // One that the game asks for meanwhile is no part of the world, and holds nothing up though it never lands.
        if (landed == 0) decoding(color(), "test:asked_meanwhile");
        late[landed++].land();
        rested = 0;
        return false;
    });

    CHECK(landed == std::size(late));
    REQUIRE(whole);
    // One page for the two that landed apart and the one that was there before them, and no layer empty.
    const GLAssetMirror& mirror = screen.gl().mirror();
    CHECK(mirror.getTexture(map)->place().page == mirror.getTexture(layerMap)->place().page);
    CHECK(mirror.texturePages().layersOf(GLTexturePages::kindOf(dot().params)) == 3u);
}
