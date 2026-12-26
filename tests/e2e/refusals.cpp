// What a host does when it cannot use what it is given.

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "io/asset/engine_assets.h"

#include "e2e/game_project.h"
#include "e2e/hosts.h"
#include "fixture/fixture.h"
#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

struct Refusal {
    std::filesystem::path    host;
    std::vector<std::string> args;
    std::string              says;
};

void expectRefused(const std::vector<Refusal>& refusals, const std::string& neverSays) {
    for (const Refusal& refusal : refusals) {
        const Ran ran = runProgram(refusal.host, refusal.args);
        CHECK(ran.exit == 1);
        CHECK(countIn(ran.output, refusal.says) >= 1);
        CHECK(countIn(ran.output, neverSays) == 0);
        if (countIn(ran.output, refusal.says) == 0) std::printf(
            "%s %s said:\n%s\n",
            refusal.host.stem().string().c_str(),
            refusal.args.back().c_str(),
            ran.output.c_str()
        );
    }
}

std::string playableProject(const std::string& name) {
    const std::filesystem::path root = openProject(name);
    writeProjectFile("scenes/main.json");
    const std::string crate = copyShape(EngineShapes::CUBE, "crate");
    authorScene("scenes/main.json", {{"Crate", crate, {0.0f, 0.5f, 0.0f}, 1.0f}});
    installModule("game_v1");
    return root.string();
}

} // namespace

TEST("a host refuses an argument it does not know, naming it, before it loads anything") {
    const std::string game     = playableProject("game");
    const std::string plan     = (std::filesystem::path(game) / "no_plan.json").string();
    const std::string unbudget = (std::filesystem::path(game) / "unbudgeted.json").string();
    writeText(unbudget, R"({ "tiers": [{ "tier": "Max" }], "views": [{ "name": "spawn" }] })");
    expectRefused({
        {RUNTIME, {game, "--bogus"}, "Unrecognized argument '--bogus'"},
        {RUNTIME, {game, "--view", "Sideways"}, "--view needs a debug view to show, one of: Lit,"},
        {RUNTIME, {game, "--connect"}, "--connect needs an address to join"},
        {RUNTIME, {game, "--bench"}, "--bench needs a plan to run"},
        {RUNTIME, {game, "--bench", plan}, "Bench plan: cannot open '" + plan + "'"},
        {RUNTIME, {game, "--bench", unbudget}, unbudget + ": tier 'Max' needs an averageMs and a low1Ms over 0"},
        {SERVER, {game, "--port", "70000"}, "'70000' is not a port to serve on"},
        {SERVER, {game, "--port"}, "--port needs a number to serve on"},
        {SERVER, {game, "--players"}, "Unrecognized argument '--players'"},
        {COOK, {game, "extra"}, COOK.stem().string() + " takes a project directory and nothing else, and 'extra' is neither"},
    }, "Loaded game module");
}

TEST("a host refuses a project it cannot play or cook, and a folder that is no project, saying how to put it right") {
    const std::string unbuilt = playableProject("unbuilt");
    std::filesystem::remove(Roots::gameplayModule());

    const std::string stale = playableProject("stale");
    installModule("game_stale");

    const std::string offline = playableProject("offline");
    installModule("game_offline");

    const std::string worldless = playableProject("worldless");
    writeProjectFile("");

    const std::string gone = playableProject("gone");
    writeProjectFile("scenes/gone.json");

    const std::string missing = playableProject("missing");
    authorScene("scenes/main.json", {{"Rock", "assets/rock.glb:mesh0", {0.0f, 0.0f, 0.0f}}});

    // No world names the splash logo, so only this check finds it missing.
    const std::string logoless = playableProject("logoless");
    writeProjectFile("scenes/main.json", R"("splash": [{ "image": "assets/logo.png" }])");

    // A folder that is not a project, beside one that is.
    const std::filesystem::path nowhere = scratch() / "nowhere";
    std::filesystem::create_directories(nowhere);
    const std::string quoted    = "'" + nowhere.string() + "'";
    const std::string noProject = quoted + " is not a project: it does not exist, or no project.json is in it or above it";

    expectRefused({
        {RUNTIME, {unbuilt}, ": build the project first"},
        {RUNTIME, {unbuilt}, "has no asset table, so none of its assets loads: cook it with `vkm cook " + unbuilt + "`"},
        {SERVER, {unbuilt}, ": build the project first"},
        {RUNTIME, {stale}, "was built against " VKM_ENGINE_NAME " 0.0.0 but this is " VKM_ENGINE_VERSION ". Rebuild the module (vkm build)."},
        {SERVER, {offline}, "has no vkmSetupNetwork entry, so it cannot take players"},
        {SERVER, {worldless}, "names no entry scene, so it has no world to start in"},
        {SERVER, {gone}, "does not start: its entry scene did not load"},
        {COOK, {missing}, "loaded with 1 failure(s)"},
        {COOK, {logoless}, "Failed to load 'project.json'"},
        {RUNTIME, {nowhere.string()}, noProject},
        {SERVER, {nowhere.string()}, noProject},
        {COOK, {nowhere.string()}, noProject},
    }, "Serving '");
}
