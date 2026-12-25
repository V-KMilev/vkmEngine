#pragma once

#include <condition_variable>
#include <cstddef>
#include <memory>
#include <mutex>

#include "vkm_platform/threading/thread_pool.h"

namespace Vkm::Test {

/**
 * @brief Keeps every worker of the pool busy until release(), so that queued work runs only on a thread that waits for it.
 */
class HeldWorkers {
    public:
        HeldWorkers() {
            for (size_t i = 0; i < Platform::workerCount(); ++i) {
                Platform::addTask([state = m_state] {
                    std::unique_lock<std::mutex> lock(state->mutex);
                    ++state->held;
                    state->changed.notify_all();
                    state->changed.wait(lock, [&] { return state->open; });
                });
            }
            std::unique_lock<std::mutex> lock(m_state->mutex);
            m_state->changed.wait(lock, [&] { return m_state->held == Platform::workerCount(); });
        }
        ~HeldWorkers() { release(); }

        HeldWorkers(const HeldWorkers& other) = delete;
        HeldWorkers& operator=(const HeldWorkers& other) = delete;

        HeldWorkers(HeldWorkers && other) = delete;
        HeldWorkers& operator=(HeldWorkers && other) = delete;

    public:
        /**
         * @brief Releases the workers, and returns once everything queued while they were held has run.
         *
         * A worker takes a task only when no batch is left, so one more task for each worker shows that.
         */
        void release() {
            {
                std::lock_guard<std::mutex> lock(m_state->mutex);
                if (m_state->open) return;
                m_state->open = true;
            }
            m_state->changed.notify_all();
            for (size_t i = 0; i < Platform::workerCount(); ++i) {
                Platform::addTask([state = m_state, workers = Platform::workerCount()] {
                    std::unique_lock<std::mutex> lock(state->mutex);
                    ++state->drained;
                    state->changed.notify_all();
                    state->changed.wait(lock, [&] { return state->drained == workers; });
                });
            }
            std::unique_lock<std::mutex> lock(m_state->mutex);
            m_state->changed.wait(lock, [&] { return m_state->drained == Platform::workerCount(); });
        }

    private:
        struct State {
            std::mutex              mutex;
            std::condition_variable changed;
            size_t                  held    = 0;
            size_t                  drained = 0;
            bool                    open    = false;
        };

        std::shared_ptr<State> m_state = std::make_shared<State>();
};

} // namespace Vkm::Test
