// Every example, played as the runtime plays it: its entry scene and each scene its bench names.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "vkm_platform/process/child_process.h"

#include "cook/cook.h"
#include "core/clock.h"
#include "ecs/scene.h"
#include "host.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "runtime/bench_system.h"
#include "system/async_loader/async_loader_system.h"
#include "system/script/module/script_module.h"

#include "harness/check.h"
#include "harness/game.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using Vkm::App::BenchPlan;
using Vkm::App::BenchView;
namespace fs = std::filesystem;

namespace {

constexpr int TICKS = 600;  ///< Ten seconds at 60 ticks a second.

constexpr char PLAYED[] = "VKM_TEST_AGAIN";  ///< Set for the run of this test that plays one scene, named as `<example's folder>/<scene>`. A process plays only one world, because the end of an engine ends its thread pool.

void setVariable(const char* key, const std::string& value) {
#if defined(_WIN32)
    _putenv_s(key, value.c_str());
#else
    if (value.empty()) unsetenv(key);
    else setenv(key, value.c_str(), 1);
#endif
}

std::optional<Project> openExample(const fs::path& root, ScriptModule& module) {
    openTreeProject(root);
    setCooker(&Cook::cookAsset);
    AssetFolder::engine().open();
    AssetFolder::project().open();
    std::optional<Project> project = loadProject(root);
    if (!project || !Vkm::App::bootGameplayModule(module, "playing")) return std::nullopt;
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

void play(const std::string& played) {
    const size_t cut = played.find('/');
    const std::vector<fs::path> examples = projectsIn(Roots::examples());
    const auto root = std::find_if(examples.begin(), examples.end(), [&](const fs::path& example) {
        return example.filename().generic_string() == played.substr(0, cut);
    });
    REQUIRE(root != examples.end());
    ScriptModule module;
    std::optional<Project> project = openExample(*root, module);
    REQUIRE(project.has_value());
    project->entryScene = played.substr(cut + 1);

    Game game;
    game.engine().open(*project);
    REQUIRE(Vkm::App::bootPlayedWorld(game.engine(), "play"));
    module.setupNetwork(game.engine().net(), game.engine().carried());
    CHECK(awaitAsyncLoads(game.resources()));
    game.run(TICKS, [&](int) { Vkm::App::closeMenus(game.scene()); });
    CHECK(game.clock().tick() >= static_cast<uint32_t>(TICKS));
    const std::string said = logText();
    if (!said.empty()) fail(__FILE__, __LINE__, "it logged:\n" + said);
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

} // namespace

TEST("every example plays its entry scene and each scene its bench names for 600 ticks with no error or warning") {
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
    for (const std::string& fault : faults) std::printf("%s\n", fault.c_str());
    CHECK(plays > 0);
    CHECK(faults.empty());
}
