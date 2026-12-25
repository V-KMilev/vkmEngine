// A scene loads in two halves: its files are read off the frame, and then the world is built step by step.

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <new>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "vkm_platform/threading/thread_pool.h"

#include "core/clock.h"
#include "core/frame/arrival/arrival_stages.h"
#include "core/frame/arrival/loading_frame.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame_context.h"
#include "core/frame_work.h"
#include "debug/error/engine_error_log.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/terrain_file.h"
#include "io/json/json_file.h"
#include "io/project/roots.h"
#include "io/scene/prefab.h"
#include "io/scene/scene_fingerprint.h"
#include "io/scene/scene_load.h"
#include "io/scene/scene_serializer.h"
#include "io/scene/scene_names.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/asset_set.h"
#include "resource/async_load_queue.h"
#include "resource/resource_manager.h"
#include "system/async_loader/async_loader_system.h"
#include "system/script/behavior.h"

#include "harness/art.h"
#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/fields.h"
#include "harness/game.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "harness/workers.h"
#include "harness/world.h"

namespace SceneLoads {

using namespace Vkm::Engine;

class Thrower : public Behavior<Thrower> {
    public:
        static inline int made = 0;

    public:
        std::vector<PrefabRef> throws;
        int                    number = ++made;
};

} // namespace SceneLoads

VKM_BEHAVIOR(::SceneLoads::Thrower)
    VKM_F(throws)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;
using SceneLoads::Thrower;
using nlohmann::json;

namespace {

void saveWorld(
    const std::filesystem::path& root,
    const std::string& name,
    const std::string& mesh,
    const std::string& material
) {
    ResourceManager named;
    Scene scene;
    Mesh draw;
    draw.mesh     = named.add(MeshAsset{}, mesh);
    draw.material = named.add(MaterialAsset{}, material);
    const EntityId id = scene.createEntity();
    scene.add(id, Transform{});
    scene.add(id, draw);
    REQUIRE(SceneSerializer::save(scene, named, (root / Roots::Folder::scenes / name).string()));
}

std::filesystem::path twoWorlds() {
    const std::filesystem::path root = openCookingProject();
    writeText(root / "assets/rock.obj", objText(boxFaces({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f})));
    writeText(root / "assets/moss.material", R"({"roughness": 0.75})");
    writeText(root / "assets/sand.material", R"({"roughness": 0.5})");
    saveWorld(root, "first.json", "assets/rock.obj:mesh0", "assets/moss.material");
    saveWorld(root, "second.json", "assets/rock.obj:mesh0", "assets/sand.material");
    return root;
}

std::filesystem::path groundWorld() {
    const std::filesystem::path root = twoWorlds();
    writeImage(root / "assets/bark.png", 1, 1, 4, {10, 20, 30, 255});
    writeText(root / "assets/moss.material", R"({"roughness": 0.75, "textures": {"albedo": "assets/bark.png"}})");

    ResourceManager authored;
    Mesh rock;
    rock.mesh     = authored.add(MeshAsset{}, "assets/rock.obj:mesh0");
    rock.material = authored.add(MaterialAsset{}, "assets/moss.material");
    TerrainAsset ground = flat(TerrainAsset::MIN_RESOLUTION, 20.0f);
    ground.layers[0]    = rock.material;
    REQUIRE(TerrainFile::write(root / "assets/ground.terrain", ground, authored));

    Scene scene;
    const EntityId id = scene.createEntity();
    scene.add(id, Transform{});
    scene.add(id, rock);
    addGround(scene, authored.add(std::move(ground), "assets/ground.terrain"));
    const std::filesystem::path file = root / Roots::Folder::scenes / "ground.json";
    REQUIRE(SceneSerializer::save(scene, authored, file.string()));

    json broken = parseJson(readText(file));
    broken["entities"].push_back({{"id", 9}, {"components", {{"Transform", {{"position", "nowhere"}}}}}});
    writeText(root / Roots::Folder::scenes / "broken.json", broken.dump());
    return root;
}

// The world of twoWorlds(), and one that draws nothing and throws a shell. A shell throws shells and sparks, and a spark throws shells.
std::filesystem::path throwingWorld() {
    const std::filesystem::path root = twoWorlds();
    writeText(root / Roots::Folder::prefabs / "shell.json", R"({"version": 6, "entities": [{"components": {
        "Mesh": {"mesh": "assets/rock.obj:mesh0", "material": "assets/moss.material"},
        "Script": {"behaviors": [{"type": "Thrower", "properties": {
            "throws": ["prefabs/shell.json", "prefabs/spark.json"]}}]}}}]})");
    writeText(root / Roots::Folder::prefabs / "spark.json", R"({"version": 6, "entities": [{"components": {
        "Mesh": {"mesh": "assets/rock.obj:mesh0", "material": "assets/sand.material"},
        "Script": {"behaviors": [{"type": "Thrower", "properties": {"throws": ["prefabs/shell.json"]}}]}}}]})");
    writeText(root / Roots::Folder::scenes / "range.json", R"({"version": 5, "entities": [{"id": 1, "components": {
        "Script": {"behaviors": [{"type": "Thrower", "properties": {"throws": ["prefabs/shell.json"]}}]}}}]})");
    return root;
}

