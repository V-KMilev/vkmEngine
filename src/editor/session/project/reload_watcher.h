#pragma once

#include <filesystem>
#include <memory>
#include <optional>

#include "io/project/roots.h"

namespace Vkm::Engine {

struct EditorCoreContext;
class ScriptModule;

/**
 * @brief Asks for a reload when a build has made a new gameplay module (WorldChange::ReloadCode), and reloads changed shaders.
 */
class ReloadWatcher {
    public:
        explicit ReloadWatcher(const ScriptModule& scriptModule);
        ~ReloadWatcher() = default;

        ReloadWatcher(const ReloadWatcher& other) = delete;
        ReloadWatcher& operator=(const ReloadWatcher& other) = delete;

        ReloadWatcher(ReloadWatcher && other) = delete;
        ReloadWatcher& operator=(ReloadWatcher && other) = delete;

    public:
        /**
         * @brief Check the module and the shaders.
         *
         * Call it every frame.
         */
        void update(EditorCoreContext& ec);

        /// The file that a build of @p module writes after linking it, so that a change is seen only once the library is complete.
        static std::filesystem::path stampOf(const std::filesystem::path& module) {
            return Roots::moduleStamp(module);
        }

    private:
        /// What the last check of the module saw.
        struct Look {
            std::filesystem::path                          module;
            std::optional<std::filesystem::file_time_type> built;  ///< When the stamp file was written. None while there is no such file.
        };

    private:
        /**
         * @brief Whether @p module was built since @p last.
         *
         * The first check of a module only records its state.
         *
         * @param built When the stamp file was written, or none while there is no such file.
         */
        static bool rebuilt(
            const Look& last,
            const std::filesystem::path& module,
            const std::optional<std::filesystem::file_time_type>& built
        ) {
            return last.module == module && built && built != last.built;
        }

        /**
         * @brief Look for shaders that have changed, every EditorCook::LOOK_INTERVAL, and reload them.
         *
         * The look is a job of the cook, so that no frame waits for the disk.
         */
        void pollShaders(EditorCoreContext& ec);

    private:
        const ScriptModule& m_scriptModule;

        float               m_shaderPollTimer = 0.0f;  ///< Seconds since the last look at the shaders ended.
        std::weak_ptr<void> m_shaderLook;              ///< Alive while a look is queued, running, or waiting for the frame to take its result.
        Look                m_last;
};

} // namespace Vkm::Engine
