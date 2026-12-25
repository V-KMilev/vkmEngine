#pragma once

namespace Vkm::Engine {

/**
 * @brief Makes sure that a fault that happens in every frame is logged only once.
 *
 * Once it disappears and comes back, it is logged again.
 */
class FaultLatch {
    public:
        FaultLatch() = default;
        ~FaultLatch() = default;

        FaultLatch(const FaultLatch& other) = default;
        FaultLatch& operator=(const FaultLatch& other) = default;

        FaultLatch(FaultLatch && other) = default;
        FaultLatch& operator=(FaultLatch && other) = default;

        /**
         * @brief Note that the fault happened in this pass.
         *
         * @return True when the caller should log it: it did not happen in the last pass, nor before in this one.
         */
        bool report() {
            m_seen = true;
            if (m_named) return false;
            m_named = true;
            return true;
        }

        /**
         * @brief End the pass.
         *
         * Call it on every way out.
         */
        void endPass() {
            m_named = m_seen;
            m_seen  = false;
        }

    private:
        bool m_seen  = false;  ///< In this pass.
        bool m_named = false;  ///< Logged, and in every pass since.
};

} // namespace Vkm::Engine
