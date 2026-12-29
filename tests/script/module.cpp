// The project's gameplay module as a host loads it. The modules are the fixture's (tests/fixture/).

#include <filesystem>
#include <string>
#include <system_error>

#include <nlohmann/json.hpp>

#include "base/container/type_values.h"
#include "base/event/event_bus.h"
#include "debug/error/engine_error_log.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "io/project/roots.h"
#include "io/scene/component_serializer.h"
#include "resource/resource_manager.h"
#include "net/net_session.h"
#include "net/wire/schema.h"
#include "system/script/behavior_registry.h"
#include "system/script/behavior_system.h"
#include "system/script/module/script_module.h"
#include "system/script/behaviors.h"
#include "vkm_platform/process/this_process.h"

#include "fixture/fixture.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

int copiesBeside(const std::filesystem::path& module) {
    const std::string prefix = module.stem().string() + ".loaded.";
    int copies = 0;
    std::error_code ec;
    for (const auto& file : std::filesystem::directory_iterator(module.parent_path(), ec)) {
        copies += file.path().filename().string().rfind(prefix, 0) == 0;
    }
    return copies;
}

EntityId addScripted(Scene& scene, const std::string& type, const nlohmann::json& fields) {
    const EntityId id = scene.createEntity();
    scene.add(id, Transform{});
    nlohmann::json script;
    script["behaviors"] = {{{"type", type}, {"properties", fields}}};
    ScriptComponent component;
    ResourceManager noAssets;  // The fixture's behaviors name none.
    ComponentSerializer::load(script, component, noAssets);
    scene.add(id, std::move(component));
    return id;
}

EntityId addCounter(Scene& scene, float speed, const std::string& label) {
    return addScripted(scene, "Counter", {{"speed", speed}, {"label", label}});
}

nlohmann::json counterOf(Scene& scene, EntityId id) {
    const ResourceManager noAssets;  // The Counter names none.
    return ComponentSerializer::save(scene.get<ScriptComponent>(id), noAssets)["behaviors"][0]["properties"];
}

void rebuildAs(const std::string& name) {
    std::error_code ec;
    std::filesystem::copy_file(
        fixtureModule(name),
        Roots::gameplayModule(),
        std::filesystem::copy_options::overwrite_existing,
        ec
    );
    REQUIRE(!ec);
}

} // namespace

TEST("the module is loaded from a copy, so a new build can land while it runs, and no copy is left behind") {
    openProject();
    const std::filesystem::path module = installModule("game_v1");
    {
        ScriptModule loader;
        EventBus events;
        REQUIRE(loader.load(module, nullptr) == ModuleLoad::Loaded);
        CHECK(loader.isLoaded());
        CHECK(loader.modulePath() == module);
        CHECK(BehaviorRegistry::contains("Counter"));
        CHECK(copiesBeside(module) == 1);

        rebuildAs("game_v2");
        Scene scene;
        ResourceManager resources;
        BehaviorSystem behaviors;
        REQUIRE(loader.reload(scene, resources, behaviors, events));
        CHECK(copiesBeside(module) == 1);

        // Over the running module, as the editor does for the next project.
        REQUIRE(loader.load(module, &events) == ModuleLoad::Loaded);
        CHECK(copiesBeside(module) == 1);
    }
    CHECK(!BehaviorRegistry::contains("Counter"));
    CHECK(copiesBeside(module) == 0);
    CHECK(std::filesystem::exists(module));
}

TEST("a module built for another engine, for none, or with no entry to register behaviors is refused, saying what to do") {
    struct Refusal {
        const char* fixture;
        std::string says;
    };
    const Refusal refusals[] = {
        {"game_stale", "was built against " VKM_ENGINE_NAME " 0.0.0 but this is " VKM_ENGINE_VERSION ". Rebuild the module (vkm build)."},
        {"game_unversioned", "declares no engine version. Rebuild it against " VKM_ENGINE_NAME " " VKM_ENGINE_VERSION},
        {"game_unregistering", "has no vkmRegisterBehaviors entry"},
    };
    for (const Refusal& refusal : refusals) {
        // A project for each, because a library that was mapped once may stay mapped under its name.
        openProject(refusal.fixture);
        const std::filesystem::path module = installModule(refusal.fixture);
        ScriptModule loader;
        CHECK(loader.load(module, nullptr) == ModuleLoad::Refused);
        CHECK(!loader.isLoaded());
        CHECK(countInLog(refusal.says) == 1);
        CHECK(copiesBeside(module) == 0);
        const std::vector<ErrorReport> refused = drainErrorReports();
        REQUIRE(refused.size() == 1);
        CHECK(refused[0].category == "Script");
    }

    openProject("no_library");
    writeText(Roots::gameplayModule(), "not a library");
    ScriptModule loader;
    CHECK(loader.load(Roots::gameplayModule(), nullptr) == ModuleLoad::Refused);
    CHECK(countInLog("dlopen failed") + countInLog("LoadLibrary") == 1);
    // A missing file is not refused, because the project is not built yet.
    std::filesystem::remove(Roots::gameplayModule());
    CHECK(loader.load(Roots::gameplayModule(), nullptr) == ModuleLoad::Missing);
    CHECK(!loader.isLoaded());
    CHECK(loader.modulePath() == Roots::gameplayModule());
}

