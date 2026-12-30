// The asset previews without a GPU: when a picture is drawn again, what it is made of, and the ones kept on disk.

#include <atomic>
#include <chrono>
#include <deque>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include "actions/create_entity.h"
#include "actions/prefab_actions.h"
#include "chrome/dialog/place_prefab_dialog.h"
#include "core/frame/pose_buffer.h"
#include "core/frame_work.h"
#include "core/frame/terrain_frame.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "decoded_image.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/engine_assets.h"
#include "io/asset/asset_names.h"
#include "io/asset/material_file.h"
#include "io/json/json_file.h"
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
#include "resource/asset/mesh_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "session/asset/asset_writes.h"
#include "session/asset/editor_cook.h"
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

        void cost(double seconds) { m_cost = std::chrono::duration<double>(seconds); }

        int drawn() const { return m_drawn; }

    private:
        std::chrono::duration<double>    m_cost{0.0};
        int                              m_drawn = 0;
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
            for (const PreviewDraw& draw : request.draws) {
                if (!resources.isAlive(draw.mesh) || !resources.isAlive(draw.material)) ++m_dead;
            }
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

// A picture that is read comes back at the next collectPicture as it was when it was asked for.
class KeepingPreviews : public NoPreviews {
    public:
        KeepingPreviews() = default;
        ~KeepingPreviews() override = default;

        KeepingPreviews(const KeepingPreviews& other) = delete;
        KeepingPreviews& operator=(const KeepingPreviews& other) = delete;

        KeepingPreviews(KeepingPreviews && other) = delete;
        KeepingPreviews& operator=(KeepingPreviews && other) = delete;