struct Changes {
    explicit Changes(ResourceManager& graph)
        : resources(graph)
        , moss(graph.findByName<MaterialAsset>("assets/moss.material"))
        , ground(graph.findByName<TerrainAsset>("assets/ground.terrain"))
        , bark(graph.findByName<TextureAsset>("assets/bark.png"))
    {
        REQUIRE(moss);
        REQUIRE(ground);
        REQUIRE(bark);
    }

    void tint() {
        resources.edit(moss).roughness = 0.1f;
        resources.commit(moss);
    }
    void dig() {
        resources.edit(ground).heights[0] = -3.0f;
        resources.commit(ground);
    }
    bool stand() const { return resources.get(moss).roughness == 0.1f && resources.get(ground).heights[0] == -3.0f; }
    bool asRead() const {
        return resources.get(moss).roughness == 0.75f && resources.get(ground).heights[0] == 0.0f
            && resources.get(moss).isAsRead() && resources.get(ground).isAsRead();
    }

    ResourceManager& resources;
    MaterialHandle   moss;
    TerrainHandle    ground;
    TextureHandle    bark;
};

void changeTo(World& frame, const std::string& scene) {
    frame.sceneChange.load(scene, frame.scene.epoch());
    frame.sceneChange.update(frame);
}

const Mesh& drawn(const Scene& world) {
    const Mesh* found = nullptr;
    world.forEach<Mesh>([&](EntityId, const Mesh& mesh) { found = &mesh; });
    REQUIRE(found);
    return *found;
}

int buildStepped(SceneLoad& load) {
    int steps = 0;
    do {
        load.step();
        ++steps;
    } while (!load.built());
    return steps;
}

int stepsOf(const std::string& scene) {
    ResourceManager resources;
    SceneLoad load(scene, resources);
    return buildStepped(load);
}

std::string said(SceneChange::OpenEnd end) {
    switch (end) {
        case SceneChange::OpenEnd::Came:    return " came";
        case SceneChange::OpenEnd::Failed:  return " failed";
        case SceneChange::OpenEnd::GivenUp: return " given up";
    }
    return {};
}

// Call it while the workers are held.
int runAllQueued() {
    int tasks = 0;
    while (Vkm::Platform::runQueued()) ++tasks;
    return tasks;
}

} // namespace

TEST("a scene loaded off the frame has read its file, its prefabs and its assets before the frame builds it") {
    const std::filesystem::path root = openCookingProject();
    writeText(root / "assets/rock.obj", objText(boxFaces({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f})));
    writeText(root / "assets/moss.material", R"({"roughness": 0.75})");

    // A rock placed by hand, and one inside an instance of a prefab.
    ResourceManager authored;
    Scene scene;
    Mesh rock;
    rock.mesh     = authored.add(MeshAsset{}, "assets/rock.obj:mesh0");
    rock.material = authored.add(MaterialAsset{}, "assets/moss.material");
    const EntityId placed = scene.createEntity();
    scene.add(placed, Transform{});
    scene.add(placed, rock);
    Scene part;
    const EntityId boulder = part.createEntity();
    part.add(boulder, Transform{});
    part.add(boulder, rock);
    REQUIRE(Prefab::save(part, boulder, "prefabs/boulder.json", authored));
    const EntityId instance = Prefab::instantiate(scene, authored, "prefabs/boulder.json");
    REQUIRE(instance);
    const std::filesystem::path file = root / Roots::Folder::scenes / "quarry.json";
    REQUIRE(SceneSerializer::save(scene, authored, file.string()));
    const std::string written  = readText(file);
    const uint64_t fingerprint = fingerprintWorld(written, SceneSerializer::prefabsOf(parseJson(written)));

    ResourceManager resources;
    SceneLoad load("scenes/quarry.json", resources);
    WAIT_FOR(load.ready());
    CHECK(load.fingerprint() == fingerprint);

    // The build must use only what the load holds. The prefab's file stays, because a host that cooks looks whether it has changed.
    std::filesystem::remove(file);
    std::filesystem::remove(root / "assets/moss.material");
    Scene world;
    REQUIRE(load.finish(world));
    CHECK(world.entityCount() == scene.entityCount());
    const MaterialHandle moss = resources.findByName<MaterialAsset>("assets/moss.material");
    REQUIRE(moss);
    CHECK(resources.get(moss).roughness == 0.75f);
    CHECK(world.get<Mesh>(placed).material == moss);
    CHECK(world.get<Mesh>(instance).material == moss);
    // The thread pool reads a mesh's body after the build asks for it.
    REQUIRE(awaitAsyncLoads(resources));
    CHECK(resources.get(world.get<Mesh>(placed).mesh).indices.size() == 36u);
}

