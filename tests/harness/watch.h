#pragma once

// Lets a Game::run hook read what a frame published.

#include "vkm_log/assert.h"

#include "core/frame_context.h"
#include "core/system.h"

#include "harness/game.h"

namespace Vkm::Test {

/**
 * @brief Keeps the frame's context for the test to read.
 *
 * It runs last in the frame, but for the system that run() adds.
 */
class Watch : public Engine::System {
    public:
        Watch()  = default;
        ~Watch() override = default;

        Watch(const Watch& other) = delete;
        Watch& operator=(const Watch& other) = delete;

        Watch(Watch && other) = delete;
        Watch& operator=(Watch && other) = delete;

    public:
        void update(Engine::FrameContext& ctx) override { m_frame = &ctx; }

        /**
         * @brief The engine's frame context, once a frame has run.
         *
         * What it holds stays until the next frame begins.
         */
        Engine::FrameContext& frame() const {
            VKM_ASSERT(m_frame, "a Watch is read from a frame's hook, once a frame has run");
            return *m_frame;
        }

    private:
        Engine::FrameContext* m_frame = nullptr;
};

/**
 * @brief Add a Watch to @p game.
 *
 * @param game The game, on which run() has not been called yet.
 * @return What the hooks of run() read the frame through.
 */
inline Watch& watch(Game& game) { return game.engine().addSystem<Watch>(Engine::SystemStage::Editor); }

} // namespace Vkm::Test
