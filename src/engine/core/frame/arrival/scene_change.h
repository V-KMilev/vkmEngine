#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/frame/arrival/arrival.h"
#include "core/frame/arrival/arrival_stages.h"
#include "core/frame/arrival/work_tally.h"
#include "core/frame_job.h"
#include "core/member_job.h"

namespace Vkm::Engine {

class AssetSet;
class SceneLoad;
struct FrameContext;

/// Sent before SceneChange replaces the world, while it still stands.
struct WorldEnding {};

/**
 * @brief The world a session moves to next: the one load that takes it there, whoever asks, and the account of its arrival.
 *
 * Behind a loading screen a scene is read and built under the cover; with none it is built and swapped at once. A load that fails changes nothing, and its scene is not read again for the game of the world that stands.
 */
class SceneChange {
    public:
        static constexpr uint32_t COVERED_FRAMES = 2;  ///< Frames covered before a load holds one: one drawn, one more presented.

    public:
        SceneChange();
        ~SceneChange();

        SceneChange(const SceneChange& other) = delete;
        SceneChange& operator=(const SceneChange& other) = delete;

        SceneChange(SceneChange && other) = delete;
        SceneChange& operator=(SceneChange && other) = delete;

    public:
        /**
         * @brief Ask for @p scenePath in place of @p world; the last ask wins.
         *
         * Nothing where it is empty or has failed for that world's game, which the log says once.
         *
         * @param scenePath Scene file, relative to the project root.
         * @param world     Scene::epoch of the world asking; dropped once that world is gone.
         */
        void load(std::string scenePath, uint64_t world);

        /// How an open ended.
        enum class OpenEnd : uint8_t {
            Came,    ///< Its world is in place.
            Failed,  ///< Its scene did not load; the world that stood goes on.
            GivenUp  ///< Another ask won, or the world that asked is gone; asked again, it may come.
        };

        /// Who hears how an open ended, on the frame it does.
        using Opened = std::function<void(FrameContext& ctx, OpenEnd end)>;

        /**
         * @brief Ask for @p scenePath as a host: read whatever failed before, and a world that a restart handler puts back.
         *
         * @param scenePath Scene file, absolute or relative to the project root; an empty one fails.
         * @param world     Scene::epoch of the world asking; given up once that world is gone.
         * @param opened    Told once how it ended. What it asks in answer is the last ask.
         */
        void open(std::string scenePath, uint64_t world, Opened opened);

        /**
         * @brief Ask for the scene last loaded to start over; a load asked in the same frame wins.
         *
         * Nothing where its file has failed for that world's game.
         *
         * @param world Scene::epoch of the world asking.
         */
        void restart(uint64_t world);

        /**
         * @brief Hand a restart of any world but one a game's load brought to @p restart, which puts it back itself.
         *
         * @param restart Called at the frame's end; null has a restart load the file again.
         */
        void setRestartHandler(std::function<void()> restart);

        /**
         * @brief Retain @p assets in the graph through every world that comes.
         *
         * @param assets Outlives its use here; null retains none.
         */
        void retainAssets(const AssetSet* assets) { m_retained = assets; }

        /// Cover the world now standing until it is ready, as a world loaded is.
        void coverUntilReady();

        /// Ask for the session to end at the frame's end.
        void quit() { m_quitRequested = true; }

        /**
         * @brief Hand a game's quit to @p quit, which ends the session itself.
         *
         * @param quit Called at the frame's end; null has a quit end the run.
         */
        void setQuitHandler(std::function<void()> quit);

        /**
         * @brief Start the load asked for, swap its world in once it may, bring the world in place on, and note whether the player has seen it; once a frame, after the stages.
         *
         * @param ctx The session's frame.
         */
        void update(FrameContext& ctx);

        /// The arrival of the world asked for last, as the last update() left it; Ready where none is on its way in.
        const Arrival& arrival() const { return replacing() ? EXPECTED : m_arriving.arrival; }

        /// The stages of the world in place, for its renderer to bring on; null once it is ready, or while another is to replace it.
        ArrivalStages* arriving() { return m_arriving.arrival.waiting() && !replacing() ? &m_arriving.stages : nullptr; }

        /**
         * @brief Whether a world asked for is not yet in place.
         *
         * Until it is, the project and the game module must stay: a scene being built holds behaviors of it.
         */
        bool replacing() const { return m_loading || !m_request.path.empty(); }

        /// The scene file of the world on its way in, as asked for: the one asked, the one read, else the one in place; empty for a world built in code.
        const std::string& arrivingScene() const;

        /**
         * @brief Whether the splash or the loading screen hides the world this frame.
         *
         * The screens say it early in the frame, so a system before them reads the last frame's.
         *
         * @return True from the ask on where no loading screen draws.
         */
        bool covered() const { return m_splashShows || m_screenCovers.value_or(arrival().waiting()); }

        /**
         * @brief Simulation seconds since this end first saw the world in place: from the frame that neither the splash nor the loading screen covered, nor the host held (Clock::isWorldPlayed).
         *
         * It counts by this end's own clock (Clock::simTime), so it goes on evenly as the game joins a server or leaves one.
         *
         * @param ctx The frame, whose world and clock are read.
         * @return 0 before then. It stands while the clock does, and starts again with each world.
         */
        double playTime(const FrameContext& ctx) const;

        /**
         * @brief Say whether the splash shows this frame: SplashSystem's.
         *
         * @param shows True while an entry of it shows.
         */
        void setSplashShows(bool shows) { m_splashShows = shows; }

        /**
         * @brief Say whether the loading screen hides the whole frame: LoadingSystem's.
         *
         * @param covers True while it does (LoadingFrame::covers).
         */
        void setScreenCovers(bool covers) { m_screenCovers = covers; }

