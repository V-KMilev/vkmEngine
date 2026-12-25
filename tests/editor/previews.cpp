// The asset previews without a GPU: when a picture is drawn again, what it is made of, and the ones kept on disk.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>
#include <imgui.h>
#include <imgui_internal.h>

#include "actions/create_entity.h"
#include "actions/prefab_actions.h"
#include "chrome/dialog/place_prefab_dialog.h"
#include "core/frame/pose_buffer.h"
#include "core/frame_work.h"
#include "core/frame/terrain_frame.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "decoded_image.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/engine_assets.h"
#include "io/asset/material_file.h"
#include "io/project/roots.h"
#include "io/scene/prefab.h"
#include "io/scene/scene_file.h"
#include "panels/asset_browser/asset_browser_panel.h"
#include "preview/asset_pictures.h"
#include "preview/kept_pictures.h"
#include "preview/preview_assets.h"
#include "preview/preview_cache.h"
#include "preview/preview_framing.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "session/asset/asset_writes.h"
#include "system/async_loader/async_loader_system.h"
#include "undo/command_stack.h"

#include "cook/cook.h"

#include "editor/desk.h"
#include "harness/art.h"
#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/gltf.h"
#include "harness/scratch.h"
#include "harness/workers.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

FrameWork::TimePoint g_now;

FrameWork::TimePoint now() { return g_now; }

const CommandStack g_history;

// A frame of the pictures as the engine and EditorSystem begin one: the frame's work, then the cache's.
void beginFrame(
    FrameWork& work,
    PreviewCache& cache,
    const CommandStack& history = g_history,
    bool playing = false
) {
    work.beginFrame(now(), 0.0f, false);
    cache.onFrameBegin(work, history, playing);
}

constexpr double SHARE = double(FrameWork::PLAY_SHARE) * double(FrameWork::DEFAULT_REFRESH);

// Its texture handles are past 32 bits, as another backend's may be.
class CountingPreviews : public NoPreviews {
    public:
        static constexpr GpuTextureId FIRST_TEXTURE = GpuTextureId(1) << 40;

    public:
        CountingPreviews() = default;
        ~CountingPreviews() override = default;

        CountingPreviews(const CountingPreviews& other) = delete;
        CountingPreviews& operator=(const CountingPreviews& other) = delete;

        CountingPreviews(CountingPreviews && other) = delete;
        CountingPreviews& operator=(CountingPreviews && other) = delete;

    public:
        GpuTextureId renderPreview(const PreviewRequest& request, const ResourceManager&) override {
            g_now += std::chrono::duration_cast<std::chrono::steady_clock::duration>(m_cost);
            m_textures[request.key] = FIRST_TEXTURE + m_drawn++;
            return m_textures[request.key];
        }

        GpuTextureId previewTexture(uint64_t key) const override {
            const auto it = m_textures.find(key);
            return it == m_textures.end() ? 0 : it->second;
        }

        void releasePreview(uint64_t key) override { m_textures.erase(key); }

        uint64_t previewLook(bool sky) const override {
            return sky ? m_sun : 0;
        }

        void moveSun() { ++m_sun; }

        void cost(double seconds) { m_cost = std::chrono::duration<double>(seconds); }

        int drawn() const { return m_drawn; }

    private:
        std::chrono::duration<double>    m_cost{0.0};
        int                              m_drawn = 0;
        uint64_t                         m_sun   = 0;
        std::map<uint64_t, GpuTextureId> m_textures;
};

// Each picture stays under its key, as in the backend.
class FigurePictures : public NoPreviews {
    public:
        FigurePictures() = default;
        ~FigurePictures() override = default;

        FigurePictures(const FigurePictures& other) = delete;
        FigurePictures& operator=(const FigurePictures& other) = delete;

        FigurePictures(FigurePictures && other) = delete;
        FigurePictures& operator=(FigurePictures && other) = delete;

    public:
        GpuTextureId renderPreview(const PreviewRequest& request, const ResourceManager& resources) override {
            ++m_drawn;
            if (!figureStands(resources, request.draws)) ++m_dead;
            m_kept.insert(request.key);
            return PICTURE;
        }

        GpuTextureId previewTexture(uint64_t key) const override { return m_kept.count(key) > 0 ? PICTURE : 0; }

        int drawn() const { return m_drawn; }
        int dead() const { return m_dead; }

    private:
        static constexpr GpuTextureId PICTURE = 1;

        std::set<uint64_t> m_kept;
        int                m_drawn = 0;
        int                m_dead  = 0;
};

// A picture that is read comes back at the next collectPicture as it was when it was asked for, as one from a GPU comes some frames later (hold).
class KeepingPreviews : public NoPreviews {
    public:
        KeepingPreviews() = default;
        ~KeepingPreviews() override = default;

        KeepingPreviews(const KeepingPreviews& other) = delete;
        KeepingPreviews& operator=(const KeepingPreviews& other) = delete;

        KeepingPreviews(KeepingPreviews && other) = delete;
        KeepingPreviews& operator=(KeepingPreviews && other) = delete;

    public:
        GpuTextureId renderPreview(const PreviewRequest& request, const ResourceManager&) override {
            ++m_drawn;
            const size_t bytes = static_cast<size_t>(request.width) * request.height * 4;
            m_pictures[request.key].assign(bytes, static_cast<uint8_t>(m_drawn));
            return textureOf(request.key);
        }

        GpuTextureId uploadPicture(uint64_t key, uint32_t, const std::vector<uint8_t>& pixels) override {
            ++m_laid;
            m_pictures[key] = pixels;
            return textureOf(key);
        }

        bool readPicture(uint64_t key) override {
            const auto it = m_pictures.find(key);
            if (it == m_pictures.end()) return false;
            ++m_reads;
            m_reading.push_back({key, PreviewCache::THUMB_SIZE, it->second});
            return true;
        }

        bool collectPicture(PictureRead& read) override {
            if (m_held || m_reading.empty()) return false;
            read = std::move(m_reading.front());
            m_reading.pop_front();
            return true;
        }

        GpuTextureId previewTexture(uint64_t key) const override {
            return m_pictures.count(key) != 0 ? textureOf(key) : 0;
        }

        void releasePreview(uint64_t key) override { m_pictures.erase(key); }
        void releaseAllPreviews() override { m_pictures.clear(); }

        const std::vector<uint8_t>& pictureOf(uint64_t key) { return m_pictures[key]; }

        void hold(bool held) { m_held = held; }

        int drawn() const { return m_drawn; }
        int laid() const { return m_laid; }
        int reads() const { return m_reads; }

    private:
        static GpuTextureId textureOf(uint64_t key) { return key + 1; }

    private:
        int                                      m_drawn = 0;
        int                                      m_laid  = 0;
        int                                      m_reads = 0;
        bool                                     m_held  = false;
        std::map<uint64_t, std::vector<uint8_t>> m_pictures;
        std::deque<PictureRead>                  m_reading;
};

