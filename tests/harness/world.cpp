#include "harness/world.h"

#include <algorithm>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "ecs/component/physics/collider.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/asset_names.h"
#include "io/asset/cooked/asset_cook.h"
#include "io/project/roots.h"
#include "system/script/behavior_registry.h"

#include "harness/check.h"

using namespace Vkm::Engine;

namespace Vkm::Test {

namespace {

class Driver : public System {
    public:
        Driver(int frames, int steps, std::function<bool(int)> each)
            : m_frames(frames)
            , m_steps(steps)
            , m_each(std::move(each))
        {}
        ~Driver() override = default;

        Driver(const Driver& other) = delete;
        Driver& operator=(const Driver& other) = delete;

        Driver(Driver && other) = delete;
        Driver& operator=(Driver && other) = delete;

    public:
        void update(FrameContext& ctx) override {
            ++m_frame;
            const bool done = m_each(m_frame);
            awaitColliders(ctx.scene, ctx.resources);
            if (done || m_frame >= m_frames) ctx.ending = true;
            else ctx.clock.requestStep(m_steps);
        }

    private:
        int                      m_frames = 0;
        int                      m_steps  = 0;
        int                      m_frame  = 0;
        std::function<bool(int)> m_each;
};

} // namespace

Game::Game(uint32_t tickRate)
    : m_systems(App::setupEngineApp(m_engine, App::Shows::Nothing))
{
    m_engine.clock().setTickRate(tickRate);
}

Game::~Game() = default;

void Game::run(int frames, const std::function<void(int frame)>& each, int steps) {
    runUntil(frames, [each](int frame) {
        if (each) each(frame);
        return false;
    }, steps);
}

int Game::runUntil(int most, const std::function<bool(int frame)>& done, int steps) {
    int at = -1;
    m_engine.addSystem<Driver>(SystemStage::Editor, most, steps, [&at, done](int frame) {
        if (at < 0 && done(frame)) at = frame;
        return at >= 0;
    });
    m_engine.clock().setPaused(true);
    m_engine.clock().requestStep(steps);
    m_engine.run();
    return at;
}

void World::tick(System& system, int ticks) {
    clock.setPaused(true);
    for (int i = 0; i < ticks; ++i) {
        clock.requestStep(1);
        clock.beginFrame();
        while (clock.consumeFixedStep()) {
            events.flush();
            system.fixedUpdate(ctx);
        }
    }
    events.flush();
}

void awaitColliders(Scene& scene, const ResourceManager& resources) {
    const auto building = [&] {
        bool any = false;
        scene.forEach<Collider>([&](EntityId, const Collider& collider) {
            for (const ColliderPart& part : collider.parts) any = any || !colliderPartBuilt(scene, part);
        });
        return any;
    };
    const auto built = [&] {
        buildColliderTriangles(scene, resources);
        return !building();
    };
    // Every build ends (CollisionMeshes::request).
    WAIT_FOR(built());
}

std::filesystem::path openProject(const std::string& name) {
    const std::filesystem::path root = scratch() / utf8Path(name);
    std::error_code ec;
    std::filesystem::create_directories(root / Roots::Folder::scenes, ec);
    std::filesystem::create_directories(root / Roots::Folder::prefabs, ec);
    Roots::setProjectRoot(root);
    AssetFolder::engine().open();
    AssetFolder::project().open();
    return root;
}

void openTreeProject(const std::filesystem::path& root) {
    Roots::setProjectRoot(root);
    BehaviorRegistry::clear();
}

std::vector<std::filesystem::path> projectsIn(const std::filesystem::path& folder) {
    std::vector<std::filesystem::path> projects;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(folder, ec)) {
        if (entry.is_directory()) projects.push_back(entry.path());
    }
    std::sort(projects.begin(), projects.end());
    return projects;
}

ProjectFiles keptFiles(const std::filesystem::path& root) {
    const auto isMade = [](const std::filesystem::path& top) {
        for (const Roots::ProjectFolder& folder : Roots::PROJECT_FOLDERS) {
            if (folder.made && top == std::filesystem::path(folder.name)) return true;
        }
        return false;
    };
    ProjectFiles files;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) {
        const std::filesystem::path path = entry.path().lexically_relative(root);
        if (!entry.is_regular_file() || isMade(*path.begin())) continue;
        files[path.generic_string()] = readText(entry.path());
    }
    return files;
}

Engine::MeshAsset engineShape(const std::string& file) {
    AssetFolder& engine = AssetFolder::engine();
    const std::string name = AssetName::mesh(file, 0);
    std::optional<TableRow> row = servingRow(engine, AssetType::Mesh, name, {});
    if (!row) {
        engine.open();
        row = servingRow(engine, AssetType::Mesh, name, {});
    }
    REQUIRE(row.has_value());
    MeshAsset mesh;
    REQUIRE(AssetCook::readMesh(engine.cookedFile(row->cooked), mesh));
    return mesh;
}

std::filesystem::path engineDir() { return Roots::engineRoot(); }

bool isPrimaryTree() { return VKM_TEST_PRIMARY_TREE; }

std::filesystem::path testProjects() { return VKM_TEST_PROJECTS; }

} // namespace Vkm::Test