TEST("the assets of a prefab that a behavior names are read off the frame and there as the world comes, and so are those of a prefab that one names, also where the two name each other") {
    const std::filesystem::path root = throwingWorld();
    ResourceManager resources;
    SceneLoad load("scenes/range.json", resources);
    WAIT_FOR(load.ready());
    std::filesystem::remove(root / "assets/moss.material");
    std::filesystem::remove(root / "assets/sand.material");

    Scene world;
    REQUIRE(load.finish(world));
    CHECK(world.entityCount() == 1u);
    CHECK(resources.findByName<MaterialAsset>("assets/moss.material"));
    CHECK(resources.findByName<MaterialAsset>("assets/sand.material"));
    const MeshHandle rock = resources.findByName<MeshAsset>("assets/rock.obj:mesh0");
    REQUIRE(rock);
    REQUIRE(awaitAsyncLoads(resources));
    CHECK(resources.get(rock).indices.size() == 36u);
}

TEST("the assets of a prefab that a behavior names stay through a restart, a spawn builds nothing else, and they go with a world that does not name it") {
    throwingWorld();
    World frame;
    changeTo(frame, "scenes/range.json");
    ResourceManager& resources = frame.resources;
    const MaterialHandle moss  = resources.findByName<MaterialAsset>("assets/moss.material");
    REQUIRE(moss);
    const uint64_t version = resources.get(moss).version();

    changeTo(frame, "scenes/range.json");
    REQUIRE(resources.isAlive(moss));
    CHECK(resources.get(moss).version() == version);
    const int made = Thrower::made;
    REQUIRE(Prefab::instantiate(frame.scene, resources, "prefabs/shell.json"));
    CHECK(Thrower::made == made + 1);

    changeTo(frame, "scenes/second.json");
    CHECK(!resources.isAlive(moss));
}

TEST("what a load fails to read off the frame is reported by the frame that builds it, once") {
    const std::filesystem::path root = openCookingProject();
    writeText(
        root / Roots::Folder::scenes / "bad.json",
        R"({"version": 4, "entities": [{"id": 1, "components": {"Mesh": {"material": "assets/bad.material"}}}]})"
    );
    writeText(root / "assets/bad.material", R"({"roughness": "rough"})");

    ResourceManager resources;
    SceneLoad load("scenes/bad.json", resources);
    WAIT_FOR(load.ready());
    CHECK(drainErrorReports().empty());
    Scene world;
    REQUIRE(load.finish(world));
    CHECK(!world.get<Mesh>(world.liveAt(1)).material);
    int unreadable = 0;
    for (const ErrorReport& report : drainErrorReports()) {
        unreadable += report.message.find("does not read") != std::string::npos ? 1 : 0;
    }
    CHECK(unreadable == 1);
}

TEST("a scene that names a prefab by no name is read to its end, and comes with an empty entity there") {
    // On a disk: a file system in memory gives a folder no size to read.
    const std::filesystem::path root = openProject();
    writeText(
        root / Roots::Folder::scenes / "nameless.json",
        R"({"version": 4, "entities": [{"id": 1, "components": {}}, {"id": 2, "prefab": ""}]})"
    );
    ResourceManager resources;
    SceneLoad load("scenes/nameless.json", resources);
    WAIT_FOR(load.ready());
    Scene world;
    REQUIRE(load.finish(world));
    CHECK(world.entityCount() == 2u);
    // Nothing of a prefab is built on it, which would give it a Transform.
    const EntityId nameless = world.liveAt(2);
    REQUIRE(nameless);
    CHECK(!world.has<Transform>(nameless));
}

