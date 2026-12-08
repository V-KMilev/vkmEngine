#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "vkm_platform/process/dynamic_library.h"

namespace Vkm::Engine {

class BehaviorSystem;
class EventBus;
class GamePlayers;
class NetSession;
class ResourceManager;
class Scene;
class TypeValues;
struct ScriptComponent;

/// The result of loading the gameplay module.
enum class ModuleLoad : uint8_t {
    Loaded,   ///< Its behaviors are registered.
    Missing,  ///< Not built yet. The path is kept for when it is.
    Refused,  ///< The log says why.
};

/**
 * @brief Loads the gameplay module, and replaces it with a new build while the game runs (docs/script/inside.md, "Loading the module").
 */
class ScriptModule {
    public:
        ScriptModule();
        ~ScriptModule();

        ScriptModule(const ScriptModule& other) = delete;
        ScriptModule& operator=(const ScriptModule& other) = delete;

        ScriptModule(ScriptModule && other) = delete;
        ScriptModule& operator=(ScriptModule && other) = delete;

    public:
        /**
         * @brief Load the gameplay module and register its behaviors.
         *
         * A module that is already loaded is released first, so no scene may be in the middle of a build (SceneChange::replacing).
         *
         * @param modulePath The built module (.dll or .so).
         * @param events     The host's event bus. Null for a host that has no Engine yet.
         * @return The result. A refusal is reported.
         */
        ModuleLoad load(const std::filesystem::path& modulePath, EventBus* events);

        /**
         * @brief Load a new build from the same path while the game runs.
         *
         * One that cannot be opened, or is for another engine version, leaves the running module as it is.
         *
         * When two of the new behaviors share a name, the old module is already gone, and the behaviors are kept as text. No component in @p scene may have been defined by the old module, because its code is unloaded, and no scene may be in the middle of a build (SceneChange::replacing). See docs/script/inside.md, "Unloading a module".
         *
         * @param scene     Its behaviors are made again from their saved fields.
         * @param resources Gives the assets in their fields by name.
         * @param behaviors The reload ends its session.
         * @param events    The old module's event types are removed from it.
         * @param held      Components outside the scene, whose behaviors are made again too. None of them may have started.
         * @return Whether the new module is loaded.
         */
        bool reload(
            Scene& scene,
            ResourceManager& resources,
            BehaviorSystem& behaviors,
            EventBus& events,
            const std::vector<ScriptComponent*>& held = {}
        );

        /**
         * @brief Call the module's optional `vkmSetupNetwork`, which says what a player is.
         *
         * @param session The session that the host will host or join with.
         * @param carried What the game carries from world to world (FrameContext::carried), for the spawn callbacks.
         * @return Whether the module has this function.
         */
        bool setupNetwork(NetSession& session, TypeValues& carried);

        bool isLoaded() const { return m_lib->isLoaded(); }

        /**
         * @brief The built module, and not the copy that was loaded.
         *
         * @return The path that was given to load(); empty when there was none.
         */
        const std::filesystem::path& modulePath() const { return m_modulePath; }

    private:
        /**
         * @brief Open the built module and check it.
         *
         * The running module is not touched.
         *
         * @return The library, or null.
         */
        std::unique_ptr<Platform::DynamicLibrary> openBuilt();

        /**
         * @brief The part of reload() for when no module is loaded.
         *
         * The behaviors that were kept as text are made.
         *
         * @return False when there is no path or the module still does not load.
         */
        bool retryLoad(
            Scene& scene,
            ResourceManager& resources,
            EventBus& events,
            const std::vector<ScriptComponent*>& held
        );

        /**
         * @brief Make @p opened the loaded module, and let it register its behaviors.
         *
         * The previous one must already be unloaded.
         *
         * @param opened The library from openBuilt().
         * @param events The host's event bus. May be null.
         * @return False when two of its behaviors have the same name. The module is then unloaded again.
         */
        bool adopt(std::unique_ptr<Platform::DynamicLibrary> opened, EventBus* events);

        /**
         * @brief Remove everything that the loaded module registered, which is its code, before it is unloaded.
         *
         * @param events The host's event bus. May be null.
         */
        void releaseRegistrations(EventBus* events);

    private:
        std::unique_ptr<Platform::DynamicLibrary> m_lib = std::make_unique<Platform::DynamicLibrary>();
        std::unique_ptr<GamePlayers>              m_players;  ///< What the module's vkmSetupNetwork was given. Its callbacks may keep a reference to it, so it lives until they are cleared.
        std::filesystem::path                     m_modulePath;
};

} // namespace Vkm::Engine