PreviewRequest drawing(uint64_t key, MeshHandle mesh, MaterialHandle material) {
    PreviewRequest request;
    request.key   = key;
    request.draws = {{mesh, material}};
    return request;
}

// A worker is held only once its earlier work has ended.
void diskDone() { HeldWorkers{}; }

// Two chunks to a side, under one layer.
TerrainHandle addYard(ResourceManager& resources) {
    TerrainAsset yard;
    yard.resolution = 2 * TerrainChunks::CELLS + 1;
    yard.size       = 32.0f;
    const size_t vertices = static_cast<size_t>(yard.resolution) * yard.resolution;
    yard.heights.assign(vertices, 0.0f);
    yard.weights.assign(vertices * TerrainAsset::WEIGHTS_PER_VERTEX, 0);
    yard.layers[0] = resources.add(MaterialAsset{}, "grass");
    return resources.add(std::move(yard), "terrains/yard.terrain");
}

} // namespace

TEST("a preview draws again only when what it shows changes, and its texture comes back whole") {
    ResourceManager resources;
    const MeshHandle cube = resources.add(engineShape(EngineShapes::CUBE), "mesh:cube");
    const MaterialHandle plain = resources.add(MaterialAsset{}, "plain");
    CountingPreviews hooks;
    PreviewCache     cache(hooks);
    const uint64_t key = PreviewCache::viewportKey(AssetType::Mesh, cube.key);

    const GpuTextureId first = cache.viewport(resources, drawing(key, cube, plain), 1);
    CHECK(first == CountingPreviews::FIRST_TEXTURE);
    CHECK(cache.viewport(resources, drawing(key, cube, plain), 1) == first);
    CHECK(hooks.drawn() == 1);
    cache.viewport(resources, drawing(key, cube, plain), 2);
    CHECK(hooks.drawn() == 2);
}

TEST("a thumbnail is drawn only when it is out of date: as many a frame as its share holds, one that is dearer alone, and again when what it is made of moves") {
    ResourceManager resources;
    const MeshHandle cube = resources.add(engineShape(EngineShapes::CUBE), "mesh:cube");
    const MaterialHandle plain = resources.add(MaterialAsset{}, "plain");
    const uint64_t thumbnail = PreviewCache::thumbnailKey(AssetType::Mesh, cube.key.index);
    CHECK(thumbnail != PreviewCache::viewportKey(AssetType::Mesh, cube.key));
    CHECK(thumbnail != PreviewCache::thumbnailKey(AssetType::Material, cube.key.index));
    const auto key = [](uint32_t id) { return PreviewCache::thumbnailKey(AssetType::Mesh, id); };

    // The pictures drawn after each of four frames, in which eight tiles ask.
    const auto drawnBy = [&](double cost) {
        FrameWork        work(&now);
        CountingPreviews hooks;
        PreviewCache     cache(hooks);
        hooks.cost(cost);
        int figures = 0;
        const auto figure = [&]() -> std::vector<PreviewDraw> {
            ++figures;
            return {{cube, plain}};
        };
        std::vector<int> drawn;
        for (int frame = 0; frame < 4; ++frame) {
            beginFrame(work, cache);
            for (uint32_t id = 1; id <= 8; ++id) cache.thumbnail(resources, key(id), 1, figure, {});
            drawn.push_back(hooks.drawn());
        }
        // The figure of a tile that waits is not made.
        CHECK(figures == hooks.drawn());

        beginFrame(work, cache);
        cache.thumbnail(resources, key(1), 1, figure, {});
        CHECK(hooks.drawn() == drawn.back());
        cache.thumbnail(resources, key(1), 2, figure, {});
        CHECK(hooks.drawn() == drawn.back() + 1);
        return drawn;
    };
    CHECK(drawnBy(SHARE / 16.0) == std::vector<int>({8, 8, 8, 8}));
    CHECK(drawnBy(4.0 * SHARE) == std::vector<int>({1, 2, 3, 4}));
}

TEST("a tile with nothing to draw yet, its mesh or its texture still decoding, is not drawn and leaves the frame's picture to the next, and has its own once it lands") {
    ResourceManager resources;
    const MeshHandle cube = resources.add(engineShape(EngineShapes::CUBE), "mesh:cube");
    const MaterialHandle plain = resources.add(MaterialAsset{}, "plain");
    MeshAsset stub;
    stub.loading = true;
    const MeshHandle mesh = resources.add(std::move(stub), "mesh:decoding");
    TextureAsset undecoded;
    undecoded.loading = true;
    const TextureHandle image = resources.add(std::move(undecoded), "texture:decoding");

    FrameWork        work(&now);
    CountingPreviews hooks;
    PreviewCache     cache(hooks);
    hooks.cost(SHARE);
    const auto key = [](uint32_t id) { return PreviewCache::thumbnailKey(AssetType::Mesh, id); };
    const uint64_t texture = PreviewCache::thumbnailKey(AssetType::Texture, image.id());
    const auto tile = [&](uint32_t id, const std::vector<PreviewDraw>& draws) {
        return cache.thumbnail(resources, key(id), 1, [&] { return draws; }, {}) != 0;
    };
    beginFrame(work, cache);
    CHECK(!tile(1, {{cube, plain}, {mesh, plain}}));
    CHECK(!tile(2, {}));
    CHECK(hooks.drawn() == 0);
    CHECK(tile(3, {{cube, plain}}));
    CHECK(!tile(4, {{cube, plain}}));
    beginFrame(work, cache);
    CHECK(cache.texturePicture(resources, texture, 1, image) == 0);
    CHECK(tile(4, {{cube, plain}}));
    resources.edit(mesh).loading = false;
    resources.commit(mesh);
    beginFrame(work, cache);
    CHECK(tile(1, {{cube, plain}, {mesh, plain}}));
    CHECK(hooks.drawn() == 3);
}

TEST("a preview in the studio stands when the scene's light moves, and one under its sky draws again") {
    ResourceManager resources;
    const MeshHandle cube = resources.add(engineShape(EngineShapes::CUBE), "mesh:cube");
    const MaterialHandle plain = resources.add(MaterialAsset{}, "plain");
    CountingPreviews hooks;
    PreviewCache     cache(hooks);

    PreviewRequest studio = drawing(PreviewCache::viewportKey(AssetType::Mesh, cube.key), cube, plain);
    PreviewRequest sky    = drawing(PreviewCache::viewportKey(AssetType::Material, plain.key), cube, plain);
    sky.sky = true;
    cache.viewport(resources, studio, 1);
    cache.viewport(resources, sky, 1);
    REQUIRE(hooks.drawn() == 2);

    hooks.moveSun();
    cache.viewport(resources, studio, 1);
    CHECK(hooks.drawn() == 2);
    cache.viewport(resources, sky, 1);
    CHECK(hooks.drawn() == 3);
}

