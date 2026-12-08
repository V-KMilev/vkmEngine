#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>

#include "vkm_platform/window/window.h"

#include "base/reflect/enum_names.h"
#include "io/project/render_settings.h"

namespace Vkm::Platform {
class FramePacer;
} // namespace Vkm::Platform

namespace Vkm::Engine {

/**
 * @brief A quality tier a game offers its players as one choice.
 */
enum class GraphicsPreset : uint8_t {
    Performance,
    Low,
    Medium,
    High,
    Max,
    Count  ///< The number of tiers; not a tier.
};

/**
 * @brief How a game's window shows its frames, as its player chose. Each is none until chosen, which leaves the host's.
 */
struct WindowChoices {
    std::optional<Platform::WindowMode> mode;
    std::optional<bool>                 vsync;
    std::optional<int>                  frameCap;  ///< Frames a second at most; 0 for no cap.
};

/**
 * @brief Give @p window and @p pacer each choice @p shown makes; one they have already changes nothing.
 *
 * @param window Null leaves the mode and vsync as they are.
 * @param pacer  The loop's pacer, which takes the cap.
 * @param shown  A choice not made leaves what is.
 */
void showWindow(Platform::Window* window, Platform::FramePacer& pacer, const WindowChoices& shown);

/**
 * @brief The render settings the frame is drawn with: the project's, and a game's changes over them.
 *
 * A change never turns on an effect the project has off. A tier is built over the project's settings each time, so a higher one brings back what a lower one turned off.
 */
class Graphics {
    public:
        Graphics()  = default;
        ~Graphics() = default;

        Graphics(const Graphics& other) = default;
        Graphics& operator=(const Graphics& other) = default;

        Graphics(Graphics && other) = default;
        Graphics& operator=(Graphics && other) = default;

    public:
        /**
         * @brief Draw with @p settings from the next frame; an effect the project has off stays off.
         *
         * A value the renderer does not take (RenderSettings::revertUnrenderable) asserts and keeps what was drawn with.
         *
         * @param settings What a game or its player chose.
         */
        void set(const RenderSettings& settings);

        /**
         * @brief Draw at @p tier: what it sets, its effects only where the project has them on; the rest as it is.
         *
         * @param tier Count asserts and reads as the last.
         */
        void setQuality(GraphicsPreset tier);

        /**
         * @brief The highest tier the frame is drawn at.
         *
         * @return The tier setQuality() would change nothing for; none once something it sets differs.
         */
        std::optional<GraphicsPreset> quality() const;

        /**
         * @brief Show the game fullscreen or in a window from the next frame, kept as the player's choice.
         *
         * @param mode The mode the player chose.
         */
        void setWindowMode(Platform::WindowMode mode) { choose(&WindowChoices::mode, mode); }

        /// Wait for the display between frames from the next one, or not; kept as the player's choice.
        void setVSync(bool vsync) { choose(&WindowChoices::vsync, vsync); }

        /// Cap the frame rate from the next frame, 0 for none; kept as the player's choice. With vsync too, the lower rate wins.
        void setFrameCap(int framesPerSecond) { choose(&WindowChoices::frameCap, framesPerSecond); }

        /**
         * @brief The window choices the player made.
         *
         * @return Each none until made.
         */
        const WindowChoices& window() const { return m_window; }

        /**
         * @brief Take what the window was asked since the last call.
         *
         * @return The choices for showWindow; each none where nothing was asked.
         */
        WindowChoices consumeWindowRequest() { return std::exchange(m_windowRequest, WindowChoices{}); }

        /**
         * @brief Write the next frame the game draws to @p path, once.
         *
         * The game's view at viewport size, without a host's panels. No frame waits on the file: it is written a frame or more later, in the order asked, and at the latest as the host closes. A second request before that frame replaces the first; a host drawing nothing writes nothing.
         *
         * @param path The directory must exist. A `.png` gets a PNG and a `.rgb` the bare rows (writeScreenshotFile); any other is refused.
         */
        void saveScreenshot(std::string path) { m_screenshotRequest = std::move(path); }

        /**
         * @brief Take the pending screenshot request.
         *
         * @return The path saveScreenshot named; empty when none is pending.
         */
        std::string consumeScreenshotRequest() { return std::exchange(m_screenshotRequest, std::string()); }

        /**
         * @brief Make @p project the project's settings and draw with them, dropping a game's changes; for the host.
         *
         * A value the renderer does not take keeps the engine's default, with a warning.
         *
         * @param project project.json's render block.
         */
        void setProject(const RenderSettings& project);

        /// Draw with the project's settings again, dropping a game's changes to them and to the window; for the host.
        void reset();

        /**
         * @brief Keep a player's choices in @p file: read and drawn with now, written whenever one changes.
         *
         * The choices are what a tier sets, the occlusion cull and the window's. A choice of the wrong type, or one the renderer does not take, keeps the project's, with a warning.
         *
         * @param file The player's file, in Roots::playerRoot.
         */
        void persistChoicesIn(std::filesystem::path file);

        /// What the frame is drawn with.
        const RenderSettings& settings() const { return m_settings; }

        /**
         * @brief The project's settings, which a quality tier is built over; for the host.
         *
         * @return The settings setProject last gave.
         */
        const RenderSettings& project() const { return m_project; }

    private:
        /**
         * @brief Ask the window for @p value from the next frame, kept as the player's choice.
         *
         * @param choice A member of WindowChoices.
         * @param value  What the player chose.
         */
        template<typename T>
        void choose(std::optional<T> WindowChoices::* choice, T value) {
            m_windowRequest.*choice = value;
            if (m_window.*choice == value) return;
            m_window.*choice = value;
            if (!m_choicesFile.empty()) writeChoices();
        }

        /// Write the choices to the player's file.
        void writeChoices() const;

    private:
        RenderSettings        m_project;            ///< A tier's base, and the effects' bound.
        RenderSettings        m_settings;
        WindowChoices         m_window;             ///< The player's.
        WindowChoices         m_windowRequest;      ///< Asked of the window, not yet taken.
        std::string           m_screenshotRequest;  ///< A path, until RenderSystem takes it.
        std::filesystem::path m_choicesFile;        ///< Empty for none.
};

} // namespace Vkm::Engine

VKM_ENUM_NAMES(::Vkm::Engine::GraphicsPreset, "Performance", "Low", "Medium", "High", "Max")
VKM_ENUM_NAMES(::Vkm::Platform::WindowMode, "Fullscreen", "Windowed")