TEST("a new build reloads into the running game: each behavior keeps its fields and starts again on the new code") {
    openProject();
    installModule("game_v1");
    ScriptModule loader;
    REQUIRE(loader.load(Roots::gameplayModule(), nullptr) == ModuleLoad::Loaded);
    Game game;
    const nlohmann::json fields = {{"speed", 2.0f}, {"label", "kept"}, {"marks", {"a", "b"}}};
    const EntityId crate = addScripted(game.scene(), "Counter", fields);

    nlohmann::json before;
    bool reloaded = false;
    game.run(120, [&](int frame) {
        if (frame != 60) return;
        before = counterOf(game.scene(), crate);
        rebuildAs("game_v2");
        reloaded = loader.reload(game.scene(), game.resources(), game.systems().behaviors, game.events());
    });

    REQUIRE(reloaded);
    const nlohmann::json after = counterOf(game.scene(), crate);
    CHECK(before["build"] == 1);
    CHECK(before["starts"] == 1);
    CHECK(after["build"] == 2);
    CHECK(after["starts"] == 2);
    CHECK(after["speed"] == 2.0f);
    CHECK(after["label"] == "kept");
    CHECK(after["marks"] == nlohmann::json({"a", "b"}));
    CHECK(after["beats"].get<int>() > before["beats"].get<int>());
    // Two seconds at 2 m/s, so the reload cost no tick.
    CHECK_NEAR(game.scene().get<Transform>(crate).position.x, 4.0f, 1e-4f);
}

TEST("a behavior's batch waits for its work as the behavior goes, so the work has left the module's code before a reload unmaps it") {
    openProject();
    installModule("game_v1");
    ScriptModule loader;
    REQUIRE(loader.load(Roots::gameplayModule(), nullptr) == ModuleLoad::Loaded);
    Game game;
    addScripted(game.scene(), "Searcher", nlohmann::json::object());

    bool reloaded     = false;
    int endedAtReload = 0;
    game.run(20, [&](int frame) {
        if (frame != 10) return;
        rebuildAs("game_v2");
        reloaded      = loader.reload(game.scene(), game.resources(), game.systems().behaviors, game.events());
        endedAtReload = countInLog("The search ended");
    });

    CHECK(reloaded);
    CHECK(endedAtReload == 1);
}

TEST("what a game carries goes while its module is loaded: at a reload, before the old build is unmapped, and at the game's end") {
    openProject();
    installModule("game_v1");
    ScriptModule loader;
    REQUIRE(loader.load(Roots::gameplayModule(), nullptr) == ModuleLoad::Loaded);
    Game game;
    addScripted(game.scene(), "Keeper", nlohmann::json::object());

    bool reloaded    = false;
    int wentAtReload = 0;
    game.run(20, [&](int frame) {
        if (frame != 10) return;
        rebuildAs("game_v2");
        reloaded     = loader.reload(game.scene(), game.resources(), game.systems().behaviors, game.events());
        wentAtReload = countInLog("The keepsake went");
    });

    CHECK(reloaded);
    // The old build's keepsake says so in its own code, which a reload that unmapped it first could not run.
    CHECK(wentAtReload == 1);
    CHECK(countInLog("The keepsake went") == 2);
}

TEST("a reload that finds a broken build keeps the module running, with its behaviors, and says why") {
    openProject();
    installModule("game_v1");
    ScriptModule loader;
    REQUIRE(loader.load(Roots::gameplayModule(), nullptr) == ModuleLoad::Loaded);
    Game game;
    const EntityId crate = addCounter(game.scene(), 1.0f, "steady");

    bool reloaded = true;
    game.run(60, [&](int frame) {
        if (frame != 30) return;
        rebuildAs("game_stale");
        reloaded = loader.reload(game.scene(), game.resources(), game.systems().behaviors, game.events());
    });
    const EngineErrorLog& errors = game.engine().errors();

    CHECK(!reloaded);
    CHECK(loader.isLoaded());
    CHECK(BehaviorRegistry::contains("Counter"));
    const nlohmann::json counter = counterOf(game.scene(), crate);
    CHECK(counter["starts"] == 1);
    CHECK(counter["build"] == 1);
    CHECK_NEAR(game.scene().get<Transform>(crate).position.x, 1.0f, 1e-4f);
    REQUIRE(errors.entries().size() == 1);
    CHECK(errors.entries()[0].message.find("Reload refused") == 0);
}