    public:
        GpuTextureId renderPreview(const PreviewRequest& request, const ResourceManager& resources) override {
            ++m_drawn;
            for (const PreviewDraw& draw : request.draws) m_worn.insert(resources.get(draw.material).name());
            // No two rows next to each other are alike, so a picture that is upside down shows.
            const size_t row = static_cast<size_t>(request.width) * 4;
            std::vector<uint8_t>& pixels = m_pictures[request.key];
            pixels.resize(row * request.height);
            for (size_t i = 0; i < pixels.size(); ++i) pixels[i] = static_cast<uint8_t>(i % row + 7 * (i / row));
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
            if (m_reading.empty()) return false;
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

        int drawn() const { return m_drawn; }
        int laid() const { return m_laid; }
        int reads() const { return m_reads; }
        const std::set<std::string>& worn() const { return m_worn; }  ///< The materials of all that was drawn.

    private:
        static GpuTextureId textureOf(uint64_t key) { return key + 1; }

    private:
        int                                      m_drawn = 0;
        int                                      m_laid  = 0;
        int                                      m_reads = 0;
        std::set<std::string>                    m_worn;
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

constexpr const char* BOT = "assets/bot.gltf";

// The rig of riggedGltf in a material of its own.
std::string dressedBot() {
    nlohmann::json bot = parseJson(riggedGltf());
    bot["materials"][0]["name"]                   = "suit";
    bot["meshes"][0]["primitives"][0]["material"] = 0;
    return bot.dump();
}

} // namespace

TEST("a preview is drawn once what it shows is there and again only when that changes, a few in each frame") {
    ResourceManager resources;
    const MeshHandle cube = resources.add(engineShape(EngineShapes::CUBE), "mesh:cube");
    const MaterialHandle plain = resources.add(MaterialAsset{}, "plain");
    const uint64_t viewport  = PreviewCache::viewportKey(AssetType::Mesh, cube.key);
    const uint64_t thumbnail = PreviewCache::thumbnailKey(AssetType::Mesh, cube.key.index);
    CHECK(thumbnail != viewport);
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

    {
        CountingPreviews hooks;
        PreviewCache     cache(hooks);
        CHECK(cache.viewport(resources, drawing(viewport, cube, plain), 1) == CountingPreviews::FIRST_TEXTURE);
        CHECK(cache.viewport(resources, drawing(viewport, cube, plain), 1) == CountingPreviews::FIRST_TEXTURE);
        CHECK(hooks.drawn() == 1);
        cache.viewport(resources, drawing(viewport, cube, plain), 2);
        CHECK(hooks.drawn() == 2);
    }

    // A tile whose mesh or texture still decodes leaves the frame's one picture to the next tile.
    MeshAsset stub;
    stub.loading = true;
    const MeshHandle mesh = resources.add(std::move(stub), "mesh:decoding");
    TextureAsset undecoded;
    undecoded.loading = true;
    const TextureHandle image = resources.add(std::move(undecoded), "texture:decoding");
    const uint64_t texture    = PreviewCache::thumbnailKey(AssetType::Texture, image.id());
    FrameWork        work(&now);
    CountingPreviews hooks;
    PreviewCache     cache(hooks);
    hooks.cost(SHARE);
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

    const std::vector<PreviewDraw> figure = prefabFigure(resources, "prefabs/blocks.json").draws;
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
    CHECK(prefabFigure(resources, "prefabs/none.json").draws.empty());
}

TEST("a prefab whose figure lost an asset is pictured once it is built again, wherever its tile shows") {
    // The pictures drawn once the asset is let go, those drawn once it is read again, and those of an asset let go.
    const auto drawnIn = [](bool browser) -> std::vector<int> {
        openProject(browser ? "browser" : "picker");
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
        PlacePrefabDialog dialog;
        // As EditorSystem does: first begin the frame of the pictures, then draw the panel or the dialog.
        const auto frame = [&] {
            beginFrame(work, previews, desk.state.document.commands, true);
            pointer.frame([&] { browser ? panel.draw(ec) : dialog.draw(ec); });
        };

        if (browser) {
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
        }
        const EntityId crate = EditorActions::createEntity(desk.ec, EditorActions::EntityKind::Cube, {});
        desk.state.document.commands.endGesture();
        REQUIRE(EditorActions::saveAsPrefab(desk.ec, crate));
        desk.state.document.commands.endGesture();
        if (!browser) desk.state.shell.requests.post(Request::PlacePrefab);
        frame();
        REQUIRE(hooks.drawn() == 1);

        // Not a prefab, and listed first. Its tile uses up the one figure that a frame may build. Changing the document makes the panel list the files again.
        writeText(Roots::prefabs() / (std::string("0") + SCENE_EXTENSION), "not a prefab");
        EditorActions::createEntity(desk.ec, EditorActions::EntityKind::Empty, {});
        desk.state.document.commands.endGesture();
        // As when loading a world drops what that world does not use.
        desk.resources().remove(desk.scene().get<Mesh>(crate).mesh);
        frame();
        const int without = hooks.drawn();
        // The next frame builds the prefab's figure with the mesh read anew, and draws its picture once the mesh has landed.
        frame();
        REQUIRE(awaitAsyncLoads(desk.resources()));
        frame();
        return {without, hooks.drawn(), hooks.dead()};
    };
    CHECK(drawnIn(true) == std::vector<int>({1, 2, 0}));
    CHECK(drawnIn(false) == std::vector<int>({1, 2, 0}));
}

TEST("a prefab whose files have changed gets its figure once the cook has read them, and a character is seen from the front") {
    const std::filesystem::path root = openProject();
    Bench bench;
    EditorCook& cook = *bench.desk.state.project.cook;
    const std::string path = "prefabs/bot.json";
    writeText(root / BOT, dressedBot());
    {
        ResourceManager resources;
        Scene authoring;
        const EntityId player = authoring.createEntity();
        authoring.add(player, Transform{});
        // The model faces +Z, and a character in a scene -Z.
        const EntityId body = authoring.createEntity();
        Transform turned;
        turned.rotation = glm::angleAxis(glm::pi<float>(), glm::vec3(0.0f, 1.0f, 0.0f));
        authoring.add(body, turned);
        const MeshHandle skin     = loadAsset<MeshAsset>(AssetName::mesh(BOT, 0), resources);
        const MaterialHandle suit = loadAsset<MaterialAsset>(AssetName::material(BOT, 0), resources);
        authoring.add(body, Mesh{skin, suit});
        Animator animator;
        animator.skeleton = loadAsset<SkeletonAsset>(AssetName::skeleton(BOT), resources);
        REQUIRE(animator.skeleton);
        authoring.add(body, animator);
        HierarchyOperations::setParent(authoring, body, player);
        REQUIRE(Prefab::save(authoring, player, path, resources));
        REQUIRE(awaitAsyncLoads(resources));
    }
    saveAgain(root / BOT, [&] { writeText(root / BOT, dressedBot() + "\n"); });

    std::atomic<bool> released{false};
    cook.post("a test's hold", [&released]() -> EditorCook::Completion {
        while (!released) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return {};
    });
    ResourceManager resources;
    PrefabFigure figure;
    CHECK(refreshFigure(figure, cook, resources, path));
    CHECK(!refreshFigure(figure, cook, resources, path));
    CHECK(!figure.built);
    released = true;
    bench.desk.runCook();
    CHECK(refreshFigure(figure, cook, resources, path));
    REQUIRE(figure.draws.size() == 1u);
    CHECK_NEAR((figure.draws.front().model * glm::vec4(0.0f, 0.0f, 1.0f, 0.0f)).z, 1.0f, 1e-5f);
    CHECK(!refreshFigure(figure, cook, resources, path));
    REQUIRE(awaitAsyncLoads(resources));
}

TEST("a clip's picture shows the character in its own material, which is loaded for it, and never in clay") {
    const std::filesystem::path root = openProject();
    setCooker(&Cook::cookAsset);
    writeText(root / BOT, dressedBot());
    ResourceManager resources;
    const AnimationClipHandle clip = loadAsset<AnimationClipAsset>(AssetName::clip(BOT, 0), resources);
    REQUIRE(clip);
    REQUIRE(loadAsset<SkeletonAsset>(AssetName::skeleton(BOT), resources));
    REQUIRE(loadAsset<MeshAsset>(AssetName::mesh(BOT, 0), resources));
    REQUIRE(awaitAsyncLoads(resources));
    REQUIRE(resources.countOfType<MaterialAsset>() == 0u);

    FrameWork work(&now);
    KeepingPreviews hooks;
    PreviewCache    cache(hooks);
    for (int i = 0; i < 6; ++i) {
        beginFrame(work, cache);
        assetPicture(cache, resources, AssetType::AnimationClip, clip.key, resources.get(clip).version());
        diskDone();
    }
    CHECK(hooks.worn() == std::set<std::string>({AssetName::material(BOT, 0)}));
}

TEST("a thumbnail is kept as a PNG of its own, and laid from it with nothing drawn until what it shows changes") {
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

    // Draws and keeps the picture where the disk has none that is whole.
    const auto drawnAndKept = [&]() -> std::vector<int> {
        KeepingPreviews hooks;
        PreviewCache    cache(hooks);
        for (int i = 0; i < 4; ++i) frame(cache, 1);
        return {hooks.drawn(), hooks.reads()};
    };
    CHECK(drawnAndKept() == std::vector<int>({1, 1}));
    const std::filesystem::path kept = KeptPictures::pathOf(AssetType::Mesh, crateName);
    const DecodedImage picture = decodeImageRGBA(kept.string());
    REQUIRE(picture.isValid());
    const std::string whole = readText(kept);
    writeText(kept, whole.substr(0, whole.size() / 2));
    CHECK(drawnAndKept() == std::vector<int>({1, 1}));
    // A whole PNG, but not the one that the JSON file beside it describes.
    std::vector<uint8_t> other = picture.pixels;
    other.front() ^= 0xff;
    const PictureMaking making{7, {{AssetType::Mesh, crateName, 11}}};
    const std::vector<uint8_t> rewritten = KeptPictures::encode(making, PreviewCache::THUMB_SIZE, other).png;
    writeText(kept, std::string(rewritten.begin(), rewritten.end()));
    CHECK(drawnAndKept() == std::vector<int>({1, 1}));

    KeepingPreviews hooks;
    PreviewCache    cache(hooks);
    for (int i = 0; i < 3; ++i) frame(cache, 1);
    CHECK(hooks.drawn() == 0);
    CHECK(hooks.laid() == 1);
    CHECK(hooks.pictureOf(key) == picture.pixels);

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

TEST("a project that opens deletes the kept pictures of assets that are gone, and no other file") {
    const std::filesystem::path root = openProject();
    const std::string woodName = "assets/materials/wood.material";
    const std::filesystem::path wood = KeptPictures::pathOf(AssetType::Material, woodName);
    const std::filesystem::path gone = KeptPictures::pathOf(AssetType::Material, "assets/materials/gone.material");
    const std::vector<std::filesystem::path> unread = {gone, KeptPictures::makingPathOf(gone)};
    const std::vector<std::filesystem::path> others = {
        wood,
        KeptPictures::makingPathOf(wood),
        KeptPictures::folder() / "notes.png",
        KeptPictures::folder() / "below" / gone.filename(),
        root / "assets" / gone.filename(),
    };
    for (const std::filesystem::path& file : unread) writeText(file, "a file");
    for (const std::filesystem::path& file : others) writeText(file, "a file");
    const auto left = [](const std::vector<std::filesystem::path>& files) {
        size_t count = 0;
        for (const std::filesystem::path& file : files) count += std::filesystem::exists(file);
        return count;
    };

    NoPreviews   hooks;
    PreviewCache cache(hooks);
    // The first cook has not filled the library yet.
    cache.follow("another");
    diskDone();
    CHECK(left(unread) == unread.size());

    writeText(root / woodName, "{}");
    REQUIRE(Cook::cookFile(AssetFolder::project(), woodName));
    cache.follow(root);
    diskDone();
    CHECK(left(unread) == 0u);
    CHECK(left(others) == others.size());
}

TEST("a preview's shapes, its clay and its bone are the engine's files, whole at once and hidden, read again after a clear, and the project is given none") {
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

    resources.clear();
    const MeshHandle plane = previewMesh(resources, PreviewShape::Plane);
    REQUIRE(plane);
    CHECK(!resources.get(plane).loading);
    CHECK(resources.get(plane).bounds.valid());
}
