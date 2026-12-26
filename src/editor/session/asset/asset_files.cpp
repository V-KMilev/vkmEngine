#define VKM_LOG_CATEGORY "EDITOR"

#include "session/asset/asset_files.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"
#include "vkm_platform/process/file_remove.h"

#include "cook/cook.h"
#include "core/frame_context.h"
#include "editor_core_context.h"
#include "import/model/source_model.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/asset_names.h"
#include "io/asset/byte_stream.h"
#include "io/asset/cooked/asset_cook.h"
#include "io/asset/terrain_file.h"
#include "io/json/reflect_json.h"
#include "io/list_files.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/scene/scene_file.h"
#include "io/whole_file_write.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/font_asset.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "session/asset/asset_writes.h"
#include "session/asset/editor_cook.h"

namespace Vkm::Engine::AssetFiles {

namespace fs = std::filesystem;

namespace {

std::string fromRoot(const fs::path& path) {
    const fs::path root = Roots::projectRoot().lexically_normal();
    return path.lexically_normal().lexically_relative(root).generic_string();
}

template<typename Wanted>
std::vector<fs::path> filesUnder(const fs::path& dir, Wanted&& wanted) {
    std::vector<fs::path> files = listFiles(dir, Walk::Tree).value_or(std::vector<fs::path>{});
    const auto unwanted = [&](const fs::path& path) { return !wanted(lowercaseExtension(path)); };
    files.erase(std::remove_if(files.begin(), files.end(), unwanted), files.end());
    return files;
}

std::optional<std::string> textOf(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::string   text;
    if (in && readRest(in, text)) return text;
    LOG_WARNING("%s could not be read; the names it holds are not known", path.string().c_str());
    return std::nullopt;
}

std::string quoted(const std::string& name) {
    return nlohmann::json(name).dump();
}

std::string partsOf(const std::string& name) {
    std::string open = quoted(name);
    open.back() = ':';
    return open;
}

bool spells(const std::string& text, const std::string& file) {
    return text.find(quoted(file)) != std::string::npos || text.find(partsOf(file)) != std::string::npos;
}

void replaceAll(std::string& text, const std::string& from, const std::string& to) {
    for (size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) {
        text.replace(at, from.size(), to);
    }
}

std::string renamed(const std::string& name, const std::string& from, const std::string& to) {
    return isOf(name, from) ? to + name.substr(from.size()) : name;
}

TerrainFile::Decoded readTerrain(const fs::path& path) {
    const TerrainFile::Body body = TerrainFile::readBody(path);
    TerrainFile::Decoded    read;
    if (body.error.empty()) {
        read = TerrainFile::decode(body.bytes.data(), body.bytes.size());
    } else {
        read.error = body.error;
    }
    if (!read.error.empty()) {
        LOG_WARNING(
            "Terrain %s %s; the names it holds are not read",
            path.string().c_str(),
            read.error.c_str()
        );
    }
    return read;
}

void eachName(TerrainFile::Names& names, const std::function<void(std::string&)>& visit) {
    for (std::string& layer : names.layers) visit(layer);
    for (auto& parts : names.plants) {
        for (auto& [mesh, material] : parts) {
            visit(mesh);
            visit(material);
        }
    }
}

// None when the file does not read.
std::optional<bool> names(const fs::path& path, const std::string& file) {
    if (lowercaseExtension(path) != TERRAIN_EXTENSION) {
        const std::optional<std::string> text = textOf(path);
        if (!text) return std::nullopt;
        return spells(*text, file);
    }
    TerrainFile::Decoded read = readTerrain(path);
    if (!read.error.empty()) return std::nullopt;
    bool named = false;
    eachName(read.names, [&](std::string& name) { named = named || isOf(name, file); });
    return named;
}

bool rewriteTerrain(const fs::path& path, const std::string& from, const std::string& to) {
    TerrainFile::Decoded read = readTerrain(path);
    if (!read.error.empty()) return false;
    eachName(read.names, [&](std::string& name) { name = renamed(name, from, to); });
    // The manager is empty, so each reference keeps its name, which the file is written with.
    const ResourceManager none;
    TerrainFile::resolve(read.terrain, read.names, none);
    return TerrainFile::write(path, read.terrain, none);
}

bool rewriteText(const fs::path& path, const std::string& from, const std::string& to) {
    std::optional<std::string> text = textOf(path);
    if (!text) return false;
    renameIn(*text, from, to);
    WholeFileWrite file(path, std::ios::binary, "A file naming a moved asset");
    if (!file) return false;
    file.stream().write(text->data(), static_cast<std::streamsize>(text->size()));
    if (!file.commit()) return false;
    WholeFileWrite::flushBehind(path);
    return true;
}

bool rewrite(const fs::path& path, const std::string& from, const std::string& to) {
    if (lowercaseExtension(path) == TERRAIN_EXTENSION) return rewriteTerrain(path, from, to);
    return rewriteText(path, from, to);
}

template<typename Visit>
void eachLoaded(const ResourceManager& resources, const std::string& file, Visit&& visit) {
    forEachAssetKind([&](auto kind) {
        using Asset = typename decltype(kind)::Type;
        std::vector<Handle<Asset>> found;
        resources.forEachOfType<Asset>([&](Handle<Asset> handle, const Asset& asset) {
            if (!asset.isHidden() && isOf(asset.name(), file)) found.push_back(handle);
        });
        for (const Handle<Asset>& handle : found) visit(handle);
    });
}

std::vector<EditorCook::Watched> loadedOf(const ResourceManager& resources, const std::string& file) {
    std::vector<EditorCook::Watched> loaded;
    eachLoaded(resources, file, [&](auto handle) {
        using Asset = typename decltype(handle)::Asset;
        const Asset& asset = resources.get(handle);
        loaded.push_back({ASSET_TYPE<Asset>, asset.name(), useOf(asset), asset.cooked()});
    });
    return loaded;
}

// The asset itself may have unsaved edits.
std::vector<std::string> readAsTheyAre(
    const ResourceManager& resources,
    const std::vector<std::string>& files
) {
    std::vector<std::string> read;
    for (const std::string& file : files) {
        for (const EditorCook::Watched& asset : loadedOf(resources, file)) {
            if (fileIsAsRead(asset.name, asset.cooked)) read.push_back(asset.name);
        }
    }
    return read;
}

std::string whyNotMove(const std::string& from, const std::string& to, const Namers& namers) {
    const fs::path source = Roots::resolveProjectPath(from);
    const fs::path target = Roots::resolveProjectPath(to);
    std::error_code ec;
    if (!fs::exists(source, ec)) return from + " is not there";
    if (fs::exists(target, ec)) return to + " is taken";
    // A model finds the files beside it by their relative place.
    if (AssetName::isModel(from) && source.parent_path() != target.parent_path()) {
        const std::vector<fs::path> needed = filesNamedBy(source, ModelFiles::AndImages);
        const auto beside = std::count_if(needed.begin() + 1, needed.end(), [&](const fs::path& file) {
            return fs::exists(file, ec);
        });
        if (beside > 0) {
            return from + " reads " + std::to_string(beside)
                + " file(s) beside it, which would stay behind: rename it in its folder";
        }
    }
    if (!namers.models.empty()) {
        return namers.models.front() + " names " + from
            + " in its own file, which the editor cannot write: it keeps its name and place";
    }
    // The editor holds project.json's values, so the next Save would write the old name back.
    if (std::find(namers.files.begin(), namers.files.end(), Project::FILE) != namers.files.end()) {
        return std::string(Project::FILE) + " names " + from + ": change it in Project Settings first";
    }
    return {};
}

std::string moveOnDisk(const std::string& from, const std::string& to) {
    const fs::path source = Roots::resolveProjectPath(from);
    const fs::path target = Roots::resolveProjectPath(to);
    std::error_code ec;
    fs::create_directories(target.parent_path(), ec);
    fs::rename(source, target, ec);
    if (ec) return "Could not move " + from + ": " + ec.message();
    const fs::path settings = Roots::resolveProjectPath(AssetName::settingsOf(from));
    if (!fs::exists(settings, ec)) return {};
    fs::rename(settings, Roots::resolveProjectPath(AssetName::settingsOf(to)), ec);
    if (!ec) return {};
    std::error_code back;
    fs::rename(target, source, back);
    return "Could not move " + AssetName::settingsOf(from) + ": " + ec.message();
}

void cookMovedModel(EditorCook& cook, const std::string& to, std::vector<EditorCook::Watched> parts) {
    cook.post("cooking " + to, [to, parts = std::move(parts)]() -> EditorCook::Completion {
        AssetFolder& project = AssetFolder::project();
        Cook::cookFile(project, to);
        for (const EditorCook::Watched& part : parts) {
            if (part.type == AssetType::Texture) Cook::cookAsset(project, part.type, part.name, part.use);
        }
        return [parts](EditorCoreContext& frame) {
            for (const EditorCook::Watched& part : parts) {
                reloadAsset(part.type, part.name, part.use, frame.frame.resources);
            }
        };
    });
}

// Empty when no file names it or may name it.
std::string namedBy(const Namers& namers, const std::string& file) {
    std::vector<std::string> all;
    for (const auto* each : {&namers.files, &namers.models, &namers.code}) {
        all.insert(all.end(), each->begin(), each->end());
    }
    if (all.empty() && namers.unread.empty()) return {};
    if (all.empty()) return namers.unread.front() + " does not read, so it may name " + file;
    if (all.size() == 1) return all.front() + " names " + file;
    return all.front() + " and " + std::to_string(all.size() - 1) + " other file(s) name " + file;
}

// A model's cooked materials hold the names of its pictures, so that no model has to be parsed.
std::vector<std::string> modelsNaming(const std::string& picture) {
    std::vector<std::string> models;
    if (AssetName::kindOf(picture) != AssetType::Texture) return models;
    const AssetFolder& folder = AssetFolder::project();
    for (const TableRow& row : folder.rows()) {
        if (row.kind != AssetType::Material) continue;
        const std::string file = AssetName::fileOf(row.name);
        // The rows are ordered by name, so those of one model follow each other.
        if (!AssetName::isModel(file) || (!models.empty() && models.back() == file)) continue;
        std::string material;
        if (!AssetCook::readMaterial(folder.cookedFile(row.cooked), material)) continue;
        if (spells(material, picture)) models.push_back(file);
    }
    return models;
}

} // namespace

bool isOf(const std::string& name, const std::string& file) {
    return name.size() >= file.size() && name.compare(0, file.size(), file) == 0
        && (name.size() == file.size() || name[file.size()] == ':');
}

Namers namersOf(const std::string& file, const Project& project) {
    const auto sceneFile     = [](const std::string& ext) { return ext == SCENE_EXTENSION; };
    const auto assetDocument = [](const std::string& ext) {
        return ext == MATERIAL_EXTENSION || ext == TERRAIN_EXTENSION || ext == IMPORT_EXTENSION;
    };
    std::vector<fs::path> authored;
    for (const fs::path& path : filesUnder(Roots::scenes(), sceneFile)) authored.push_back(path);
    for (const fs::path& path : filesUnder(Roots::prefabs(), sceneFile)) authored.push_back(path);
    for (const fs::path& path : filesUnder(Roots::assets(), assetDocument)) authored.push_back(path);

    Namers namers;
    const std::string settings = AssetName::settingsOf(file);
    const auto look = [&](const fs::path& path, std::vector<std::string>& naming) {
        const std::string name = fromRoot(path);
        if (name == file || name == settings) return;
        const std::optional<bool> named = names(path, file);
        if (!named) namers.unread.push_back(name);
        else if (*named) naming.push_back(name);
    };
    for (const fs::path& path : authored) look(path, namers.files);
    const fs::path saved = Roots::projectRoot() / Project::FILE;
    std::error_code ec;
    if (spells(ReflectJson::toJson(project).dump(), file)) namers.files.push_back(Project::FILE);
    else if (fs::exists(saved, ec)) look(saved, namers.files);
    for (const fs::path& path : filesUnder(Roots::sources(), [](const std::string&) { return true; })) {
        look(path, namers.code);
    }
    namers.models = modelsNaming(file);
    for (auto* each : {&namers.files, &namers.code, &namers.unread}) std::sort(each->begin(), each->end());
    return namers;
}

Target targetOf(const std::string& from, const std::string& typed) {
    fs::path wanted = fs::path(typed).lexically_normal();
    if (typed.empty() || wanted.filename().empty()) return {{}, "Type a file name"};
    if (!wanted.has_parent_path()) wanted = fs::path(from).parent_path() / wanted;
    const std::string extension = lowercaseExtension(from);
    if (lowercaseExtension(wanted).empty()) wanted += extension;
    if (lowercaseExtension(wanted) != extension) {
        return {{}, "A file keeps its extension (" + extension + "): its kind is its extension"};
    }
    const std::string to = wanted.generic_string();
    if (to.rfind("..", 0) == 0 || wanted.is_absolute()) return {{}, "A file stays inside the project"};
    const std::string taken = Roots::pathOf(to).generic_string();
    if (taken != to) return {{}, "Windows refuses this name, and takes " + taken};
    return {to, {}};
}

void renameIn(std::string& json, const std::string& from, const std::string& to) {
    replaceAll(json, quoted(from), quoted(to));
    replaceAll(json, partsOf(from), partsOf(to));
}

Outcome move(
    const std::string& from,
    const std::string& to,
    const Project& project,
    ResourceManager& resources,
    EditorCook& cook
) {
    Outcome outcome;
    if (from == to) return outcome;
    const Namers namers = namersOf(from, project);
    outcome.refused = whyNotMove(from, to, namers);
    if (outcome.refused.empty()) outcome.refused = moveOnDisk(from, to);
    if (!outcome.refused.empty()) return outcome;

    // Asked before the files are written again.
    const std::vector<std::string> read = readAsTheyAre(resources, namers.files);
    for (const std::string& namer : namers.files) {
        if (!rewrite(Roots::resolveProjectPath(namer), from, to)) outcome.unwritten.push_back(namer);
    }
    const size_t written = namers.files.size() - outcome.unwritten.size();
    outcome.unwritten.insert(outcome.unwritten.end(), namers.unread.begin(), namers.unread.end());
    outcome.code = namers.code;

    AssetFolder& folder = AssetFolder::project();
    folder.moveFile(from, to);
    folder.save();
    eachLoaded(resources, from, [&](auto handle) {
        resources.rename(handle, renamed(resources.get(handle).name(), from, to));
    });
    // Only the new name was written into these files, so their loaded assets can take the new keys.
    for (const std::string& name : read) cookWritten(resources, name);
    // The parts of a model name each other in their cooked files.
    if (AssetName::isModel(to)) cookMovedModel(cook, to, loadedOf(resources, to));
    LOG_INFO("Moved %s to %s; %zu file(s) naming it written again", from.c_str(), to.c_str(), written);
    return outcome;
}

Outcome remove(const std::string& file, const Project& project, ResourceManager& resources) {
    Outcome outcome;
    outcome.refused = namedBy(namersOf(file, project), file);
    if (!outcome.refused.empty()) return outcome;
    std::error_code ec;
    if (!Platform::removeFile(Roots::resolveProjectPath(file), ec) || ec) {
        const std::string why = ec ? ec.message() : "it is not there";
        outcome.refused = "Could not delete " + file + ": " + why;
        return outcome;
    }
    Platform::removeFile(Roots::resolveProjectPath(AssetName::settingsOf(file)), ec);

    AssetFolder& folder = AssetFolder::project();
    if (folder.dropFile(file)) folder.save();
    eachLoaded(resources, file, [&](auto handle) { resources.remove(handle); });
    LOG_INFO("Deleted %s", file.c_str());
    return outcome;
}

} // namespace Vkm::Engine::AssetFiles
