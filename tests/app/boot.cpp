// Every host but the cooker opens a project's world the same way.

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

#include "core/clock.h"
#include "core/frame/arrival/scene_change.h"
#include "core/input_map.h"
#include "core/system.h"
#include "ecs/component/light/light.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "ecs/settings/environment.h"
#include "ecs/settings/physics_settings.h"
#include "host.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/scene/scene_serializer.h"
#include "resource/resource_manager.h"

#include "harness/check.h"
#include "harness/game.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

Project projectAt(const std::filesystem::path& root) {
    Project project = loadProject(root).value_or(Project{});
    return project;
}

} // namespace

TEST("a scene saved as the editor saves it is the world the game opens, on the project's clock and actions") {
    const std::filesystem::path root = openProject();
    writeText(root / Project::FILE, R"({"name": "Opened", "tickRate": 30, "actions": {"Jump": ["Space"]}})");

    Scene authored;
    ResourceManager resources;
    const EntityId sun = authored.createEntity();
    authored.add(sun, Transform{});
    Light light;
    light.intensity = 4.0f;
    authored.add(sun, light);
    const EntityId eye = authored.createEntity();
    Transform back;
    back.position = {0.0f, 2.0f, 8.0f};
    authored.add(eye, back);
    authored.add(eye, Camera{});
    authored.environment().fog.density *= 3.0f;
    authored.physics().gravity = {0.0f, -4.0f, 0.0f};
    const std::filesystem::path scenes = root / Roots::Folder::scenes;
    REQUIRE(SceneSerializer::save(authored, resources, (scenes / "level.json").string()));
    const std::optional<Project> namedRead = loadProject(root);
    REQUIRE(namedRead);
    Project named = *namedRead;
    named.entryScene = "scenes/level.json";
    REQUIRE(saveProject(root, named));

    Game game;
    game.engine().open(projectAt(root));
    REQUIRE(Vkm::App::bootPlayedWorld(game.engine()));
    CHECK(SceneSerializer::saveToString(
        game.scene(),
        game.resources()
    ) == SceneSerializer::saveToString(authored, resources));
    CHECK(game.clock().fixedStep() == 1.0f / 30.0f);
    CHECK(game.engine().input().bindings("Jump").size() == 1u);

    const uint32_t opened = game.clock().tick();
    game.run(3);
    CHECK(game.clock().tick() == opened + 3u);
}

TEST("a played host refuses a project whose entry scene will not load, and one that names none") {
    const std::filesystem::path root = openProject();
    writeText(root / Project::FILE, R"({"name": "Broken", "entryScene": "scenes/gone.json"})");
    Game failed;
    failed.engine().open(projectAt(root));
    CHECK(!Vkm::App::bootPlayedWorld(failed.engine()));
    CHECK(countInLog("Project 'Broken' does not start: its entry scene did not load") == 1);

    writeText(root / Project::FILE, R"({"name": "Empty"})");
    Game empty;
    empty.engine().open(projectAt(root));
    CHECK(!Vkm::App::bootPlayedWorld(empty.engine()));
    CHECK(countInLog("Project 'Empty' names no entry scene, so it has no world to start in") == 1);
}