TEST("a framed box reaches four fifths of the picture and no further, whatever its shape") {
    const PreviewFraming       start;
    const PreviewFraming::Axes view = PreviewFraming::axes(start.yawDeg, start.pitchDeg);
    const float down = std::tan(glm::radians(PreviewFraming::FIELD_DEGREES * 0.5f));

    const glm::vec3 shapes[] = {{1.0f, 1.0f, 1.0f}, {0.1f, 4.0f, 0.1f}, {6.0f, 0.2f, 1.0f}, {0.5f, 0.5f, 9.0f}};
    const float aspects[] = {1.0f, 1.6f};
    for (const glm::vec3& half : shapes) {
        for (const float aspect : aspects) {
            const Math::AABB box{glm::vec3(3.0f) - half, glm::vec3(3.0f) + half};
            const float stand = PreviewFraming::framedDistance(box, aspect);

            // How far each corner is from the picture's middle, where 1 is the picture's edge.
            float reach = 0.0f;
            for (int corner = 0; corner < 8; ++corner) {
                const glm::vec3 signs(
                    (corner & 1) ? 1.0f : -1.0f,
                    (corner & 2) ? 1.0f : -1.0f,
                    (corner & 4) ? 1.0f : -1.0f
                );
                const glm::vec3 point = half * signs;
                const float     depth = stand - glm::dot(point, view.back);
                REQUIRE(depth > 0.0f);
                reach = std::max(reach, std::abs(glm::dot(point, view.right)) / (depth * down * aspect));
                reach = std::max(reach, std::abs(glm::dot(point, view.up)) / (depth * down));
            }
            CHECK(std::abs(reach - PreviewFraming::FILL) < 1e-3f);
        }
    }
}

TEST("a material's sphere reaches about seven tenths of the picture") {
    // The edge of a sphere is where a line from the eye touches it.
    const float radius = 0.5f;
    const Math::AABB box{glm::vec3(-radius), glm::vec3(radius)};
    const float stand = SPHERE_FRAMED * PreviewFraming::framedDistance(box, 1.0f);
    const float down  = std::tan(glm::radians(PreviewFraming::FIELD_DEGREES * 0.5f));
    const float reach = std::tan(std::asin(radius / stand)) / down;
    CHECK(std::abs(reach - 0.7f) < 0.02f);
}

TEST("a flat thing is looked at from higher, so that it reads") {
    const Math::AABB slab{{-2.0f, 0.0f, -2.0f}, {2.0f, 0.1f, 2.0f}};
    const Math::AABB post{{-0.1f, 0.0f, -0.1f}, {0.1f, 3.0f, 0.1f}};
    CHECK(PreviewFraming::pitchFor(slab) == PreviewFraming::FLAT_PITCH);
    CHECK(PreviewFraming::pitchFor(post) == PreviewFraming{}.pitchDeg);
}

TEST("a framing hands the backend plain values: the eye at its framed distance, the studio's lights swung, the backdrop or the sky") {
    const Math::AABB box{glm::vec3(-1.0f, 0.0f, -1.0f), glm::vec3(1.0f, 2.0f, 1.0f)};
    PreviewRequest request;
    request.width  = 320;
    request.height = 200;

    PreviewFraming framing;
    framing.frame(box, 1.5f);
    framing.apply(request, box);
    const float stand = 1.5f * PreviewFraming::framedDistance(box, 320.0f / 200.0f);
    CHECK_NEAR(glm::distance(request.camera.position, box.center()), stand, 1e-3f);
    CHECK(!request.sky);
    REQUIRE(!request.lights.empty());

    const std::vector<LightData> still = request.lights;
    framing.lightYawDeg = 90.0f;
    framing.background  = PreviewBackground::Gray;
    PreviewRequest swung = request;
    framing.apply(swung, box);
    for (size_t i = 0; i < still.size(); ++i) {
        const glm::vec3& before = still[i].direction;
        const glm::vec3& after  = swung.lights[i].direction;
        CHECK_NEAR(after.y, before.y, 1e-5f);
        CHECK_NEAR(glm::dot(after, before), before.y * before.y, 1e-4f);
    }
    CHECK(glm::length(swung.backdrop.edge - request.backdrop.edge) > 0.1f);
    framing.background = PreviewBackground::Sky;
    framing.apply(swung, box);
    CHECK(swung.sky);
}

TEST("a sound's picture tells a click from an ambience: a bar falling away, and a level band") {
    const uint32_t rate = 8000;
    const auto sound = [&](size_t loud, int16_t amplitude) {
        std::vector<int16_t> samples(rate, 0);
        for (size_t i = 0; i < loud; ++i) samples[i] = static_cast<int16_t>(i % 2 ? amplitude : -amplitude);
        AudioClipAsset clip;
        REQUIRE(Vkm::Audio::Clip::make(rate, 1, std::move(samples), clip) == "");
        return clip;
    };
    const AudioClipAsset click    = sound(300, 20000);
    const AudioClipAsset ambience = sound(rate, 3000);

    // The pixels in column x that the bar there covers. The first and the last bar are at the picture's two edges.
    const uint32_t side = 64;
    const auto covered = [&](const std::vector<uint8_t>& pixels, uint32_t x) {
        int rows = 0;
        for (uint32_t y = 0; y < side; ++y) {
            const uint8_t red = pixels[(static_cast<size_t>(y) * side + x) * 4];
            rows += red > 120 ? 1 : 0;
        }
        return rows;
    };
    const std::vector<uint8_t> clicked = soundPicture(click, side);
    const std::vector<uint8_t> steady  = soundPicture(ambience, side);
    REQUIRE(clicked.size() == static_cast<size_t>(side) * side * 4);
    CHECK(covered(clicked, 1) > 8 * covered(clicked, side - 2));
    CHECK(std::abs(covered(steady, 1) - covered(steady, side - 2)) <= 1);
    CHECK(covered(steady, side - 2) > covered(clicked, side - 2));
}

TEST("a skeleton's picture is a bone from each joint to its parent's, made again under the same mesh") {
    ResourceManager resources;
    SkeletonAsset   rig;
    rig.bones       = {{"root", -1}, {"spine", 0}, {"head", 1}};
    rig.bindPose    = {BonePose{}, BonePose{{0.0f, 1.0f, 0.0f}}, BonePose{{0.0f, 1.0f, 0.0f}}};
    rig.inverseBind = {
        glm::mat4(1.0f),
        glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -1.0f, 0.0f)),
        glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -2.0f, 0.0f)),
    };
    REQUIRE(findSkeletonFault(rig).empty());

    PoseBuffer        pose;
    const PreviewDraw figure = boneFigure(resources, rig, pose);
    REQUIRE(figure.mesh);
    const MeshAsset& bones = resources.get(figure.mesh);
    CHECK(bones.isHidden());
    CHECK(resources.get(figure.material).isHidden());
    CHECK(bones.vertices.size() == 2u * 8u * 3u);
    CHECK_NEAR(bones.bounds.min.y, 0.0f, 1e-4f);
    CHECK_NEAR(bones.bounds.max.y, 2.0f, 1e-4f);
    CHECK(boneFigure(resources, rig, pose).mesh == figure.mesh);
}