TEST("a scene built a step at a time is the scene built whole") {
    const std::filesystem::path root = openProject();
    // Rows of entities under parents and an instance of a prefab, so the build takes every kind of step.
    ResourceManager authored;
    Scene part;
    const EntityId boulder = part.createEntity();
    part.add(boulder, Transform{});
    REQUIRE(Prefab::save(part, boulder, "prefabs/boulder.json", authored));
    Scene scene;
    EntityId parent;
    for (int i = 0; i < 40; ++i) {
        const EntityId id = scene.createEntity();
        Transform pose;
        pose.position = {static_cast<float>(i), 0.0f, 0.0f};
        scene.add(id, pose);
        if (i % 4 == 0) {
            parent = id;
        } else {
            HierarchyOperations::setParent(scene, id, parent);
        }
    }
    REQUIRE(Prefab::instantiate(scene, authored, "prefabs/boulder.json"));
    REQUIRE(SceneSerializer::save(scene, authored, (root / Roots::Folder::scenes / "rows.json").string()));

    ResourceManager wholeAssets;
    SceneLoad whole("scenes/rows.json", wholeAssets);
    Scene wholeWorld;
    REQUIRE(whole.finish(wholeWorld));

    ResourceManager steppedAssets;
    SceneLoad stepped("scenes/rows.json", steppedAssets);
    const int steps = buildStepped(stepped);
    Scene steppedWorld;
    REQUIRE(stepped.finish(steppedWorld));

    CHECK(steps > 40);
    CHECK(steppedWorld.entityCount() == scene.entityCount());
    const std::string steppedSave = SceneSerializer::saveToString(steppedWorld, steppedAssets);
    CHECK(steppedSave == SceneSerializer::saveToString(wholeWorld, wholeAssets));
}

TEST("a world the loading screen covers is built over frames as the frame's work allows, a step at the most in a frame whose work has no time, the old one standing until the frame its build ends") {
    const std::filesystem::path root = openProject();
    constexpr int CROWD = 40;
    Scene crowd;
    for (int i = 0; i < CROWD; ++i) crowd.add(crowd.createEntity(), Transform{});
    const std::filesystem::path scenes = root / Roots::Folder::scenes;
    REQUIRE(SceneSerializer::save(crowd, ResourceManager{}, (scenes / "crowd.json").string()));

    // A frame as the engine begins one, its work given @p refresh.
    const auto frame = [](World& world, float refresh) {
        FrameContext& at = world;
        at.clock.beginFrame();
        beginWork(at, refresh);
        at.sceneChange.update(at);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    };

    World covered;
    LoadingFrame cover;
    covered.loading = &cover;
    const EntityId standing = covered.scene.createEntity();
    const uint64_t old = covered.scene.epoch();
    covered.sceneChange.load("scenes/crowd.json", old);
    int frames = 0;
    int stood  = 0;
    while (covered.scene.epoch() == old && frames < 100000) {
        frame(covered, NO_TIME_REFRESH);
        ++frames;
        stood += covered.scene.epoch() == old && covered.scene.isAlive(standing) ? 1 : 0;
    }

    // Given a refresh's time, a frame takes the steps that fit in it.
    World timed;
    LoadingFrame timedCover;
    timed.loading = &timedCover;
    const uint64_t timedOld = timed.scene.epoch();
    timed.sceneChange.load("scenes/crowd.json", timedOld);
    for (int i = 0; i < 100000 && timed.scene.epoch() == timedOld; ++i) frame(timed, FrameWork::DEFAULT_REFRESH);
    REQUIRE(timed.work.report().size() == 1u);
    CHECK(timed.work.report()[0].worst.units > 1u);

    World bare;
    bare.sceneChange.load("scenes/crowd.json", bare.scene.epoch());
    bare.sceneChange.update(bare);

    REQUIRE(bare.scene.entityCount() == static_cast<size_t>(CROWD));
    CHECK(covered.scene.entityCount() == static_cast<size_t>(CROWD));
    CHECK(stood == frames - 1);
    // A covered frame with no time left still runs one step.
    CHECK(frames >= static_cast<int>(SceneChange::COVERED_FRAMES) + stepsOf("scenes/crowd.json"));
    const std::string coveredSave = SceneSerializer::saveToString(covered.scene, covered.resources);
    CHECK(coveredSave == SceneSerializer::saveToString(bare.scene, bare.resources));
}

