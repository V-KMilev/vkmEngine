#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "system/script/behavior_api.h"

#include "town.h"

namespace Town {

namespace Engine = Vkm::Engine;

/// A level's or a whole run's time, medal and lanterns.
struct Result {
    std::string        title;                   ///< The level's; empty for a whole run
    float              seconds  = 0.0f;
    Medal              medal    = Medal::None;
    int                lanterns = 0;
    int                of       = 0;
    std::vector<float> splits;
};

/// The player's progress file: each level's best by its title, and the town's.
struct Progress {
    std::map<std::string, Result> levels;
    Result                        town;
};

/**
 * @brief A level's round: its lamps and lanterns, the run's clock, splits and medals, and the bests kept in the player's progress file.
 *
 * A run is the whole town, level after level, or one level alone. It starts in the game's first level, or from play(), and is carried from level to level. Every lamp lit, the level keeps its bests and sends LevelLit, and the round opens the gate under it, playing its animations and sounds; in a run of the town the gate's trigger loads the level after this one in the menus' `levels`. The run ends in its last level.
 */
class Round : public Engine::Behavior<Round> {
    public:
        void onStart() override;
        void onUpdate(float dt) override;
        void onTriggerEnter(Engine::EntityId other) override;

        /// This level's lamps lit.
        int lit() const { return m_lit; }

        /// This level's lamps, braziers aside.
        int lamps() const { return m_lamps; }

        /// This level's lanterns lit.
        int lanternsLit() const { return m_lanternsLit; }

        /// This level's lanterns.
        int lanterns() const { return m_lanterns; }

        /// Seconds the run has taken so far, from its first level.
        float seconds() const { return m_seconds; }

        /**
         * @brief This level's time at its last lamp lit, less its best's at as many lamps: below 0 ahead of it.
         *
         * @return None before a lamp, or with no best.
         */
        std::optional<float> split() const;

        /**
         * @brief A best as it stood when this level began, so a new one can say by how much it beats it.
         *
         * @param level The title of the level whose best it is; empty for the run under way's, the town's or this level's alone.
         */
        Result best(std::string_view level = {}) const;

        /// This run's levels, each once its every lamp is lit.
        const std::vector<Result>& levels() const { return m_levels; }

        /// The whole run: its time, its lowest medal and every lantern.
        Result total() const;

        /// Whether every lamp of this level is lit and that ends the run: a level alone, or the town's last.
        bool ended() const { return m_done && (m_alone || m_next.empty()); }

        /// Whether this level plays alone, not as part of the town.
        bool alone() const { return m_alone; }

        /// Whether no run is under way: the game opened on this level, or a menu came back to it, and nothing was played from it yet.
        bool fresh() const { return m_fresh; }

        /**
         * @brief Play the level of @p scene alone, or the town from it.
         *
         * @param scene Empty for this level, from where it stands under a menu.
         */
        void play(const std::string& scene, bool alone);

        /// Play this level again, with the run as it was carried in.
        void restart();

        /// Play the run again from its start: this level alone, or the town from the game's first level.
        void again();

    public:
        std::string title;
        float       gold   = 60.0f;
        float       silver = 80.0f;
        float       bronze = 110.0f;

    private:
        int                 m_lamps       = 0;
        int                 m_lit         = 0;
        int                 m_lanterns    = 0;
        int                 m_lanternsLit = 0;
        bool                m_fresh       = true;   ///< No run under way
        bool                m_alone       = false;
        bool                m_done        = false;  ///< Every lamp lit
        float               m_seconds     = 0.0f;
        float               m_start       = 0.0f;   ///< The run's time as this level began
        std::string         m_next;                 ///< The next level's scene in a run of the town; none after the last
        std::vector<Result> m_levels;               ///< The run's levels done
        std::vector<float>  m_splits;               ///< This level's time at each lamp lit
        Progress            m_progress;             ///< As this level began
};

} // namespace Town

VKM_REFLECT_BEGIN(::Town::Result)
    VKM_F(seconds, "The time; 0 for none yet")
    VKM_F(medal, "The medal it won")
    VKM_F(lanterns, "The lanterns lit")
    VKM_F(of, "The lanterns there are")
    VKM_F(splits, "The level's time at each lamp, kept with its best")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Town::Progress)
    VKM_F(levels, "Each level's best, by its title")
    VKM_F(town, "The best run of the whole town")
VKM_REFLECT_END()

VKM_BEHAVIOR(::Town::Round)
    VKM_F(title, "The level's name, which its bests are kept under, as the menus' `levels` lists it")
    VKM_F(gold, 0.0f, 600.0f, "The most seconds the level may take for gold")
    VKM_F(silver, 0.0f, 600.0f, "For silver")
    VKM_F(bronze, 0.0f, 600.0f, "For bronze")
VKM_REFLECT_END()
