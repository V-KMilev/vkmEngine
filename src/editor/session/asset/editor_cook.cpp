#define VKM_LOG_CATEGORY "EDITOR"

#include "session/asset/editor_cook.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <type_traits>
#include <utility>

#include "vkm_log/logger.h"

#include "cook/cook.h"
#include "core/clock.h"
#include "core/frame_context.h"
#include "editor_core_context.h"
#include "editor_settings.h"
#include "editor_state.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/asset_names.h"
#include "io/list_files.h"
#include "io/project/roots.h"
#include "io/whole_file_write.h"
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
#include "session/play_session.h"
#include "undo/asset_commands.h"
#include "undo/composite_command.h"

namespace Vkm::Engine {

namespace fs = std::filesystem;

namespace {

template<typename Asset>
bool reading(const Asset& asset) {
    if constexpr (std::is_same_v<Asset, MeshAsset> || std::is_same_v<Asset, TextureAsset>) {
        return asset.loading;
    }
    return false;
}

std::vector<EditorCook::Watched> loadedOf(const ResourceManager& resources) {
    std::vector<EditorCook::Watched> loaded;
    forEachAssetKind([&](auto kind) {
        using Asset = typename decltype(kind)::Type;
        resources.forEachOfType<Asset>([&](Handle<Asset>, const Asset& asset) {
            const bool ofItsFile = AssetName::kindOf(asset.name()) == ASSET_TYPE<Asset>;
            if (asset.isHidden() || reading(asset) || !ofItsFile) return;
            loaded.push_back({ASSET_TYPE<Asset>, asset.name(), useOf(asset), asset.cooked()});
        });
    });
    return loaded;
}

bool isAsSeen(const std::vector<EditorCook::Watched>& loaded, const EditorCook::Watched& seen) {
    return std::any_of(loaded.begin(), loaded.end(), [&](const EditorCook::Watched& asset) {
        return asset.cooked == seen.cooked && asset.type == seen.type && asset.name == seen.name
            && asset.use == seen.use;
    });
}

std::optional<std::vector<std::string>> assetFiles(const AssetFolder& folder) {
    const std::optional<std::vector<fs::path>> listed = listFiles(folder.assetsDir(), Walk::Tree);
    if (!listed) return std::nullopt;
    const fs::path root = folder.root();
    std::vector<std::string> files;
    for (const fs::path& path : *listed) {
        if (lowercaseExtension(path) == IMPORT_EXTENSION) continue;
        files.push_back(path.lexically_relative(root).generic_string());
    }
    std::sort(files.begin(), files.end());
    return files;
}

std::set<std::string> filesServed(const AssetFolder& folder) {
    std::set<std::string> served;
    for (const TableRow& row : folder.rows()) served.insert(AssetName::fileOf(row.name));
    return served;
}

bool cookedUnasked(const std::string& file) {
    const std::optional<AssetType> kind = AssetName::kindOf(file);
    return AssetName::isModel(file) || (kind && *kind != AssetType::Texture);
}

bool isGone(const AssetFolder& folder, const std::string& file) {
    std::error_code unread;
    return !fs::exists(folder.resolve(file), unread) && !unread;
}

void dropGone(AssetFolder& folder, const std::set<std::string>& served) {
    for (const std::string& file : served) {
        if (isGone(folder, file)) folder.dropFile(file);
    }
}

// Not in the cook's own folder, which AssetFolder::removeUnnamedCooked() cleans.
void removeLeftovers() {
    WholeFileWrite::removeLeftovers(Roots::projectRoot(), Walk::Folder);
    for (const fs::path& folder : {Roots::assets(), Roots::scenes(), Roots::prefabs(), EditorSettings::folder()}) {
        WholeFileWrite::removeLeftovers(folder, Walk::Tree);
    }
}

bool isCharted(AssetFolder& folder, const std::string& mesh) {
    const std::optional<TableRow> charts = folder.find(mesh, LIGHTMAP_USE);
    return charts && folder.isCurrent(*charts);
}

// Only the charts of a mesh are new then, and the editor made them itself.
bool isFileAsLoaded(const AssetFolder& folder, const EditorCook::Watched& asset) {
    const std::optional<TableRow> plain = folder.find(asset.name, {});
    return plain && plain->cooked == asset.cooked;
}

} // namespace

EditorCook::~EditorCook() {
    if (m_unwraps) m_unwraps->ended = true;
    {
        const std::lock_guard<std::mutex> lock(m_lock);
        m_ending = true;
        for (const Queued& left : m_jobs) {
            LOG_WARNING("The project closed first, so this was given up: %s", left.what.c_str());
        }
        m_jobs.clear();
    }
    m_wake.notify_all();
    if (m_thread.joinable()) m_thread.join();
    if (m_unwrapping.valid()) m_unwrapping.wait();
    // For what was unwrapped since the last look, and for a save that failed.
    AssetFolder::project().save();
}

void EditorCook::post(std::string what, Job job) {
    {
        const std::lock_guard<std::mutex> lock(m_lock);
        m_jobs.push_back({std::move(what), std::move(job)});
        if (!m_thread.joinable()) m_thread = std::thread([this] { run(); });
    }
    m_wake.notify_all();
}

void EditorCook::update(EditorCoreContext& ec) {
    runCompletions(ec);
    // Stop puts back the materials' values from before Play, and would undo a reload during play.
    if (ec.play.isPlaying()) return;
    // A gesture goes on from the values that it began with.
    if (!m_toReload.empty() && !ec.state.document.commands.inGesture()) reloadChanged(ec);
    m_sinceLook += ec.frame.clock.deltaTime();
    if (m_look.expired() && m_sinceLook >= LOOK_INTERVAL) look(ec);
}

void EditorCook::look(EditorCoreContext& ec) {
    if (AssetFolder::project().root().empty()) return;
    unwrapWanted(ec);
    const auto held = std::make_shared<char>();
    m_look      = held;
    m_sinceLook = 0.0;
    auto job = [this, held, loaded = loadedOf(ec.frame.resources)]() -> Completion {
        Found found = lookAt(loaded);
        return [this, held, found = std::move(found)](EditorCoreContext& frame) mutable {
            applyLook(frame, std::move(found));
        };
    };
    post("looking at the project's files", std::move(job));
}

void EditorCook::unwrapWanted(const EditorCoreContext& ec) {
    std::vector<std::string> wanted = meshesToUnwrap(ec.frame.scene, ec.frame.resources);
    if (m_unwrapping.valid() && m_unwrapping.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        const size_t at = m_unwraps->at;
        const std::vector<std::string>& meshes = m_unwraps->meshes;
        // The next look begins what is wanted by then.
        if (at < meshes.size() && !std::binary_search(wanted.begin(), wanted.end(), meshes[at])) {
            m_unwraps->ended = true;
        }
        return;
    }
    // A mesh lacks its charts until the look after its unwrap reads it again.
    AssetFolder& folder = AssetFolder::project();
    const auto charted  = [&](const std::string& mesh) { return isCharted(folder, mesh); };
    wanted.erase(std::remove_if(wanted.begin(), wanted.end(), charted), wanted.end());
    if (wanted.empty()) return;
    m_unwraps         = std::make_unique<Unwraps>();
    m_unwraps->meshes = std::move(wanted);
    m_unwrapping      = std::async(std::launch::async, [&unwraps = *m_unwraps] {
        for (const std::string& mesh : unwraps.meshes) {
            Cook::cookUnwrapped(AssetFolder::project(), mesh, [&] { return !unwraps.ended; });
            if (unwraps.ended) break;
            ++unwraps.at;
        }
        unwraps.at = unwraps.meshes.size();
    });
}

uint32_t EditorCook::unwrapsLeft() const {
    return m_unwraps ? static_cast<uint32_t>(m_unwraps->meshes.size() - m_unwraps->at) : 0u;
}

void EditorCook::run() {
    removeLeftovers();
    std::unique_lock<std::mutex> lock(m_lock);
    for (;;) {
        m_wake.wait(lock, [&] { return m_ending || !m_jobs.empty(); });
        if (m_ending) return;
        Queued next = std::move(m_jobs.front());
        m_jobs.pop_front();
        lock.unlock();
        Completion completion;
        // A file whose reading throws ends only its own job.
        try {
            completion = next.job();
        } catch (const std::exception& e) {
            LOG_ERROR("The editor's cook: %s ended in an exception: %s", next.what.c_str(), e.what());
        }
        lock.lock();
        if (completion) m_completions.push_back(std::move(completion));
    }
}

void EditorCook::runCompletions(EditorCoreContext& ec) {
    std::vector<Completion> completions;
    {
        const std::lock_guard<std::mutex> lock(m_lock);
        completions.swap(m_completions);
    }
    for (Completion& completion : completions) completion(ec);
}

EditorCook::Found EditorCook::lookAt(const std::vector<Watched>& loaded) {
    Found found;
    AssetFolder& folder = AssetFolder::project();
    found.files = assetFiles(folder);
    // What has changed goes first, because cooking one part of a model cooks the whole file.
    cookChanged(folder, loaded, found);
    const std::set<std::string> served = filesServed(folder);
    if (found.files) cookUnserved(folder, *found.files, served);
    dropGone(folder, served);
    folder.saveChanges();
    // For what was cooked of it since the last look, as a tile asked for it.
    AssetFolder::engine().saveChanges();
    return found;
}

void EditorCook::cookChanged(AssetFolder& folder, const std::vector<Watched>& loaded, Found& found) {
    for (const Watched& asset : loaded) {
        if (m_ending) return;
        // A file that is gone leaves its asset loaded.
        if (isGone(folder, AssetName::fileOf(asset.name))) continue;
        std::optional<TableRow> row = servingRow(folder, asset.type, asset.name, asset.use);
        if (!row) {
            const bool known = folder.failsStill(asset.name, rowUse(asset.type, asset.use));
            if (known || !Cook::cookAsset(folder, asset.type, asset.name, asset.use)) {
                found.failing.push_back(asset.name);
                found.failed = found.failed || !known;
                continue;
            }
            row = servingRow(folder, asset.type, asset.name, asset.use);
        }
        if (row && row->cooked != asset.cooked) found.changed.push_back(asset);
    }
}

void EditorCook::cookUnserved(
    AssetFolder& folder,
    const std::vector<std::string>& files,
    const std::set<std::string>& served
) {
    for (const std::string& file : files) {
        if (m_ending) return;
        if (served.count(file) == 0 && cookedUnasked(file)) Cook::cookFile(folder, file);
    }
}

void EditorCook::applyLook(EditorCoreContext& ec, Found found) {
    m_sinceLook = 0.0;
    if (found.files && *found.files != m_files) {
        m_files = std::move(*found.files);
        ++m_filesRevision;
    }
    m_toReload = std::move(found.changed);
    m_failing  = std::move(found.failing);
    if (!found.failed && !m_failing.empty()) return;
    Toasts& toasts = ec.state.shell.toasts;
    toasts.dismiss(std::exchange(m_failingSays, {}));
    if (m_failing.empty()) return;
    m_failingSays = std::to_string(m_failing.size()) + " asset(s) changed on disk do not cook: the Console says why";
    toasts.push(ToastKind::Error, m_failingSays);
}

std::vector<std::string> EditorCook::namesOf(AssetType type) const {
    std::vector<std::string> table = AssetFolder::project().namesOf(type);
    if (m_filesRevision == 0) return table;
    std::vector<std::string> names;
    const std::string assets = std::string(Roots::Folder::assets) + "/";
    for (std::string& name : table) {
        const std::string file = AssetName::fileOf(name);
        const bool under = file.rfind(assets, 0) == 0;
        if (!under || std::binary_search(m_files.begin(), m_files.end(), file)) names.push_back(std::move(name));
    }
    // The extension of a file tells its kind. A model file is not an asset itself: the table lists its parts.
    for (const std::string& file : m_files) {
        if (AssetName::kindOf(file) == type) names.push_back(file);
    }
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    return names;
}

namespace {

constexpr const char* RELOAD = "Reload From Disk";

// The step that brings back what a material or a terrain holds, once its file is read again. Null when nothing asks for one.
template<typename Asset, typename Edit>
std::unique_ptr<Command> editsOf(
    const CommandStack& history,
    ResourceManager& resources,
    const std::string& name
) {
    const Handle<Asset> handle = resources.findByName<Asset>(name);
    if (!handle) return nullptr;
    const Asset& held = resources.get(handle);
    // An edit can be in no step, such as one that Recover brought. It leaves the scene unsaved.
    const bool edited = history.isDirty() && !held.isAsRead();
    // A step from before the read would put its old values into what the file holds now.
    if (!edited && !history.changesAsset(ASSET_TYPE<Asset>, handle.key)) return nullptr;
    return std::make_unique<Edit>(resources, handle, Asset(held), RELOAD);
}

void sayReadOver(Toasts& toasts, const std::vector<std::string>& files) {
    for (const std::string& file : files) {
        LOG_WARNING("%s changed outside the editor: read again, as a step of undo", file.c_str());
    }
    const size_t others    = files.size() - 1;
    const std::string rest = others > 0 ? " and " + std::to_string(others) + " other file(s)" : std::string();
    toasts.push(ToastKind::Warning, files.front() + rest + " changed outside the editor: read again, and one Undo brings back what you had");
}

} // namespace

void EditorCook::reloadChanged(EditorCoreContext& ec) {
    ResourceManager& resources = ec.frame.resources;
    CommandStack& history = ec.state.document.commands;
    Toasts& toasts = ec.state.shell.toasts;
    const std::vector<Watched> loaded = loadedOf(resources);
    auto step = std::make_unique<CompositeCommand>(RELOAD);
    std::vector<std::string> readOver;
    size_t read = 0;
    for (const Watched& asset : m_toReload) {
        // An asset that was saved or read since the look is up to date, and reading it again would lose later edits.
        if (!isAsSeen(loaded, asset)) continue;
        auto edits = editsOf<MaterialAsset, MaterialEditCommand>(history, resources, asset.name);
        if (!edits) edits = editsOf<TerrainAsset, TerrainEditCommand>(history, resources, asset.name);
        if (!reloadAsset(asset.type, asset.name, asset.use, resources)) continue;
        if (!edits) {
            if (!isFileAsLoaded(AssetFolder::project(), asset)) ++read;
            continue;
        }
        step->add(std::move(edits));
        readOver.push_back(asset.name);
    }
    m_toReload.clear();
    if (read > 0) {
        toasts.push(ToastKind::Done, "Reloaded " + std::to_string(read) + " asset(s) changed on disk");
    }
    if (readOver.empty()) return;
    const bool unsaved = history.isDirty();
    history.push(std::move(step));
    // The files hold what they gave, so a saved scene is still saved. In another, no undo leads back to what the files hold now.
    if (unsaved) history.markChanged();
    else history.markSaved();
    sayReadOver(toasts, readOver);
}

void cookWritten(ResourceManager& resources, const std::string& name) {
    AssetFolder& project = AssetFolder::project();
    // Not read from the row, because a cook that fails leaves none.
    const std::optional<uint64_t> written = Cook::keyNow(project, name);
    Cook::cookFile(project, name);
    if (!written) return;
    const MaterialHandle material = resources.findByName<MaterialAsset>(name);
    const TerrainHandle  terrain  = resources.findByName<TerrainAsset>(name);
    if (material) resources.edit(material).setCooked(*written);
    if (terrain) resources.edit(terrain).setCooked(*written);
}

} // namespace Vkm::Engine