TEST("a world read on the frame's thread is freed there, so no frame after it pays for the free, and one a worker read on a worker") {
    const std::filesystem::path root = openProject();
    Scene one;
    one.add(one.createEntity(), Transform{});
    const std::filesystem::path file = root / Roots::Folder::scenes / "one.json";
    REQUIRE(SceneSerializer::save(one, ResourceManager{}, file.string()));
    ResourceManager resources;

    // With the workers held, this thread reads the scene, and the load's queued task finds it already read.
    {
        HeldWorkers held;
        SceneLoad load("scenes/one.json", resources);
        Scene world;
        REQUIRE(load.finish(world));
        CHECK(runAllQueued() == 1);
    }

    // A worker reads the scene. Only the task that frees the load is queued.
    {
        SceneLoad load("scenes/one.json", resources);
        WAIT_FOR(load.ready());
        HeldWorkers held;
        Scene world;
        REQUIRE(load.finish(world));
        CHECK(runAllQueued() == 1);
    }
}

TEST("a read still queued as its engine goes runs after it and touches nothing of it, and the next engine loads the world whole") {
    twoWorlds();
    // The ended engine's memory is written over, so a read that still used it would crash.
    alignas(Game) std::array<std::byte, sizeof(Game)> memory;
    HeldWorkers held;
    {
        // With no loading screen, the world is in place at the end of the frame, with its mesh's body still to be read.
        Game* ended = new (memory.data()) Game;
        ended->engine().sceneChange().load("scenes/first.json", ended->scene().epoch());
        ended->run(1);
        CHECK(ended->resources().get(drawn(ended->scene()).mesh).loading);
        ended->~Game();
    }
    memory.fill(std::byte{0xFF});
    held.release();

    Game next;
    next.engine().sceneChange().load("scenes/first.json", next.scene().epoch());
    next.run(1);
    REQUIRE(awaitAsyncLoads(next.resources()));
    CHECK(next.resources().get(drawn(next.scene()).mesh).indices.size() == 36u);
}

TEST("an open is told once how it ended: arrived, failed, or given up before its load began or while it ran") {
    const std::filesystem::path root = openProject();
    for (const int count : {1, 2}) {
        Scene scene;
        for (int i = 0; i < count; ++i) scene.add(scene.createEntity(), Transform{});
        const char* name = count == 1 ? "one.json" : "two.json";
        const std::string file = (root / Roots::Folder::scenes / name).string();
        REQUIRE(SceneSerializer::save(scene, ResourceManager{}, file));
    }
    std::vector<std::string> heard;
    const auto asker = [&heard](const std::string& name) {
        return [&heard, name](FrameContext&, SceneChange::OpenEnd end) { heard.push_back(name + said(end)); };
    };
    World bare;
    const auto frame = [&] { bare.sceneChange.update(bare); };

    bare.sceneChange.open("scenes/one.json", bare.scene.epoch(), asker("arrived"));
    frame();
    CHECK(bare.scene.entityCount() == 1u);
    bare.sceneChange.open("scenes/none.json", bare.scene.epoch(), asker("failed"));
    frame();
    // Given up when a load or another open replaces it, or when the world it was asked from is gone.
    bare.sceneChange.open("scenes/one.json", bare.scene.epoch(), asker("replaced by a load"));
    bare.sceneChange.load("scenes/two.json", bare.scene.epoch());
    frame();
    CHECK(bare.scene.entityCount() == 2u);
    bare.sceneChange.open("scenes/two.json", bare.scene.epoch(), asker("replaced by an open"));
    bare.sceneChange.open("scenes/one.json", bare.scene.epoch(), asker("the open after it"));
    frame();
    bare.sceneChange.open("scenes/two.json", bare.scene.epoch() - 1, asker("from a world gone"));
    frame();
    frame();
    CHECK(heard == std::vector<std::string>{
        "arrived came", "failed failed", "replaced by a load given up", "replaced by an open given up",
        "the open after it came", "from a world gone given up"
    });

    // With the workers held, its read stays in flight, and another file replaces it while it runs.
    heard.clear();
    World covered;
    LoadingFrame cover;
    covered.loading = &cover;
    {
        HeldWorkers held;
        covered.sceneChange.open("scenes/one.json", covered.scene.epoch(), asker("in flight"));
        covered.sceneChange.update(covered);
        CHECK(heard.empty());
        covered.sceneChange.open("scenes/two.json", covered.scene.epoch(), asker("after it"));
        covered.sceneChange.update(covered);
        CHECK(heard == std::vector<std::string>{"in flight given up"});
        held.release();
    }
    const auto ended = [&] {
        beginWork(covered);
        covered.sceneChange.update(covered);
        return heard.size() > 1;
    };
    WAIT_FOR(ended());
    for (int i = 0; i < 3; ++i) {
        beginWork(covered);
        covered.sceneChange.update(covered);
    }
    CHECK(heard == std::vector<std::string>{"in flight given up", "after it came"});
    CHECK(covered.scene.entityCount() == 2u);
}