TEST("a clip's picture is made again as a mesh rigged to its skeleton is added, and goes with the last of them") {
    ResourceManager resources;
    SkeletonAsset   rig;
    rig.bones       = {{"root", -1}, {"spine", 0}};
    rig.bindPose    = {BonePose{}, BonePose{{0.0f, 1.0f, 0.0f}}};
    rig.inverseBind = {glm::mat4(1.0f), glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -1.0f, 0.0f))};
    REQUIRE(findSkeletonFault(rig).empty());
    resources.add(std::move(rig), "rig");
    AnimationClipAsset walk;
    walk.skeleton = "rig";
    walk.duration = 1.0f;
    walk.bones.resize(2);
    const AnimationClipHandle clip = resources.add(std::move(walk), "walk");
    const auto addRigged = [&](const std::string& name) {
        MeshAsset body = engineShape(EngineShapes::CUBE);
        body.skin.assign(body.vertices.size(), SkinVertex{{0, 0, 0, 0}, {255, 0, 0, 0}});
        body.skeleton = "rig";
        return resources.add(std::move(body), name);
    };
    const MeshHandle body = addRigged("body");

    FrameWork        work(&now);
    CountingPreviews hooks;
    PreviewCache     cache(hooks);
    const auto frame = [&] {
        beginFrame(work, cache);
        const uint64_t version = resources.get(clip).version();
        return assetPicture(cache, resources, AssetType::AnimationClip, clip.key, version);
    };
    REQUIRE(frame() != 0);
    frame();
    CHECK(hooks.drawn() == 1);

    const MeshHandle cape = addRigged("cape");
    frame();
    CHECK(hooks.drawn() == 2);

    resources.remove(body);
    resources.remove(cape);
    CHECK(frame() == 0);
    CHECK(hooks.drawn() == 2);
}

TEST("a terrain's picture is its chunks at their coarsest, under its layers, made again under the same assets") {
    ResourceManager     resources;
    const TerrainHandle terrain = addYard(resources);

    const std::vector<PreviewDraw> ground = terrainGround(resources, terrain);
    REQUIRE(ground.size() == 4u);
    const MaterialAsset& look = resources.get(ground[0].material);
    const auto& layers = resources.get(terrain).layers;
    CHECK(std::equal(look.layers.begin(), look.layers.end(), layers.begin()));
    CHECK(static_cast<bool>(look.layerWeights));
    for (const PreviewDraw& chunk : ground) {
        CHECK(chunk.material == ground[0].material);
        CHECK(resources.get(chunk.mesh).isHidden());
    }

    const std::vector<PreviewDraw> again = terrainGround(resources, terrain);
    REQUIRE(again.size() == ground.size());
    for (size_t c = 0; c < ground.size(); ++c) CHECK(again[c].mesh == ground[c].mesh);
}

TEST("a terrain's tile stays as it was while a stroke is held, from the frame of the press, and is drawn once when it ends") {
    ResourceManager     resources;
    const TerrainHandle yard = addYard(resources);
    FrameWork           work(&now);
    CountingPreviews    hooks;
    PreviewCache        cache(hooks);
    CommandStack        history;
    const auto pictured = [&] {
        const uint64_t version = resources.get(yard).version();
        return assetPicture(cache, resources, AssetType::Terrain, yard.key, version);
    };

    // A tile that has no picture yet does not wait.
    beginFrame(work, cache, history);
    history.beginGesture();
    REQUIRE(pictured() != 0);
    for (int dab = 0; dab < 3; ++dab) {
        resources.edit(yard).heights.front() += 1.0f;
        resources.commit(yard);
        pictured();
        beginFrame(work, cache, history);
    }
    CHECK(hooks.drawn() == 1);

    history.endGesture();
    for (int frame = 0; frame < 3; ++frame) {
        beginFrame(work, cache, history);
        pictured();
    }
    CHECK(hooks.drawn() == 2);
}

TEST("a prefab's picture draws its meshes where it stands them, and a file that does not read draws nothing") {
    openProject();
    ResourceManager resources;
    const MeshHandle cube = resources.add(engineShape(EngineShapes::CUBE), "test:cube");
    const MaterialHandle plain = resources.add(MaterialAsset{}, "assets/materials/plain.material");

    Scene authoring;
    const EntityId stand = authoring.createEntity();
    authoring.add(stand, Transform{});
    for (const glm::vec3& at : {glm::vec3(2.0f, 0.0f, 0.0f), glm::vec3(0.0f, 3.0f, 0.0f)}) {
        const EntityId block = authoring.createEntity();
        Transform placed;
        placed.position = at;
        authoring.add(block, placed);
        authoring.add(block, Mesh{cube, plain});
        HierarchyOperations::setParent(authoring, block, stand);
    }
    REQUIRE(Prefab::save(authoring, stand, "prefabs/blocks.json", resources));

    const std::vector<PreviewDraw> figure = prefabFigure(resources, "prefabs/blocks.json");
    REQUIRE(figure.size() == 2u);
    float across = 0.0f;
    float up     = 0.0f;
    for (const PreviewDraw& draw : figure) {
        CHECK(draw.mesh == cube);
        across += draw.model[3].x;
        up     += draw.model[3].y;
    }
    CHECK_NEAR(across, 2.0f, 1e-5f);
    CHECK_NEAR(up, 3.0f, 1e-5f);
    CHECK(prefabFigure(resources, "prefabs/none.json").empty());
}

TEST("a prefab's picture is drawn again when its figure has a mesh or a material in the slot of one that went") {
    ResourceManager  resources;
    FrameWork        work(&now);
    CountingPreviews hooks;
    PreviewCache     cache(hooks);
    const auto drawnWith = [&](MeshHandle mesh, MaterialHandle material) {
        beginFrame(work, cache);
        prefabPicture(cache, resources, "prefabs/post.json", {{mesh, material}});
        return hooks.drawn();
    };
    const MeshHandle post = resources.add(engineShape(EngineShapes::CUBE), "mesh:post");
    const MaterialHandle plain = resources.add(MaterialAsset{}, "plain");
    CHECK(drawnWith(post, plain) == 1);
    CHECK(drawnWith(post, plain) == 1);

    resources.remove(post);
    const MeshHandle ball = resources.add(engineShape(EngineShapes::SPHERE), "mesh:ball");
    REQUIRE(ball.id() == post.id());
    CHECK(drawnWith(ball, plain) == 2);

    resources.remove(plain);
    const MaterialHandle red = resources.add(MaterialAsset{}, "red");
    REQUIRE(red.id() == plain.id());
    CHECK(drawnWith(ball, red) == 3);
}

