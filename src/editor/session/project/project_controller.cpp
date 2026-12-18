#define VKM_LOG_CATEGORY "EDITOR"

#include "session/project/project_controller.h"

#include <filesystem>
#include <optional>
#include <utility>

#include "vkm_log/logger.h"
#include "vkm_platform/process/this_process.h"

#include "base/utf8.h"
#include "core/clock.h"
#include "core/graphics.h"
#include "core/input_map.h"
#include "core/system.h"
#include "ecs/scene.h"
#include "editor_core_context.h"

#include "editor_settings.h"
#include "editor_state.h"
#include "io/asset/asset_folder.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "session/asset/asset_writes.h"
#include "session/play_session.h"
#include "session/scene_session.h"
#include "core/project_boot.h"
#include "system/audio/audio_system.h"
#include "system/script/module/script_module.h"
#include "system/ui/ui_fonts.h"

namespace fs = std::filesystem;

namespace Vkm::Engine::ProjectController {

namespace {

struct Found {
    fs::path root;
    Project  project;      ///< When project.json could not be read, this has the defaults and the name of its folder.
    bool     read = true;  ///< Whether project.json could be read.
};

std::optional<Found> findProject(EditorCoreContext& ec, const std::string& projectRoot, OpenKind kind) {
    const fs::path root = findProjectRoot(projectRoot);
    if (root.empty()) {
        // At startup, the command line need not name a project.
        if (kind == OpenKind::Requested) {
            LOG_ERROR("'%s' is not a project (no project.json in it or above it)", projectRoot.c_str());
            ec.state.shell.toasts.push(ToastKind::Error, "Not a project: " + projectRoot);
        } else {
            LOG_INFO("No project was named: the start screen opens");
        }
        return std::nullopt;
    }
    // The folder has a project.json, so if it cannot be read, its content is wrong.
    const std::optional<Project> read = loadProject(root);
    Found found{root, read.value_or(Project{}), read.has_value()};
    if (!read) found.project.name = root.filename().string();
    // Its module would neither build nor load in this engine.
    if (!compatibleEngine(found.project.engineVersion)) {
        const Project& project = found.project;
        ec.state.shell.requests.post(ProjectToUpdate{root.string(), project.name, project.engineVersion});
        return std::nullopt;
    }
    return found;
}

void closeProject(EditorCoreContext& ec) {
    // The authored world is the one that is closed.
    ec.play.stop(ec.frame, ec.state);
    if (!ec.state.project.open) return;
    // Written while the paths still belong to the old project.
    ec.session.rememberView(ec.state);
    EditorSettings::save(ec.state);
    // Cleared while the old module is loaded, whose code the behaviors need for onDestroy.
    ec.session.clearWorld(ec.frame, ec.state);
    ec.state.shell.requests = Requests{};
    // This waits for the cook's running job, so it comes last, and before another project is the root.
    ec.state.project = ProjectView{};
}

void enterProject(EditorCoreContext& ec, const Found& found) {
    Roots::setProjectRoot(found.root);
    // After the play session has ended, which puts back the old project's settings.
    openProject(ec.frame, found.project);
    const Project& project = ec.frame.project;
    ec.state.shell.previewTier.reset();

    AssetFolder::project().open();
    loadFonts(ec.frame.resources, project.fonts);
    ProjectView view;
    view.open     = true;
    view.saved    = project;
    view.fileHash = hashNow(found.root / Project::FILE);
    EditorSettings::load(view);
    ec.state.project = std::move(view);
}

bool loadModule(EditorCoreContext& ec, ScriptModule& scriptModule) {
    ec.audioSystem.stopEverything();
    // A module that was not built yet is loaded after its first build.
    const ModuleLoad module = scriptModule.load(Roots::gameplayModule(), &ec.frame.events);
    if (module == ModuleLoad::Missing) {
        LOG_INFO("Project '%s' has no gameplay module yet", ec.frame.project.name.c_str());
    }
    // The editor is never a server or a client, but Project Settings shows the game's messages.
    scriptModule.setupNetwork(ec.frame.net);
    return module == ModuleLoad::Refused;
}

void sayOpened(EditorCoreContext& ec, bool read, bool moduleRefused) {
    const Project& project = ec.frame.project;
    Toasts& toasts = ec.state.shell.toasts;
    if (!read) {
        const std::string opened = project.name + " opened with its defaults";
        toasts.push(ToastKind::Error, "project.json did not read: " + opened, ConsoleView::Log);
    }
    if (moduleRefused) {
        const char* withoutModule =
            " without its gameplay module: behaviors are kept but do not run; fix the build and use "
            "File > Reload Code";
        toasts.push(ToastKind::Error, "Opened " + project.name + withoutModule, ConsoleView::Errors);
    } else {
        toasts.push(ToastKind::Done, "Opened " + project.name);
    }
}

} // namespace

bool open(EditorCoreContext& ec, ScriptModule& scriptModule, const std::string& projectRoot, OpenKind kind) {
    const std::optional<Found> found = findProject(ec, projectRoot, kind);
    if (!found) return false;
    closeProject(ec);
    enterProject(ec, *found);
    const bool moduleRefused = loadModule(ec, scriptModule);
    ec.session.openEntryScene(ec.frame, ec.state, ec.frame.project.entryScene);
    // The settings are JSON, which must be UTF-8, so another path here would stop all of them from being saved.
    if (Utf8::isValid(found->root.string())) {
        pushRecent(ec.state.person.recentProjects, found->root.string());
    } else {
        LOG_WARNING(
            "'%s' is not named in UTF-8, so it is not kept among the recent projects",
            Utf8::mended(found->root.string()).c_str()
        );
    }
    sayOpened(ec, found->read, moduleRefused);
    LOG_INFO("Opened project '%s' at '%s'", ec.frame.project.name.c_str(), found->root.string().c_str());
    return true;
}

void apply(EditorCoreContext& ec, bool fontsEdited) {
    const Project& project = ec.frame.project;
    openProject(ec.frame, project);
    // The previewed tier is applied over the project's settings again.
    const std::optional<GraphicsPreset> tier = ec.state.shell.previewTier;
    if (tier) ec.frame.graphics.setQuality(*tier);
    if (fontsEdited) loadFonts(ec.frame.resources, project.fonts);
}

bool save(const Project& edited, EditorState& state) {
    if (!state.project.unsaved(edited)) return true;
    const fs::path file = Roots::projectRoot() / Project::FILE;
    if (!mayWriteOver(file, state.project.fileHash, state.shell.toasts)) return false;
    if (!saveProject(Roots::projectRoot(), edited)) {
        state.shell.toasts.push(ToastKind::Error, "Could not write project.json", ConsoleView::Log);
        return false;
    }
    state.project.saved    = edited;
    state.project.fileHash = hashNow(file);
    return true;
}

fs::path projectsFolder(const std::vector<std::string>& recentProjects) {
    const fs::path engine = Roots::engineRoot().lexically_normal();
    for (const std::string& root : recentProjects) {
        const fs::path parent = fs::path(root).lexically_normal().parent_path();
        // An example or a template in the engine's folder does not count.
        const fs::path inside = parent.lexically_relative(engine);
        if (inside.empty() || *inside.begin() == "..") return parent;
    }
    const fs::path documents = Platform::userDocumentsDir();
    return documents.empty() ? fs::path() : documents / (std::string(VKM_ENGINE_NAME) + " Projects");
}

} // namespace Vkm::Engine::ProjectController