TEST("what an open given up asks in answer is the last ask, the world covered all the while, whether it was given up before its load began or while it ran") {
    const std::filesystem::path root = openProject();
    for (const int count : {1, 2}) {
        Scene scene;
        for (int i = 0; i < count; ++i) scene.createEntity();
        const std::string name = "of" + std::to_string(count) + ".json";
        REQUIRE(SceneSerializer::save(scene, ResourceManager{}, (root / Roots::Folder::scenes / name).string()));
    }
    for (const bool running : {false, true}) {
        World frame;
        LoadingFrame cover;
        frame.loading = &cover;
        const uint64_t old = frame.scene.epoch();
        std::vector<std::string> heard;
        const SceneChange::Opened again = [&](FrameContext&, SceneChange::OpenEnd end) { heard.push_back("again" + said(end)); };
        frame.sceneChange.open("scenes/of1.json", old, [&](FrameContext& ctx, SceneChange::OpenEnd end) {
            heard.push_back("first" + said(end));
            ctx.sceneChange.open("scenes/of1.json", old, again);
        });
        if (running) frame.sceneChange.update(frame);
        frame.sceneChange.load("scenes/of2.json", old);
        const auto ended = [&] {
            CHECK(frame.sceneChange.replacing());
            beginWork(frame);
            frame.sceneChange.update(frame);
            return heard.size() > 1;
        };
        WAIT_FOR(ended());
        CHECK(frame.scene.entityCount() == 1u);
        CHECK(heard == std::vector<std::string>{"first given up", "again came"});
    }
}

TEST("a level change keeps what both worlds use as it is, read once, and lets go of what only the old one used") {
    twoWorlds();
    World frame;
    changeTo(frame, "scenes/first.json");
    REQUIRE(awaitAsyncLoads(frame.resources));
    ResourceManager& resources = frame.resources;
    const MeshHandle rock = resources.findByName<MeshAsset>("assets/rock.obj:mesh0");
    const MaterialHandle moss = resources.findByName<MaterialAsset>("assets/moss.material");
    const MeshHandle made  = resources.add(MeshAsset{}, "game:made");
    const MeshHandle chunk = resources.addPrivate(MeshAsset{}, "system:chunk");
    REQUIRE(rock);
    REQUIRE(moss);
    const uint64_t uid     = resources.get(rock).uid();
    const uint64_t version = resources.get(rock).version();
    const uint64_t epoch   = resources.epoch();

    changeTo(frame, "scenes/second.json");
    CHECK(resources.epoch() == epoch);
    REQUIRE(resources.isAlive(rock));
    CHECK(resources.get(rock).uid() == uid);
    CHECK(resources.get(rock).version() == version);
    CHECK(!resources.get(rock).loading);
    CHECK(drawn(frame.scene).mesh == rock);
    const MaterialHandle sand = resources.findByName<MaterialAsset>("assets/sand.material");
    REQUIRE(sand);
    CHECK(drawn(frame.scene).material == sand);
    // Only the old world named the moss, and a game created the other mesh. The mesh that a system owns stays.
    CHECK(!resources.isAlive(moss));
    CHECK(!resources.isAlive(made));
    CHECK(resources.isAlive(chunk));
}

TEST("a level change reads again, in place, what a game changed since its read") {
    twoWorlds();
    World frame;
    changeTo(frame, "scenes/first.json");
    ResourceManager& resources = frame.resources;
    const MaterialHandle moss  = resources.findByName<MaterialAsset>("assets/moss.material");
    REQUIRE(moss);
    const uint64_t uid = resources.get(moss).uid();
    resources.edit(moss).roughness = 0.1f;
    resources.commit(moss);

    changeTo(frame, "scenes/first.json");
    REQUIRE(resources.isAlive(moss));
    CHECK(resources.get(moss).uid() == uid);
    CHECK(resources.get(moss).roughness == 0.75f);
    CHECK(resources.get(moss).isAsRead());
    CHECK(drawn(frame.scene).material == moss);
}