TEST("a prefab's tile whose figure lost an asset is pictured once its figure is built again, never of the asset let go") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    FigurePictures hooks;
    PreviewCache previews(hooks);
    FrameWork work([] { return FrameWork::TimePoint(); });
    EditorContext ec{
        {
            desk.ec.frame,
            desk.state,
            desk.ec.cameraController,
            hooks,
            desk.ec.audioSystem,
            desk.session,
            desk.play
        },
        desk.ec.renderSystem,
        previews,
        desk.assetUsers
    };
    Pointer pointer;
    AssetBrowserPanel panel;
    // As EditorSystem does: first begin the frame of the pictures, then draw the panel.
    const auto frame = [&] {
        beginFrame(work, previews, desk.state.document.commands, true);
        pointer.frame([&] { panel.draw(ec); });
    };

    ImGuiID prefabs = 0;
    pointer.frame([&] {
        panel.draw(ec);
        ImGui::BeginChild("##abRail");
        ImGui::PushID("Prefabs");
        prefabs = ImGui::GetID("##row");
        ImGui::PopID();
        ImGui::EndChild();
    });
    ImGui::ActivateItemByID(prefabs);
    frame();

    const EntityId crate = EditorActions::createEntity(desk.ec, EditorActions::EntityKind::Cube);
    desk.state.document.commands.endGesture();
    REQUIRE(EditorActions::saveAsPrefab(desk.ec, crate));
    frame();
    REQUIRE(hooks.drawn() == 1);

    // Not a prefab, and listed first. Its tile uses up the one figure that a frame may build. Changing the document makes the panel list the files again.
    writeText(Roots::prefabs() / (std::string("0") + SCENE_EXTENSION), "not a prefab");
    EditorActions::createEntity(desk.ec, EditorActions::EntityKind::Empty);
    desk.state.document.commands.endGesture();
    // As when loading a world drops what that world does not use.
    desk.resources().remove(desk.scene().get<Mesh>(crate).mesh);
    frame();
    CHECK(hooks.dead() == 0);
    CHECK(hooks.drawn() == 1);

    // The next frame builds the prefab's figure with the mesh read anew, and draws its picture once the mesh has landed.
    frame();
    CHECK(hooks.dead() == 0);
    REQUIRE(awaitAsyncLoads(desk.resources()));
    frame();
    CHECK(hooks.dead() == 0);
    CHECK(hooks.drawn() == 2);
}

TEST("Create > Prefab's picker pictures a prefab whose figure lost an asset of its figure built again, never of the asset let go") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    FigurePictures hooks;
    PreviewCache previews(hooks);
    FrameWork work([] { return FrameWork::TimePoint(); });
    EditorContext ec{
        {
            desk.ec.frame,
            desk.state,
            desk.ec.cameraController,
            hooks,
            desk.ec.audioSystem,
            desk.session,
            desk.play
        },
        desk.ec.renderSystem,
        previews,
        desk.assetUsers
    };
    Pointer pointer;
    PlacePrefabDialog dialog;
    // As EditorSystem does: first begin the frame of the pictures, then draw the dialog.
    const auto frame = [&] {
        beginFrame(work, previews, desk.state.document.commands, true);
        pointer.frame([&] { dialog.draw(ec); });
    };

    const EntityId crate = EditorActions::createEntity(desk.ec, EditorActions::EntityKind::Cube);
    desk.state.document.commands.endGesture();
    REQUIRE(EditorActions::saveAsPrefab(desk.ec, crate));
    desk.state.shell.requests.post(Request::PlacePrefab);
    frame();
    REQUIRE(hooks.drawn() == 1);

    // As when loading a world drops what that world does not use. The next frame builds the prefab's figure with the mesh read anew.
    desk.resources().remove(desk.scene().get<Mesh>(crate).mesh);
    frame();
    CHECK(hooks.dead() == 0);
    REQUIRE(awaitAsyncLoads(desk.resources()));
    frame();
    CHECK(hooks.dead() == 0);
    CHECK(hooks.drawn() == 2);
}

TEST("a kept picture is a PNG any reader opens and a JSON file of what it was drawn from, and a PNG rewritten or cut short is none") {
    openProject();
    PictureMaking making;
    making.look    = 7;
    making.sources = {
        {AssetType::Mesh, "assets/crate.gltf:mesh0", 11},
        {AssetType::Material, "assets/crate.gltf:mat0", 12}
    };
    const uint32_t side = 4;
    std::vector<uint8_t> pixels(static_cast<size_t>(side) * side * 4);
    for (size_t i = 0; i < pixels.size(); ++i) pixels[i] = static_cast<uint8_t>(i * 7);

    const KeptFiles files = KeptPictures::encode(making, side, pixels);
    REQUIRE(!files.png.empty());
    const std::optional<KeptPicture> read = KeptPictures::decode(files);
    REQUIRE(read.has_value());
    CHECK(read->side == side);
    CHECK(read->pixels == pixels);
    CHECK(read->making.look == making.look);
    CHECK(read->making.sources == making.sources);

    // An ordinary image reader reads the rows the right way up.
    const std::filesystem::path written = scratch() / "kept.png";
    std::ofstream(written, std::ios::binary).write(
        reinterpret_cast<const char*>(files.png.data()),
        static_cast<std::streamsize>(files.png.size())
    );
    const DecodedImage plain = decodeImageRGBA(written.string());
    REQUIRE(plain.isValid());
    CHECK(plain.pixels == pixels);

    // The JSON describes only the PNG it was written with.
    KeptFiles cut = files;
    cut.png.resize(files.png.size() / 2);
    CHECK(!KeptPictures::decode(cut).has_value());
    std::vector<uint8_t> other = pixels;
    other.front() ^= 0xff;
    KeptFiles rewritten = files;
    rewritten.png = KeptPictures::encode(making, side, other).png;
    CHECK(!KeptPictures::decode(rewritten).has_value());
}

TEST("a kept picture fits while each asset it shows has the cooked key its table row holds") {
    openProject();
    AssetFolder& table = AssetFolder::project();
    table.open();
    const std::string crate = "assets/crate.glb:mesh0";
    const std::string wood  = "assets/materials/wood.material";
    table.addRows({{crate, {}, AssetType::Mesh, 1, {}}, {wood, {}, AssetType::Material, 3, {}}}, {});
    PictureMaking made;
    made.look    = 5;
    made.sources = {
        {AssetType::Mesh, crate, KeptPictures::keyInLibrary(AssetType::Mesh, crate)},
        {AssetType::Material, wood, KeptPictures::keyInLibrary(AssetType::Material, wood)},
    };
    CHECK(made.sources[0].key == 1u);
    CHECK(made.sources[1].key == 3u);
    CHECK(KeptPictures::keyInLibrary(AssetType::Mesh, "assets/barrel.glb:mesh0") == 0);
    CHECK(KeptPictures::keyInLibrary(AssetType::Material, crate) == 0);

    // For an asset in memory, everything the picture shows is compared.
    CHECK(KeptPictures::fits(made, made, true));
    PictureMaking other = made;
    other.sources[1].key += 1;
    CHECK(!KeptPictures::fits(made, other, true));

    // For an asset that is not in memory, only its own key is given. The other keys are checked against the table.
    PictureMaking own;
    own.look    = made.look;
    own.sources = {made.sources[0]};
    CHECK(KeptPictures::fits(made, own, false));
    own.look = 6;
    CHECK(!KeptPictures::fits(made, own, false));
    own.look = made.look;
    table.addRows({{wood, {}, AssetType::Material, 9, {}}}, {});
    CHECK(!KeptPictures::fits(made, own, false));
}

