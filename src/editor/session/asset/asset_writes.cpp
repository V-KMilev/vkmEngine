#define VKM_LOG_CATEGORY "EDITOR"

#include "session/asset/asset_writes.h"

#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include "vkm_log/logger.h"
#include "vkm_platform/process/file_remove.h"

#include "cook/cook.h"
#include "editor_state.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_names.h"
#include "io/list_files.h"
#include "io/project/roots.h"
#include "io/whole_file_write.h"
#include "resource/resource.h"
#include "session/asset/material_files.h"
#include "session/asset/terrain_files.h"

namespace Vkm::Engine {

namespace {

std::vector<std::string> copiesUnder(const std::filesystem::path& dir) {
    std::vector<std::string> names;
    const std::optional<std::vector<std::filesystem::path>> files = listFiles(dir, Walk::Tree);
    if (!files) return names;
    for (const std::filesystem::path& file : *files) {
        const std::string name = file.lexically_relative(dir).generic_string();
        const std::optional<AssetType> kind = AssetName::kindOf(name);
        if (kind == AssetType::Terrain || kind == AssetType::Material) names.push_back(name);
    }
    return names;
}

} // namespace

std::string AssetWrites::missed() const {
    if (!terrains) return "a terrain could not be written";
    if (!materials) return "a material could not be written";
    if (left.empty()) return {};
    // A file that cannot be read comes first, because only the user can mend it.
    for (const FileLeft& file : left) {
        if (file.state != FileState::Unreadable) continue;
        return file.name + " was changed outside the editor and does not read: mend or delete it";
    }
    const size_t others    = left.size() - 1;
    const std::string rest = others > 0 ? " and " + std::to_string(others) + " other file(s)" : std::string();
    return left.front().name + rest + " changed outside the editor: read again, not written over";
}

bool fileIsAsRead(const std::string& name, uint64_t cooked) {
    return cooked != 0 && Cook::keyNow(AssetFolder::project(), name) == cooked;
}

uint64_t hashNow(const std::filesystem::path& path) {
    const std::optional<FileStamp> stamp = FileStamp::of(path);
    return stamp ? stamp->hash : 0;
}

bool mayWriteOver(const std::filesystem::path& path, uint64_t known, const char* action, EditorState& state) {
    const uint64_t now = hashNow(path);
    const bool changed = known != 0 && now != 0 && now != known;
    const auto refused = state.document.refusedFiles.extract(path.string());
    if (!changed || (refused && refused.mapped() == now)) return true;
    state.document.refusedFiles[path.string()] = now;
    const std::string shown = path.filename().string();
    state.shell.toasts.push(
        ToastKind::Warning,
        shown + " changed outside the editor since it was read: " + action + " again to write over it"
    );
    return false;
}

FileState fileStateOf(const Resource& asset, std::optional<bool> same) {
    if (same == true) return FileState::Same;
    std::error_code ec;
    if (!std::filesystem::exists(Roots::resolveProjectPath(asset.name()), ec)) return FileState::Behind;
    if (fileIsAsRead(asset.name(), asset.cooked())) return FileState::Behind;
    if (asset.isAsRead()) return FileState::Same;
    return same ? FileState::ChangedOutside : FileState::Unreadable;
}

AssetWrites writeAssets(ResourceManager& resources, const AssetSet* only) {
    AssetWrites writes;
    writes.terrains  = writeTerrainFiles(resources, only, writes.left);
    writes.materials = writeMaterialFiles(resources, only, writes.left);
    return writes;
}

AssetWrites writeAssetCopies(
    const ResourceManager& resources,
    const std::filesystem::path& dir,
    std::map<std::string, uint64_t>& unsaved
) {
    AssetWrites writes;
    writes.terrains  = writeTerrainCopies(resources, dir, unsaved);
    writes.materials = writeMaterialCopies(resources, dir, unsaved);
    for (const std::string& name : copiesUnder(dir)) {
        std::error_code ec;
        if (unsaved.count(name) == 0) Platform::removeFile(dir / name, ec);
    }
    return writes;
}

void placeNewAssets(const std::filesystem::path& dir) {
    for (const std::string& name : copiesUnder(dir)) {
        const std::filesystem::path file = Roots::resolveProjectPath(name);
        std::error_code ec;
        if (std::filesystem::exists(file, ec) || ec) continue;
        const std::error_code refused = WholeFileWrite::copy(dir / name, file);
        if (refused) LOG_ERROR("Could not bring back '%s' as a file: %s", name.c_str(), refused.message().c_str());
    }
}

size_t readAssetCopies(ResourceManager& resources, const std::filesystem::path& dir) {
    size_t lost = 0;
    for (const std::string& name : copiesUnder(dir)) {
        const bool terrain = AssetName::kindOf(name) == AssetType::Terrain;
        const bool back    = terrain
            ? readTerrainCopy(resources, name, dir / name)
            : readMaterialCopy(resources, name, dir / name);
        if (!back) ++lost;
    }
    return lost;
}

} // namespace Vkm::Engine
