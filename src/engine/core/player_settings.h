#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "vkm_platform/window/window.h"

#include "base/named_value.h"
#include "base/reflect/enum_names.h"
#include "base/reflect/reflect.h"
#include "core/graphics.h"

namespace Vkm::Platform {
class FramePacer;
} // namespace Vkm::Platform

namespace Vkm::Engine {

struct Project;

/**
 * @brief How a player chose that the game's window shows its frames.
 *
 * What is empty is the host's.
 */
struct WindowChoices {
    std::optional<Platform::WindowMode> mode;
    std::optional<bool>                 vsync;
    std::optional<int>                  frameCap;
};

/**
 * @brief What a player chose, as a settings screen shows it.
 *
 * Only the key bindings are elsewhere (InputMap).
 *
 * An empty choice, and a name that a list lacks, is the game's own, so a player who never touched a setting follows the game when it changes it. PlayerStore keeps these in the player's file under the names below.
 */
struct PlayerSettings {
    float volume           = 1.0f;
    float mouseSensitivity = 1.0f;
    bool  invertY          = false;
    bool  showStats        = false;

    std::optional<float>    fieldOfView;
    std::vector<NamedValue> buses;
    std::vector<NamedValue> choices;
    WindowChoices           window;
    GraphicsChoices         graphics;
};

/**
 * @brief The player's settings in this session, and the file they are kept in.
 */
class PlayerStore {
    public:
        PlayerStore()  = default;
        ~PlayerStore() = default;

        PlayerStore(const PlayerStore& other) = default;
        PlayerStore& operator=(const PlayerStore& other) = default;

        PlayerStore(PlayerStore && other) = default;
        PlayerStore& operator=(PlayerStore && other) = default;

    public:
        const PlayerSettings& settings() const { return m_settings; }

        /**
         * @brief Take @p chosen as the player's settings from this frame.
         *
         * @param chosen settings(), changed. A number past its range is held to it. One the engine cannot take at all, such as one that is not finite, reads as not chosen, with a warning.
         */
        void set(PlayerSettings chosen);

        /// Choose the quality tier @p tier (GraphicsChoices::setQuality()).
        void setQuality(GraphicsPreset tier);

        /**
         * @brief The volume of the bus named @p bus, 0 silent to 1 full: the player's, else full.
         *
         * @param project Its soundBuses.
         * @param bus     One of them. Another reads full, with one warning for each name.
         */
        float busVolume(const Project& project, std::string_view bus);

        /**
         * @brief The value of the game's own choice named @p name: the player's pick, else the project's.
         *
         * @param project Its choices.
         * @param name    One of them. Another reads 0, with one warning for each name.
         */
        float choice(const Project& project, std::string_view name);

        /**
         * @brief Say how the window shows the game where the player has not chosen; for the host.
         *
         * reset() leaves it.
         *
         * @param window A field left empty leaves the window as it is once the player clears that choice.
         */
        void setHostWindow(const WindowChoices& window) { m_hostWindow = window; }

        /// How the window shows the game: as the player chose, else as the host said.
        WindowChoices window() const;

        /// Take what set() changed of window() since the last call, for showWindow().
        WindowChoices consumeWindowRequest() { return std::exchange(m_windowRequest, WindowChoices{}); }

        /**
         * @brief Read the player's settings from @p file, and keep them there from now on; for the host.
         *
         * What does not read is as if never chosen, with a warning, and costs nothing else in the file.
         *
         * @param file In Roots::playerRoot.
         */
        void persistIn(std::filesystem::path file);

        /**
         * @brief Write the settings to their file once after set() changed them.
         *
         * UISystem calls it in each frame that holds no press, so that dragging a slider writes once.
         */
        void saveChanges();

        /// Write the settings to their file if it lacks a change, also one whose write failed; the Engine calls it as the session ends.
        void save();

        /// Drop every choice, and leave the player's file as it is; for the host.
        void reset();

    private:
        /// Warn once that the project does not list the @p kind named @p name.
        void warnUnlisted(const char* kind, std::string_view name);

    private:
        PlayerSettings                     m_settings;
        WindowChoices                      m_hostWindow;       ///< What a choice the player clears goes back to.
        WindowChoices                      m_windowRequest;    ///< Changed, and not yet asked of the window.
        std::filesystem::path              m_file;             ///< Empty for none.
        bool                               m_changed = false;  ///< Since saveChanges() last wrote.
        bool                               m_unsaved = false;  ///< The file lacks a change.
        std::set<std::string, std::less<>> m_unlisted;         ///< The names warned of.
};

/**
 * @brief Give @p window and @p pacer each choice @p shown makes; one they have already changes nothing.
 *
 * A host without a window, such as a server, sets its own pace, and no choice of a player changes that.
 *
 * @param window The window that shows the game.
 * @param pacer  The loop's pacer, which takes the cap.
 * @param shown  A choice not made leaves what is.
 */
void showWindow(Platform::Window& window, Platform::FramePacer& pacer, const WindowChoices& shown);

} // namespace Vkm::Engine

VKM_ENUM_NAMES(::Vkm::Platform::WindowMode, "Fullscreen", "Borderless", "Windowed")

VKM_REFLECT_BEGIN(::Vkm::Engine::WindowChoices)
    VKM_F(mode)
    VKM_F(vsync, "Whether a frame waits for the display")
    VKM_F(frameCap, "Frames a second at most; 0 for no cap. With vsync too, the lower rate wins")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Vkm::Engine::PlayerSettings)
    VKM_F(volume, "Of every sound, as a slider shows it: 0 silent to 1 full")
    VKM_F(mouseSensitivity, "Times the game's own speed. FollowCameraSystem applies it; a game that turns the view itself multiplies by it")
    VKM_F(invertY, "Whether the view turns down as the mouse moves up. FollowCameraSystem applies it; a game that turns the view itself reads it")
    VKM_F(showStats, "Whether each UIStats shows")
    VKM_F(fieldOfView, "The vertical field of view in radians that a camera with takesPlayerFov draws at; empty for each camera's own")
    VKM_F(buses, "The volume of each of the project's soundBuses, under `volume`; full for one not listed")
    VKM_F(choices, "The player's picks of the game's own choices (Project::choices); the project's value for one not listed")
    VKM_F(window)
    VKM_F(graphics)
VKM_REFLECT_END()
