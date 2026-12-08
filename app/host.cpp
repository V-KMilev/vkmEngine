#define VKM_LOG_CATEGORY "PROJECT"

#include "host.h"

#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "vkm_log/assert.h"
#include "vkm_log/logger.h"

#include "core/frame/arrival/scene_change.h"
#include "ecs/scene.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/project/roots.h"

namespace Vkm::App {

namespace Roots = Engine::Roots;

Host::Host(const HostRole& role, Engine::Project project, Engine::ScriptModule& module)
    : m_role(role)
    , m_project(std::move(project))
    , m_module(module)
{}

Host::~Host() = default;

bool Host::start() {
    VKM_ASSERT(!m_engine, "a host starts once");
    if (m_role.plays) {
        // The project holds the asset table and the module.
        if (Roots::projectRoot().empty()) {
            LOG_ERROR("No project to %s: name its folder on the command line", m_role.plays->verb);
            return false;
        }
        Engine::AssetFolder& assets = Engine::AssetFolder::project();
        assets.open();
        // Said once here, as no asset's load says it again (Loader::reportMissing).
        if (Engine::loadsNothing(assets)) {
            const std::string root = assets.root().string();
            LOG_ERROR("%s has no asset table, so none of its assets loads: cook it with `vkm cook %s`", root.c_str(), root.c_str());
        }
        if (!bootGameplayModule(m_module, m_role.plays->doing)) return false;
    }
    m_engine.emplace();
    if (m_role.plays) m_engine->open(m_project);
    m_systems.emplace(setupEngineApp(*m_engine, m_role.shows));
    return true;
}

bool Host::playWorld() {
    VKM_ASSERT(m_engine && m_role.plays, "a host that plays a world of its own plays it once started");
    return bootPlayedWorld(*m_engine, m_role.plays->verb);
}

void Host::run() {
    VKM_ASSERT(
        m_role.shows == Shows::Nothing || m_engine->window(),
        "a host that shows frames opens its window first"
    );
    m_ran = true;
    m_engine->run();
}

int runHost(int argc, char** argv, const HostRole& role, const std::function<int(Host&)>& steps) {
    // Outside runProgram(), which joins the thread pool at its end. Until then, a task that the game gave to the pool runs code of the module.
    Engine::ScriptModule module;
    return runProgram(argc, argv, role, [&](Engine::Project project) {
        Host host(role, std::move(project), module);
        const int ran = steps(host);
        return ran == EXIT_SUCCESS || host.hasRun() ? ran : stoppedBeforeFrames(role, ran);
    });
}

bool bootGameplayModule(Engine::ScriptModule& module, const char* doing) {
    const std::filesystem::path modulePath = Roots::gameplayModule();
    // There is no event bus and no earlier module yet.
    switch (module.load(modulePath, nullptr)) {
        case Engine::ModuleLoad::Loaded:
            return true;
        case Engine::ModuleLoad::Missing:
            LOG_ERROR(
                "No gameplay module at '%s' - build the project before %s it",
                modulePath.string().c_str(),
                doing
            );
            return false;
        case Engine::ModuleLoad::Refused:
            return false;
    }
    return false;
}

bool bootPlayedWorld(Engine::Engine& engine, const char* verb) {
    const Engine::Project& project = engine.project();
    if (project.entryScene.empty()) {
        LOG_ERROR(
            "Project '%s' names no entry scene, so it has no world of its own to %s",
            project.name.c_str(),
            verb
        );
        return false;
    }
    // The scene is asked for as in a running game, so there is only one way to load one.
    using End = Engine::SceneChange::OpenEnd;
    const auto came = std::make_shared<std::optional<bool>>();
    engine.sceneChange().open(
        project.entryScene,
        engine.scene().epoch(),
        // The open is given up only for the world that the server names.
        [came](Engine::FrameContext&, End end) { *came = end != End::Failed; }
    );
    if (!engine.runUntil([&] { return came->has_value(); })) return true;
    if (!**came) {
        LOG_ERROR("Project '%s' has no world of its own to %s", project.name.c_str(), verb);
        return false;
    }
    return true;
}

} // namespace Vkm::App