    private:
        static constexpr Arrival EXPECTED{Arrival::Stage::Expected, 0.0f, 0, 0};  ///< Published for a world asked for and not in place.

    private:
        /// What is asked for and not yet started, and the world that asked.
        struct Request {
            std::string path;
            bool        restart = false;
            uint64_t    world   = 0;
            Opened      opened;  ///< An open's; empty for a load or a restart.
        };

        /// An open that ended with no load of its own, and how.
        using Ended = std::pair<Opened, OpenEnd>;

        /// The load to start: the request's, or the server's word; an empty path for none.
        struct NextLoad {
            std::string path;
            Opened      opened;            ///< An open's; empty for another's.
            bool        followed = false;  ///< The server's word, which a client cannot stay behind.
        };

        /// The load reading off the frame, and who hears how it ends.
        struct Loading {
            std::unique_ptr<SceneLoad> load;
            std::string                path;              ///< As asked for.
            bool                       followed = false;  ///< The server's word, which a client cannot stay behind.
            Opened                     opened;            ///< An open's; empty for another's.
            uint32_t                   covered  = 0;      ///< Frames covered for it.
        };

        /// The account of the world in place; by default it waits on nothing.
        struct Arriving {
            Arrival       arrival;
            ArrivalStages stages;   ///< What the world is waited for.
            WorkTally     terrain;  ///< What its terrains owe.
            WorkTally     count;    ///< What the stages of arrival's one have left.
            WorkTally     part;     ///< What the open one of them has left.

            size_t                  counted = 0;     ///< The stage that part is of.
            float                   passed  = 0.0f;  ///< The stages passed, with the share done of the open one. It never goes back.
            std::optional<uint64_t> world;           ///< Scene::epoch of the world whose stages these are; none until it is known.
            std::string             scene;           ///< The file it was loaded from, as asked for; empty for a world built in code.

            /**
             * @brief The world now standing, covered.
             *
             * @p epoch is its Scene::epoch; none where the next update() finds it.
             */
            static Arriving inPlace(std::optional<uint64_t> epoch);
        };

        /// When the player first saw the world in place.
        struct Sight {
            uint64_t world = 0;      ///< Its Scene::epoch.
            double   from  = 0.0;    ///< The Clock::simTime that playTime() counts from: that of the last frame in which it was not seen.
            bool     seen  = false;  ///< Whether it has been; until then `from` follows the clock.
        };

        /// The scenes a world's game asked for that did not load.
        struct Failed {
            uint64_t                           world = 0;  ///< Its Scene::epoch.
            std::vector<std::filesystem::path> scenes;     ///< Their files, absolute, compared as paths, so either separator spells one.
        };

        /// Whether @p scenePath has failed for @p world's game.
        bool hasFailed(const std::string& scenePath, uint64_t world) const;

        /// Note that @p scenePath failed for @p world's game.
        void noteFailed(const std::string& scenePath, uint64_t world);

        /// Start the load asked for, swap its world in once it may, and bring the world in place on.
        void change(FrameContext& ctx);

        /// Note whether the player has seen the world in place yet, after any move to a new one.
        void watchSeen(const FrameContext& ctx);

        /// The request @p world makes: the one pending if it is that world's, else a new one, the other's given up.
        Request& requestFrom(uint64_t world);

        /// Set @p opened aside, to be told @p end at the next update().
        void putAside(Opened&& opened, OpenEnd end);

        /// The request, or the server's word, as the load to start, the request left empty.
        NextLoad nextLoad(FrameContext& ctx);

        /// Start @p next's load, or let the load in flight serve it if it reads the same file; an open it replaces is told.
        void startLoad(FrameContext& ctx, NextLoad next);

        /**
         * @brief Wait for the cover and the load's read, then build its scene by the frame's share.
         *
         * @param ctx The frame, whose loading screen and work are read.
         * @return Whether it is for finish() to end.
         */
        bool bringLoad(FrameContext& ctx);

        /**
         * @brief Swap the load in, tell the net, and tell an open how it ended.
         *
         * False where it failed, and the world that stands goes on.
         */
        bool finish(FrameContext& ctx);

        /**
         * @brief Bring the world in place on through the stages before ArrivalStages::Stage::Uploads, and the rest where no renderer draws behind a screen.
         *
         * In tests and development builds a miscounted stage stops the program (ArrivalStages::miscounted).
         *
         * @param ctx The frame, whose clock, assets and terrains are read.
         */
        void advance(FrameContext& ctx);

        /// Publish how far the stages have come.
        void publish();

        /// The build job's next piece: a step of the load's scene, while one is left.
        std::optional<FrameJob::Piece> nextStep();

        /// Build a step of the load's scene.
        uint64_t buildStep(uint64_t most);

    private:
        Request                m_request;
        std::optional<Loading> m_loading;                  ///< Reading off the frame; none while nothing is.
        std::vector<Ended>     m_ended;                    ///< Opens told at the next update().
        Failed                 m_failed;
        std::string            m_loadedScene;              ///< The file the last load loaded.
        uint64_t               m_gamesWorld    = 0;        ///< Scene::epoch of the last world that came by no host's open.
        std::function<void()>  m_restartHandler;
        std::function<void()>  m_quitHandler;
        bool                   m_quitRequested = false;
        const AssetSet*        m_retained      = nullptr;
        Arriving               m_arriving;                 ///< The world in place, until it is ready.
        bool                   m_splashShows   = false;
        std::optional<bool>    m_screenCovers;             ///< None where no loading screen draws.
        Sight                  m_sight;

        MemberJob<SceneChange> m_build{*this, &SceneChange::nextStep, &SceneChange::buildStep};
        FrameLane              m_lane;  ///< Its one job, m_build.
};

} // namespace Vkm::Engine