TEST("the tint and the craters a game made stand while it asks in every frame for a scene that does not load, and go as its world starts over") {
    groundWorld();
    World frame;
    changeTo(frame, "scenes/ground.json");
    Changes changes(frame.resources);
    changes.tint();
    changes.dig();

    LoadingFrame cover;
    frame.loading = &cover;
    const uint64_t world = frame.scene.epoch();
    int after = 0;
    const auto tenFramesAfterTheFailure = [&] {
        frame.sceneChange.load("scenes/broken.json", world);
        beginWork(frame);
        frame.sceneChange.update(frame);
        REQUIRE(changes.stand());
        after += countInLog("failed to load") > 0;
        return after >= 10;
    };
    WAIT_FOR(tenFramesAfterTheFailure());
    CHECK(frame.scene.epoch() == world);
    CHECK(countInLog("failed to load") == 1);

    frame.loading = nullptr;
    frame.sceneChange.restart(world);
    frame.sceneChange.update(frame);
    CHECK(frame.scene.epoch() != world);
    CHECK(changes.asRead());
}

TEST("what the world that stands changes once a build has used it is its file's in the world that comes") {
    groundWorld();
    World frame;
    changeTo(frame, "scenes/ground.json");
    Changes changes(frame.resources);

    SceneLoad load("scenes/ground.json", frame.resources);
    REQUIRE(load.build());
    changes.tint();
    changes.dig();
    CHECK(changes.stand());
    REQUIRE(load.finish(frame.scene));
    CHECK(changes.asRead());
    CHECK(drawn(frame.scene).material == changes.moss);
}

TEST("a material read again has the texture its file names read again too, which the world that comes is covered for until it is in") {
    groundWorld();
    World frame;
    changeTo(frame, "scenes/ground.json");
    REQUIRE(awaitAsyncLoads(frame.resources));
    ResourceManager& resources = frame.resources;
    const Changes changes(resources);
    const std::vector<uint8_t> read = resources.get(changes.bark).pixelData;
    resources.edit(changes.bark).pixelData.assign(read.size(), 7);
    resources.commit(changes.bark);
    // Now only the file of the moss names the bark.
    resources.edit(changes.moss).albedoTexture = {};
    resources.commit(changes.moss);

    HeldWorkers held;
    frame.clock.setPaused(true);
    changeTo(frame, "scenes/ground.json");
    REQUIRE(resources.isAlive(changes.bark));
    CHECK(resources.get(changes.moss).albedoTexture == changes.bark);
    for (int i = 0; i < 5; ++i) frame.sceneChange.update(frame);
    REQUIRE(frame.sceneChange.arriving());
    CHECK(frame.sceneChange.arriving()->stage() == ArrivalStages::Stage::Loads);

    held.release();
    REQUIRE(awaitAsyncLoads(resources));
    CHECK(resources.get(changes.bark).pixelData == read);
    CHECK(resources.get(changes.bark).isAsRead());
}

TEST("a texture still being read again as another world comes is not read once more") {
    groundWorld();
    World frame;
    changeTo(frame, "scenes/ground.json");
    REQUIRE(awaitAsyncLoads(frame.resources));
    ResourceManager& resources = frame.resources;
    const TextureHandle bark   = Changes(resources).bark;
    resources.edit(bark).pixelData.assign(resources.get(bark).pixelData.size(), 7);
    resources.commit(bark);

    const HeldWorkers held;
    for (int i = 0; i < 2; ++i) changeTo(frame, "scenes/ground.json");
    runAllQueued();
    std::vector<LoadCompletion<TextureAsset>> read = resources.loads()->drainTextures();
    CHECK(read.size() == 1u);
    for (LoadCompletion<TextureAsset>& texture : read) resources.loads()->pushTexture(std::move(texture));
    REQUIRE(awaitAsyncLoads(resources));
    CHECK(resources.get(bark).isAsRead());
}

TEST("a material whose file is saved and read again while a world is built has the texture it names now in that world") {
    const std::filesystem::path root = groundWorld();
    writeImage(root / "assets/ash.png", 1, 1, 4, {90, 90, 90, 255});
    World frame;
    changeTo(frame, "scenes/ground.json");
    ResourceManager& resources = frame.resources;
    const Changes changes(resources);

    SceneLoad load("scenes/ground.json", resources);
    REQUIRE(load.build());
    writeText(root / "assets/moss.material", R"({"roughness": 0.5, "textures": {"albedo": "assets/ash.png"}})");
    REQUIRE(reloadAsset(AssetType::Material, "assets/moss.material", {}, resources));
    const TextureHandle ash = resources.get(changes.moss).albedoTexture;
    REQUIRE(resources.isAlive(ash));
    REQUIRE(ash != changes.bark);
    REQUIRE(load.finish(frame.scene));
    CHECK(resources.isAlive(ash));
    CHECK(!resources.isAlive(changes.bark));
}

