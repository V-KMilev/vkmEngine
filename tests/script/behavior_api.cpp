// What a behavior can use from behavior_api.h. The test harness, included after it, declares nothing that the behaviors here call.

#include "system/script/behavior_api.h"

#include "harness/check.h"
#include "harness/world.h"

namespace ScriptApi {

using namespace Vkm::Engine;

class RunCounter : public Behavior<RunCounter> {
    public:
        void onStart() override {
            const auto file     = playerFile("progress.json");
            nlohmann::json save = readOwnFile(file);
            save["runs"] = save.value("runs", 0) + 1;
            writeOwnFile(file, save);
        }
};

} // namespace ScriptApi

VKM_BEHAVIOR(::ScriptApi::RunCounter)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;

TEST("a behavior keeps its player's progress with readOwnFile and writeOwnFile, from behavior_api.h alone") {
    const std::filesystem::path root = openProject();
    writeText(root / "project.json", R"({"name": "Tower Climb"})");
    Project tower;
    tower.name = "Tower Climb";
    for (int run = 0; run < 2; ++run) {
        Game game;
        game.engine().open(tower);
        addBehavior<ScriptApi::RunCounter>(game.scene(), game.scene().createEntity());
        game.run(1);
    }
    CHECK(readOwnFile(Roots::playerFile("Tower Climb", "progress.json"))["runs"] == 2);
}
