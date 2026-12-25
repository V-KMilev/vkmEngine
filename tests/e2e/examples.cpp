// Every example, played as the runtime plays it: its entry scene and each scene its bench names, and where it takes players, by two on a server.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_platform/input/input_state.h"
#include "vkm_platform/process/child_process.h"

#include "base/container/type_values.h"
#include "cook/cook.h"
#include "core/clock.h"
#include "core/host_chrome.h"
#include "ecs/scene.h"
#include "host.h"
#include "input/input_binding.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "net/net_session.h"
#include "runtime/bench_system.h"
#include "system/async_loader/async_loader_system.h"
#include "system/script/module/script_module.h"
#include "system/ui/ui_fonts.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/lockstep.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using Vkm::App::BenchPlan;
using Vkm::App::BenchView;
namespace fs = std::filesystem;

namespace {

constexpr int TICKS = 600;  ///< Nearly ten seconds at the engine's own tick rate.

constexpr char PLAYED[] = "VKM_TEST_AGAIN";  ///< Set for a run of one of these tests in a process of its own, to what it plays: `<example's folder>/<scene>`, or for two players the folder alone. The log, and a crash, are then of that play alone.

void setVariable(const char* key, const std::string& value) {
#if defined(_WIN32)
    _putenv_s(key, value.c_str());
#else
    if (value.empty()) unsetenv(key);
    else setenv(key, value.c_str(), 1);
#endif
}

// Empty when no example is in the folder @p name.
fs::path rootOf(const std::string& name) {
    for (const fs::path& root : projectsIn(Roots::examples())) {
        if (root.filename().generic_string() == name) return root;
    }
    return {};
}

std::optional<Project> openExample(const fs::path& root, ScriptModule& module) {
    openTreeProject(root);
    setCooker(&Cook::cookAsset);
    AssetFolder::engine().open();
    AssetFolder::project().open();
    std::optional<Project> project = loadProject(root);
    if (!project || !Vkm::App::bootGameplayModule(module)) return std::nullopt;
    return project;
}

std::vector<std::string> scenesOf(const Project& project, const BenchPlan& bench) {
    std::vector<std::string> scenes = {project.entryScene};
    for (const BenchView& view : bench.views) {
        const bool named = std::find(scenes.begin(), scenes.end(), view.scene) != scenes.end();
        if (!view.scene.empty() && !named) scenes.push_back(view.scene);
    }
    return scenes;
}

// As on a screen, so that the game's UI is laid out.
void giveScreen(Game& game, const Project& project) {
    game.engine().chrome().viewport = {0, 0, 1920, 1080};
    loadFonts(game.resources(), project.fonts);
}

void setControl(Game& game, const InputAction& action, bool down) {
    if (action.bindings.empty()) return;
    Vkm::Platform::InputState& device = game.engine().device();
    const InputControl& control = action.bindings.front().control;
    if (const auto* key = std::get_if<Vkm::Platform::Key>(&control)) device.setKey(*key, down);
    else device.setButton(std::get<Vkm::Platform::MouseButton>(control), down);
}

void letGo(Game& game, const Project& project) {
    for (const InputAction& action : project.actions) setControl(game, action, false);
}

// Holds the first control of each action in turn, all of them twice in @p frames frames, as the first time can fall in a countdown.
void pressInTurn(Game& game, const Project& project, int frame, int frames) {
    if (project.actions.empty()) return;
    const int held = frames / (2 * static_cast<int>(project.actions.size()));
    const int past = frame - 1;  // Frames count from 1.
    if (past % held != 0) return;
    letGo(game, project);
    setControl(game, project.actions[static_cast<size_t>(past / held) % project.actions.size()], true);
}

void failOnLog() {
    const std::string said = logText();
    if (!said.empty()) fail(__FILE__, __LINE__, "it logged:\n" + said);
}

void play(const std::string& played) {
    const size_t cut = played.find('/');
    ScriptModule module;
    std::optional<Project> project = openExample(rootOf(played.substr(0, cut)), module);
    REQUIRE(project.has_value());
    project->entryScene = played.substr(cut + 1);

    Game game;
    game.engine().open(*project);
    giveScreen(game, *project);
    REQUIRE(Vkm::App::bootPlayedWorld(game.engine()));
    module.setupNetwork(game.engine().net(), game.engine().carried());
    CHECK(awaitAsyncLoads(game.resources()));
    game.run(TICKS, [&](int frame) {
        Vkm::App::closeMenus(game.scene());
        pressInTurn(game, *project, frame, TICKS);
    });
    CHECK(game.clock().tick() >= static_cast<uint32_t>(TICKS));
    failOnLog();
}

// Set up as vkm_server and two vkm_runtime do it, but in one process and in step.
void playMatch(const std::string& example) {
    ScriptModule module;
    const std::optional<Project> project = openExample(rootOf(example), module);
    REQUIRE(project.has_value());
    const uint32_t tickRate = project->tickRate;
    Game server(tickRate, Vkm::App::Shows::Nothing);
    Game first(tickRate);
    Game second(tickRate);
    const std::vector<Game*> players = {&first, &second};
    for (Game* end : {&server, &first, &second}) {
        end->engine().open(*project);
        if (end != &server) giveScreen(*end, *project);
        REQUIRE(Vkm::App::bootPlayedWorld(end->engine()));
        CHECK(awaitAsyncLoads(end->resources()));
    }
    // The server's alone, as a module holds the players of one session, and what it replicates holds for the whole process.
    REQUIRE(module.setupNetwork(server.engine().net(), server.engine().carried()));
    REQUIRE(server.serve(0, project->maxPlayers, tickRate));
    const uint16_t port = server.engine().net().localPort();
    for (Game* player : players) REQUIRE(player->join(loopback(port), tickRate));

    // An entity has the same slot at every end.
    const auto placeAt = [](Game& end, EntityId player) {
        const EntityId here = end.scene().liveAt(player.slot());
        REQUIRE(here);
        return positionOf(end.scene(), here);
    };
    constexpr float UNSEEN = 0.05f;  // In meters: nobody sees that a player is this much off.
    const int rest = TICKS - static_cast<int>(tickRate);  // They stand still for the last second, so what was under way has arrived.
    std::vector<std::optional<glm::vec3>> seatedAt(players.size());
    runLockstep({&server, &first, &second}, TICKS, [&](int frame) {
        for (size_t i = 0; i < players.size(); ++i) {
            Game& player = *players[i];
            const NetSession& net = player.engine().net();
            Vkm::App::closeMenus(player.scene());
            if (frame < rest) pressInTurn(player, *project, frame, rest);
            else letGo(player, *project);
            if (!seatedAt[i] && net.localEntity()) seatedAt[i] = placeAt(server, net.localEntity());
            if (frame < TICKS) continue;

            REQUIRE(net.isPlaying());
            REQUIRE(net.localEntity());
            const glm::vec3 stands = placeAt(server, net.localEntity());
            for (Game* end : players) CHECK_NEAR(placeAt(*end, net.localEntity()), stands, UNSEEN);
            const glm::vec3 moved = stands - *seatedAt[i];
            CHECK(glm::length(glm::vec2(moved.x, moved.z)) > UNSEEN);
        }
    });
    failOnLog();
}

std::string playApart(const std::string& played) {
    setVariable(PLAYED, played);
    Vkm::Platform::ChildProcess run;
    std::error_code ec;
    const bool started = run.start(VKM_TEST_SELF, {runningTest()}, fs::current_path(ec));
    setVariable(PLAYED, "");
    std::string said = run.takeOutput();
    if (!started) return "it did not start: " + said;
    const auto ended = [&] {
        said += run.takeOutput();
        return !run.running();
    };
    WAIT_FOR(ended());
    said += run.takeOutput();
    return run.exitCode() == 0 ? std::string() : run.answer() + said;
}

void report(int plays, const std::vector<std::string>& faults) {
    for (const std::string& fault : faults) std::printf("%s\n", fault.c_str());
    CHECK(plays > 0);
    CHECK(faults.empty());
}

} // namespace

