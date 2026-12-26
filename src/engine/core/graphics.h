#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/reflect/enum_names.h"
#include "base/reflect/reflect.h"
#include "io/project/render_settings.h"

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
 * @brief What a player chose of how the frame is drawn: a quality tier, and options that win over it.
 *
 * What is empty is the game's.
 */
struct GraphicsChoices {
    std::optional<GraphicsPreset> quality;
    std::optional<uint32_t>       msaaSamples;
    std::optional<uint32_t>       shadowResolution;
    std::optional<uint32_t>       probeResolution;
    std::optional<uint32_t>       textureAnisotropy;
    std::optional<float>          renderScale;
    std::optional<bool>           ssrHalfResolution;
    std::optional<bool>           gtao;
    std::optional<bool>           ssr;
    std::optional<bool>           bloom;
    std::optional<bool>           softShadows;
    std::optional<bool>           occlusionCulling;

    /// Choose @p tier, dropping the options chosen before of what it sets.
    void setQuality(GraphicsPreset tier);

    /// @p settings with these choices over them: what the tier sets, then each option.
    RenderSettings over(RenderSettings settings) const;

    /// Empty each option that the renderer does not take (RenderSettings::revertUnrenderable), and return their names.
    std::vector<const char*> dropUnrenderable();
};

/**
 * @brief The render settings of the session: the project's, with the changes that the game made to them.
 *
 * The player's choices go over them as the frame is drawn (drawnWith()).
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
         * @brief Make @p settings the game's look from the next frame, such as its exposure in a dream.
         *
         * What the player chose stays the player's (PlayerSettings::graphics).
         *
         * A value the renderer does not take (RenderSettings::revertUnrenderable) asserts and keeps what it was.
         *
         * @param settings The whole look: settings(), changed.
         */
        void set(const RenderSettings& settings);

        /// The project's settings with the game's changes, before the player's choices.
        const RenderSettings& settings() const { return m_settings; }

        /**
         * @brief What a frame is drawn with: the game's look, and over it what the player chose.
         *
         * An effect the project has off stays off.
         *
         * @param chosen The player's.
         */
        RenderSettings drawnWith(const GraphicsChoices& chosen) const;

        /**
         * @brief The highest tier that a frame is drawn at.
         *
         * @param chosen The player's.
         * @return The tier that would change nothing if the player chose it; none once something it sets differs.
         */
        std::optional<GraphicsPreset> quality(const GraphicsChoices& chosen) const;

        /**
         * @brief Write the next frame the game draws to @p path, once.
         *
         * The game's view at viewport size, without a host's panels. No frame waits on the file: it is written a frame or more later, in the order asked, and at the latest as the host closes. A second request before that frame replaces the first; a host drawing nothing writes nothing.
         *
         * A film that asks in every frame, faster than the files are written, slows the frames to their pace once ScreenshotWriter::MOST_WAITING is waiting.
         *
         * @param path A `.png` gets a PNG, and a `.rgb` the bare rows, in a directory that must exist (writeScreenshotFile); any other is refused.
         */
        void saveScreenshot(std::string path) { m_screenshotRequest = std::move(path); }

        /**
         * @brief Take the pending screenshot request.
         *
         * @return The path saveScreenshot named; empty when none is pending.
         */
        std::string consumeScreenshotRequest() { return std::exchange(m_screenshotRequest, std::string()); }

        /**
         * @brief Make @p project the project's settings and the game's look, dropping the game's changes; for the host.
         *
         * A value the renderer does not take keeps the engine's default, with a warning.
         *
         * @param project project.json's render block.
         */
        void setProject(const RenderSettings& project);

        /// Drop the game's changes; for the host.
        void reset() { m_settings = m_project; }

        /// The project's settings as setProject() last gave them; for the host.
        const RenderSettings& project() const { return m_project; }

    private:
        RenderSettings m_project;            ///< Also the bound of the effects.
        RenderSettings m_settings;
        std::string    m_screenshotRequest;  ///< A path, until RenderSystem takes it.
};

} // namespace Vkm::Engine

VKM_ENUM_NAMES(::Vkm::Engine::GraphicsPreset, "Performance", "Low", "Medium", "High", "Max")

VKM_REFLECT_BEGIN(::Vkm::Engine::GraphicsChoices)
    VKM_F(quality)
    VKM_F(msaaSamples)
    VKM_F(shadowResolution)
    VKM_F(probeResolution)
    VKM_F(textureAnisotropy)
    VKM_F(renderScale)
    VKM_F(ssrHalfResolution)
    VKM_F(gtao)
    VKM_F(ssr)
    VKM_F(bloom)
    VKM_F(softShadows)
    VKM_F(occlusionCulling, "No tier sets it")
VKM_REFLECT_END()
