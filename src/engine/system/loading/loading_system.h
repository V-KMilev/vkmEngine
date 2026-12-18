#pragma once

#include "core/system.h"
#include "core/frame/loading_frame.h"
#include "core/frame/ui_draw_data.h"
#include "ecs/component/ui/ui_text.h"
#include "system/ui/ui_draw_writer.h"

namespace Vkm::Engine {

/**
 * @brief Shows the loading screen from the frame a scene is asked for until the world is ready, then fades it out.
 *
 * SceneChange's Arrival says what the screen shows. This system fades it on ctx.loading, tells SceneChange when it hides the whole frame, and lays out the line naming the current step on ctx.cover, above the bar the backend draws. A host that draws the cover itself (HostChrome::drawsCover) gets no line.
 */
class LoadingSystem : public System {
    public:
        static constexpr float FADE_SECONDS = 0.4f;  ///< The fade once the world is ready, in seconds.

        static constexpr float CONTENT_SECONDS = 0.8f;  ///< The content's fade-in once a splash has gone, in seconds.

        static constexpr float LINE_SIZE  = 22.0f;  ///< In reference pixels.
        static constexpr float LINE_GAP   = 14.0f;  ///< Between the line and the bar, in reference pixels.
        static constexpr float LINE_ALPHA = 0.7f;   ///< The white line's opacity.

    public:
        LoadingSystem();
        ~LoadingSystem() override;

        LoadingSystem(const LoadingSystem& other) = delete;
        LoadingSystem& operator=(const LoadingSystem& other) = delete;

        LoadingSystem(LoadingSystem && other) = delete;
        LoadingSystem& operator=(LoadingSystem && other) = delete;

    public:
        void update(FrameContext& ctx) override;

    private:
        /// Lays the line out above the bar and publishes it on ctx.cover.
        void layOutLine(FrameContext& ctx);

    private:
        LoadingFrame m_frame;  ///< Published on ctx.loading.
        UIDrawData   m_cover;  ///< The line, published on ctx.cover.
        UIText       m_line;   ///< Kept, so that assigning its text each frame reuses the string's memory.
        UIDrawWriter m_writer;
};

} // namespace Vkm::Engine
