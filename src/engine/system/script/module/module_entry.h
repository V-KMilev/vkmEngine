#pragma once

#include <vector>

namespace Vkm::Engine {
    class GamePlayers;

    /**
     * @brief One function for each VKM_BEHAVIOR block of a module.
     *
     * It registers the behavior, and returns whether its name was free.
     */
    using ModuleBehaviors = std::vector<bool (*)()>;
}

/**
 * @brief Marks a function that a host looks up in a gameplay module.
 */
#if defined(_WIN32)
    #define VKM_MODULE_ENTRY extern "C" __declspec(dllexport)
#else
    #define VKM_MODULE_ENTRY extern "C"
#endif

/**
 * @brief Marks a function that only its own module can see, so that a rebuilt copy beside the running one uses its own.
 *
 * A Windows DLL needs nothing for that.
 */
#if defined(_WIN32)
    #define VKM_MODULE_LOCAL
#else
    #define VKM_MODULE_LOCAL __attribute__((visibility("hidden")))
#endif

/**
 * @brief The version of the engine that this module was built with.
 *
 * VKM_GAME_MODULE defines it.
 *
 * The host refuses another version, because the memory layouts may differ.
 *
 * @return VKM_ENGINE_VERSION when the module was compiled.
 */
VKM_MODULE_ENTRY const char* vkmModuleEngineVersion();

/**
 * @brief Register this module's behaviors in the host's BehaviorRegistry.
 *
 * VKM_GAME_MODULE defines it.
 *
 * @return False when two behaviors have the same name. The host then refuses the module.
 */
VKM_MODULE_ENTRY bool vkmRegisterBehaviors();

/**
 * @brief Tell the session how players join and what they get.
 *
 * Only a game with networking needs it.
 *
 * @param players Given before the session serves, hosts or connects. It lasts as long as the callbacks it is given, so they may keep a reference to it.
 */
VKM_MODULE_ENTRY void vkmSetupNetwork(Vkm::Engine::GamePlayers& players);

/**
 * @brief The list of this module's behaviors.
 *
 * VKM_GAME_MODULE defines it.
 */
VKM_MODULE_LOCAL ::Vkm::Engine::ModuleBehaviors& vkmModuleBehaviors();

/**
 * @brief Defines what every gameplay module must have.
 *
 * Write it once in each module.
 */
#define VKM_GAME_MODULE()                                                               \
    VKM_MODULE_LOCAL ::Vkm::Engine::ModuleBehaviors& vkmModuleBehaviors() {            \
        static ::Vkm::Engine::ModuleBehaviors s_listed;                                \
        return s_listed;                                                               \
    }                                                                                  \
    VKM_MODULE_ENTRY const char* vkmModuleEngineVersion() { return VKM_ENGINE_VERSION; } \
    VKM_MODULE_ENTRY bool vkmRegisterBehaviors() {                                     \
        bool named = true;                                                             \
        for (bool (*listed)() : vkmModuleBehaviors()) named = listed() && named;       \
        return named;                                                                  \
    }