TEST("an asset in memory has its row's cooked key while it is what its cooked file holds, and an edited material none until saved and cooked again") {
    const std::filesystem::path root = openProject();
    setCooker(&Cook::cookAsset);
    AssetFolder& table = AssetFolder::project();
    table.open();
    ResourceManager resources;
    const std::string woodName = "assets/materials/wood.material";
    REQUIRE(writeMaterialFile(root / woodName, materialToJson(MaterialAsset{}, resources)));
    const MaterialHandle wood = loadAsset<MaterialAsset>(woodName, resources);
    REQUIRE(wood);
    const std::optional<TableRow> cooked = table.find(woodName, "");
    REQUIRE(cooked);
    CHECK(KeptPictures::keyInLibrary(AssetType::Material, woodName) == cooked->cooked);
    CHECK(KeptPictures::keyInMemory(AssetType::Material, resources.get(wood), resources) == cooked->cooked);

    // An edited material has no key until it is saved, because saving cooks the file it writes.
    resources.edit(wood).roughness = 0.125f;
    resources.commit(wood);
    CHECK(KeptPictures::keyInMemory(AssetType::Material, resources.get(wood), resources) == 0);
    REQUIRE(writeAssets(resources).materials);
    const std::optional<TableRow> recooked = table.find(woodName, "");
    REQUIRE(recooked);
    CHECK(recooked->cooked != cooked->cooked);
    CHECK(KeptPictures::keyInMemory(AssetType::Material, resources.get(wood), resources) == recooked->cooked);

    // A model's own material, unchanged since its file was read.
    Gltf gltf;
    const int cloth = gltf.add("materials", {
        {"name", "cloth"},
        {"pbrMetallicRoughness", {{"roughnessFactor", 0.7}}},
    });
    gltf.add("nodes", {{"mesh", addMesh(gltf, boxFaces({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}), cloth)}});
    gltf.add("scenes", {{"nodes", {0}}});
    writeText(root / "assets/chair.gltf", gltf.text());
    const MaterialHandle seat = loadAsset<MaterialAsset>("assets/chair.gltf:mat0", resources);
    REQUIRE(seat);
    const std::optional<TableRow> seatRow = table.find("assets/chair.gltf:mat0", "");
    REQUIRE(seatRow);
    CHECK(KeptPictures::keyInMemory(AssetType::Material, resources.get(seat), resources) == seatRow->cooked);

    // A texture's key is in the row of the use it was read for. Its name alone looks for the color use, which has no row here.
    writeImage(root / "assets/grain.png", 2, 2, 4, std::vector<uint8_t>(16, 90));
    const TextureUse    data  = {TextureUsage::Data, {}};
    const TextureHandle grain = loadTexture("assets/grain.png", data, resources);
    REQUIRE(awaitAsyncLoads(resources));
    const std::optional<TableRow> grainRow = table.find("assets/grain.png", data.spelled());
    REQUIRE(grainRow);
    CHECK(KeptPictures::keyInMemory(AssetType::Texture, resources.get(grain), resources) == grainRow->cooked);
    CHECK(KeptPictures::keyInLibrary(AssetType::Texture, "assets/grain.png") == 0);

    // The brushes change a terrain without marking it as edited.
    const TerrainHandle terrain = resources.add(TerrainAsset{}, "assets/terrain/yard.terrain");
    table.addRows({{"assets/terrain/yard.terrain", {}, AssetType::Terrain, 7, {}}}, {});
    CHECK(KeptPictures::keyInMemory(AssetType::Terrain, resources.get(terrain), resources) == 0);
}

TEST("a mesh whose file was cooked again has no key while it holds what the old file gave it, and the new one once that is read") {
    const std::filesystem::path root = openCookingProject();
    const std::filesystem::path file = root / "assets/box.glb";
    const auto box = [](float height) { return boxGlb({0.0f, 0.0f, 0.0f}, {1.0f, height, 1.0f}); };
    writeText(file, box(1.0f));
    const std::string name = "assets/box.glb:mesh0";
    ResourceManager resources;
    const MeshHandle mesh = loadAsset<MeshAsset>(name, resources);
    REQUIRE(mesh);
    REQUIRE(awaitAsyncLoads(resources));
    const auto key = [&](const ResourceManager& in, MeshHandle of) {
        return KeptPictures::keyInMemory(AssetType::Mesh, in.get(of), in);
    };
    const uint64_t first = KeptPictures::keyInLibrary(AssetType::Mesh, name);
    REQUIRE(first != 0);
    CHECK(key(resources, mesh) == first);

    saveAgain(file, [&] { writeText(file, box(3.0f)); });
    REQUIRE(Cook::cookFile(AssetFolder::project(), "assets/box.glb"));
    const uint64_t second = KeptPictures::keyInLibrary(AssetType::Mesh, name);
    REQUIRE(second != first);
    CHECK(key(resources, mesh) == 0);

    ResourceManager again;
    const MeshHandle read = loadAsset<MeshAsset>(name, again);
    REQUIRE(read);
    REQUIRE(awaitAsyncLoads(again));
    CHECK(key(again, read) == second);
}

