#define VKM_LOG_CATEGORY "EDITOR"

#include "session/asset/file_import.h"

#include <algorithm>
#include <exception>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "vkm_log/logger.h"

#include "base/free_name.h"
#include "base/utf8.h"
#include "cook/cook.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame_context.h"
#include "editor_core_context.h"
#include "editor_state.h"
#include "import/model/model_import.h"
#include "import/model/source_model.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/asset_names.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/whole_file_write.h"
#include "undo/entity_commands.h"
#include "undo/entity_snapshot.h"
#include "undo/settings_edit_command.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/font_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "session/asset/editor_cook.h"
#include "session/play_session.h"
#include "view/view_placement.h"

namespace Vkm::Engine::FileImport {

namespace fs = std::filesystem;

namespace {

enum class Imported { Model, Image, Sound, Font };

template<typename List>
bool among(const List& list, const std::string& name) {
    return std::find(list.begin(), list.end(), name) != list.end();
}

std::optional<Imported> importedAs(const fs::path& file) {
    const std::string extension = lowercaseExtension(file);
    if (among(MODEL_EXTENSIONS, extension)) return Imported::Model;
    if (among(IMAGE_EXTENSIONS, extension)) return Imported::Image;
    if (among(AUDIO_EXTENSIONS, extension)) return Imported::Sound;
    if (among(FONT_EXTENSIONS, extension))  return Imported::Font;
    return std::nullopt;
}

std::string_view homeOf(Imported kind) {
    switch (kind) {
        case Imported::Model: return Roots::MODELS_FOLDER;
        case Imported::Image: return Roots::TEXTURES_FOLDER;
        case Imported::Sound: return Roots::SOUNDS_FOLDER;
        case Imported::Font:  return Roots::FONTS_FOLDER;
    }
    return {};
}

struct Placed {
    fs::path    file;  ///< Empty when it could not be copied into the project.
    std::string note;  ///< Why the import failed, or what did not come in as it was dropped.
};

bool sameBytes(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    if (fs::file_size(a, ec) != fs::file_size(b, ec) || ec) return false;
    std::ifstream ia(a, std::ios::binary);
    std::ifstream ib(b, std::ios::binary);
    return std::equal(
        std::istreambuf_iterator<char>(ia),
        std::istreambuf_iterator<char>(),
        std::istreambuf_iterator<char>(ib)
    );
}

fs::path freeName(const fs::path& wanted) {
    const std::string extension = wanted.extension().string();
    const auto taken = [&](const std::string& stem) {
        std::error_code ec;
        return fs::exists(wanted.parent_path() / (stem + extension), ec);
    };
    return wanted.parent_path() / (firstFreeName(wanted.stem().string(), taken) + extension);
}

Placed copied(const fs::path& file, const fs::path& target) {
    const std::error_code refused = WholeFileWrite::copy(file, target);
    if (!refused) return {target, {}};
    return {{}, "Could not copy " + file.string() + " into the project: " + refused.message()};
}

std::string besideAnother(const fs::path& wanted, const fs::path& given) {
    return "The project has another " + wanted.filename().string() + ", so this one is beside it, as "
        + given.filename().string();
}

Placed placeFile(const fs::path& file, const fs::path& dir) {
    std::error_code ec;
    const fs::path wanted = dir / file.filename();
    if (!fs::exists(wanted, ec)) return copied(file, wanted);
    if (sameBytes(file, wanted)) return {wanted, {}};

    Placed placed = copied(file, freeName(wanted));
    if (!placed.file.empty()) placed.note = besideAnother(wanted, placed.file);
    return placed;
}

// Copies a file that the model names to the same place beside its copy. The result says why that failed, or is empty.
std::string placeBeside(const fs::path& file, const fs::path& model, const fs::path& folder) {
    std::error_code ec;
    if (!fs::exists(file, ec)) return "it is not there";
    const fs::path relative = file.lexically_relative(model.parent_path().lexically_normal());
    const fs::path to       = (folder / relative).lexically_normal();
    if (relative.empty() || Roots::below(to, folder).empty()) return "it lies outside the model's folder";
    if (!Utf8::isValid(relative.string())) return "it is not named in UTF-8";
    if (fs::exists(to, ec)) return sameBytes(file, to) ? "" : "the project has another file there, which is kept";
    const std::error_code refused = WholeFileWrite::copy(file, to);
    return refused ? refused.message() : std::string();
}

size_t placeModelFiles(const fs::path& model, const fs::path& folder) {
    const std::vector<fs::path> named = filesNamedBy(model, ModelFiles::AndImages);
    size_t left = 0;
    for (size_t i = 1; i < named.size(); ++i) {
        const std::string why = placeBeside(named[i], model, folder);
        if (why.empty()) continue;
        LOG_WARNING(
            "%s names '%s', which was not copied into the project: %s",
            model.filename().string().c_str(),
            Utf8::mended(named[i].string()).c_str(),
            why.c_str()
        );
        ++left;
    }
    return left;
}

Placed placeModel(const fs::path& model, const fs::path& models) {
    std::error_code ec;
    const fs::path wanted = models / model.stem();
    const bool another    = fs::exists(wanted, ec) && !sameBytes(model, wanted / model.filename());
    const fs::path folder = another ? freeName(wanted) : wanted;
    const fs::path target = folder / model.filename();

    Placed placed = fs::exists(target, ec) ? Placed{target, {}} : copied(model, target);
    if (placed.file.empty()) return placed;
    if (another) placed.note = besideAnother(wanted, folder);
    const size_t left = placeModelFiles(model, folder);
    if (left == 0) return placed;
    const std::string who = std::to_string(left) + " file(s) that " + model.filename().string();
    placed.note += (another ? ". " : "") + who + " names were not copied: the Console says why";
    return placed;
}

Placed intoProject(const fs::path& file, Imported kind, const fs::path& assets) {
    const fs::path there = Roots::below(file, assets);
    if (!there.empty()) return {assets / there, {}};
    const fs::path home = assets / homeOf(kind);
    return kind == Imported::Model ? placeModel(file, home) : placeFile(file, home);
}

void sayNotImported(const std::string& name, EditorCoreContext& ec) {
    ec.state.shell.toasts.push(ToastKind::Error, "Could not import " + name + ": the Console says why");
}

// @p world is the Document::open of the world that the import was asked in.
void placeImported(const std::string& name, const std::weak_ptr<char>& world, EditorCoreContext& ec) {
    EditorState& state = ec.state;
    const bool playing = ec.play.isPlaying();
    if (playing || world.expired() || ec.frame.sceneChange.replacing()) {
        const std::string why     = playing ? "the game is playing" : "another scene was opened";
        const std::string message = name + " is imported but not placed, because " + why
            + ". Import it again to place it.";
        state.shell.toasts.push(ToastKind::Info, message);
        return;
    }
    const ModelImport imported = importModelIntoScene(name, ec.frame.resources, ec.frame.scene);
    if (imported.root) {
        ViewPlacement::place(ec.frame.scene, ec.frame.resources, imported.root, state.shell.viewAim);
        // An undo step, because the new entities may have taken a slot that the undo of an earlier delete needs.
        SubtreeSnapshot made = SubtreeSnapshot::capture(ec.frame.scene, imported.root);
        state.document.commands.push(std::make_unique<CreateSubtreeCommand>(std::move(made), "Import Model"));
        state.document.selection.select(imported.root);
    } else if (imported.ok) {
        // The file has clips but no mesh.
        const std::string message = "Imported " + std::to_string(imported.clips)
            + " clip(s). The file has no mesh, so nothing was added to the scene.";
        state.shell.toasts.push(ToastKind::Done, message);
    } else {
        sayNotImported(name, ec);
    }
}

// The image is read as a color texture.
void showImage(const std::string& name, EditorCoreContext& ec) {
    ResourceManager& resources = ec.frame.resources;
    EditorState& state = ec.state;
    // Checked first, because a load would return the existing texture without saying so.
    if (resources.findByName<TextureAsset>(name)) {
        state.shell.toasts.push(ToastKind::Info, name + " is already imported");
        return;
    }
    DeferredReads reads;
    if (!loadTexture(name, {}, Loader(resources).readingLater(reads))) {
        sayNotImported(name, ec);
        return;
    }
    auto bake = [name, reads = std::move(reads)]() mutable -> EditorCook::Completion {
        // The cook reports an image that it cannot cook, and the texture stays empty.
        Cook::cookAsset(AssetFolder::project(), AssetType::Texture, name, {});
        return [reads = std::move(reads)](EditorCoreContext&) mutable { startReads(reads); };
    };
    state.project.cook->post("cooking " + name, std::move(bake));
}

template<typename Asset>
void loadCooked(const std::string& name, EditorCoreContext& ec) {
    ResourceManager& resources = ec.frame.resources;
    if (resources.findByName<Asset>(name)) {
        ec.state.shell.toasts.push(ToastKind::Info, name + " is already imported");
        return;
    }
    if (loadAsset<Asset>(name, resources)) return;
    ec.state.shell.toasts.push(ToastKind::Error, "Could not decode " + name);
}

// A game loads the fonts that its project lists and no other, so the import lists it, as one undo step that loads it too.
void listFont(const std::string& name, EditorCoreContext& ec) {
    Project listed = ec.frame.project;
    if (among(listed.fonts, name)) {
        loadCooked<FontAsset>(name, ec);
        return;
    }
    listed.fonts.push_back(name);
    editSettings(ec.frame, ec.state, ec.frame.project, listed, "Add Font");
}

EditorCook::Completion say(ToastKind kind, std::string what) {
    return [kind, what = std::move(what)](EditorCoreContext& ec) { ec.state.shell.toasts.push(kind, what); };
}

void importCooked(
    const std::string& name,
    Imported kind,
    const std::weak_ptr<char>& world,
    EditorCoreContext& ec
) {
    switch (kind) {
        case Imported::Model: placeImported(name, world, ec); return;
        case Imported::Image: showImage(name, ec); return;
        case Imported::Sound: loadCooked<AudioClipAsset>(name, ec); return;
        case Imported::Font:  listFont(name, ec); return;
    }
}

struct Cooked {
    bool        usable = true;  ///< Whether there is something to load.
    std::string note;           ///< What to tell the author when a part of it is missing.
};

Cooked cookPlaced(AssetFolder& folder, const std::string& name, Imported kind) {
    // An image is cooked when it is loaded.
    if (kind == Imported::Image) return {};
    if (kind != Imported::Model) return {Cook::cookFile(folder, name), {}};

    const std::shared_ptr<const SourceModel> model = loadSourceModel(folder.resolve(name).string(), name);
    if (!model) return {false, {}};
    // A file of animations alone cooks as it is loaded, once it has a rig (importModelIntoScene).
    if (model->meshes.empty() || Cook::cookFile(folder, name)) return {};
    return {true, "Some parts of " + name + " did not cook: the Console says why"};
}

EditorCook::Completion bringIn(const fs::path& dropped, const std::weak_ptr<char>& world) {
    AssetFolder& folder = AssetFolder::project();
    std::error_code notThere;
    if (!fs::is_regular_file(dropped, notThere)) {
        return say(ToastKind::Error, dropped.string() + " is not a file; bring in the files themselves");
    }
    if (const std::string file = dropped.filename().string(); !Utf8::isValid(file)) {
        const std::string why = "' is not named in UTF-8, so nothing could name it: rename it first";
        return say(ToastKind::Error, "'" + Utf8::mended(file) + why);
    }
    const std::optional<Imported> kind = importedAs(dropped);
    if (!kind) {
        const std::string file = dropped.filename().string();
        return say(ToastKind::Error, file + ": not a model, an image, a sound or a font the editor reads");
    }
    Placed placed;
    // A file whose reading throws ends only its own import.
    try {
        placed = intoProject(dropped, *kind, folder.assetsDir());
    } catch (const std::exception& e) {
        placed = {{}, "Could not read " + dropped.string() + ": " + e.what()};
    }
    if (placed.file.empty()) return say(ToastKind::Error, placed.note);

    const fs::path root    = folder.root().lexically_normal();
    const std::string name = placed.file.lexically_normal().lexically_relative(root).generic_string();
    const Cooked cooked    = cookPlaced(folder, name, *kind);
    return [name, note = placed.note, cooked, kind = *kind, world](EditorCoreContext& ec) {
        if (!note.empty()) ec.state.shell.toasts.push(ToastKind::Warning, note);
        if (!cooked.note.empty()) ec.state.shell.toasts.push(ToastKind::Warning, cooked.note);
        if (!cooked.usable) {
            sayNotImported(name, ec);
            return;
        }
        try {
            importCooked(name, kind, world, ec);
        } catch (const std::exception& e) {
            ec.state.shell.toasts.push(ToastKind::Error, "Could not import " + name + ": " + e.what());
        }
    };
}

} // namespace

void importFiles(const std::vector<std::string>& paths, EditorState& state) {
    for (const std::string& named : paths) {
        const fs::path dropped = Roots::resolveProjectPath(named);
        auto job = [dropped, world = std::weak_ptr<char>(state.document.open)] { return bringIn(dropped, world); };
        state.project.cook->post("bringing in " + dropped.string(), std::move(job));
    }
}

} // namespace Vkm::Engine::FileImport
