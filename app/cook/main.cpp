#define VKM_LOG_CATEGORY "COOK"

#include <cstddef>
#include <cstdlib>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "vkm_log/logger.h"
#include "vkm_platform/process/this_process.h"
#include "vkm_platform/threading/thread_pool.h"

#include "cook/cook.h"
#include "cook/game_cook.h"
#include "cook/package_list.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/engine_assets.h"
#include "io/project/project.h"
#include "io/project/roots.h"

#include "cook/questions.h"
#include "host_boot.h"

namespace {

constexpr std::string_view ENGINE_FLAG = "--engine";  ///< As the only argument, it cooks the engine's own folder.

const char* whyIncomplete() {
    return Vkm::Platform::stopRequested() ? "it was asked to stop" : "each failure is reported above";
}

int cookEngine() {
    using namespace Vkm::Engine;
    AssetFolder& engine = AssetFolder::engine();
    bool images = true;
    for (const EngineImage& image : EngineImages::ALL) {
        if (Vkm::Platform::stopRequested()) break;
        images = Cook::cookAsset(engine, AssetType::Texture, std::string(image.name), image.use()) && images;
    }
    const bool cooked = images && Cook::cookFolder(engine);
    // The shapes that a person creates are copied into the project with their rows. One that cannot be unwrapped is lit live.
    const std::vector<std::string> shapes = engine.namesOf(AssetType::Mesh);
    Vkm::Platform::parallelFor(shapes.size(), 1, [&](size_t i) {
        Cook::cookUnwrapped(engine, shapes[i], [] { return !Vkm::Platform::stopRequested(); });
    });
    engine.saveChanges();
    if (!cooked || Vkm::Platform::stopRequested() || !Cook::writeEngineList(engine)) {
        LOG_ERROR("The cook of the engine's folder did not complete: %s", whyIncomplete());
        return EXIT_FAILURE;
    }
    LOG_INFO("The engine's folder is cooked in %s", engine.cookedDir().string().c_str());
    return EXIT_SUCCESS;
}

// After a failed cook the table may lack files that the project still uses, so none is deleted.
int cookProject(const Vkm::Engine::Project& project) {
    if (Vkm::Engine::Roots::projectRoot().empty()) {
        LOG_ERROR("No project to cook: name its folder, or %s for the engine's own", ENGINE_FLAG.data());
        return EXIT_FAILURE;
    }
    Vkm::Engine::AssetFolder& folder = Vkm::Engine::AssetFolder::project();
    folder.open();
    const std::optional<Vkm::Engine::Cook::CookedGame> game = Vkm::Engine::Cook::cookGame(project);
    if (!game) {
        LOG_ERROR("The cook of '%s' did not complete: %s", project.name.c_str(), whyIncomplete());
        return EXIT_FAILURE;
    }
    if (!Vkm::Engine::Cook::writeGameList(project, *game)) return EXIT_FAILURE;
    LOG_INFO(
        "Cooked %zu scene(s) and %zu prefab(s) of '%s': %zu asset(s) reached",
        game->scenes.size(),
        game->prefabs.size(),
        project.name.c_str(),
        game->rows.size()
    );
    folder.removeUnnamedCooked();
    return EXIT_SUCCESS;
}

int cook(int argc, char** argv, const Vkm::Engine::Project& project) {
    // One worker less than there are logical CPUs, because this thread also cooks while it waits for what it loads.
    Vkm::Platform::startPool(Vkm::Platform::logicalCpuCount() - 1);
    Vkm::Engine::setCooker(&Vkm::Engine::Cook::cookAsset);
    if (argc == 2 && argv[1] == ENGINE_FLAG) return cookEngine();
    if (!Vkm::App::refuseExtraArgs(argc, argv)) return EXIT_FAILURE;
    return cookProject(project);
}

} // namespace

int main(int argc, char** argv) {
    const std::function<int()> answer = Vkm::App::questionIn(argc, argv);
    if (answer) return Vkm::App::runCaught(answer);
    return Vkm::App::runProgram(argc, argv, Vkm::App::HostRole{}, [&](const Vkm::Engine::Project& project) {
        return cook(argc, argv, project);
    });
}
