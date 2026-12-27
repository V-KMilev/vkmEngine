#define VKM_LOG_CATEGORY "SCRIPT"

#include "system/script/module/script_module.h"

#include <cstring>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"

#include "base/event/event_bus.h"
#include "debug/error/engine_error_log.h"
#include "ecs/scene.h"
#include "io/project/roots.h"
#include "io/scene/component_serializer.h"
#include "io/scene/entity_places.h"
#include "io/scene/unread_keys.h"
#include "net/wire/codecs.h"
#include "net/wire/schema.h"
#include "net/net_session.h"
#include "system/script/behavior_registry.h"
#include "system/script/behavior_system.h"
#include "system/script/behaviors.h"
#include "system/script/game_handles.h"

namespace Vkm::Engine {

namespace {

using RegisterFn     = bool (*)();
using VersionFn      = const char* (*)();
using SetupNetworkFn = void (*)(GamePlayers&);

struct SavedBehaviors {
    std::vector<std::pair<EntityId, nlohmann::json>> world;
    std::vector<nlohmann::json>                      held;
    EntityPlaces                                     named;  ///< The entities in their fields. The editor's undo can bring back a deleted one under the same id.
};

template<typename Visit>
void forEachScript(Scene& scene, const std::vector<ScriptComponent*>& held, Visit&& visit) {
    if (auto* storage = scene.storage<ScriptComponent>()) {
        storage->forEach([&](uint32_t, ScriptComponent& sc) { visit(sc); });
    }
    for (ScriptComponent* sc : held) visit(*sc);
}

SavedBehaviors saveBehaviors(
    Scene& scene,
    const ResourceManager& resources,
    const std::vector<ScriptComponent*>& held
) {
    SavedBehaviors saved;
    const EntityNamer name(saved.named);
    const ComponentSerializer::Namer namer{resources, name};
    if (auto* storage = scene.storage<ScriptComponent>()) {
        storage->forEach([&](uint32_t entityIdx, ScriptComponent& sc) {
            saved.world.emplace_back(scene.liveAt(entityIdx), ComponentSerializer::save(sc, namer));
        });
    }
    saved.held.reserve(held.size());
    for (ScriptComponent* sc : held) saved.held.push_back(ComponentSerializer::save(*sc, namer));
    return saved;
}

void restoreBehaviors(
    Scene& scene,
    ResourceManager& resources,
    SavedBehaviors& saved,
    const std::vector<ScriptComponent*>& held
) {
    const EntityResolver resolve(saved.named);
    const ComponentSerializer::Resolver resolver{resources, resolve};
    for (const auto& [id, data] : saved.world) {
        if (ScriptComponent* script = scene.tryGet<ScriptComponent>(id)) {
            ComponentSerializer::load(data, *script, resolver);
        }
    }
    for (size_t i = 0; i < held.size(); ++i) ComponentSerializer::load(saved.held[i], *held[i], resolver);
}

void warnUnread(const SavedBehaviors& saved) {
    SceneSerializer::UnreadKeys unread;
    std::set<std::pair<std::string, std::string>> names;
    for (const auto& [id, script] : saved.world) ComponentSerializer::unreadBehaviors(script, unread.behaviors, unread.fields, names);
    SceneSerializer::warnUnread(unread, "the running scene");
    for (const auto& [field, name] : names) {
        LOG_WARNING("Unknown value '%s' of '%s' in 'the running scene' (schema drift; read as the default)", name.c_str(), field.c_str());
    }

    // No error, because a game that drops a behavior also deletes the entities that had it.
    SceneSerializer::UnreadKeys left;
    std::set<std::pair<std::string, std::string>> leftNames;
    for (const nlohmann::json& script : saved.held) ComponentSerializer::unreadBehaviors(script, left.behaviors, left.fields, leftNames);
    for (const std::string& type : left.behaviors) {
        if (unread.behaviors.count(type) == 0) LOG_INFO("A deleted entity had the behavior '%s', which the game's module no longer has: an undo brings it back without it", type.c_str());
    }
}

} // namespace

void ScriptModule::releaseRegistrations(EventBus* events) {
    BehaviorRegistry::clear();
    NetSchema::clear();

    // endSession() has removed the module's listeners (EventBus::dropIdleBuses).
    if (events) events->dropIdleBuses();

    // Assigning to a std::function runs code of the function that it held, which is in the module.
    if (m_players) m_players->onSpawn(nullptr, nullptr);
    m_players.reset();
}

// Here, where GamePlayers is complete.
ScriptModule::ScriptModule() = default;

ScriptModule::~ScriptModule() {
    // The Engine, with its session and its bus, no longer exists.
    BehaviorRegistry::clear();
    NetSchema::clear();

    m_lib->unload();
}

ModuleLoad ScriptModule::load(const std::filesystem::path& modulePath, EventBus* events) {
    // First, so that a failed load leaves nothing that points into an unloaded library.
    releaseRegistrations(events);
    m_lib->unload();

    m_modulePath = modulePath;
    std::error_code ec;
    const bool built = std::filesystem::exists(modulePath, ec);
    if (!ec && !built) return ModuleLoad::Missing;
    if (ec) {
        LOG_ERROR(
            "Cannot look for the gameplay module at '%s': %s",
            modulePath.string().c_str(),
            ec.message().c_str()
        );
    }

    std::unique_ptr<Platform::DynamicLibrary> opened = ec ? nullptr : openBuilt();
    if (opened && adopt(std::move(opened), events)) return ModuleLoad::Loaded;

    // For the errors in the editor's Console. The log already says why.
    reportError(
        "Script",
        modulePath.string(),
        "Gameplay module failed to load; no behavior type is registered, so "
        "behaviors in the scene are held as text and do not run."
    );
    return ModuleLoad::Refused;
}

std::unique_ptr<Platform::DynamicLibrary> ScriptModule::openBuilt() {
    const std::filesystem::path& src = m_modulePath;
    std::error_code ec;
    if (!std::filesystem::exists(src, ec)) {
        LOG_ERROR("Game module not found at '%s'", src.string().c_str());
        return nullptr;
    }

    // A copy, so that a build can write the file while this one runs. A packaged game is never rebuilt.
    auto lib = std::make_unique<Platform::DynamicLibrary>();
    if (!(Roots::isPackagedGame() ? lib->load(src) : lib->loadCopy(src))) return nullptr;

    // Refused here with a message, because other memory layouts would crash it later.
    auto versionFn = reinterpret_cast<VersionFn>(lib->symbol("vkmModuleEngineVersion"));
    if (!versionFn) {
        LOG_ERROR(
            "Game module '%s' declares no engine version. Rebuild it against vkmEngine %s.",
            src.string().c_str(),
            VKM_ENGINE_VERSION
        );
        return nullptr;
    }
    if (const char* built = versionFn(); std::strcmp(built, VKM_ENGINE_VERSION) != 0) {
        LOG_ERROR(
            "Game module '%s' was built against vkmEngine %s but this is %s. Rebuild the module (vkm build).",
            src.string().c_str(),
            built,
            VKM_ENGINE_VERSION
        );
        return nullptr;
    }
    if (!lib->symbol("vkmRegisterBehaviors")) {
        LOG_ERROR("Game module '%s' has no vkmRegisterBehaviors entry", src.string().c_str());
        return nullptr;
    }

    return lib;
}

bool ScriptModule::adopt(std::unique_ptr<Platform::DynamicLibrary> opened, EventBus* events) {
    m_lib = std::move(opened);

    auto registerFn     = reinterpret_cast<RegisterFn>(m_lib->symbol("vkmRegisterBehaviors"));
    const size_t before = BehaviorRegistry::names().size();
    if (!registerFn()) {
        // The registry has logged the name.
        releaseRegistrations(events);
        m_lib->unload();
        return false;
    }
    const size_t registered = BehaviorRegistry::names().size() - before;
    LOG_INFO(
        "Loaded game module '%s' (%zu behavior type(s) registered)",
        m_modulePath.string().c_str(),
        registered
    );

    if (registered == 0) {
        LOG_WARNING(
            "Game module '%s' registered no behavior types: a behavior registers through its "
            "VKM_BEHAVIOR block and the module's VKM_GAME_MODULE(). One the scene names that no "
            "module registers is held as text and never runs.",
            m_modulePath.string().c_str()
        );
    }
    return true;
}

bool ScriptModule::reload(
    Scene& scene,
    ResourceManager& resources,
    BehaviorSystem& behaviors,
    EventBus& events,
    const std::vector<ScriptComponent*>& held
) {
    if (!m_lib->isLoaded()) return retryLoad(scene, resources, events, held);

    std::unique_ptr<Platform::DynamicLibrary> next = openBuilt();
    if (!next) {
        reportError(
            "Script",
            m_modulePath.string(),
            "Reload refused: the new build did not load (the log says why). The "
            "module already running stays, with its behaviors."
        );
        return false;
    }

    // Before onDestroy, so that what the author set is restored. visitFields() and typeName() are the module's code.
    SavedBehaviors saved = saveBehaviors(scene, resources, held);

    behaviors.endSession(scene);
    forEachScript(scene, held, [](ScriptComponent& sc) { sc.behaviors.clear(); });

    releaseRegistrations(&events);
    m_lib->unload();
    // If the new module is refused now, the behaviors are kept as text.
    const bool adopted = adopt(std::move(next), &events);
    restoreBehaviors(scene, resources, saved, held);

    if (!adopted) {
        reportError(
            "Script",
            m_modulePath.string(),
            "Reload refused: two of the new build's behaviors share a name (the log says which). "
            "Behaviors are held as text until a build that loads."
        );
        return false;
    }
    warnUnread(saved);
    LOG_INFO("Script reload complete (%zu entit(y/ies) restored)", saved.world.size());
    return true;
}

bool ScriptModule::retryLoad(
    Scene& scene,
    ResourceManager& resources,
    EventBus& events,
    const std::vector<ScriptComponent*>& held
) {
    if (m_modulePath.empty()) {
        LOG_WARNING("ScriptModule::reload called but no module was ever configured");
        return false;
    }
    LOG_INFO("ScriptModule::reload: no module loaded, retrying load of '%s'", m_modulePath.string().c_str());
    std::unique_ptr<Platform::DynamicLibrary> opened = openBuilt();
    if (!opened || !adopt(std::move(opened), &events)) {
        reportError("Script", m_modulePath.string(), "Reload failed: the module still does not load.");
        return false;
    }

    // The types of the behaviors that were kept as text exist now.
    SavedBehaviors saved = saveBehaviors(scene, resources, held);
    restoreBehaviors(scene, resources, saved, held);
    warnUnread(saved);
    return true;
}

bool ScriptModule::setupNetwork(NetSession& session, TypeValues& carried) {
    if (!m_lib->isLoaded()) return false;

    // Nothing of an earlier module may be left.
    NetSchema::clear();
    m_players = std::make_unique<GamePlayers>(session, carried);

    auto setupFn = reinterpret_cast<SetupNetworkFn>(m_lib->symbol("vkmSetupNetwork"));
    if (!setupFn) return false;  // Optional.

    // The engine's types come first, always in the same order, because the network knows a type by its index.
    registerEngineNetTypes();
    setupFn(*m_players);
    return true;
}

} // namespace Vkm::Engine
