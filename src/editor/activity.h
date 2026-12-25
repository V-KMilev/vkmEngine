#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "core/frame/arrival/work_tally.h"

namespace Vkm::Engine {

struct FrameContext;

/**
 * @brief Counts the background work: the world's assets loading, and its light being baked, its meshes unwrapped for it among that.
 *
 * A job is reported after SHOWN_AFTER seconds.
 */
class Activity {
    public:
        /// The kinds of work, in the order they are listed.
        enum class Job : uint8_t { Assets, Lighting };

        static constexpr size_t JOBS        = 2;
        static constexpr float  SHOWN_AFTER = 0.3f;  ///< Seconds a job runs before it is reported.

        /// The progress of a reported job.
        struct Work {
            Job      job   = Job::Assets;
            uint32_t done  = 0;
            uint32_t total = 0;  ///< Units since the job began, finished or not.
        };

    public:
        Activity() = default;
        ~Activity() = default;

        Activity(const Activity& other) = delete;
        Activity& operator=(const Activity& other) = delete;

        Activity(Activity && other) = delete;
        Activity& operator=(Activity && other) = delete;

    public:
        /**
         * @brief Count the work of this frame.
         *
         * A world that is still arriving counts as none.
         *
         * @param ctx     The frame.
         * @param unwraps The meshes left to unwrap (EditorCook::unwrapsLeft), counted with the light's steps.
         */
        void follow(const FrameContext& ctx, uint32_t unwraps);

        /**
         * @brief Count one frame's work.
         *
         * @param assets   Assets decoding, being made or going up to the GPU.
         * @param lighting Steps the renderer has begun and not finished.
         * @param seconds  Real seconds since the last count.
         */
        void update(uint32_t assets, uint32_t lighting, float seconds);

        /// The reported jobs, in Job order.
        const Work* begin() const { return m_said.data(); }
        const Work* end() const { return m_said.data() + m_count; }
        size_t      count() const { return m_count; }

    private:
        /// One kind of work while it goes on.
        struct Running {
            WorkTally tally;
            float     seconds = 0.0f;  ///< Since the job began.
        };

    private:
        std::array<Running, JOBS> m_jobs{};
        std::array<Work, JOBS>    m_said{};  ///< The first m_count entries are the reported jobs, in Job order.
        size_t                    m_count = 0;

        uint64_t m_countedAt = 0;  ///< The assets' revision when m_loading was counted.
        uint32_t m_loading   = 0;
};

/// The loading screen's words for @p job.
const char* jobWords(Activity::Job job);

} // namespace Vkm::Engine
