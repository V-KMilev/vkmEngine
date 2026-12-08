#include "harness/projects.h"

#include <algorithm>
#include <optional>
#include <system_error>

#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/asset_names.h"
#include "io/asset/cooked/asset_cook.h"
#include "io/project/roots.h"
#include "resource/asset/mesh_asset.h"
#include "system/script/behavior_registry.h"

#include "harness/check.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;

namespace Vkm::Test {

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
