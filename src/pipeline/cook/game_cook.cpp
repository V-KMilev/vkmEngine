#define VKM_LOG_CATEGORY "COOK"

#include "cook/game_cook.h"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <map>
#include <string>
#include <system_error>
#include <utility>

#include "vkm_log/logger.h"
#include "vkm_platform/process/this_process.h"
#include "vkm_platform/threading/thread_pool.h"

#include "cook/cook.h"
#include "ecs/scene.h"
#include "io/asset/asset_loader.h"
#include "io/asset/texture_uses.h"
#include "io/list_files.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/scene/prefab.h"
#include "io/scene/scene_file.h"
#include "io/scene/scene_serializer.h"
#include "mesh/lightmap_unwrap.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/font_asset.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "system/async_loader/async_loader_system.h"

namespace Vkm::Engine::Cook {

namespace {

namespace fs = std::filesystem;

using GameRows = std::map<std::pair<std::string, std::string>, TableRow>;

using WorldLoad = std::function<bool(Scene& scene, const Loader& loader)>;

std::optional<std::vector<fs::path>> worldsIn(const fs::path& dir) {
    std::optional<std::vector<fs::path>> files = listFiles(dir, Walk::Tree);
    if (!files) return std::nullopt;
    const auto notAWorld = [](const fs::path& file) { return file.extension() != SCENE_EXTENSION; };
    files->erase(std::remove_if(files->begin(), files->end(), notAWorld), files->end());
    return files;
}

std::optional<CookedGame> worldsOf(const Project& project) {
    std::optional<std::vector<fs::path>> scenes  = worldsIn(Roots::scenes());
    std::optional<std::vector<fs::path>> prefabs = worldsIn(Roots::prefabs());
    if (!scenes || !prefabs) {
        LOG_ERROR("A partial sweep would cook a partial game, so nothing was cooked.");
        return std::nullopt;
    }
    if (!project.entryScene.empty()) {
        const fs::path entry = Roots::resolveProjectPath(project.entryScene);
        const auto isEntry = [&](const fs::path& scene) {
            std::error_code ec;
            return fs::equivalent(scene, entry, ec);
        };
        if (std::none_of(scenes->begin(), scenes->end(), isEntry)) scenes->insert(scenes->begin(), entry);
    }
    return CookedGame{std::move(*scenes), std::move(*prefabs), {}};
}

// False when an asset has no row to serve it, as when its file was saved after the world loaded. Each is logged.
bool addRowsOf(const fs::path& world, const ResourceManager& resources, GameRows& rows) {
    AssetFolder& folder = AssetFolder::project();
    bool complete = true;
    forEachAssetKind([&](auto kind) {
        using Asset = typename decltype(kind)::Type;
        resources.forEachOfType<Asset>([&](Handle<Asset>, const Asset& asset) {
            if (asset.isHidden()) return;
            std::optional<TableRow> row = servingRow(folder, ASSET_TYPE<Asset>, asset.name(), useOf(asset));
            if (!row) {
                LOG_ERROR(
                    "'%s', which '%s' uses, changed while the game was cooked, so a package would leave it out. Cook again.",
                    asset.name().c_str(),
                    world.string().c_str()
                );
                complete = false;
                return;
            }
            // An earlier world can have taken the mesh before it was unwrapped.
            if (row->use == LIGHTMAP_USE) rows.erase({row->name, {}});
            rows[{row->name, row->use}] = std::move(*row);
        });
    });
    return complete;
}

bool loadWorld(const fs::path& file, const WorldLoad& load, GameRows& rows) {
    if (Platform::stopRequested()) return false;

    Scene           scene;
    ResourceManager resources;
    LoadFailures    failures;
    const Loader loader = Loader(resources).notingFailures(failures);
    const bool   loaded = load(scene, loader) && awaitAsyncLoads(resources);
    if (!loaded) {
        LOG_ERROR("Failed to load '%s'", file.string().c_str());
        return false;
    }
    if (!failures.empty()) {
        LOG_ERROR(
            "'%s' loaded with %zu failure(s), each reported above, so a package of it would ship the slots "
            "they left empty. A file the world names and the project does not have has to be put back.",
            file.string().c_str(),
            failures.size()
        );
        return false;
    }
    const std::vector<std::string> meshes = meshesToUnwrap(scene, resources);
    Platform::parallelFor(meshes.size(), 1, [&](size_t i) {
        if (Platform::stopRequested()) return;
        LOG_INFO("Unwrapping '%s' for baked light", meshes[i].c_str());
        cookUnwrapped(AssetFolder::project(), meshes[i], [] { return !Platform::stopRequested(); });
    });
    if (Platform::stopRequested()) return false;
    if (!addRowsOf(file, resources, rows)) return false;
    LOG_INFO("Cooked '%s'", file.string().c_str());
    return true;
}

bool loadProjectNames(const Project& project, const Loader& loader) {
    bool loaded = true;
    for (const std::string& font : project.fonts) loaded = loadAsset<FontAsset>(font, loader) && loaded;
    const std::string& grading = project.render.gradingLut;
    if (!grading.empty()) {
        loaded = loadTexture(grading, textureUseOf(project.render, "gradingLut"), loader) && loaded;
    }
    for (const SplashEntry& logo : project.splash) {
        loaded = loadTexture(logo.image, textureUseOf(logo, "image"), loader) && loaded;
    }
    // A picture left empty is the engine's own screen, which every package carries.
    std::vector<std::string> pictures{project.loading.picture};
    for (const ScenePicture& own : project.loading.scenes) pictures.push_back(own.picture);
    for (const std::string& picture : pictures) {
        if (!picture.empty()) loaded = loadTexture(picture, textureUseOf(project.loading, "picture"), loader) && loaded;
    }
    return loaded;
}

} // namespace

std::optional<CookedGame> cookGame(const Project& project) {
    std::optional<CookedGame> game = worldsOf(project);
    if (!game) return std::nullopt;

    GameRows rows;
    bool cooked = true;
    for (const fs::path& scene : game->scenes) {
        cooked = loadWorld(scene, [&](Scene& world, const Loader& loader) {
            return SceneSerializer::load(world, loader, scene.string());
        }, rows) && cooked;
    }
    for (const fs::path& prefab : game->prefabs) {
        cooked = loadWorld(prefab, [&](Scene& world, const Loader& loader) {
            return static_cast<bool>(Prefab::instantiate(world, loader, prefab.string()));
        }, rows) && cooked;
    }
    cooked = loadWorld(Project::FILE, [&](Scene&, const Loader& loader) {
        return loadProjectNames(project, loader);
    }, rows) && cooked;
    AssetFolder::project().saveChanges();
    if (!cooked) return std::nullopt;

    for (auto& [key, row] : rows) game->rows.push_back(std::move(row));
    return game;
}

} // namespace Vkm::Engine::Cook