TEST("a value that an enum of the new build lacks is named once, however many entities hold it, and reads as the default") {
    openProject();
    installModule("game_v1");
    ScriptModule loader;
    REQUIRE(loader.load(Roots::gameplayModule(), nullptr) == ModuleLoad::Loaded);
    Game game;
    const EntityId crate  = addScripted(game.scene(), "Counter", {{"gait", "Crawl"}});
    const EntityId barrel = addScripted(game.scene(), "Counter", {{"gait", "Run"}});
    addScripted(game.scene(), "Counter", {{"gait", "Crawl"}});
    REQUIRE(counterOf(game.scene(), crate)["gait"] == "Crawl");

    bool reloaded = false;
    game.run(20, [&](int frame) {
        if (frame != 10) return;
        rebuildAs("game_v2");
        reloaded = loader.reload(game.scene(), game.resources(), game.systems().behaviors, game.events());
    });

    REQUIRE(reloaded);
    CHECK(countInLog("Unknown value 'Crawl' of 'Script.Counter.gait' in 'the running scene'") == 1);
    CHECK(countInLog("Unknown value") == 1);
    CHECK(countInLog("Unknown field") == 0);
    CHECK(counterOf(game.scene(), crate)["gait"] == "Walk");
    CHECK(counterOf(game.scene(), barrel)["gait"] == "Run");
}

TEST("a behavior that the new build lacks is named once, however many entities hold it, and comes back with its fields when a later build has it again") {
    openProject();
    installModule("game_v1");
    ScriptModule loader;
    REQUIRE(loader.load(Roots::gameplayModule(), nullptr) == ModuleLoad::Loaded);
    Game game;
    const EntityId clerk = addScripted(game.scene(), "Retired", {{"pension", 7.0f}});
    addScripted(game.scene(), "Retired", {{"pension", 8.0f}});

    size_t heldAsText = 0;
    bool   dropped    = false;
    bool   returned   = false;
    game.run(40, [&](int frame) {
        if (frame != 10 && frame != 20) return;
        rebuildAs(frame == 10 ? "game_v2" : "game_v1");
        const bool reloaded = loader.reload(game.scene(), game.resources(), game.systems().behaviors, game.events());
        (frame == 10 ? dropped : returned) = reloaded;
        if (frame == 10) heldAsText = game.scene().get<ScriptComponent>(clerk).unknown.size();
    });

    REQUIRE(dropped);
    REQUIRE(returned);
    CHECK(heldAsText == 1);
    CHECK(countInLog("'the running scene' names the behavior 'Retired'") == 1);
    REQUIRE(game.scene().get<ScriptComponent>(clerk).behaviors.size() == 1);
    CHECK(counterOf(game.scene(), clerk)["pension"] == 7.0f);
    CHECK(counterOf(game.scene(), clerk)["starts"] == 2);
}

TEST("behaviors held as text while no module is loaded come to life, fields and all, when one is built") {
    openProject();
    ScriptModule loader;
    Game game;
    REQUIRE(loader.load(Roots::gameplayModule(), &game.events()) == ModuleLoad::Missing);
    const EntityId crate = addCounter(game.scene(), 3.0f, "waiting");
    addScripted(game.scene(), "NobodysBehavior", {});
    CHECK(game.scene().get<ScriptComponent>(crate).unknown.size() == 1);

    bool loaded = false;
    game.run(70, [&](int frame) {
        if (frame != 10) return;
        installModule("game_v1");
        loaded = loader.reload(game.scene(), game.resources(), game.systems().behaviors, game.events());
    });

    REQUIRE(loaded);
    const ScriptComponent& script = game.scene().get<ScriptComponent>(crate);
    CHECK(script.unknown.empty());
    REQUIRE(script.behaviors.size() == 1);
    const nlohmann::json counter = counterOf(game.scene(), crate);
    CHECK(counter["speed"] == 3.0f);
    CHECK(counter["label"] == "waiting");
    CHECK(counter["starts"] == 1);
    CHECK(countInLog("'the running scene' names the behavior 'NobodysBehavior'") == 1);
    // Sixty ticks at 3 m/s, from the tick after the load.
    CHECK_NEAR(game.scene().get<Transform>(crate).position.x, 3.0f, 1e-4f);
}

TEST("a module's network entry adds its types after the engine's, and a module without one says it has none") {
    openProject();
    installModule("game_v1");
    {
        ScriptModule loader;
        REQUIRE(loader.load(Roots::gameplayModule(), nullptr) == ModuleLoad::Loaded);
        NetSession session;
        TypeValues carried;
        CHECK(loader.setupNetwork(session, carried));
        CHECK(NetSchema::indexOf("Transform") == 0);
        CHECK(NetSchema::indexOf("Health") == static_cast<int>(NetSchema::types().size()) - 1);
    }
    CHECK(NetSchema::types().empty());

    openProject("offline");
    installModule("game_offline");
    ScriptModule loader;
    REQUIRE(loader.load(Roots::gameplayModule(), nullptr) == ModuleLoad::Loaded);
    NetSession session;
    TypeValues carried;
    CHECK(!loader.setupNetwork(session, carried));
}