TEST("a thumbnail drawn once is kept, then laid from the disk with nothing drawn, shown for an asset not in memory, and an edit not saved is drawn and not kept") {
    const std::filesystem::path root = openProject();
    AssetFolder& table = AssetFolder::project();
    table.open();
    ResourceManager resources;
    // What a cook leaves: each file's table rows, and a cooked material file that holds the same as memory.
    const std::string crateName = "assets/crate.glb:mesh0";
    const std::string woodName  = "assets/materials/wood.material";
    std::filesystem::create_directories(root / Roots::Folder::assets);
    const std::filesystem::path cube = engineDir() / EngineShapes::CUBE;
    REQUIRE(std::filesystem::copy_file(cube, root / Roots::Folder::assets / "crate.glb"));
    REQUIRE(writeMaterialFile(root / woodName, materialToJson(MaterialAsset{}, resources)));
    REQUIRE(Cook::cookFile(table, "assets/crate.glb"));
    REQUIRE(Cook::cookFile(table, woodName));
    const MeshHandle mesh     = resources.add(engineShape(EngineShapes::CUBE), crateName);
    const MaterialHandle wood = resources.add(MaterialAsset{}, woodName);
    resources.edit(mesh).setCooked(KeptPictures::keyInLibrary(AssetType::Mesh, crateName));

    FrameWork work(&now);
    const uint64_t key = PreviewCache::thumbnailKey(AssetType::Mesh, mesh.id());
    const auto figure = [&]() -> std::vector<PreviewDraw> { return {{mesh, wood}}; };
    const auto frame = [&](PreviewCache& cache, uint64_t stamp) {
        beginFrame(work, cache);
        cache.thumbnail(resources, key, stamp, figure, {{AssetType::Mesh, &resources.get(mesh)}});
        diskDone();
    };

    {
        KeepingPreviews hooks;
        PreviewCache    cache(hooks);
        for (int i = 0; i < 4; ++i) frame(cache, 1);
        CHECK(hooks.drawn() == 1);
        CHECK(hooks.reads() == 1);
        const std::filesystem::path kept = KeptPictures::pathOf(AssetType::Mesh, crateName);
        CHECK(std::filesystem::exists(kept));
        CHECK(std::filesystem::exists(KeptPictures::makingPathOf(kept)));
    }

    KeepingPreviews hooks;
    PreviewCache    cache(hooks);
    for (int i = 0; i < 3; ++i) frame(cache, 1);
    CHECK(hooks.drawn() == 0);
    CHECK(hooks.laid() == 1);
    const size_t texels = static_cast<size_t>(PreviewCache::THUMB_SIZE) * PreviewCache::THUMB_SIZE;
    CHECK(hooks.pictureOf(key) == std::vector<uint8_t>(texels * 4, 1));

    // The stamp changes but nothing the picture shows does, as when a map finishes loading.
    frame(cache, 2);
    CHECK(hooks.drawn() == 0);

    // For an asset that is not in memory the same picture shows, and it is asked for once.
    {
        KeepingPreviews shelf;
        PreviewCache    unloaded(shelf);
        const uint64_t away = PreviewCache::libraryKey(AssetType::Mesh, crateName);
        beginFrame(work, unloaded);
        CHECK(unloaded.libraryPicture(away, AssetType::Mesh, crateName) == 0);
        diskDone();
        beginFrame(work, unloaded);
        CHECK(unloaded.libraryPicture(away, AssetType::Mesh, crateName) != 0);
        CHECK(shelf.pictureOf(away) == hooks.pictureOf(key));
    }

    // An edit that is not saved draws the thumbnail again, and the new picture is not kept.
    resources.edit(wood).roughness = 0.125f;
    resources.commit(wood);
    for (int i = 0; i < 3; ++i) frame(cache, 3);
    CHECK(hooks.drawn() == 1);
    CHECK(hooks.reads() == 0);

    // The material has since changed on disk, so the kept picture of a mesh that is not in memory is not shown.
    MaterialAsset changed;
    changed.roughness = 0.75f;
    REQUIRE(writeMaterialFile(root / woodName, materialToJson(changed, resources)));
    REQUIRE(Cook::cookFile(table, woodName));
    KeepingPreviews shelf;
    PreviewCache    unloaded(shelf);
    const uint64_t away = PreviewCache::libraryKey(AssetType::Mesh, crateName);
    beginFrame(work, unloaded);
    unloaded.libraryPicture(away, AssetType::Mesh, crateName);
    diskDone();
    beginFrame(work, unloaded);
    CHECK(unloaded.libraryPicture(away, AssetType::Mesh, crateName) == 0);
    CHECK(shelf.laid() == 0);
}

TEST("a tile whose picture is on the disk waits for it and is never drawn, though each frame has room to ask for one alone") {
    openProject();
    AssetFolder& table = AssetFolder::project();
    table.open();
    ResourceManager resources;
    std::vector<MeshHandle> meshes;
    for (uint64_t cooked = 1; cooked <= 6; ++cooked) {
        const std::string name = "assets/crate" + std::to_string(cooked) + ".glb:mesh0";
        table.addRows({{name, {}, AssetType::Mesh, cooked, {}}}, {});
        meshes.push_back(resources.add(engineShape(EngineShapes::CUBE), name));
        resources.edit(meshes.back()).setCooked(cooked);
    }
    const MaterialHandle clay = neutralPreviewMaterial(resources);

    FrameWork work(&now);
    std::chrono::duration<double> cost{0.0};
    const auto frames = [&](PreviewCache& cache, int count) {
        for (int i = 0; i < count; ++i) {
            beginFrame(work, cache);
            for (const MeshHandle mesh : meshes) {
                const uint64_t key = PreviewCache::thumbnailKey(AssetType::Mesh, mesh.id());
                const auto figure = [&]() -> std::vector<PreviewDraw> {
                    g_now += std::chrono::duration_cast<FrameWork::TimePoint::duration>(cost);
                    return {{mesh, clay}};
                };
                cache.thumbnail(resources, key, 1, figure, {{AssetType::Mesh, &resources.get(mesh)}});
            }
            diskDone();
        }
    };
    {
        KeepingPreviews hooks;
        PreviewCache    cache(hooks);
        frames(cache, 4);
        REQUIRE(hooks.drawn() == 6);
    }

    // The second figure of a frame no longer fits in its share.
    cost = std::chrono::duration<double>(0.6 * SHARE);
    KeepingPreviews hooks;
    PreviewCache    cache(hooks);
    frames(cache, 8);
    CHECK(hooks.laid() == 6);
    CHECK(hooks.drawn() == 0);
}

TEST("an asset in the slot of one that went has no picture until its own is drawn, and the other's, back from the GPU by then, is not kept as its own") {
    openProject();
    AssetFolder& table = AssetFolder::project();
    table.open();
    const std::string crateName = "assets/crate.glb:mesh0";
    const std::string ballName  = "assets/ball.glb:mesh0";
    table.addRows({{crateName, {}, AssetType::Mesh, 1, {}}, {ballName, {}, AssetType::Mesh, 2, {}}}, {});

    // As the loader adds a mesh: its data lands later, and moves the version on.
    ResourceManager resources;
    const auto add = [&](const std::string& name, uint64_t cooked) {
        MeshAsset decoding = engineShape(EngineShapes::CUBE);
        decoding.loading = true;
        const MeshHandle mesh = resources.add(std::move(decoding), name);
        resources.edit(mesh).setCooked(cooked);
        return mesh;
    };
    const auto land = [&](MeshHandle mesh) {
        resources.edit(mesh).loading = false;
        resources.commit(mesh);
    };

    FrameWork       work(&now);
    KeepingPreviews hooks;
    PreviewCache    cache(hooks);
    const auto pictured = [&](MeshHandle mesh) {
        beginFrame(work, cache);
        const uint64_t     version = resources.get(mesh).version();
        const GpuTextureId picture = assetPicture(cache, resources, AssetType::Mesh, mesh.key, version);
        diskDone();
        return picture;
    };

    hooks.hold(true);
    const MeshHandle crate = add(crateName, 1);
    land(crate);
    for (int i = 0; i < 3; ++i) pictured(crate);
    REQUIRE(hooks.drawn() == 1);
    REQUIRE(hooks.reads() == 1);

    // As when the load of a scene drops what that scene does not use.
    resources.remove(crate);
    const MeshHandle ball = add(ballName, 2);
    REQUIRE(ball.id() == crate.id());
    CHECK(pictured(ball) == 0);
    land(ball);
    for (int i = 0; i < 3; ++i) pictured(ball);
    CHECK(hooks.drawn() == 2);
    CHECK(pictured(ball) != 0);

    hooks.hold(false);
    pictured(ball);
    CHECK(!std::filesystem::exists(KeptPictures::pathOf(AssetType::Mesh, ballName)));
}

