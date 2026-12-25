#pragma once

#include <array>
#include <string>

#include "core/system.h"
#include "core/frame/arrival/loading_frame.h"
#include "core/frame/ui_draw_data.h"
#include "ecs/component/ui/ui_text.h"
#include "system/ui/ui_draw_writer.h"

namespace Vkm::Engine {

/**
 * @brief Shows the loading screen from the frame a scene is asked for until the world is ready, then fades it out.
 *
 * SceneChange's Arrival says what the screen shows. This system fades it on ctx.loading, tells SceneChange when it hides the whole frame, and lays the screen out: its backdrop on ctx.loading, its steps and words on ctx.cover. The engine's own screen shows its mark, the game's name, the scene's and three steps; a game's picture (Project::loading) fills the screen, the steps at its foot.
 */
class LoadingSystem : public System {
    public:
        static constexpr float FADE_SECONDS = 0.4f;  ///< The fade once the world is ready, in seconds.

        static constexpr float CONTENT_SECONDS = 0.8f;  ///< The content's fade-in once a splash has gone and the picture is up, in seconds.

        static constexpr float SHEEN_SECONDS = 1.6f;  ///< How long the sheen takes to cross the bar of the step at work, and the editor's placeholder light its panel, in seconds.

    public:
        LoadingSystem();
        ~LoadingSystem() override;

        LoadingSystem(const LoadingSystem& other) = delete;
        LoadingSystem& operator=(const LoadingSystem& other) = delete;

        LoadingSystem(LoadingSystem && other) = delete;
        LoadingSystem& operator=(LoadingSystem && other) = delete;

    public:
        /// Name the first world's picture, so the backend reads it while the splash shows.
        void init(FrameContext& ctx) override;

        void update(FrameContext& ctx) override;

    private:
        /// What the screen says of one step.
        struct StepWords {
            UIText words;
            UIText share;  ///< At work: how far through it is, in hundredths.
        };

    private:
        /**
         * @brief Pick the picture and the scene's name for the scene on its way in.
         *
         * For a picture that cannot be read, the log says so and the engine's screen shows.
         *
         * @return Whether the picture is another, or its file was written again.
         */
        bool pick(const FrameContext& ctx);

        /// Lay out the backdrop and the cover over the viewport.
        void layOut(FrameContext& ctx);

        /**
         * @brief Lay out the three steps, the tops of their bars at @p barTop.
         *
         * @param ctx    The frame, whose fonts measure the words.
         * @param place  The whole viewport, at the screen's scale and opacity.
         * @param barTop In the viewport's pixels.
         */
        void layOutSteps(const FrameContext& ctx, const UIPlace& place, float barTop);

    private:
        LoadingFrame m_frame;  ///< Published on ctx.loading.
        UIDrawData   m_cover;  ///< Published on ctx.cover.
        UIDrawWriter m_writer;

        UIText                   m_title;  ///< The game's name.
        UIText                   m_scene;  ///< The scene's.
        std::array<StepWords, 3> m_steps;  ///< Kept, so that assigning their text each frame reuses the strings' memory.

        std::string m_asked;           ///< The scene that the picture was picked for, as asked for.
        float       m_seconds = 0.0f;  ///< Since the screen came up, for the sheen.
};

} // namespace Vkm::Engine
