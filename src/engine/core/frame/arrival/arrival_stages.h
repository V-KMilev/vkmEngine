#pragma once

#include <chrono>
#include <cstdint>

namespace Vkm::Engine {

/**
 * @brief How far a world has come up behind the loading screen, and the one place that says what the screen waits for.
 *
 * The stages open in a fixed order, each as the one before closes. As a stage opens it takes what the world holds then as its due, and it closes when that is done; what the world asks later is play's. So every stage ends, even in a world that changes every frame. The log says each stage as it opens and closes.
 */
class ArrivalStages {
    public:
        /// The stages in their order, and what each waits for.
        enum class Stage : uint8_t {
            Programs,  ///< The renderer's programs are compiled.
            Begun,     ///< A frame of the world has run, with a tick unless its time stands, and its behaviors could start (Clock::isWorldWaiting). In a server's world, its first snapshot has been shown too (NetSession::awaitsSnapshot).
            Loads,     ///< The meshes and textures that were loading have landed or failed.
            Terrain,   ///< As much is made for its terrains as they owed (TerrainFrame::owed).
            Uploads,   ///< The assets that waited to go up are on the GPU.
            Sky,       ///< The sky it showed lights it.
            StandIns,  ///< The renderer's programs are drawn once, under the settings it had.
            Gathered,  ///< A frame has gathered what the world draws (RenderReadiness::readsWorld).
            Objects,   ///< The objects it had are on the GPU, with their places in the lightmaps.
            Warming,   ///< Each material and mesh they are drawn with is drawn once.
            Captures,  ///< Its irradiance volume, its probes and its lightmaps are baked once, as it stood.
            Over,      ///< Nothing is waited for.
        };

    public:
        ArrivalStages()  = default;
        ~ArrivalStages() = default;

        ArrivalStages(const ArrivalStages& other) = default;
        ArrivalStages& operator=(const ArrivalStages& other) = default;

        ArrivalStages(ArrivalStages && other) = default;
        ArrivalStages& operator=(ArrivalStages && other) = default;

    public:
        /**
         * @brief Close each stage that is done and open the next, from the open one to the last before @p end.
         *
         * @tparam Open Takes a Stage, takes what the world holds now as its due, and answers its mark. Called once a stage.
         * @tparam Left Takes a Stage and its mark, and answers how much of that due is left in the stage's own units; 0 once done.
         * @param first The first stage the caller reads; nothing happens while an earlier one is open.
         * @param end   The stage after the last one the caller reads.
         * @param open  See Open.
         * @param left  See Left.
         */
        template <typename Open, typename Left>
        void advance(Stage first, Stage end, const Open& open, const Left& left) {
            while (m_stage >= first && m_stage < end) {
                const bool opens = !m_open;
                if (opens) m_mark = open(m_stage);
                m_open = true;
                m_left = left(m_stage, m_mark);
                if (opens) sayOpened();
                if (m_left > 0) return;
                sayClosed();
                m_stage = static_cast<Stage>(static_cast<uint8_t>(m_stage) + 1);
                m_open  = false;
            }
        }

        /// End them all, done or not: for a world no renderer brings up, or one shown as it is.
        void finish() {
            m_stage = Stage::Over;
            m_left  = 0;
        }

        /// The stage that is open, or the next to open.
        Stage stage() const { return m_stage; }

        /// How much of that stage's due was left when advance() last asked.
        uint32_t left() const { return m_left; }

        bool isOver() const { return m_stage == Stage::Over; }

        /**
         * @brief Whether the open stage owes what it owed at the last call, with all it waits on at rest since and a tick between, or its time standing.
         *
         * Nothing can close it then.
         *
         * @param rests  Whether nothing a stage waits on is under way or owed: no load, no piece of the frame's work, nothing of the renderer's (RenderReadiness::rests) or of a terrain, no snapshot.
         * @param tick   The world's tick (Clock::tick()).
         * @param stands Whether the world's time stands, so that no tick comes.
         * @return True where it owes the same at rest a second time.
         */
        bool miscounted(bool rests, uint64_t tick, bool stands);

        /// The name of @p stage, as the log says it.
        static const char* nameOf(Stage stage);

    private:
        /// Say in the log that the open stage opened, and what it owes.
        void sayOpened();

        /// Say that it closed, and how long it was open.
        void sayClosed();

    private:
        Stage    m_stage = Stage::Programs;
        bool     m_open  = false;  ///< Whether m_stage has taken its due.
        uint64_t m_mark  = 0;      ///< What open() answered for m_stage.
        uint32_t m_left  = 0;

        std::chrono::steady_clock::time_point m_opened;  ///< When m_stage opened.

        bool     m_rested      = false;  ///< Whether the last call to miscounted() found it at rest.
        uint64_t m_restedOwing = 0;      ///< The stage and what it owed then.
        uint64_t m_restedTick  = 0;      ///< The world's tick then.
};

} // namespace Vkm::Engine