TEST("the world that comes waits no more for what a game changed and whose file no longer reads") {
    groundWorld();
    World frame;
    changeTo(frame, "scenes/ground.json");
    REQUIRE(awaitAsyncLoads(frame.resources));
    ResourceManager& resources = frame.resources;
    Changes changes(resources);
    changes.tint();
    const std::vector<uint8_t> painted(resources.get(changes.bark).pixelData.size(), 7);
    resources.edit(changes.bark).pixelData = painted;
    resources.commit(changes.bark);
    const AssetFolder& folder = AssetFolder::project();
    const std::optional<TableRow> bark = folder.find("assets/bark.png", "Color");
    const std::optional<TableRow> moss = folder.find("assets/moss.material", "");
    REQUIRE(bark);
    REQUIRE(moss);
    std::filesystem::remove(folder.cookedFile(bark->cooked));
    writeText(folder.cookedFile(moss->cooked), "");
    openAsRuntime();

    const uint64_t world = frame.scene.epoch();
    changeTo(frame, "scenes/ground.json");
    CHECK(frame.scene.epoch() != world);
    CHECK(awaitAsyncLoads(resources));
    CHECK(!resources.get(changes.bark).loading);
}

TEST("a load that fails takes back what its build added, and leaves the world and the graph as they were") {
    const std::filesystem::path root = twoWorlds();
    // The entity after the rock does not read, when the build has already added the sand.
    json broken = parseJson(readText(root / Roots::Folder::scenes / "second.json"));
    broken["entities"].push_back({{"id", 9}, {"components", {{"Transform", {{"position", "nowhere"}}}}}});
    writeText(root / Roots::Folder::scenes / "broken.json", broken.dump());

    World frame;
    changeTo(frame, "scenes/first.json");
    ResourceManager& resources = frame.resources;
    const MaterialHandle moss = resources.findByName<MaterialAsset>("assets/moss.material");
    const uint64_t world = frame.scene.epoch();
    REQUIRE(moss);

    changeTo(frame, "scenes/broken.json");
    CHECK(frame.scene.epoch() == world);
    CHECK(!resources.findByName<MaterialAsset>("assets/sand.material"));
    CHECK(resources.isAlive(moss));
    CHECK(drawn(frame.scene).material == moss);
    CHECK(resources.findByName<MeshAsset>("assets/rock.obj:mesh0") == drawn(frame.scene).mesh);
}

TEST("a load says whether its scene came before anything is swapped in, the same however often it is asked") {
    const std::filesystem::path root = twoWorlds();
    json broken = parseJson(readText(root / Roots::Folder::scenes / "second.json"));
    broken["entities"].push_back({{"id", 9}, {"components", {{"Transform", {{"position", "nowhere"}}}}}});
    writeText(root / Roots::Folder::scenes / "broken.json", broken.dump());

    World frame;
    Scene& world = frame.scene;
    ResourceManager& resources = frame.resources;
    const uint64_t old = world.epoch();
    for (const char* lost : {"scenes/broken.json", "scenes/none.json"}) {
        SceneLoad load(lost, resources);
        for (int i = 0; i < 2; ++i) CHECK(!load.build());
        CHECK(!resources.findByName<MaterialAsset>("assets/sand.material"));
        CHECK(!load.finish(world));
        CHECK(world.epoch() == old);
    }
    CHECK(countInLog("Aborted while reading entity 9") == 1);

    SceneLoad load("scenes/second.json", resources);
    for (int i = 0; i < 2; ++i) CHECK(load.build());
    CHECK(world.epoch() == old);
    CHECK(world.entityCount() == 0u);
    REQUIRE(load.finish(world));
    CHECK(world.epoch() != old);
    CHECK(resources.get(drawn(world).material).roughness == 0.5f);
}

TEST("assets kept through a level change stay though the next world does not reach them, as play keeps the world it found") {
    twoWorlds();
    World frame;
    changeTo(frame, "scenes/first.json");
    ResourceManager& resources = frame.resources;
    const MaterialHandle moss  = resources.findByName<MaterialAsset>("assets/moss.material");
    REQUIRE(moss);

    const AssetSet found = resources.worldAssets();
    frame.sceneChange.retainAssets(&found);
    changeTo(frame, "scenes/second.json");
    CHECK(resources.isAlive(moss));
    CHECK(resources.findByName<MaterialAsset>("assets/sand.material"));

    frame.sceneChange.retainAssets(nullptr);
    changeTo(frame, "scenes/second.json");
    CHECK(!resources.isAlive(moss));
}