TEST("a picture that cannot be written costs itself alone, said in the log, and the next is written once the folder takes it") {
    const std::filesystem::path root = openProject();
    // A file stands where the folder of cooked files would be, so nothing can be created under it.
    const std::filesystem::path cooked = root / Roots::Folder::cooked;
    std::ofstream(cooked) << "not a folder";
    AssetFolder& table = AssetFolder::project();
    table.open();

    // The table cannot be written either, so it holds the rows only in memory.
    ResourceManager resources;
    const auto add = [&](const char* shape, const char* name, uint64_t key) {
        table.addRows({{name, {}, AssetType::Mesh, key, {}}}, {});
        const MeshHandle mesh = resources.add(engineShape(shape), name);
        resources.edit(mesh).setCooked(key);
        return mesh;
    };
    const MeshHandle crate = add(EngineShapes::CUBE, "assets/crate.glb:mesh0", 1);
    const MeshHandle ball  = add(EngineShapes::SPHERE, "assets/ball.glb:mesh0", 2);
    const MeshHandle box   = add(EngineShapes::CUBE, "assets/box.glb:mesh0", 3);
    const MaterialHandle clay = neutralPreviewMaterial(resources);

    FrameWork       work(&now);
    KeepingPreviews hooks;
    PreviewCache    cache(hooks);
    const auto frames = [&](int count, const std::vector<MeshHandle>& shown) {
        for (int i = 0; i < count; ++i) {
            beginFrame(work, cache);
            diskDone();
            for (const MeshHandle mesh : shown) {
                const uint64_t key = PreviewCache::thumbnailKey(AssetType::Mesh, mesh.id());
                const auto figure = [&]() -> std::vector<PreviewDraw> { return {{mesh, clay}}; };
                cache.thumbnail(resources, key, 1, figure, {{AssetType::Mesh, &resources.get(mesh)}});
            }
            diskDone();
        }
    };

    frames(6, {crate, ball});
    CHECK(hooks.drawn() == 2);
    CHECK(hooks.reads() == 2);
    CHECK(!std::filesystem::exists(KeptPictures::folder()));
    // Once for each picture, and not again while its tile shows.
    CHECK(countInLog("Kept picture '") == 2);

    std::filesystem::remove(cooked);
    frames(4, {crate, ball, box});
    CHECK(hooks.drawn() == 3);
    const auto kept = [](const char* name) {
        const std::filesystem::path picture = KeptPictures::pathOf(AssetType::Mesh, name);
        return std::filesystem::exists(KeptPictures::makingPathOf(picture));
    };
    CHECK(kept("assets/box.glb:mesh0"));
    CHECK(!kept("assets/crate.glb:mesh0"));
}

TEST("a picture is kept in the project it was drawn in, though another is open by the time it is written") {
    const std::filesystem::path first = openProject("first");
    KeptPictures pictures;
    const PictureMaking making{1, {{AssetType::Mesh, "assets/crate.glb:mesh0", 1}}};
    const std::filesystem::path path = KeptPictures::pathOf(AssetType::Mesh, "assets/crate.glb:mesh0");
    HeldWorkers busy;
    pictures.write(making, 1, std::vector<uint8_t>(4, 200));

    openProject("second");
    busy.release();
    CHECK(std::filesystem::exists(path));
    CHECK(std::filesystem::exists(KeptPictures::makingPathOf(path)));
    CHECK(!std::filesystem::exists(KeptPictures::folder()));
}

TEST("a picture that plays is drawn every frame with room for it, and the tiles wait while it does") {
    ResourceManager resources;
    const MeshHandle cube = resources.add(engineShape(EngineShapes::CUBE), "mesh:cube");
    const MaterialHandle plain = resources.add(MaterialAsset{}, "plain");
    FrameWork        work(&now);
    CountingPreviews hooks;
    PreviewCache     cache(hooks);
    const auto tile = [&] {
        const uint64_t key = PreviewCache::thumbnailKey(AssetType::Mesh, cube.key.index);
        const auto figure = [&]() -> std::vector<PreviewDraw> { return {{cube, plain}}; };
        return cache.thumbnail(resources, key, 1, figure, {});
    };

    for (int frame = 0; frame < 3; ++frame) {
        beginFrame(work, cache);
        cache.reserve();
        CHECK(cache.playing(resources, drawing(0, cube, plain)) != 0);
        CHECK(tile() == 0);
    }
    CHECK(hooks.drawn() == 3);

    beginFrame(work, cache);
    CHECK(tile() != 0);

    // The frame has no room for another, so the last picture stays.
    hooks.cost(SHARE);
    beginFrame(work, cache);
    const GpuTextureId shown = cache.playing(resources, drawing(0, cube, plain));
    const int drawn = hooks.drawn();
    CHECK(shown != 0);
    CHECK(cache.playing(resources, drawing(0, cube, plain)) == shown);
    CHECK(hooks.drawn() == drawn);
}

TEST("a preview's shapes, its clay and its bone are the engine's files, whole at once and hidden, read again by a graph swapped in, and the project is given none") {
    const std::filesystem::path root = openProject();
    ResourceManager resources;
    const MeshHandle sphere = previewMesh(resources, PreviewShape::Sphere);
    REQUIRE(sphere);
    CHECK(!resources.get(sphere).loading);
    CHECK(resources.get(sphere).isHidden());
    const MeshAsset shape = engineShape(EngineShapes::SPHERE);
    CHECK(resources.get(sphere).vertices.size() == shape.vertices.size());
    CHECK(previewMesh(resources, PreviewShape::Sphere) == sphere);
    const MaterialHandle clay = neutralPreviewMaterial(resources);
    REQUIRE(clay);
    CHECK(resources.get(clay).isHidden());
    CHECK(resources.get(clay).roughness == 0.72f);
    const MaterialHandle bone = bonePreviewMaterial(resources);
    REQUIRE(bone);
    CHECK(bone != clay);
    CHECK(!std::filesystem::exists(root / Roots::Folder::assets));

    ResourceManager next;
    resources.swap(next);
    const MeshHandle plane = previewMesh(resources, PreviewShape::Plane);
    REQUIRE(plane);
    CHECK(!resources.get(plane).loading);
    CHECK(resources.get(plane).bounds.valid());
}
