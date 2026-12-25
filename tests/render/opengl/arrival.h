#pragma once

#include <cstdint>
#include <cstdio>
#include <functional>

#include <glm/glm.hpp>

#include "vkm_opengl/core/gl.h"

#include "core/clock.h"
#include "core/frame/arrival/arrival_stages.h"
#include "core/frame/arrival/render_readiness.h"
#include "core/frame/arrival/scene_change.h"
#include "ecs/scene.h"
#include "offline/gl_capture_settle.h"
#include "system/loading/loading_system.h"

#include "harness/check.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

namespace Vkm::Test {

/// Whether the world arriving behind @p screen's loading screen is at @p stage or past it; true when none is arriving.
inline bool reached(Screen& screen, Engine::ArrivalStages::Stage stage) {
    const Engine::ArrivalStages* arriving = screen.game().engine().sceneChange().arriving();
    return !arriving || arriving->stage() >= stage;
}

/**
 * @brief A world under way, then another in its place behind the loading screen.
 */
struct Arriving {
    static constexpr int MOST = 3000;  ///< The most frames each world may take to be ready; it only stops a hang.

    Screen        screen;
    Engine::Scene asMade;  ///< The first world, before a frame of it ran.

    bool covered() { return screen.game().engine().sceneChange().covered(); }

    uint32_t owed() const {
        const Engine::RenderReadiness now = screen.readiness();
        return now.total - now.done;
    }

    /// Put @p next in the world's place, behind the screen.
    void start(const std::function<void()>& next) {
        screen.scene().clear();
        screen.game().engine().sceneChange().coverUntilReady();
        next();
    }

    /**
     * @brief The first world again behind the screen, as a level started over, then @p change.
     *
     * Its fixed world is the one baked, so its bakes are kept.
     */
    void startOver(const std::function<void()>& change) {
        screen.scene().copyFrom(asMade);
        screen.game().engine().sceneChange().coverUntilReady();
        change();
    }

    /**
     * @brief Play @p first; once it has played UNDER_WAY frames and is ready, @p arrive puts another in its place.
     *
     * Then @p each runs after every frame, numbered from 1, until it returns true.
     */
    void run(
        const std::function<void()>& first,
        const std::function<void()>& arrive,
        const std::function<bool(int after)>& each,
        int steps
    ) {
        screen.game().engine().addSystem<Engine::LoadingSystem>(Engine::SystemStage::Simulation);
        first();
        asMade.copyFrom(screen.scene());
        int arrived = 0;  // The frame the second arrived after; 0 before.
        screen.play(UNDER_WAY + 2 * MOST, [&](int frame) {
            if (arrived == 0) {
                if (frame < UNDER_WAY || !screen.readiness().ready()) return;
                arrived = frame;
                arrive();
                return;
            }
            if (each(frame - arrived)) screen.finish();
        }, steps);
    }

    /// run(), @p next arriving.
    void play(
        const std::function<void()>& first,
        const std::function<void()>& next,
        const std::function<bool(int after)>& each,
        int steps = 16
    ) {
        run(first, [&] { start(next); }, each, steps);
    }

    /// run(), the first world starting over with @p change.
    void playOver(
        const std::function<void()>& first,
        const std::function<void()>& change,
        const std::function<bool(int after)>& each,
        int steps = 16
    ) {
        run(first, [&] { startOver(change); }, each, steps);
    }
};

/**
 * @brief plainRoom() into @p room, with a lamp of @p color by the wall behind the eye, so the chrome ball shows it only through the probe.
 *
 * With @p another, one fixed block more makes it another world to bake.
 *
 * @return The lamp.
 */
inline Engine::EntityId litRoom(Screen& screen, Room& room, const glm::vec3& color, bool another) {
    Engine::Scene& scene = screen.scene();
    room = plainRoom(screen);
    const Engine::EntityId lamp = addLamp(scene, {2.6f, 1.6f, 3.9f}, color, 30.0f, 6.0f);
    if (!another) return lamp;
    const Shapes shapes(screen.resources());
    const Engine::MaterialHandle look = material(screen.resources(), "test:new", glm::vec3(0.7f));
    scene.get<Engine::Mesh>(place(scene, shapes.cube, look, {2.0f, 0.4f, -2.5f})).movable = false;
    return lamp;
}

/**
 * @brief Two frames of an arrived world: once the loading screen has faded, and once a capture's rest is over and nothing is owed.
 */
struct FromTheLift {
    int     lifted = 0;    ///< The frame the screen lifted in, from the arrival; 0 while it has not.
    double  since  = 0.0;  ///< Seconds played since the lift.
    Picture first;
    Picture later;

    /**
     * @brief Take either frame as it comes, @p after frames into @p arrival.
     *
     * @return Whether both are taken.
     */
    bool look(Arriving& arrival, int after) {
        Screen& screen = arrival.screen;
        if (lifted == 0 && !arrival.covered()) lifted = after;
        // A frame's light is measured on the GPU and read back when it answers; finishing here makes the next frame read it however busy the machine is.
        if (lifted != 0) glFinish();
        if (lifted == 0 || after == lifted) return false;
        since += screen.game().clock().deltaTime();
        if (first.rgb.empty()) {
            if (since >= Engine::LoadingSystem::FADE_SECONDS) first = screen.picture();
            return false;
        }
        if (since < Engine::CAPTURE_REST || !screen.readiness().ready()) return false;
        later = screen.picture();
        return true;
    }

    /// Check that the two are one picture, @p room's chrome ball too.
    void check(Engine::Scene& scene, const Room& room) const {
        REQUIRE(lifted > 0);
        REQUIRE(!later.rgb.empty());
        const Rect ball = Rect::around(pixelOf(scene, room.eye, {1.0f, 0.6f, -1.0f}), 10);
        std::printf(
            "  lifted %d frames on: %.4f of the frame moves after, %.3f levels on average, %.3f on the "
            "ball\n",
            lifted,
            differing(first, later),
            meanApart(first, later),
            meanApart(first, later, ball)
        );
        CHECK(differing(first, later) < 0.002f);
        CHECK(meanApart(first, later) < 0.2f);
        CHECK(meanApart(first, later, ball) < 0.5f);
    }
};

} // namespace Vkm::Test
