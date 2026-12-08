#define VKM_LOG_CATEGORY "EDITOR"

#include "session/asset/terrain_files.h"

#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include "vkm_log/logger.h"

#include "io/asset/asset_loader.h"
#include "io/asset/terrain_file.h"
#include "io/project/roots.h"
#include "resource/asset/terrain_asset.h"
#include "resource/resource_manager.h"
#include "session/asset/asset_writes.h"
#include "session/asset/editor_cook.h"

namespace Vkm::Engine {

namespace {

// Collected first, so that a caller can change the terrains.
std::vector<TerrainHandle> namedTerrains(const ResourceManager& resources) {
    std::vector<TerrainHandle> terrains;
    resources.forEachOfType<TerrainAsset>([&](TerrainHandle handle, const TerrainAsset& terrain) {
        if (!terrain.isHidden() && !terrain.name().empty()) terrains.push_back(handle);
    });
    return terrains;
}

std::optional<bool> matchesItsFile(const TerrainAsset& terrain, const ResourceManager& resources) {
    const TerrainFile::Body onDisk = TerrainFile::readBody(Roots::resolveProjectPath(terrain.name()));
    if (!onDisk.error.empty()) return std::nullopt;
    if (onDisk.bytes == TerrainFile::encode(terrain, resources)) return true;
    const TerrainFile::Decoded other = TerrainFile::decode(onDisk.bytes.data(), onDisk.bytes.size());
    if (!other.error.empty()) return std::nullopt;
    return false;
}

} // namespace

bool writeTerrainFiles(ResourceManager& resources, std::vector<FileLeft>& left) {
    bool written = true;
    for (const TerrainHandle handle : namedTerrains(resources)) {
        const TerrainAsset& terrain = resources.get(handle);
        // A terrain's name is the path of its file in the project.
        const std::string& name = terrain.name();
        const FileState state   = fileStateOf(terrain, matchesItsFile(terrain, resources));
        if (state == FileState::Same) continue;
        if (state != FileState::Behind) {
            left.push_back({name, state});
            continue;
        }
        const std::filesystem::path path = Roots::resolveProjectPath(name);
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        if (!TerrainFile::write(path, terrain, resources)) {
            written = false;
            continue;
        }
        cookWritten(resources, name);
        resources.markRead(handle);
    }
    return written;
}

bool writeTerrainCopies(
    const ResourceManager& resources,
    const std::filesystem::path& dir,
    std::map<std::string, uint64_t>& unsaved
) {
    bool kept = true;
    for (const TerrainHandle handle : namedTerrains(resources)) {
        const TerrainAsset& terrain = resources.get(handle);
        if (fileStateOf(terrain, matchesItsFile(terrain, resources)) == FileState::Same) continue;
        unsaved[terrain.name()] = terrain.cooked();
        kept = TerrainFile::write(dir / terrain.name(), terrain, resources) && kept;
    }
    return kept;
}

bool readTerrainCopy(ResourceManager& resources, const std::string& name, const std::filesystem::path& copy) {
    const TerrainFile::Body kept = TerrainFile::readBody(copy);
    TerrainFile::Decoded read;
    if (kept.error.empty()) read = TerrainFile::decode(kept.bytes.data(), kept.bytes.size());
    const std::string& wrong = kept.error.empty() ? read.error : kept.error;
    if (!wrong.empty()) {
        LOG_ERROR("Terrain '%s' is not brought back: its kept copy %s", name.c_str(), wrong.c_str());
        return false;
    }
    const TerrainHandle handle = loadAsset<TerrainAsset>(name, resources);
    if (!handle) {
        LOG_ERROR("Terrain '%s' is not brought back: no file serves its name", name.c_str());
        return false;
    }
    TerrainFile::resolve(read.terrain, read.names, resources);
    resources.swapValue(handle, read.terrain);
    return true;
}

} // namespace Vkm::Engine
