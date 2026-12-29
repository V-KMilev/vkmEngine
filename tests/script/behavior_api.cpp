// What a behavior can use from behavior_api.h. The test harness, included after it, declares nothing that the behaviors here call.

#include "system/script/behavior_api.h"

#include "debug/error/engine_error_log.h"
#include "ecs/scene.h"
#include "io/json/own_file.h"
#include "io/project/project.h"

#include "harness/check.h"
#include "harness/game.h"
#include "harness/projects.h"
#include "harness/scratch.h"

namespace ScriptApi {

struct Progress {
    int         runs = 0;
    std::string hero = "nobody";
};

} // namespace ScriptApi

VKM_REFLECT_BEGIN(::ScriptApi::Progress)
    VKM_F(runs)
    VKM_F(hero)
VKM_REFLECT_END()

namespace ScriptApi {

using namespace Vkm::Engine;

class RunCounter : public Behavior<RunCounter> {
    public:
        void onStart() override {
            Progress progress = readOwnFile<Progress>(playerFile("progress.json"));
            ++progress.runs;
            writeOwnFile(playerFile("progress.json"), progress);
        }
};

} // namespace ScriptApi

VKM_BEHAVIOR(::ScriptApi::RunCounter)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;

TEST("a behavior keeps its player's progress in a reflected struct with readOwnFile and writeOwnFile, from behavior_api.h alone, in the folder that the project names, and a field gone wrong reads as its default") {
    const std::filesystem::path root = openProject();
    writeText(root / "project.json", R"({"name": "Tower Run", "playerFolder": "Tower Climb"})");
    Project tower;
    tower.name         = "Tower Run";
    tower.playerFolder = "Tower Climb";
    const std::filesystem::path file = Roots::playerFile("Tower Climb", "progress.json");
    // The errors that the run's behaviors reported.
    const auto runOnce = [&] {
        Game game;
        game.engine().open(tower);
        addBehavior<ScriptApi::RunCounter>(game.scene(), game.scene().createEntity());
        game.run(1);
        return game.engine().errors().entries().size();
    };

    CHECK(runOnce() == 0u);
    CHECK(runOnce() == 0u);
    CHECK(readOwnFile(file) == nlohmann::json({{"runs", 2}, {"hero", "nobody"}}));

    writeText(file, R"({"runs": "many", "hero": "Ada"})");
    CHECK(runOnce() == 0u);
    const ScriptApi::Progress read = readOwnFile<ScriptApi::Progress>(file);
    CHECK(read.runs == 1);
    CHECK(read.hero == "Ada");
}