TEST("every example plays its entry scene and each scene its bench names for 600 ticks, its controls pressed in turn, with no error or warning") {
    if (const char* played = std::getenv(PLAYED)) return play(played);

    int plays = 0;
    std::vector<std::string> faults;
    for (const fs::path& root : projectsIn(Roots::examples())) {
        const std::string example = root.filename().generic_string();
        ScriptModule module;
        const std::optional<Project> project = openExample(root, module);
        const std::optional<BenchPlan> bench = Vkm::App::loadBenchPlan(root / "bench.json");
        if (!project || !bench) {
            faults.push_back(example + ": does not open\n" + logText());
            continue;
        }
        for (const std::string& scene : scenesOf(*project, *bench)) {
            ++plays;
            const std::string said = playApart(example + "/" + scene);
            if (!said.empty()) faults.push_back(example + "/" + scene + ":\n" + said);
        }
    }
    report(plays, faults);
}

TEST("in every example that takes players, two on one server move by their controls and each has both where the server has them, with no error or warning") {
    if (const char* played = std::getenv(PLAYED)) return playMatch(played);

    int plays = 0;
    std::vector<std::string> faults;
    for (const fs::path& root : projectsIn(Roots::examples())) {
        const std::string example = root.filename().generic_string();
        ScriptModule module;
        NetSession session;
        TypeValues carried;
        if (!openExample(root, module)) {
            faults.push_back(example + ": does not open\n" + logText());
            continue;
        }
        if (!module.setupNetwork(session, carried)) continue;
        ++plays;
        const std::string said = playApart(example);
        if (!said.empty()) faults.push_back(example + ":\n" + said);
    }
    report(plays, faults);
}
