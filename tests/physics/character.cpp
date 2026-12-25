// A capsule that walks, climbs steps, jumps, rides what it stands on, and says what that is.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <utility>
#include <vector>

#include "vkm_physics/tolerance.h"
#include "vkm_platform/input/key.h"

#include "core/clock.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/script/script_component.h"
#include "ecs/scene.h"
#include "ecs/settings/physics_settings.h"
#include "system/physics/physics_events.h"
#include "system/physics/teleport.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/lockstep.h"
#include "harness/match.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace Physics = Vkm::Physics;

namespace {

EntityId addCharacter(Scene& scene, const glm::vec3& feet, float radius = 0.3f) {
    const EntityId id = addBody(
        scene,
        feet + glm::vec3(0.0f, 3.0f * radius, 0.0f),
        capsule(radius, 2.0f * radius)
    );
    bodyOf(scene, id).mass = 70.0f;
    scene.add(id, CharacterController{});
    return id;
}

CharacterController& controllerOf(Scene& scene, EntityId id) { return scene.get<CharacterController>(id); }
float feetOf(Scene& scene, EntityId id) {
    const ColliderPart& part = scene.get<Collider>(id).parts[0];
    return positionOf(scene, id).y + part.center.y - part.halfHeight - part.radius;
}

// The landings that @p game hears from now on.
const std::vector<LandingEvent>& landingsIn(Game& game) {
    const auto heard = std::make_shared<std::vector<LandingEvent>>();
    game.events().subscribe<LandingEvent>([heard](const LandingEvent& landing) {
        heard->push_back(landing);
    });
    return *heard;
}

struct Longest {
    int now  = 0;
    int most = 0;
    void tick(bool ticked) {
        now  = ticked ? now + 1 : 0;
        most = std::max(most, now);
    }
};

} // namespace

TEST("a character with a body as it comes is heard by a trigger as long as it stands in it, and nothing topples it") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const EntityId crate = addCrate(scene, {5.0f, 0.5f, 0.0f});
    const EntityId still = addCharacter(scene, {0.0f, 0.0f, 0.0f});
    const EntityId fire  = addBody(scene, {0.0f, 0.5f, 0.0f}, box(glm::vec3(0.5f)), Physics::Motion::Static);
    scene.get<Collider>(fire).isTrigger = true;
    int heard = 0;
    game.events().subscribe<TriggerEvent>([&](const TriggerEvent& event) {
        heard += event.other == still && event.phase == ContactPhase::Stayed;
    });

    const EntityId ram = addBody(scene, {-3.0f, 1.6f, 0.0f}, box(glm::vec3(0.1f)));
    bodyOf(scene, ram).gravityScale = 0.0f;
    bool crateSlept = false;
    game.run(150, [&](int frame) {
        if (frame == 120) heard = 0;
        if (frame == 129) crateSlept = bodyOf(scene, crate).sleeping;
        if (frame == 130) {
            CHECK(heard == 10);
            bodyOf(scene, ram).linearVelocity = {20.0f, 0.0f, 0.0f};
        }
    });

    CHECK(crateSlept);
    CHECK(!bodyOf(scene, still).sleeping);
    CHECK(positionOf(scene, still).x > 0.0f);
    CHECK(scene.get<Transform>(still).rotation == glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
}

TEST("a character without an enabled capsule Collider is named in the log, once while that lasts") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const EntityId guard = addBody(scene, {0.0f, 0.5f, 0.0f}, box(glm::vec3(0.5f)));
    scene.add(guard, makeName("Guard"));
    scene.add(guard, CharacterController{});
    game.run(3);
    CHECK(countInLog("'Guard'") == 1);
    CHECK(countInLog("no enabled capsule Collider") == 1);
}

TEST("a character walks at the speed asked, stays grounded and slides along a wall") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    addBody(
        scene,
        {6.0f, 1.0f, 0.0f},
        box({0.25f, 1.0f, 6.0f}),
        Physics::Motion::Static,
        glm::angleAxis(glm::radians(30.0f), glm::vec3(0.0f, 1.0f, 0.0f))
    );
    const EntityId walker = addCharacter(scene, {0.0f, 0.0f, 0.0f});
    controllerOf(scene, walker).moveInput = {3.0f, 0.0f, 0.0f};

    bool alwaysGrounded = true;
    float speedAt1s     = 0.0f;
    game.run(240, [&](int frame) {
        if (frame > 10) alwaysGrounded = alwaysGrounded && controllerOf(scene, walker).grounded;
        if (frame == 60) speedAt1s = controllerOf(scene, walker).measuredSpeed;
    });

    CHECK(alwaysGrounded);
    CHECK_NEAR(speedAt1s, 3.0f, 0.05f);
    CHECK_NEAR(feetOf(scene, walker), 0.0f, 0.02f);
    const glm::vec3 across = glm::angleAxis(
        glm::radians(30.0f),
        glm::vec3(0.0f, 1.0f, 0.0f)
    ) * glm::vec3(1.0f, 0.0f, 0.0f);
    CHECK(glm::dot(positionOf(scene, walker) - glm::vec3(6.0f, 0.9f, 0.0f), across) < -0.5f);
    CHECK(std::fabs(positionOf(scene, walker).z) > 1.0f);
}

TEST("a character climbs a slope just within its limit, and not one just past it") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    // A ramp 10 m long that rises from the floor at x = 1.
    auto ramp = [&](float z, float degrees) {
        const float a = glm::radians(degrees);
        const glm::quat tip = glm::angleAxis(a, glm::vec3(0.0f, 0.0f, 1.0f));
        const glm::vec3 middle(1.0f + 5.0f * std::cos(a), 5.0f * std::sin(a), z);
        addBody(
            scene,
            middle + tip * glm::vec3(0.0f, -0.25f, 0.0f),
            box({5.0f, 0.25f, 1.5f}),
            Physics::Motion::Static,
            tip
        );
    };
    // Two degrees either side of maxSlopeAngle.
    const float limit = CharacterController{}.maxSlopeAngle;
    ramp(-3.0f, limit - 2.0f);
    ramp(3.0f, limit + 2.0f);
    const EntityId gentle = addCharacter(scene, {0.0f, 0.0f, -3.0f});
    const EntityId steep  = addCharacter(scene, {0.0f, 0.0f, 3.0f});
    controllerOf(scene, gentle).moveInput = {2.0f, 0.0f, 0.0f};
    controllerOf(scene, steep).moveInput  = {2.0f, 0.0f, 0.0f};

    float steepHighest = 0.0f;
    game.run(180, [&](int) { steepHighest = std::max(steepHighest, feetOf(scene, steep)); });

    // Two seconds and more on the ramp at 2 m/s climb well over 1.5 m.
    CHECK(feetOf(scene, gentle) > 1.5f);
    CHECK(controllerOf(scene, gentle).grounded);
    // It neither walks up nor mounts it as a step.
    CHECK(steepHighest < controllerOf(scene, steep).stepHeight);
    CHECK_NEAR(feetOf(scene, steep), 0.0f, 0.03f);
    CHECK(positionOf(scene, steep).x < 1.5f);
}

TEST("a character jumps when asked from the ground, and not in the air") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const EntityId jumper = addCharacter(scene, {0.0f, 0.0f, 0.0f});

    float peak       = 0.0f;
    float secondPeak = 0.0f;
    bool jumpingSeen = false;
    game.run(150, [&](int frame) {
        CharacterController& c = controllerOf(scene, jumper);
        if (frame == 20 || frame == 30) c.jumpRequested = true;  // The second request comes in mid-air.
        jumpingSeen = jumpingSeen || c.jumping;
        if (frame < 100) peak = std::max(peak, feetOf(scene, jumper));
        else secondPeak = std::max(secondPeak, feetOf(scene, jumper));
    });

    // v^2 / 2g at 5 m/s.
    CHECK_NEAR(peak, 1.27f, 0.1f);
    CHECK(jumpingSeen);
    CHECK(secondPeak < 0.05f);
    CHECK(controllerOf(scene, jumper).grounded);
}

TEST("a character knocked off its ground faster than a contact bounces is thrown, and one knocked slower stays on it, standing or at a run") {
    // A run faster than the knock: only what the walk runs into turns it upward, so on the flat the run counts for nothing.
    for (const float run : {0.0f, 6.0f}) {
        for (const bool thrown : {false, true}) {
            Game game;
            Scene& scene = game.scene();
            addFloor(scene);
            const EntityId knocked = addCharacter(scene, {0.0f, 0.0f, 0.0f});
            controllerOf(scene, knocked).moveInput = {run, 0.0f, 0.0f};

            const float speed = (thrown ? 1.25f : 0.8f) * Physics::RESTITUTION_THRESHOLD;
            bool left = false;
            float peak = 0.0f;
            game.run(90, [&](int frame) {
                if (frame == 30) bodyOf(scene, knocked).linearVelocity.y = speed;
                if (frame <= 30) return;
                left = left || !controllerOf(scene, knocked).grounded;
                peak = std::max(peak, feetOf(scene, knocked));
            });

            CHECK(left == thrown);
            CHECK(controllerOf(scene, knocked).grounded);
            // A character that is kept rises only in the one tick before its controller takes the knock back.
            if (!thrown) CHECK(peak <= speed / 60.0f);
            else CHECK_NEAR(peak, speed * speed / (2.0f * 9.81f), 0.01f);
        }
    }
}

TEST("a character thrown as it meets a step goes up with the throw, and one lifted as fast as it climbs climbs on") {
    // Twice the whole speed that its climb gives it, which a riser's edge may turn upward, and the climb's own rise.
    for (const bool thrown : {true, false}) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        const float rise = 0.2f, front = 1.0f, walk = 3.0f;
        addBody(scene, {front + 5.0f, rise / 2.0f, 0.0f}, box({5.0f, rise / 2.0f, 1.5f}), Physics::Motion::Static);
        const EntityId walker  = addCharacter(scene, {0.0f, 0.0f, 0.0f});
        CharacterController& c = controllerOf(scene, walker);
        c.moveInput = {walk, 0.0f, 0.0f};
        const float climb = c.stepHeight / c.stepClimbTime;
        const float lift  = thrown ? 2.0f * std::hypot(walk, climb) : climb;

        bool  lifted = false;
        float peak   = 0.0f;
        game.run(180, [&](int) {
            if (c.stepping && !lifted) {
                bodyOf(scene, walker).linearVelocity.y = lift;
                lifted = true;
            }
            peak = std::max(peak, feetOf(scene, walker));
        });

        REQUIRE(lifted);
        if (thrown) {
            CHECK_NEAR(peak, lift * lift / (2.0f * 9.81f), 0.05f);
        } else {
            CHECK_NEAR(peak, rise, 0.03f);
            CHECK(positionOf(scene, walker).x > front + 1.0f);
        }
        CHECK_NEAR(feetOf(scene, walker), rise, 0.03f);
    }
}

TEST("a character keeps its feet on ground that sinks under it by up to its step height, and falls to what sank further") {
    for (const float share : {0.8f, 1.2f}) {
        Game game;
        Scene& scene = game.scene();
        const EntityId floor = addFloor(scene);
        const EntityId still = addCharacter(scene, {0.0f, 0.0f, 0.0f});
        const float sunk = share * controllerOf(scene, still).stepHeight;

        bool left = false;
        game.run(90, [&](int frame) {
            if (frame == 30) scene.get<Transform>(floor).position.y -= sunk;
            if (frame > 30) left = left || !controllerOf(scene, still).grounded;
        });

        CHECK(left == (share > 1.0f));
        CHECK_NEAR(feetOf(scene, still), -sunk, 0.01f);
    }
}

TEST("a character mounts a curb just under or at its step height and stops at one just over, narrow or wide") {
    for (const float radius : {0.2f, 2.0f}) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        // Over the capsule's round end, so that a curb's edge meets its straight side as a wall.
        const float stepHeight = 2.0f * radius;
        const float front      = 2.0f * radius + 1.0f;
        std::vector<EntityId> walkers;
        for (const float share : {0.95f, 1.0f, 1.05f}) {
            const float z = (static_cast<float>(walkers.size()) - 1.0f) * (3.0f * radius + 3.0f);
            const glm::vec3 half(5.0f, share * stepHeight / 2.0f, 1.5f * radius + 0.5f);
            addBody(scene, {front + half.x, half.y, z}, box(half), Physics::Motion::Static);
            const EntityId walker = addCharacter(scene, {0.0f, 0.0f, z}, radius);
            controllerOf(scene, walker).stepHeight = stepHeight;
            controllerOf(scene, walker).moveInput  = {3.0f, 0.0f, 0.0f};
            walkers.push_back(walker);
        }

        game.run(150);

        for (size_t i = 0; i < 2; ++i) {
            CHECK_NEAR(feetOf(scene, walkers[i]), (i == 0 ? 0.95f : 1.0f) * stepHeight, 0.03f);
            CHECK(positionOf(scene, walkers[i]).x > front);
        }
        CHECK_NEAR(feetOf(scene, walkers[2]), 0.0f, 0.03f);
        CHECK(positionOf(scene, walkers[2]).x < front);
    }
}

TEST("a character mounts a curb within its step height walking into it square or aslant, along a wall beside it or from rest against it, and not one it walks away from") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    // One curb along z, its face at x = front, and a wall at each of its ends.
    const float rise  = 0.9f * CharacterController{}.stepHeight;
    const float front = 1.0f;
    const float end   = 15.0f;
    addBody(scene, {front + 5.0f, rise / 2.0f, 0.0f}, box({5.0f, rise / 2.0f, end}), Physics::Motion::Static);
    for (const float side : {-1.0f, 1.0f}) {
        addBody(scene, {front, 1.0f, side * (end + 0.5f)}, box({10.0f, 1.0f, 0.5f}), Physics::Motion::Static);
    }
    std::vector<EntityId> walkers;
    const auto walk = [&](const glm::vec3& feet, const glm::vec3& input) {
        walkers.push_back(addCharacter(scene, feet));
        controllerOf(scene, walkers.back()).moveInput = input;
    };
    for (const float degrees : {0.0f, 45.0f, 70.0f}) {
        const float a = glm::radians(degrees);
        walk({0.0f, 0.0f, 6.0f * static_cast<float>(walkers.size()) - 12.0f}, 2.0f * glm::vec3(std::cos(a), 0.0f, std::sin(a)));
    }
    // Touching a wall: straight along one, and pressing into the other.
    walk({0.0f, 0.0f, end - 0.3f}, {2.0f, 0.0f, 0.0f});
    walk({0.0f, 0.0f, 0.3f - end}, {2.0f, 0.0f, -0.3f});
    // Resting against the curb, and walking away from it.
    const EntityId leaving = addCharacter(scene, {front - 0.3f + Physics::MAX_SINK / 2.0f, 0.0f, 10.0f});
    controllerOf(scene, leaving).moveInput = {-2.0f, 0.0f, 0.0f};
    // Resting against it, then asked into it at a walk and at a run.
    const size_t resting = walkers.size();
    for (const float z : {-9.0f, 7.0f}) walkers.push_back(addCharacter(scene, {front - 0.3f + Physics::MAX_SINK / 2.0f, 0.0f, z}));

    float highest = 0.0f;
    int off = 0;
    game.run(150, [&](int frame) {
        highest = std::max(highest, feetOf(scene, leaving));
        for (size_t i = resting; i < walkers.size(); ++i) {
            CharacterController& c = controllerOf(scene, walkers[i]);
            if (frame == 30) c.moveInput = {i == resting ? 1.0f : 4.0f, 0.0f, 0.0f};
            off += frame > 30 && !c.grounded;
        }
    });

    for (const EntityId walker : walkers) {
        CHECK_NEAR(feetOf(scene, walker), rise, 0.03f);
        CHECK(positionOf(scene, walker).x > front);
    }
    CHECK(highest < 0.03f);
    CHECK(off == 0);
}

TEST("a character that runs onto a low curb stays on the ground, as the edge that turns its run upward throws nothing") {
    // A step, and an edge low enough that the foot walks over it.
    for (const float share : {0.3f, 0.2f}) {
        const float rise = share * CharacterController{}.stepHeight;
        for (const float run : {4.0f, 9.0f}) {
            // Where along a tick's run the edge is met.
            for (const float place : {0.0f, 0.25f, 0.5f, 0.75f}) {
                Game game;
                Scene& scene = game.scene();
                addFloor(scene);
                addBody(scene, {6.0f, rise / 2.0f, 0.0f}, box({5.0f, rise / 2.0f, 2.0f}), Physics::Motion::Static);
                const EntityId walker = addCharacter(scene, {-1.0f - place * run * game.clock().fixedStep(), 0.0f, 0.0f});
                controllerOf(scene, walker).moveInput = {run, 0.0f, 0.0f};

                bool grounded = false, off = false;
                game.run(60, [&](int) {
                    const CharacterController& cc = controllerOf(scene, walker);
                    off      = off || (grounded && !cc.grounded);
                    grounded = grounded || cc.grounded;
                });

                CHECK(!off);
                CHECK_NEAR(feetOf(scene, walker), rise, 0.03f);
            }
        }
    }
}

TEST("a character that runs over low edges, up and down, stays on the ground and loses no more way than the tick that met each, whatever its gravity") {
    const float run = 5.5f;
    for (const float gravityScale : {1.0f, 2.0f}) {
        for (const float rise : {0.02f, 0.05f, 0.08f, 0.11f, 0.125f}) {
            // Where along a tick's run the first edge is met.
            for (const float place : {0.0f, 0.25f, 0.5f, 0.75f}) {
                Game game;
                Scene& scene     = game.scene();
                const float tick = game.clock().fixedStep();
                addFloor(scene);
                for (const float x : {1.0f, 3.0f}) addBody(scene, {x, rise / 2.0f, 0.0f}, box({0.5f, rise / 2.0f, 2.0f}), Physics::Motion::Static);
                const EntityId walker = addCharacter(scene, {-2.0f - place * run * tick, 0.0f, 0.0f});
                bodyOf(scene, walker).gravityScale = gravityScale;
                controllerOf(scene, walker).moveInput = {run, 0.0f, 0.0f};

                float from = 0.0f, slowest = run;
                bool  off  = false;
                game.run(80, [&](int frame) {
                    if (frame == 20) from = positionOf(scene, walker).x;
                    if (frame < 20) return;
                    slowest = std::min(slowest, bodyOf(scene, walker).linearVelocity.x);
                    off     = off || !controllerOf(scene, walker).grounded;
                });

                CHECK(!off);
                // A higher edge is climbed as a step, which goes up before it goes on.
                if (rise < 0.1f) CHECK_NEAR(slowest, run, 0.01f);
                // Four edges in 60 ticks.
                CHECK(positionOf(scene, walker).x - from > 56.0f * run * tick);
            }
        }
    }
}

TEST("a character that runs down a low edge right before a wall stays on the ground") {
    for (const float run : {5.5f, 9.0f}) {
        for (const float room : {0.05f, 0.3f, 0.5f}) {
            for (const float place : {0.0f, 0.25f, 0.5f, 0.75f}) {
                Game game;
                Scene& scene = game.scene();
                addFloor(scene);
                const float rise = 0.08f;
                addBody(scene, {-5.0f, rise / 2.0f, 0.0f}, box({5.0f, rise / 2.0f, 2.0f}), Physics::Motion::Static);
                addBody(scene, {room + 0.5f, 1.0f, 0.0f}, box({0.5f, 1.0f, 2.0f}), Physics::Motion::Static);
                const EntityId walker = addCharacter(scene, {-4.0f - place * run * game.clock().fixedStep(), rise, 0.0f});
                controllerOf(scene, walker).moveInput = {run, 0.0f, 0.0f};

                bool off = false;
                game.run(90, [&](int frame) {
                    off = off || (frame > 10 && !controllerOf(scene, walker).grounded);
                });

                CHECK(!off);
            }
        }
    }
}

TEST("a character that runs along a ledge, half over its side, stays on the ground where it meets the ledge's end") {
    const float run = 5.5f;
    const float top = 0.5f;
    for (const float over : {0.05f, 0.12f, 0.19f, 0.22f}) {
        // Of a curb behind the end, over the ledge.
        for (const float curb : {0.0f, 0.05f}) {
            // Where along a tick's run the end is met.
            for (const float place : {0.0f, 0.25f, 0.5f, 0.75f}) {
                Game game;
                Scene& scene = game.scene();
                addFloor(scene);
                addBody(scene, {0.0f, top / 2.0f, -over - 1.0f}, box({10.0f, top / 2.0f, 1.0f}), Physics::Motion::Static);
                addBody(scene, {7.0f, top / 2.0f, 0.0f}, box({5.0f, top / 2.0f, 5.0f}), Physics::Motion::Static);
                if (curb > 0.0f) addBody(scene, {7.12f, top + curb / 2.0f, 0.0f}, box({5.0f, curb / 2.0f, 5.0f}), Physics::Motion::Static);
                // Down as far as the edge lets a foot of its radius.
                const float feet = top - 0.3f + std::sqrt(0.3f * 0.3f - over * over);
                const EntityId walker = addCharacter(scene, {-2.0f - place * run * game.clock().fixedStep(), feet, 0.0f});
                controllerOf(scene, walker).moveInput = {run, 0.0f, 0.0f};

                bool off = false;
                float highest = 0.0f;
                game.run(90, [&](int frame) {
                    off     = off || (frame > 20 && !controllerOf(scene, walker).grounded);
                    highest = std::max(highest, feetOf(scene, walker));
                });

                CHECK(!off);
                // The contact may lift it a little past the end in the tick that meets it.
                CHECK(highest < top + curb + 0.02f);
                CHECK(positionOf(scene, walker).x > 3.0f);
            }
        }
    }
}

TEST("a character that runs onto a ramp at a sprint stays on the ground at its own speed, as the slope that turns its run upward throws nothing") {
    const float along = 30.0f;
    for (const float degrees : {30.0f, 40.0f, 45.0f}) {
        for (const float run : {9.0f, 12.0f}) {
            // Where along a tick's run the ramp is met.
            for (const float place : {0.0f, 0.25f, 0.5f, 0.75f}) {
                Game game;
                Scene& scene = game.scene();
                addFloor(scene);
                // A ramp that rises from the floor at x = 1.
                const float a = glm::radians(degrees);
                const glm::quat tip = glm::angleAxis(a, glm::vec3(0.0f, 0.0f, 1.0f));
                const glm::vec3 middle(1.0f + 0.5f * along * std::cos(a), 0.5f * along * std::sin(a), 0.0f);
                addBody(scene, middle + tip * glm::vec3(0.0f, -0.25f, 0.0f), box({0.5f * along, 0.25f, 2.0f}), Physics::Motion::Static, tip);
                const EntityId walker = addCharacter(scene, {-3.0f - place * run * game.clock().fixedStep(), 0.0f, 0.0f});
                controllerOf(scene, walker).moveInput = {run, 0.0f, 0.0f};

                bool  grounded = false, off = false;
                float slowest  = run;
                game.run(75, [&](int frame) {
                    const CharacterController& cc = controllerOf(scene, walker);
                    off      = off || (grounded && !cc.grounded);
                    grounded = grounded || cc.grounded;
                    if (frame >= 20) slowest = std::min(slowest, bodyOf(scene, walker).linearVelocity.x);
                });

                CHECK(!off);
                CHECK_NEAR(slowest, run, 0.01f);
            }
        }
    }
}

TEST("a character that runs at a wall with a low ledge at its foot stays on the ground") {
    struct Ledge {
        float rise;
        float depth;
    };
    for (const Ledge ledge : {Ledge{0.05f, 0.20f}, Ledge{0.08f, 0.16f}, Ledge{0.10f, 0.12f}}) {
        for (const float run : {5.5f, 9.0f}) {
            // Where along a tick's run the ledge is met.
            for (const float place : {0.0f, 0.25f, 0.5f, 0.75f}) {
                Game game;
                Scene& scene = game.scene();
                addFloor(scene);
                addBody(scene, {-0.5f * ledge.depth, 0.5f * ledge.rise, 0.0f}, box({0.5f * ledge.depth, 0.5f * ledge.rise, 2.0f}), Physics::Motion::Static);
                addBody(scene, {0.5f, 1.0f, 0.0f}, box({0.5f, 1.0f, 2.0f}), Physics::Motion::Static);
                const EntityId walker = addCharacter(scene, {-4.0f - place * run * game.clock().fixedStep(), 0.0f, 0.0f});
                controllerOf(scene, walker).moveInput = {run, 0.0f, 0.0f};

                bool off = false;
                float highest = 0.0f;
                game.run(120, [&](int frame) {
                    off     = off || (frame > 10 && !controllerOf(scene, walker).grounded);
                    highest = std::max(highest, feetOf(scene, walker));
                });

                CHECK(!off);
                // A contact turns at most half of a run upward, for the rest of the tick that meets it.
                CHECK(highest < ledge.rise + 0.5f * run * game.clock().fixedStep());
            }
        }
    }
}

TEST("a character that runs over a low edge onto a belt takes the belt's speed on no faster than it steers") {
    const float run = 5.5f, rise = 0.05f;
    for (const float belt : {-3.0f, 3.0f}) {
        // Where along a tick's run the edge is met.
        for (const float place : {0.0f, 0.25f, 0.5f, 0.75f}) {
            Game game;
            Scene& scene     = game.scene();
            const float tick = game.clock().fixedStep();
            addFloor(scene);
            const EntityId ridden = addBody(scene, {5.0f, 0.5f * rise, 0.0f}, box({5.0f, 0.5f * rise, 2.0f}), Physics::Motion::Static);
            bodyOf(scene, ridden).surfaceVelocity = {belt, 0.0f, 0.0f};
            const EntityId walker = addCharacter(scene, {-2.0f - place * run * tick, 0.0f, 0.0f});
            const CharacterController& cc = controllerOf(scene, walker);
            controllerOf(scene, walker).moveInput = {run, 0.0f, 0.0f};

            float last = 0.0f, quickest = 0.0f;
            game.run(70, [&](int frame) {
                const float speed = bodyOf(scene, walker).linearVelocity.x;
                if (frame > 20) quickest = std::max(quickest, std::fabs(speed - last));
                last = speed;
            });

            CHECK(cc.groundEntity == ridden);
            CHECK_NEAR(last, run + belt, 0.01f);
            // Its foot first meets the belt within a tick, which rubs it for the rest of it.
            const float grip = bodyOf(scene, walker).friction * glm::length(scene.physics().gravity);
            CHECK(quickest < (cc.acceleration + grip) * tick + 1e-3f);
        }
    }
}

TEST("a slide over a ribbed floor that ends in a run is never slower than the run") {
    const float run = 5.5f, rise = 0.05f, rib = 0.1f;
    // Where along a rib the slide starts, so that it ends on each part of one.
    for (const float place : {0.0f, 0.25f, 0.5f, 0.75f}) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        for (int i = 0; i < 40; ++i) {
            addBody(scene, {4.0f * rib * static_cast<float>(i), 0.5f * rise, 0.0f}, box({rib, 0.5f * rise, 2.0f}), Physics::Motion::Static);
        }
        const EntityId slider  = addCharacter(scene, {-3.0f - 4.0f * rib * place, 0.0f, 0.0f});
        CharacterController& c = controllerOf(scene, slider);
        c.canSlide  = true;
        c.moveInput = {run, 0.0f, 0.0f};

        bool  slid    = false;
        float slowest = run;
        game.run(150, [&](int frame) {
            if (frame == 30) {
                c.wantedStance   = Stance::Crouched;
                c.slideRequested = true;
            }
            slid = slid || c.sliding();
            if (frame > 30) slowest = std::min(slowest, bodyOf(scene, slider).linearVelocity.x);
        });

        CHECK(slid);
        CHECK(!c.sliding());
        CHECK_NEAR(slowest, run, 0.01f);
    }
}

TEST("a character pushed up as it runs over a crest, where it touches nothing, is thrown as on the flat") {
    const float run = 5.5f, push = 6.0f;
    Game game;
    Scene& scene = game.scene();
    // Flat up to x = 0, then down at 30 degrees.
    addBody(scene, {-5.0f, -0.5f, 0.0f}, box({5.0f, 0.5f, 2.0f}), Physics::Motion::Static);
    const glm::quat tip = glm::angleAxis(glm::radians(-30.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    addBody(scene, tip * glm::vec3(5.0f, -0.5f, 0.0f), box({5.0f, 0.5f, 2.0f}), Physics::Motion::Static, tip);
    const EntityId walker = addCharacter(scene, {-3.0f, 0.0f, 0.0f});
    controllerOf(scene, walker).moveInput = {run, 0.0f, 0.0f};

    bool pushed = false, thrown = false;
    game.run(90, [&](int) {
        const CharacterController& cc = controllerOf(scene, walker);
        thrown = thrown || cc.jumping;
        if (pushed || positionOf(scene, walker).x < 0.0f || !cc.grounded || bodyOf(scene, walker).supportBody) return;
        bodyOf(scene, walker).linearVelocity.y += push;
        pushed = true;
    });

    REQUIRE(pushed);
    CHECK(thrown);
}

TEST("a character that climbs a curb slowly, nearly along it or beside a wall ahead goes up once and stands there") {
    const float rise  = 0.9f * CharacterController{}.stepHeight;
    const float front = 1.0f;
    struct Walk {
        float degrees;  // Off the curb's line, toward it.
        float speed;
        bool  wallAhead;
    };
    for (const Walk walk : {Walk{90.0f, 0.2f, false}, Walk{10.0f, 2.0f, false}, Walk{1.0f, 2.0f, false}, Walk{1.0f, 2.0f, true}, Walk{5.0f, 2.0f, true}}) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        addBody(scene, {front + 5.0f, rise / 2.0f, 0.0f}, box({5.0f, rise / 2.0f, 20.0f}), Physics::Motion::Static);
        if (walk.wallAhead) addBody(scene, {front, 1.0f, 2.5f}, box({10.0f, 1.0f, 0.5f}), Physics::Motion::Static);
        const float a = glm::radians(walk.degrees);
        const EntityId walker = addCharacter(scene, {front - 0.3f, 0.0f, -3.0f});
        controllerOf(scene, walker).moveInput = walk.speed * glm::vec3(std::sin(a), 0.0f, std::cos(a));

        int  downs = 0;
        bool up    = false;
        game.run(300, [&](int) {
            const bool now = feetOf(scene, walker) > rise / 2.0f;
            downs += up && !now;
            up = now;
        });
        CHECK(downs == 0);
        CHECK_NEAR(feetOf(scene, walker), rise, 0.03f);
        CHECK(controllerOf(scene, walker).grounded);
    }
}

TEST("a climb whose step is taken away, driven off or shoved off ends, with the key held, as a climb and a fall would") {
    const float rise = 0.9f * CharacterController{}.stepHeight;
    enum class Away { Removed, Driven, Shoved };
    for (const Away away : {Away::Removed, Away::Driven, Away::Shoved}) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        // A crate light and quick enough to be shoved off by the climb, or a curb.
        const bool crate = away == Away::Shoved;
        const glm::vec3 half = crate ? glm::vec3(0.4f, rise / 2.0f, 0.4f) : glm::vec3(5.0f, rise / 2.0f, 2.0f);
        const Physics::Motion motion = crate ? Physics::Motion::Dynamic : away == Away::Driven ? Physics::Motion::Kinematic : Physics::Motion::Static;
        const EntityId step   = addBody(scene, {1.0f + half.x, rise / 2.0f, 0.0f}, box(half), motion);
        const EntityId walker = addCharacter(scene, {0.7f - Physics::MAX_SINK, 0.0f, 0.0f});
        if (crate) bodyOf(scene, step).mass = 2.0f;
        controllerOf(scene, walker).moveInput = {crate ? 4.0f : 0.5f, 0.0f, 0.0f};

        const float tick = game.clock().fixedStep();
        int climbing     = 0;
        bool halfway     = false;
        game.run(120, [&](int) {
            const CharacterController& cc = controllerOf(scene, walker);
            climbing += cc.stepping ? 1 : 0;
            // The physics measures a driven body's speed from its poses.
            if (halfway && away == Away::Driven) scene.get<Transform>(step).position.x += 3.0f * tick;
            if (halfway || !cc.stepping || feetOf(scene, walker) < rise / 2.0f) return;
            halfway = true;
            if (away == Away::Removed) scene.destroyEntity(step);
        });
        if (away == Away::Driven) CHECK(positionOf(scene, step).x > 3.0f);
        // A whole climb, and a fall from its top.
        const CharacterController& cc = controllerOf(scene, walker);
        const float most = rise * cc.stepClimbTime / cc.stepHeight + std::sqrt(2.0f * rise / glm::length(scene.physics().gravity));
        CHECK(climbing <= static_cast<int>(std::ceil(most / tick)));
        CHECK_NEAR(feetOf(scene, walker), 0.0f, 0.03f);
        CHECK(cc.grounded);
    }
}

TEST("a character climbs a step that moves under it, a loose crate its walk shoves or a deck under way, and walks on at its own speed on top") {
    const float rise = 0.75f * CharacterController{}.stepHeight;
    struct Crate {
        float mass;
        float speed;
    };
    for (const Crate crate : {Crate{20.0f, 2.0f}, Crate{20.0f, 4.0f}, Crate{20.0f, 6.5f}, Crate{5.0f, 2.0f}}) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        const EntityId step   = addBody(scene, {1.5f, rise / 2.0f, 0.0f}, box({0.3f, rise / 2.0f, 0.5f}));
        const EntityId walker = addCharacter(scene, {0.0f, 0.0f, 0.0f});
        bodyOf(scene, step).mass = crate.mass;
        controllerOf(scene, walker).moveInput = {crate.speed, 0.0f, 0.0f};

        bool stood = false;
        game.run(120, [&](int) {
            const CharacterController& cc = controllerOf(scene, walker);
            stood = stood || (cc.grounded && !cc.stepping && cc.groundEntity == step);
        });
        CHECK(stood);
    }

    // Toward the walker, across its way and away from it.
    constexpr float WALK = 4.0f;
    for (const glm::vec3 run : {glm::vec3(-2.0f, 0.0f, 0.0f), glm::vec3(0.0f, 0.0f, 2.0f), glm::vec3(2.0f, 0.0f, 0.0f)}) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        const glm::vec3 half(1.0f, rise / 2.0f, run.z != 0.0f ? 8.0f : 1.5f);
        const EntityId  deck   = addBody(scene, {run.x < 0.0f ? 5.0f : 2.0f, half.y, 0.0f}, box(half), Physics::Motion::Kinematic);
        const EntityId  walker = addCharacter(scene, {0.0f, 0.0f, 0.0f});
        controllerOf(scene, walker).moveInput = {WALK, 0.0f, 0.0f};

        const float tick = game.clock().fixedStep();
        bool grounded = false, off = false, stood = false;
        float walk = 0.0f;
        game.run(90, [&](int) {
            // The physics measures a driven body's speed from its poses.
            scene.get<Transform>(deck).position += run * tick;
            const CharacterController& cc = controllerOf(scene, walker);
            off      = off || (grounded && !cc.grounded);
            grounded = grounded || cc.grounded;
            if (stood || !cc.grounded || cc.stepping || cc.groundEntity != deck) return;
            stood = true;
            const glm::vec3 over = bodyOf(scene, walker).linearVelocity - run;
            walk = glm::length(glm::vec2(over.x, over.z));
        });
        CHECK(stood);
        CHECK(!off);
        CHECK_NEAR(walk, WALK, 0.05f);
    }
}

TEST("a character that turns back in mid climb comes down on the side it climbed from") {
    const float rise  = 0.9f * CharacterController{}.stepHeight;
    const float front = 1.0f;
    for (const float speed : {0.5f, 2.0f}) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        addBody(scene, {front + 5.0f, rise / 2.0f, 0.0f}, box({5.0f, rise / 2.0f, 2.0f}), Physics::Motion::Static);
        const EntityId walker = addCharacter(scene, {front - 0.3f - Physics::MAX_SINK, 0.0f, 0.0f});
        controllerOf(scene, walker).moveInput = {speed, 0.0f, 0.0f};

        float turned = -1.0f, highest = 0.0f;
        game.run(120, [&](int) {
            CharacterController& cc = controllerOf(scene, walker);
            const float feet = feetOf(scene, walker);
            if (turned >= 0.0f) highest = std::max(highest, feet);
            if (turned >= 0.0f || !cc.stepping || feet < rise / 2.0f) return;
            turned       = feet;
            cc.moveInput = -cc.moveInput;
        });
        const CharacterController& cc = controllerOf(scene, walker);
        CHECK(turned >= 0.0f);
        // The tick it turned in still climbed.
        CHECK(highest <= turned + cc.stepHeight / cc.stepClimbTime * game.clock().fixedStep() + Physics::MAX_SINK);
        CHECK_NEAR(feetOf(scene, walker), 0.0f, 0.03f);
        CHECK(positionOf(scene, walker).x < front);
    }
}

TEST("a character climbs a stair whose risers are within its step height however short the treads, at 40 and 45 degrees, and not one whose risers are over it") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const float stepHeight = CharacterController{}.stepHeight;
    const float front      = 1.0f;
    const int steps = 8;
    // Each step a column from the floor, as stairs are built; then a landing.
    const auto stair = [&](float z, float degrees, float rise) {
        const float tread = rise / std::tan(glm::radians(degrees));
        for (int k = 1; k <= steps; ++k) {
            const glm::vec3 half(tread / 2.0f, static_cast<float>(k) * rise / 2.0f, 1.0f);
            const glm::vec3 at(front + (static_cast<float>(k) - 0.5f) * tread, half.y, z);
            addBody(scene, at, box(half), Physics::Motion::Static);
        }
        const float end = front + static_cast<float>(steps) * tread;
        const glm::vec3 landing(10.0f, static_cast<float>(steps) * rise / 2.0f, 1.0f);
        addBody(scene, {end + landing.x, landing.y, z}, box(landing), Physics::Motion::Static);
        return end;
    };
    struct Stair {
        float    degrees;
        float    rise;
        float    end = 0.0f;
        EntityId walker{};
    };
    // Risers short of the step height: no tread of the two holds the whole capsule. Then risers over it.
    Stair stairs[] = {{40.0f, 0.45f * stepHeight}, {45.0f, 0.45f * stepHeight}, {45.0f, 1.1f * stepHeight}};
    for (size_t i = 0; i < std::size(stairs); ++i) {
        const float z = 3.0f * (static_cast<float>(i) - 1.0f);
        stairs[i].end    = stair(z, stairs[i].degrees, stairs[i].rise);
        stairs[i].walker = addCharacter(scene, {0.0f, 0.0f, z});
        controllerOf(scene, stairs[i].walker).moveInput = {2.0f, 0.0f, 0.0f};
    }

    game.run(300);

    for (size_t i = 0; i < 2; ++i) {
        CHECK_NEAR(feetOf(scene, stairs[i].walker), static_cast<float>(steps) * stairs[i].rise, 0.03f);
        CHECK(positionOf(scene, stairs[i].walker).x > stairs[i].end);
        CHECK(controllerOf(scene, stairs[i].walker).grounded);
    }
    CHECK_NEAR(feetOf(scene, stairs[2].walker), 0.0f, 0.03f);
    CHECK(positionOf(scene, stairs[2].walker).x < front);
}

TEST("a character walks up and down a stair whose risers are within its step height on the ground all the way, at a walk and a run, from any place across a tread, lands nothing and steps at the pace of its walk") {
    const float rise  = 0.45f * CharacterController{}.stepHeight;
    const float front = 1.0f;
    const int   steps = 8;
    for (const bool down : {true, false}) {
        for (const float degrees : {30.0f, 35.0f, 40.0f, 45.0f}) {
            // Where along a tread the walk meets each riser.
            for (const float place : {0.0f, 0.25f, 0.5f, 0.75f}) {
                for (const float walk : {2.0f, 6.5f}) {
                    Game game;
                    Scene& scene = game.scene();
                    addFloor(scene);
                    // Each step a column from the floor, as stairs are built; then a landing, where a walk down starts.
                    const float tread = rise / std::tan(glm::radians(degrees));
                    for (int k = 1; k <= steps; ++k) {
                        const glm::vec3 half(tread / 2.0f, static_cast<float>(k) * rise / 2.0f, 1.0f);
                        addBody(scene, {front + (static_cast<float>(k) - 0.5f) * tread, half.y, 0.0f}, box(half), Physics::Motion::Static);
                    }
                    const float end = front + static_cast<float>(steps) * tread;
                    const glm::vec3 landing(10.0f, static_cast<float>(steps) * rise / 2.0f, 1.0f);
                    addBody(scene, {end + landing.x, landing.y, 0.0f}, box(landing), Physics::Motion::Static);
                    // Up, from far enough back to be at speed by the first riser.
                    const float back = 1.0f + place * tread;
                    const EntityId walker = down ? addCharacter(scene, {end + back, 2.0f * landing.y, 0.0f}) : addCharacter(scene, {-back, 0.0f, 0.0f});
                    controllerOf(scene, walker).moveInput = {down ? -walk : walk, 0.0f, 0.0f};
                    const std::vector<LandingEvent>& landings = landingsIn(game);

                    bool off = false;
                    float paced   = 0.0f;
                    float fastest = 0.0f;
                    game.run(180, [&](int frame) {
                        const CharacterController& cc = controllerOf(scene, walker);
                        if (frame > 10) off = off || !cc.grounded;
                        if (cc.stepping) paced = std::max(paced, std::abs(cc.measuredSpeed - walk));
                        fastest = std::max(fastest, -bodyOf(scene, walker).linearVelocity.y);
                    });
                    // Down a step no faster than up one: a whole step in stepClimbTime, or the walk down the steepest slope, and a tick of gravity.
                    const CharacterController& cc = controllerOf(scene, walker);
                    const float pace = std::max(cc.stepHeight / cc.stepClimbTime, walk * std::tan(glm::radians(cc.maxSlopeAngle)));
                    CHECK(fastest <= pace + glm::length(scene.physics().gravity) * game.clock().fixedStep());

                    CHECK(!off);
                    CHECK(landings.empty());
                    if (down) {
                        CHECK_NEAR(feetOf(scene, walker), 0.0f, 0.03f);
                        CHECK(positionOf(scene, walker).x < 0.0f);
                    } else {
                        CHECK_NEAR(feetOf(scene, walker), static_cast<float>(steps) * rise, 0.03f);
                        CHECK(positionOf(scene, walker).x > end);
                        CHECK(paced < 0.01f);
                    }
                }
            }
        }
    }
}

TEST("a climb takes longer for a longer stepClimbTime, and one that a ceiling stops ends at the first tick it brings no higher") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    for (const float z : {-6.0f, -3.0f, 3.0f}) {
        addBody(scene, {5.0f, 0.15f, z}, box({2.0f, 0.15f, 1.0f}), Physics::Motion::Static);
    }
    // A ceiling 5 cm over the head of one standing on the floor, so it cannot stand on the curb.
    addBody(scene, {3.5f, 2.1f, 3.0f}, box({3.5f, 0.25f, 1.0f}), Physics::Motion::Static);
    const EntityId quick   = addCharacter(scene, {0.0f, 0.0f, -6.0f});
    const EntityId slow    = addCharacter(scene, {0.0f, 0.0f, -3.0f});
    const EntityId blocked = addCharacter(scene, {0.0f, 0.0f, 3.0f});
    controllerOf(scene, slow).stepClimbTime = 4.0f * controllerOf(scene, quick).stepClimbTime;
    for (const EntityId walker : {quick, slow, blocked}) {
        controllerOf(scene, walker).moveInput = {2.0f, 0.0f, 0.0f};
    }

    Longest quickClimb, slowClimb, blockedClimb;
    game.run(150, [&](int) {
        quickClimb.tick(controllerOf(scene, quick).stepping);
        slowClimb.tick(controllerOf(scene, slow).stepping);
        blockedClimb.tick(controllerOf(scene, blocked).stepping);
    });

    CHECK_NEAR(feetOf(scene, quick), 0.3f, 0.03f);
    CHECK_NEAR(feetOf(scene, slow), 0.3f, 0.03f);
    CHECK(slowClimb.most > quickClimb.most);
    CHECK(blockedClimb.most > 0);
    // A whole climb's ticks.
    const float climbTime = controllerOf(scene, blocked).stepClimbTime;
    CHECK(blockedClimb.most <= static_cast<int>(std::ceil(climbTime * 60.0f)));
    CHECK(positionOf(scene, blocked).x < 3.0f);
}

TEST("a character run at a kickboard with a net right behind it, square, aslant or along a wall that ends at it, walking or sprinting, from the ground or a jump, climbs no higher than the ground, ends on it and gets no deeper in the net than a tick of its walk") {
    struct Run {
        float degrees;
        float z;
    };
    // Square, aslant, and aslant into a wall beside, which ends flush with the board's face, so that the walk slides along it into the corner.
    const Run runs[] = {{0.0f, -3.0f}, {-30.0f, -2.0f}, {10.0f, -0.4f}};
    for (const Run& run : runs) {
        for (const float walk : {2.0f, 4.0f, 6.5f}) {
            for (const bool jump : {false, true}) {
                Game game;
                Scene& scene = game.scene();
                addFloor(scene);
                // A board within step height, too narrow on top for a foot, and the net right behind it, as on a playing field.
                const float rise  = 0.875f * CharacterController{}.stepHeight;
                const float front = 2.0f;
                const float net   = front + 0.04f;
                // Long enough that the aslant walk, turned along them, does not get round their ends.
                addBody(scene, {(front + net) / 2.0f, rise / 2.0f, 0.0f}, box({(net - front) / 2.0f, rise / 2.0f, 50.0f}), Physics::Motion::Static);
                addBody(scene, {net + 0.01f, 1.5f, 0.0f}, box({0.01f, 1.5f, 50.0f}), Physics::Motion::Static);
                addBody(scene, {front - 2.5f, 1.5f, 0.25f}, box({2.5f, 1.5f, 0.25f}), Physics::Motion::Static);
                const float a = glm::radians(run.degrees);
                const EntityId walker = addCharacter(scene, {0.0f, 0.0f, run.z});
                controllerOf(scene, walker).moveInput = walk * glm::vec3(std::cos(a), 0.0f, std::sin(a));
                const float radius = scene.get<Collider>(walker).parts[0].radius;

                bool  jumped    = false;
                float climbedTo = 0.0f;
                float deepest   = 0.0f;
                game.run(180, [&](int) {
                    CharacterController& cc = controllerOf(scene, walker);
                    const glm::vec3 at = positionOf(scene, walker);
                    if (jump && !jumped && at.x > front - 1.0f) cc.jumpRequested = jumped = true;
                    // A landing sinks the feet, and the ground they come back up to is climbed as any step.
                    if (cc.stepping) climbedTo = std::max(climbedTo, feetOf(scene, walker));
                    deepest = std::max(deepest, at.x + radius - net);
                });

                // On the ground is no higher or deeper than a body rests in what holds it.
                const CharacterController& cc = controllerOf(scene, walker);
                CHECK(climbedTo <= Physics::MAX_SINK);
                CHECK(cc.grounded);
                CHECK_NEAR(feetOf(scene, walker), 0.0f, Physics::MAX_SINK);
                // A walker goes as far into a wall in a tick, as the physics step meets a contact where its bodies start.
                CHECK(deepest <= walk * game.clock().fixedStep() + Physics::MAX_SINK);
            }
        }
    }
}

TEST("a climb that a wall set on the step stops on top ends at the first tick it goes no further onto the step, and the character stands on the ground again") {
    for (const float walk : {2.0f, 6.5f}) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        const float rise  = 0.875f * CharacterController{}.stepHeight;
        const float front = 2.0f;
        addBody(scene, {front + 1.0f, rise / 2.0f, 0.0f}, box({1.0f, rise / 2.0f, 5.0f}), Physics::Motion::Static);
        const EntityId walker = addCharacter(scene, {0.0f, 0.0f, 0.0f});
        controllerOf(scene, walker).moveInput = {walk, 0.0f, 0.0f};

        // As the climb starts, a wall stands on the step too near its edge for the foot to get on it.
        Longest climb;
        bool walled = false;
        game.run(150, [&](int) {
            const bool stepping = controllerOf(scene, walker).stepping;
            if (stepping && !walled) {
                addBody(scene, {front + 0.05f, rise + 1.0f, 0.0f}, box({0.01f, 1.0f, 5.0f}), Physics::Motion::Static);
                walled = true;
            }
            climb.tick(stepping);
        });

        const CharacterController& cc = controllerOf(scene, walker);
        CHECK(walled);
        // A whole climb's ticks, and the one on top that finds it no further.
        CHECK(climb.most <= static_cast<int>(std::ceil(cc.stepClimbTime / game.clock().fixedStep())) + 1);
        CHECK(cc.grounded);
        CHECK_NEAR(feetOf(scene, walker), 0.0f, Physics::MAX_SINK);
    }
}

TEST("a crouched character stands beside a wall it touches, and not under a ceiling's edge that reaches over its side by a hair, narrow or wide") {
    // Deeper than a body rests in what holds it, 2.5 mm, and under a twentieth of the narrowest radius tried.
    constexpr float HAIR = 0.005f;
    for (const float radius : {0.2f, 2.0f}) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        const float apart = 3.0f * radius + 1.0f;
        const EntityId byWall    = addCharacter(scene, {0.0f, 0.0f, -apart}, radius);
        const EntityId underEdge = addCharacter(scene, {0.0f, 0.0f, apart}, radius);
        // Its face touches the capsule's side.
        addBody(
            scene,
            {-radius - 0.5f, 4.0f * radius, -apart},
            box({0.5f, 4.0f * radius, 2.0f * radius}),
            Physics::Motion::Static
        );
        for (const EntityId id : {byWall, underEdge}) {
            controllerOf(scene, id).crouchHeight = 4.0f * radius;
            controllerOf(scene, id).wantedStance = Stance::Crouched;
        }

        bool shortUnder = false;
        game.run(60, [&](int frame) {
            // Between the crouched top, at 4 radii, and the standing one, at 6.
            const glm::vec3 half(1.0f, 0.25f, 2.0f * radius);
            const glm::vec3 at(radius - HAIR + half.x, 5.0f * radius + half.y, apart);
            if (frame == 20) addBody(scene, at, box(half), Physics::Motion::Static);
            if (frame == 30) {
                shortUnder = controllerOf(scene, underEdge).stance == Stance::Crouched;
                for (const EntityId id : {byWall, underEdge}) {
                    controllerOf(scene, id).wantedStance = Stance::Standing;
                }
            }
        });

        CHECK(shortUnder);
        CHECK(controllerOf(scene, byWall).stance == Stance::Standing);
        CHECK(controllerOf(scene, underEdge).stance == Stance::Crouched);
    }
}

TEST("a character walks up, down and across a slope at the level speed asked, and drifts nowhere else, at every angle it can walk") {
    const float limit  = CharacterController{}.maxSlopeAngle;
    const float asked  = 4.0f;
    const float along  = 10.0f;
    const float radius = 0.3f;
    for (const float degrees : {0.0f, 10.0f, 25.0f, 40.0f, limit - 2.0f}) {
        // A ramp that rises from the floor at x = 1. A point on it is that share of the way up, and z across.
        const float a = glm::radians(degrees);
        const auto onRamp = [&](float share, float z) {
            return glm::vec3(1.0f + share * along * std::cos(a), share * along * std::sin(a), z);
        };
        const glm::vec3 lift(0.0f, radius / std::cos(a) - radius + Physics::CONTACT_TOLERANCE, 0.0f);
        // Up from the floor, down from near the top, and across from near a side, set down on the slope.
        struct Walk {
            glm::vec3 start;
            glm::vec3 way;
        };
        const Walk walks[] = {
            {glm::vec3(0.0f), {1.0f, 0.0f, 0.0f}},
            {onRamp(0.9f, 0.0f) + lift, {-1.0f, 0.0f, 0.0f}},
            {onRamp(0.45f, -0.4f * along) + lift, {0.0f, 0.0f, 1.0f}},
        };
        for (const Walk& walk : walks) {
            Game game;
            Scene& scene = game.scene();
            addFloor(scene);
            const glm::quat tip = glm::angleAxis(a, glm::vec3(0.0f, 0.0f, 1.0f));
            addBody(
                scene,
                onRamp(0.5f, 0.0f) + tip * glm::vec3(0.0f, -0.25f, 0.0f),
                box({0.5f * along, 0.25f, 0.5f * along}),
                Physics::Motion::Static,
                tip
            );
            const EntityId walker = addCharacter(scene, walk.start, radius);
            controllerOf(scene, walker).moveInput = asked * walk.way;

            // Timed over the middle of the ramp, a tenth of it either side.
            const glm::vec3 middle = onRamp(0.45f, 0.0f);
            std::vector<std::pair<int, glm::vec3>> passed;
            bool grounded = true;
            game.run(300, [&](int frame) {
                const glm::vec3 at = positionOf(scene, walker);
                if (std::fabs(glm::dot(at - middle, walk.way)) > 0.1f * along) return;
                passed.emplace_back(frame, at);
                grounded = grounded && controllerOf(scene, walker).grounded;
            });

            REQUIRE(passed.size() > 2);
            const float tick    = game.clock().fixedStep();
            const float seconds = static_cast<float>(passed.back().first - passed.front().first) * tick;
            const glm::vec3 moved = passed.back().second - passed.front().second;
            const glm::vec3 level(moved.x, 0.0f, moved.z);
            const float forward = glm::dot(level, walk.way);
            // Gravity drags it neither back nor aside, down the slope as it walks across, by more than a body rests in what holds it.
            CHECK_NEAR(forward / seconds, asked, Physics::MAX_SINK / seconds);
            CHECK(glm::length(level - walk.way * forward) <= Physics::MAX_SINK);
            CHECK(grounded);
        }
    }
}

TEST("a character stands still on a slope it can stand on, however long, on fixed ground and on a deck under way") {
    const float radius = 0.3f;
    for (const float degrees : {30.0f, 40.0f, CharacterController{}.maxSlopeAngle - 2.0f}) {
        for (const float speed : {0.0f, 1.5f}) {
            Game game;
            Scene& scene = game.scene();
            // A slope through the origin, which goes across it at @p speed.
            const float a = glm::radians(degrees);
            const glm::quat tip = glm::angleAxis(a, glm::vec3(0.0f, 0.0f, 1.0f));
            const EntityId slope = addBody(
                scene,
                tip * glm::vec3(0.0f, -0.25f, 0.0f),
                box({3.0f, 0.25f, 20.0f}),
                speed > 0.0f ? Physics::Motion::Kinematic : Physics::Motion::Static,
                tip
            );
            const float lift = radius / std::cos(a) - radius + Physics::CONTACT_TOLERANCE;
            const EntityId stander = addCharacter(scene, {0.0f, lift, 0.0f}, radius);

            // From a second on, once it has settled, for ten.
            const float tick = game.clock().fixedStep();
            const int settled = static_cast<int>(std::lround(1.0f / tick));
            const int stood   = static_cast<int>(std::lround(10.0f / tick));
            const glm::vec3 deckFrom = scene.get<Transform>(slope).position;
            glm::vec3 from(0.0f);
            glm::vec3 to(0.0f);
            bool grounded = true;
            game.run(settled + stood + 1, [&](int frame) {
                // The physics measures the deck's speed from its poses.
                Transform& deck = scene.get<Transform>(slope);
                deck.position.z = deckFrom.z + speed * static_cast<float>(frame) * tick;
                const glm::vec3 on = positionOf(scene, stander) - deck.position;
                if (frame == settled) from = on;
                if (frame == settled + stood) to = on;
                if (frame >= settled) grounded = grounded && controllerOf(scene, stander).grounded;
            });

            CHECK(glm::length(to - from) <= Physics::MAX_SINK);
            CHECK(grounded);
        }
    }
}

TEST("only the level part of moveInput steers, on a slope as on the flat") {
    // A ramp at 30 degrees from x = 1.
    const auto measured = [](const glm::vec3& asked) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        const float a = glm::radians(30.0f);
        const glm::quat tip = glm::angleAxis(a, glm::vec3(0.0f, 0.0f, 1.0f));
        const glm::vec3 middle(1.0f + 5.0f * std::cos(a), 5.0f * std::sin(a), 0.0f);
        addBody(
            scene,
            middle + tip * glm::vec3(0.0f, -0.25f, 0.0f),
            box({5.0f, 0.25f, 1.5f}),
            Physics::Motion::Static,
            tip
        );
        const EntityId walker = addCharacter(scene, {0.0f, 0.0f, 0.0f});
        controllerOf(scene, walker).moveInput = asked;
        game.run(90);
        return std::make_pair(controllerOf(scene, walker).measuredSpeed, positionOf(scene, walker));
    };

    const auto level = measured({2.0f, 0.0f, 0.0f});
    CHECK(level.second.y > 1.0f);
    CHECK(measured({2.0f, 1.5f, 0.0f}) == level);
    CHECK(measured({2.0f, -1.5f, 0.0f}) == level);
}

TEST("a character rides a moving platform, and turns with a turning one") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene, -5.0f);
    const EntityId deck = addBody(
        scene,
        {0.0f, -0.25f, 0.0f},
        box({3.0f, 0.25f, 3.0f}),
        Physics::Motion::Kinematic
    );
    const EntityId wheel = addBody(
        scene,
        {20.0f, -0.25f, 0.0f},
        box({4.0f, 0.25f, 4.0f}),
        Physics::Motion::Kinematic
    );
    const EntityId rider = addCharacter(scene, {0.0f, 0.0f, 0.0f});
    const EntityId spun  = addCharacter(scene, {22.0f, 0.0f, 0.0f});

    const float speed = 1.5f, spin = 0.5f;
    game.run(120, [&](int frame) {
        const float t = frame / 60.0f;
        // The physics measures their speed from their poses.
        scene.get<Transform>(deck).position.x = speed * t;
        scene.get<Transform>(wheel).rotation  = glm::angleAxis(spin * t, glm::vec3(0.0f, 1.0f, 0.0f));
    });

    // In two seconds the deck moved 3 m, and the wheel turned by a radian, with its rider 2 m from its center.
    CHECK_NEAR(positionOf(scene, rider).x, 3.0f, 0.1f);
    CHECK(controllerOf(scene, rider).grounded);
    CHECK_NEAR(controllerOf(scene, rider).groundVelocity, glm::vec3(speed, 0.0f, 0.0f), 0.05f);
    const glm::vec3 round = positionOf(scene, spun) - glm::vec3(20.0f, 0.0f, 0.0f);
    CHECK_NEAR(glm::length(glm::vec2(round.x, round.z)), 2.0f, 0.1f);
    CHECK_NEAR(std::atan2(-round.z, round.x), 1.0f, 0.1f);
    CHECK_NEAR(controllerOf(scene, spun).groundSpin, spin, 0.01f);
}

TEST("a crouching character shortens with its feet in place and stands once there is room") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    // A ceiling at 1.4 m, over x > 2.
    addBody(scene, {5.0f, 1.65f, 0.0f}, box({3.0f, 0.25f, 2.0f}), Physics::Motion::Static);
    const EntityId crouched = addCharacter(scene, {0.0f, 0.0f, 0.0f});
    controllerOf(scene, crouched).crouchHeight = 1.0f;

    bool shortUnder = false, staysShort = false;
    game.run(300, [&](int frame) {
        CharacterController& c = controllerOf(scene, crouched);
        if (frame == 10) {
            c.wantedStance = Stance::Crouched;
            c.moveInput    = {2.0f, 0.0f, 0.0f};
        }
        if (frame == 100) {
            const ColliderPart& part = scene.get<Collider>(crouched).parts[0];
            shortUnder     = c.stance == Stance::Crouched && part.halfHeight < 0.3f;
            c.wantedStance = Stance::Standing;
            c.moveInput    = {0.0f, 0.0f, 0.0f};
        }
        if (frame == 150) {
            staysShort  = c.stance == Stance::Crouched;
            c.moveInput = {-3.0f, 0.0f, 0.0f};
        }
    });

    CHECK(shortUnder);
    CHECK(staysShort);
    CHECK(controllerOf(scene, crouched).stance == Stance::Standing);
    CHECK_NEAR(scene.get<Collider>(crouched).parts[0].halfHeight, 0.6f, 1e-4f);
    CHECK(std::fabs(feetOf(scene, crouched)) < 0.03f);
}

TEST("a character lying down shortens to its prone height with its feet in place, rises to a crouch under a roof too low to stand, and stands once clear") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    // A roof at 0.8 m over 2 < x < 4, between the prone and the crouched height, and one at 1.4 m over 4 < x < 7.
    addBody(scene, {3.0f, 1.05f, 0.0f}, box({1.0f, 0.25f, 2.0f}), Physics::Motion::Static);
    addBody(scene, {5.5f, 1.65f, 0.0f}, box({1.5f, 0.25f, 2.0f}), Physics::Motion::Static);
    const EntityId lying = addCharacter(scene, {0.0f, 0.0f, 0.0f});
    controllerOf(scene, lying).canGoProne   = true;
    controllerOf(scene, lying).crouchHeight = 1.0f;
    controllerOf(scene, lying).proneHeight  = 0.6f;

    bool proneUnder = false, staysProne = false, crouchedUnder = false, noJump = false;
    float feetProne = 1.0f;
    game.run(400, [&](int frame) {
        CharacterController& c = controllerOf(scene, lying);
        const float x = positionOf(scene, lying).x;
        if (frame == 10) {
            c.wantedStance = Stance::Prone;
            c.moveInput    = {2.0f, 0.0f, 0.0f};
        }
        if (frame == 100) {
            const ColliderPart& part = scene.get<Collider>(lying).parts[0];
            proneUnder     = c.stance == Stance::Prone && part.halfHeight < 1e-4f && x > 2.3f;
            feetProne      = feetOf(scene, lying);
            c.wantedStance = Stance::Standing;
            c.moveInput    = {0.0f, 0.0f, 0.0f};
        }
        if (frame == 130) c.jumpRequested = true;
        if (frame == 131) noJump = !c.jumping && c.stance == Stance::Prone;
        if (frame == 150) {
            staysProne  = c.stance == Stance::Prone;
            c.moveInput = {2.0f, 0.0f, 0.0f};
        }
        if (x > 4.6f && x < 6.4f) crouchedUnder = crouchedUnder || c.stance == Stance::Crouched;
    });

    CHECK(proneUnder);
    CHECK(std::fabs(feetProne) < 0.03f);
    CHECK(staysProne);
    CHECK(noJump);
    CHECK(crouchedUnder);
    CHECK(positionOf(scene, lying).x > 7.5f);
    CHECK(controllerOf(scene, lying).stance == Stance::Standing);
    CHECK_NEAR(scene.get<Collider>(lying).parts[0].halfHeight, 0.6f, 1e-4f);
    CHECK(std::fabs(feetOf(scene, lying)) < 0.03f);
}

TEST("a move the game left off does nothing when asked, and a character rises only to a stance it takes") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    // A roof at 1.4 m over 5 < x < 7, between the crouched and the standing height.
    addBody(scene, {6.0f, 1.65f, 0.0f}, box({1.0f, 0.25f, 2.0f}), Physics::Motion::Static);
    const EntityId plain   = addCharacter(scene, {0.0f, 0.0f, -6.0f});
    const EntityId upright = addCharacter(scene, {0.0f, 0.0f, -4.0f});
    const EntityId flat    = addCharacter(scene, {3.0f, 0.0f, 0.0f});
    controllerOf(scene, upright).canCrouch = false;
    controllerOf(scene, flat).canCrouch    = false;
    controllerOf(scene, flat).canGoProne   = true;
    const auto halfOf = [&](EntityId id) { return scene.get<Collider>(id).parts[0].halfHeight; };
    const float standing = halfOf(plain);

    bool plainTall = false, unslid = false, staysProne = false;
    game.run(160, [&](int frame) {
        CharacterController& p = controllerOf(scene, plain);
        CharacterController& f = controllerOf(scene, flat);
        if (frame == 10) {
            p.wantedStance = Stance::Prone;
            p.moveInput    = {5.0f, 0.0f, 0.0f};
            f.wantedStance = Stance::Prone;
            f.moveInput    = {2.0f, 0.0f, 0.0f};
            controllerOf(scene, upright).wantedStance = Stance::Crouched;
        }
        if (frame == 60) {
            plainTall        = p.stance == Stance::Standing && halfOf(plain) == standing;
            p.wantedStance   = Stance::Crouched;
            p.slideRequested = true;
        }
        if (frame == 61) unslid = p.stance == Stance::Crouched && !p.sliding();
        if (frame == 100) {
            f.wantedStance = Stance::Standing;
            f.moveInput    = glm::vec3(0.0f);
        }
        if (frame == 150) staysProne = f.stance == Stance::Prone && positionOf(scene, flat).x > 5.3f;
    });

    CHECK(plainTall);
    CHECK(unslid);
    CHECK(controllerOf(scene, upright).stance == Stance::Standing);
    CHECK(halfOf(upright) == standing);
    CHECK(staysProne);
}

TEST("a slide starts at its speed, the ground's grip slows it to the speed asked, and steering takes over from there") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const EntityId slider  = addCharacter(scene, {-15.0f, 0.0f, 0.0f});
    CharacterController& c = controllerOf(scene, slider);
    c.canSlide  = true;
    c.moveInput = {5.0f, 0.0f, 0.0f};

    const float asked = 1.0f;
    float first = 0.0f, from = 0.0f, to = 0.0f, after = 0.0f;
    int began = 0, ended = 0;
    bool shortAll = true;
    game.run(240, [&](int frame) {
        if (frame == 60) {
            c.wantedStance   = Stance::Crouched;
            c.slideRequested = true;
            c.moveInput      = {asked, 0.0f, 0.0f};
            from             = positionOf(scene, slider).x;
        }
        if (frame == 61) first = c.measuredSpeed;
        if (c.sliding() && !began) began = frame;
        if (began && !ended) shortAll = shortAll && c.stance == Stance::Crouched;
        if (began && !ended && !c.sliding()) {
            ended = frame;
            to    = positionOf(scene, slider).x;
        }
        if (frame == 230) after = c.measuredSpeed;
    });

    // The contact's grip takes g times the two bodies' friction, their geometric mean, off its speed each second.
    const float friction = std::sqrt(bodyOf(scene, slider).friction * Rigidbody{}.friction);
    const float grip     = glm::length(scene.physics().gravity) * friction;
    const float slide    = c.slideSpeed;
    const float tick     = game.clock().fixedStep();
    CHECK(began == 61);
    CHECK_NEAR(first, slide, grip * tick + 1e-3f);
    CHECK(shortAll);
    REQUIRE(ended > began);
    CHECK_NEAR(static_cast<float>(ended - began) * tick, (slide - asked) / grip, 3.0f * tick);
    // Each end is found to a tick, at a tick's travel or less.
    CHECK_NEAR(to - from, (slide * slide - asked * asked) / (2.0f * grip), 2.0f * slide * tick);
    CHECK_NEAR(after, asked, 1e-3f);
    CHECK(!c.slideRequested);
}

TEST("a slide with nothing asked glides to a stop on the ground's grip, and ends there") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const EntityId slider  = addCharacter(scene, {-15.0f, 0.0f, 0.0f});
    CharacterController& c = controllerOf(scene, slider);
    c.canSlide  = true;
    c.moveInput = {5.0f, 0.0f, 0.0f};

    int began = 0, ended = 0;
    game.run(240, [&](int frame) {
        if (frame == 60) {
            c.wantedStance   = Stance::Crouched;
            c.slideRequested = true;
            c.moveInput      = glm::vec3(0.0f);
        }
        if (c.sliding() && !began) began = frame;
        if (began && !ended && !c.sliding()) ended = frame;
    });

    const float friction = std::sqrt(bodyOf(scene, slider).friction * Rigidbody{}.friction);
    const float grip     = glm::length(scene.physics().gravity) * friction;
    const float tick     = game.clock().fixedStep();
    REQUIRE(began == 61);
    REQUIRE(ended > began);
    CHECK_NEAR(static_cast<float>(ended - began) * tick, c.slideSpeed / grip, 3.0f * tick);
    CHECK(c.measuredSpeed == 0.0f);
    CHECK(c.stance == Stance::Crouched);
}

TEST("a slide goes farther down a slope and less far up one, ends as crouching is let go while its coast goes on, and none starts in the air or without crouching") {
    // Up, flat and down a ramp at 10 degrees, the slide's level reach.
    const auto reach = [](float degrees) {
        Game game;
        Scene& scene = game.scene();
        const glm::quat tip = glm::angleAxis(glm::radians(-degrees), glm::vec3(0.0f, 0.0f, 1.0f));
        const glm::vec3 ramp = tip * glm::vec3(0.0f, -0.5f, 0.0f);
        addBody(scene, ramp, box({30.0f, 0.5f, 5.0f}), Physics::Motion::Static, tip);
        const float radius = 0.3f;
        const float lift   = radius / std::cos(glm::radians(degrees)) - radius + Physics::CONTACT_TOLERANCE;
        const float startX = -12.0f;
        const float startY = -startX * std::tan(glm::radians(degrees)) + lift;
        const EntityId slider = addCharacter(scene, {startX, startY, 0.0f}, radius);
        CharacterController& c = controllerOf(scene, slider);
        c.canSlide  = true;
        c.moveInput = {5.0f, 0.0f, 0.0f};
        float from = 0.0f, to = 0.0f;
        game.run(300, [&](int frame) {
            if (frame == 60) {
                c.wantedStance   = Stance::Crouched;
                c.slideRequested = true;
                c.moveInput      = {1.0f, 0.0f, 0.0f};
                from             = positionOf(scene, slider).x;
            }
            if (frame > 61 && c.sliding()) to = positionOf(scene, slider).x;
        });
        return to - from;
    };
    const float up = reach(-10.0f), flat = reach(0.0f), down = reach(10.0f);
    CHECK(up < flat - 0.5f);
    CHECK(down > flat + 0.5f);

    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const EntityId slider  = addCharacter(scene, {-15.0f, 0.0f, 0.0f});
    CharacterController& c = controllerOf(scene, slider);
    c.canSlide  = true;
    c.moveInput = {5.0f, 0.0f, 0.0f};
    bool letGo = true, steered = true, standing = true, inAir = true, slidAgain = false;
    game.run(200, [&](int frame) {
        if (frame == 40) {
            c.wantedStance   = Stance::Crouched;
            c.slideRequested = true;
        }
        if (frame == 50) c.wantedStance = Stance::Standing;
        if (frame == 51) letGo = !c.sliding() && c.coasting() && c.stance == Stance::Standing;
        if (frame == 85) steered = !c.coasting() && std::fabs(c.measuredSpeed - 5.0f) < 1e-3f;
        // Standing, then in a jump.
        if (frame == 70) c.slideRequested = true;
        if (frame == 71) standing = !c.sliding();
        if (frame == 90) c.jumpRequested = true;
        if (frame == 93) {
            c.wantedStance   = Stance::Crouched;
            c.slideRequested = true;
        }
        if (frame == 94) inAir = !c.sliding() && !c.grounded;
        if (frame > 94) slidAgain = slidAgain || c.sliding();
    });
    CHECK(letGo);
    CHECK(steered);
    CHECK(standing);
    CHECK(inAir);
    CHECK(!slidAgain);
}

TEST("a slide ends at the tick its character takes hold of a face") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const EntityId slider  = addCharacter(scene, {0.0f, 0.0f, 0.0f});
    CharacterController& c = controllerOf(scene, slider);
    c.canSlide  = true;
    c.moveInput = {5.0f, 0.0f, 0.0f};

    bool slid = false, heldSliding = false;
    game.run(60, [&](int frame) {
        if (frame == 30) {
            c.wantedStance   = Stance::Crouched;
            c.slideRequested = true;
            c.moveInput      = glm::vec3(0.0f);
        }
        if (frame > 30 && frame <= 40) slid = slid || c.sliding();
        if (frame <= 40) return;
        heldSliding   = heldSliding || (frame > 41 && c.sliding());
        c.climbing    = true;
        c.climbNormal = {-1.0f, 0.0f, 0.0f};
    });

    CHECK(slid);
    CHECK(!heldSliding);
}

TEST("a slide asked for at a standstill with nothing asked does not start, on the flat or on a slope") {
    for (const float degrees : {0.0f, 20.0f}) {
        Game game;
        Scene& scene = game.scene();
        const glm::quat tip = glm::angleAxis(glm::radians(-degrees), glm::vec3(0.0f, 0.0f, 1.0f));
        const glm::vec3 ramp = tip * glm::vec3(0.0f, -0.5f, 0.0f);
        addBody(scene, ramp, box({30.0f, 0.5f, 5.0f}), Physics::Motion::Static, tip);
        const float radius = 0.3f;
        const float lift   = radius / std::cos(glm::radians(degrees)) - radius + Physics::CONTACT_TOLERANCE;
        const EntityId still = addCharacter(scene, {0.0f, lift, 0.0f}, radius);
        CharacterController& c = controllerOf(scene, still);
        c.canSlide = true;

        bool slid = false;
        game.run(90, [&](int frame) {
            if (frame == 60) {
                c.wantedStance   = Stance::Crouched;
                c.slideRequested = true;
            }
            slid = slid || c.sliding();
        });
        CHECK(!slid);
    }
}

TEST("a slide climbs a curb within its step height, and goes on past it") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    // Over the capsule's round end, so that the curb's edge meets its straight side as a wall.
    const float rise = 0.35f, front = 2.0f;
    addBody(
        scene,
        {front + 5.0f, rise / 2.0f, 0.0f},
        box({5.0f, rise / 2.0f, 3.0f}),
        Physics::Motion::Static
    );
    const EntityId slider  = addCharacter(scene, {-6.0f, 0.0f, 0.0f});
    CharacterController& c = controllerOf(scene, slider);
    c.canSlide  = true;
    c.moveInput = {5.0f, 0.0f, 0.0f};

    bool slid = false;
    game.run(150, [&](int frame) {
        // Nothing asked, so only the coast can carry it up.
        if (frame == 60) {
            c.wantedStance   = Stance::Crouched;
            c.slideRequested = true;
            c.moveInput      = glm::vec3(0.0f);
        }
        slid = slid || c.sliding();
    });

    REQUIRE(slid);
    CHECK_NEAR(feetOf(scene, slider), rise, 0.03f);
    CHECK(positionOf(scene, slider).x > front + 0.5f);
}

TEST("a wall stops a slide that meets it square, and takes only the part going into it from one that meets it aslant") {
    const auto slide = [](bool square, std::vector<glm::vec3>& coasts, std::vector<float>& xs) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        // Square, a wall across the way with its face at x = -11; aslant, one along it with its face at z = -1.
        if (square) addBody(scene, {-10.5f, 1.0f, 0.0f}, box({0.5f, 1.0f, 3.0f}), Physics::Motion::Static);
        else        addBody(scene, {-5.0f, 1.0f, -1.5f}, box({12.0f, 1.0f, 0.5f}), Physics::Motion::Static);
        const glm::vec3 aslantWay = glm::normalize(glm::vec3(1.0f, 0.0f, -1.0f));
        const glm::vec3 way       = square ? glm::vec3(1.0f, 0.0f, 0.0f) : aslantWay;
        const EntityId slider = addCharacter(scene, glm::vec3(-14.0f, 0.0f, 0.0f) - way * 3.0f);
        CharacterController& c = controllerOf(scene, slider);
        c.canSlide  = true;
        c.moveInput = way * 3.0f;
        game.run(140, [&](int frame) {
            if (frame == 60) {
                c.wantedStance   = Stance::Crouched;
                c.slideRequested = true;
                c.moveInput      = glm::vec3(0.0f);
            }
            if (frame <= 60) return;
            coasts.push_back(c.coastVelocity);
            xs.push_back(positionOf(scene, slider).x);
        });
    };

    std::vector<glm::vec3> square, aslant;
    std::vector<float>     squareX, aslantX;
    slide(true, square, squareX);
    slide(false, aslant, aslantX);
    Game game;
    const float tick = game.clock().fixedStep();
    // Both bodies have the default friction.
    const float grip = glm::length(game.scene().physics().gravity) * Rigidbody{}.friction;

    // It reaches the square wall and stops there. The contact's bounce moves it back a little; a coast on it would carry it off.
    REQUIRE(!square.empty());
    CHECK(square.back() == glm::vec3(0.0f));
    const float farthest = *std::max_element(squareX.begin(), squareX.end());
    CHECK(farthest > -11.35f);
    CHECK(squareX.back() > farthest - 0.05f);

    // Aslant, the tick it meets the wall loses the part across, and along the wall no more than the ground's grip.
    const auto met = std::find_if(
        aslant.begin(),
        aslant.end(),
        [](const glm::vec3& v) { return v.z > -1e-4f; }
    );
    REQUIRE(met != aslant.end());
    REQUIRE(met != aslant.begin());
    const glm::vec3 before = *(met - 1);
    CHECK(std::fabs(met->z) < 1e-4f);
    CHECK(met->x > before.x - 2.0f * grip * tick);
    CHECK(met->x <= before.x + 1e-4f);
}

TEST("steering only turns a coast, as fast as it turns in the air, and never slows it") {
    const auto coast = [](const glm::vec3& asked) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        const EntityId slider  = addCharacter(scene, {-15.0f, 0.0f, 0.0f});
        CharacterController& c = controllerOf(scene, slider);
        c.canSlide  = true;
        c.moveInput = {5.0f, 0.0f, 0.0f};
        game.run(80, [&](int frame) {
            if (frame != 60) return;
            c.wantedStance   = Stance::Crouched;
            c.slideRequested = true;
            c.moveInput      = asked;
        });
        return c.coastVelocity;
    };
    const glm::vec3 alone = coast(glm::vec3(0.0f));
    const glm::vec3 back  = coast({-1.0f, 0.0f, 0.0f});
    const glm::vec3 side  = coast({0.0f, 0.0f, 1.0f});

    Game game;
    const CharacterController defaults;
    const float turn = defaults.acceleration * defaults.airControl * game.clock().fixedStep();
    REQUIRE(alone.x > 1.0f);
    CHECK_NEAR(back, alone, 1e-3f);
    CHECK_NEAR(glm::length(side), glm::length(alone), 1e-3f);
    // Turned in each of its 20 ticks, never past the side asked for.
    CHECK(side.z > 15.0f * turn);
    CHECK(side.z < 21.0f * turn);
}

TEST("a shove coasts only where the game lets it, fading at coastDrag in the air and by the ground's grip on it, and slides crouched") {
    struct Run {
        bool  coasted = false;
        bool  slid    = false;
        float level   = 0.0f;  ///< 20 ticks after the shove.
    };
    const auto shove = [](bool shoveable, float drag, const glm::vec3& push, bool crouched) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        const EntityId pushed = addCharacter(scene, {0.0f, 0.0f, 0.0f});
        // So that in the air only coastDrag slows it.
        bodyOf(scene, pushed).linearDamping = 0.0f;
        CharacterController& c = controllerOf(scene, pushed);
        c.canBeShoved = shoveable;
        c.canSlide    = true;
        c.coastDrag   = drag;
        if (crouched) c.wantedStance = Stance::Crouched;
        Run run;
        game.run(81, [&](int frame) {
            if (frame == 60) bodyOf(scene, pushed).linearVelocity = push;
            if (frame <= 60) return;
            run.coasted = run.coasted || c.coasting();
            run.slid    = run.slid || c.sliding();
            const glm::vec3 v = bodyOf(scene, pushed).linearVelocity;
            if (frame == 80) run.level = glm::length(glm::vec2(v.x, v.z));
        });
        return run;
    };
    Game game;
    const float tick = game.clock().fixedStep();
    // Both bodies have the default friction.
    const float grip = glm::length(game.scene().physics().gravity) * Rigidbody{}.friction;
    const float drag = 3.0f;

    const Run aloft = shove(true, drag, {6.0f, 4.0f, 0.0f}, false);
    CHECK(aloft.coasted);
    CHECK_NEAR(aloft.level, 6.0f - 20.0f * drag * tick, 1e-3f);

    const Run along = shove(true, 0.0f, {6.0f, 0.0f, 0.0f}, false);
    CHECK(along.coasted);
    CHECK(!along.slid);
    CHECK_NEAR(along.level, 6.0f - 20.0f * grip * tick, 2.0f * grip * tick);

    const Run held = shove(false, 0.0f, {6.0f, 0.0f, 0.0f}, false);
    CHECK(!held.coasted);
    CHECK(held.level < 1e-3f);

    CHECK(shove(true, 0.0f, {6.0f, 0.0f, 0.0f}, true).slid);
}

TEST("a crate pushing a character that can be shoved moves it at the crate's speed, which never builds up") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const float half     = 0.5f;
    const float radius   = 0.3f;
    const EntityId crate = addBody(
        scene,
        {-3.0f, half, 0.0f},
        box(glm::vec3(half)),
        Physics::Motion::Kinematic
    );
    const EntityId pushed = addCharacter(scene, {-1.5f, 0.0f, 0.0f}, radius);
    controllerOf(scene, pushed).canBeShoved = true;

    const float speed    = 2.0f;
    const float tick     = game.clock().fixedStep();
    const float touching = half + radius;
    bool coasted = false, touched = false, carried = true;
    game.run(180, [&](int frame) {
        scene.get<Transform>(crate).position.x = -3.0f + speed * frame * tick;
        const float gap = positionOf(scene, pushed).x - positionOf(scene, crate).x;

        coasted = coasted || controllerOf(scene, pushed).coasting();
        touched = touched || gap < touching;
        // Once touched, its middle stays ahead of the crate's face and never gets further ahead than the crate moves in a tick.
        carried = carried && (!touched || (gap > half && gap < touching + speed * tick));
    });

    CHECK(coasted);
    CHECK(touched);
    CHECK(carried);
}

TEST("ground that speeds up under a character that can be shoved, slowly or at once, or a moving deck it lands on, is no shove") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene, -5.0f);
    const EntityId lift = addBody(
        scene,
        {0.0f, -0.25f, 0.0f},
        box({4.0f, 0.25f, 4.0f}),
        Physics::Motion::Kinematic
    );
    const EntityId deck = addBody(
        scene,
        {0.0f, -0.25f, 12.0f},
        box({4.0f, 0.25f, 4.0f}),
        Physics::Motion::Kinematic
    );
    const EntityId cart = addBody(
        scene,
        {0.0f, -0.25f, 24.0f},
        box({4.0f, 0.25f, 4.0f}),
        Physics::Motion::Kinematic
    );
    const EntityId rider   = addCharacter(scene, {0.0f, 0.0f, 0.0f});
    const EntityId jumper  = addCharacter(scene, {0.0f, 1.0f, 12.0f});
    const EntityId stander = addCharacter(scene, {0.0f, 0.0f, 24.0f});
    for (const EntityId id : {rider, jumper, stander}) controllerOf(scene, id).canBeShoved = true;

    bool shoved = false, landed = false;
    game.run(120, [&](int frame) {
        const float t = frame / 60.0f;
        // The lift speeds up from a standstill at 2 m/s^2; the deck runs at 2 m/s throughout; the cart starts at 2 m/s at once, faster than its grip passes to a body in a tick.
        scene.get<Transform>(lift).position.x = t * t;
        scene.get<Transform>(deck).position.x = 2.0f * t;
        scene.get<Transform>(cart).position.x = 2.0f * glm::max(t - 1.0f, 0.0f);
        landed = landed || controllerOf(scene, jumper).grounded;
        for (const EntityId id : {rider, jumper, stander}) shoved = shoved || controllerOf(scene, id).coasting();
    });

    CHECK(landed);
    CHECK(!shoved);
    CHECK_NEAR(positionOf(scene, rider).x, 4.0f, 0.15f);
}

TEST("a character's feet do not slide: it covers the distance asked on the floor and on a deck that runs across its way, and leaves a loose deck it crosses or stands on where it lies") {
    // At a walk and a run, timed over two seconds once up to speed. The deck runs at 2 m/s across the walk.
    for (const float speed : {2.0f, 6.0f}) {
        for (const bool riding : {false, true}) {
            Game game;
            Scene& scene = game.scene();
            addFloor(scene, -1.0f);
            const EntityId deck = addBody(
                scene,
                {0.0f, -0.25f, 0.0f},
                box({30.0f, 0.25f, 30.0f}),
                riding ? Physics::Motion::Kinematic : Physics::Motion::Static
            );
            const EntityId walker = addCharacter(scene, {-15.0f, 0.0f, 0.0f});
            controllerOf(scene, walker).moveInput = {speed, 0.0f, 0.0f};
            float from = 0.0f;
            game.run(150, [&](int frame) {
                if (riding) scene.get<Transform>(deck).position.z = 2.0f * frame / 60.0f;
                if (frame == 30) from = positionOf(scene, walker).x;
            });
            CHECK_NEAR(positionOf(scene, walker).x - from, 2.0f * speed, Physics::MAX_SINK);
        }
    }

    // A deck lying loose on the floor, of 5 kg, that the character crosses and walks off, or stops and stands on.
    for (const bool stops : {false, true}) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        const EntityId deck = addBody(scene, {0.0f, 0.2f, 0.0f}, box({4.0f, 0.2f, 1.5f}));
        bodyOf(scene, deck).mass = 5.0f;
        const EntityId walker = addCharacter(scene, {-3.0f, 0.4f, 0.0f});
        controllerOf(scene, walker).moveInput = {2.0f, 0.0f, 0.0f};
        bool crossed = false;
        game.run(300, [&](int frame) {
            if (stops && frame == 150) controllerOf(scene, walker).moveInput = glm::vec3(0.0f);
            crossed = crossed || controllerOf(scene, walker).groundEntity == deck;
        });
        CHECK(crossed);
        CHECK((controllerOf(scene, walker).groundEntity == deck) == stops);
        CHECK(std::fabs(positionOf(scene, deck).x) < Physics::MAX_SINK);
    }
}

TEST("a character pushes a crate it walks into square along at a steady speed below its own, and one it walks along aslant is not dragged along its face") {
    for (const float mass : {25.0f, 80.0f}) {
        // Where along a tick's walk the crate is met.
        for (const float place : {0.0f, 0.25f, 0.5f, 0.75f}) {
            Game game;
            Scene& scene = game.scene();
            addFloor(scene);
            const EntityId crate = addBody(scene, {1.6f, 0.5f, 0.0f}, box(glm::vec3(0.5f)));
            bodyOf(scene, crate).mass = mass;
            const float walk = 2.0f;
            const EntityId walker = addCharacter(scene, {-place * walk * game.clock().fixedStep(), 0.0f, 0.0f});
            controllerOf(scene, walker).moveInput = {walk, 0.0f, 0.0f};
            float from = 0.0f;
            game.run(180, [&](int frame) { if (frame == 120) from = positionOf(scene, crate).x; });
            // Over the last second: pushed on, and never faster than the walk.
            const float pushed = positionOf(scene, crate).x - from;
            CHECK(pushed > walk / 2.0f);
            CHECK(pushed < walk);
            // Pushed square, it goes no further aside than a body rests in what holds it.
            CHECK(std::fabs(positionOf(scene, crate).z) <= Physics::MAX_SINK);
            CHECK_NEAR(positionOf(scene, crate).y, 0.5f, 0.01f);
        }
    }

    // 30 degrees off square, so the walk runs along the crate's face as it pushes.
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const EntityId crate = addBody(scene, {1.6f, 0.5f, 0.0f}, box(glm::vec3(0.5f)));
    bodyOf(scene, crate).mass = 25.0f;
    const EntityId walker = addCharacter(scene, {0.0f, 0.0f, 0.0f});
    const float a = glm::radians(30.0f);
    controllerOf(scene, walker).moveInput = 2.0f * glm::vec3(std::cos(a), 0.0f, std::sin(a));
    game.run(180);
    CHECK(positionOf(scene, crate).x > 1.7f);
    CHECK(positionOf(scene, crate).z < 0.0f);
    CHECK(positionOf(scene, walker).z > 2.5f);
}

TEST("a character's walkVelocity is the walk it was given while it stands, and zero in a jump, a slide and while it holds a face") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const EntityId walker  = addCharacter(scene, {0.0f, 0.0f, 0.0f});
    CharacterController& c = controllerOf(scene, walker);
    c.canSlide  = true;
    c.moveInput = {3.0f, 0.0f, 0.0f};

    bool walked = false, wrongWalking = false, wrongOff = false, jumped = false, slid = false;
    game.run(240, [&](int frame) {
        // This tick held the face from the one after the first ask.
        const bool holding    = frame > 200;
        const glm::vec3 given = bodyOf(scene, walker).linearVelocity - c.groundVelocity;
        if (c.grounded && !c.coasting() && !holding) {
            walked       = walked || c.walkVelocity != glm::vec3(0.0f);
            wrongWalking = wrongWalking || c.walkVelocity != given;
        } else {
            wrongOff = wrongOff || c.walkVelocity != glm::vec3(0.0f);
        }
        jumped = jumped || c.jumping;
        slid   = slid || c.sliding();

        // Asked of the next tick.
        if (frame == 60) c.jumpRequested = true;  // It lands about a second later.
        if (frame == 150) {
            c.wantedStance   = Stance::Crouched;
            c.slideRequested = true;
        }
        if (frame == 180) c.wantedStance = Stance::Standing;
        if (frame >= 200) {
            c.climbing    = true;
            c.climbNormal = {-1.0f, 0.0f, 0.0f};
        }
    });

    CHECK(walked);
    CHECK(!wrongWalking);
    CHECK(jumped);
    CHECK(slid);
    CHECK(!wrongOff);
}

TEST("a character on a belt is carried at the belt's speed as it stands, and walks on it at its own speed relative to the belt") {
    constexpr float BELT = 2.0f;
    // Timed over a second once up to speed: standing, and walking against the belt faster than it runs.
    for (const float walk : {0.0f, -3.0f}) {
        Game game;
        Scene& scene = game.scene();
        const EntityId belt = addFloor(scene);
        bodyOf(scene, belt).surfaceVelocity = {BELT, 0.0f, 0.0f};
        const EntityId walker = addCharacter(scene, {0.0f, 0.0f, 0.0f});
        controllerOf(scene, walker).moveInput = {walk, 0.0f, 0.0f};
        float from = 0.0f;
        game.run(90, [&](int frame) { if (frame == 30) from = positionOf(scene, walker).x; });
        CHECK(controllerOf(scene, walker).groundEntity == belt);
        CHECK_NEAR(positionOf(scene, walker).x - from, BELT + walk, Physics::MAX_SINK);
    }
}

TEST("characters stood on one another's heads stay there while the one under them walks") {
    // Three stacked, the lowest walking at a run for five seconds.
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    std::vector<EntityId> stack;
    for (int k = 0; k < 3; ++k) stack.push_back(addCharacter(scene, {0.0f, 1.8f * static_cast<float>(k), 0.0f}));
    bool stayed = true;
    game.run(360, [&](int frame) {
        if (frame == 60) controllerOf(scene, stack[0]).moveInput = {4.0f, 0.0f, 0.0f};
        for (size_t k = 1; k < stack.size() && frame >= 60; ++k) {
            stayed = stayed && controllerOf(scene, stack[k]).groundEntity == stack[k - 1];
        }
    });
    CHECK(stayed);
    for (size_t k = 1; k < stack.size(); ++k) {
        CHECK_NEAR(positionOf(scene, stack[k]).x, positionOf(scene, stack[0]).x, Physics::MAX_SINK);
    }
}

TEST("characters are stepped in slot order, so one riding another moves alike whatever order they were made in") {
    // The lower of two stacked characters walks off. The rider takes its velocity, so the order of the steps matters.
    const auto ride = [](bool riderFirst) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        const EntityId walker = scene.createEntity();
        const EntityId rider  = scene.createEntity();
        // The stores hold the two in either order, and the slots stay the same.
        std::vector<EntityId> order = {walker, rider};
        if (riderFirst) std::swap(order[0], order[1]);
        for (const EntityId id : order) {
            const float feet = id == rider ? 1.8f : 0.0f;
            Transform at;
            at.position = {0.0f, feet + 0.9f, 0.0f};
            scene.add(id, at);
            Rigidbody body;
            body.mass = 70.0f;
            scene.add(id, body);
            Collider collider;
            collider.parts = {capsule(0.3f, 0.6f)};
            scene.add(id, collider);
            scene.add(id, CharacterController{});
        }
        game.run(40, [&](int frame) {
            if (frame == 10) controllerOf(scene, walker).moveInput = {2.0f, 0.0f, 0.0f};
        });
        return positionOf(scene, rider);
    };

    const glm::vec3 walkerFirst = ride(false);
    CHECK(walkerFirst.y > 2.0f);
    CHECK(ride(true) == walkerFirst);
}

TEST("a character held to a face with no input stays where it is held, and falls once let go") {
    Game game;
    Scene& scene = game.scene();
    const EntityId climber = addCharacter(scene, {0.0f, 5.0f, 0.0f});
    float held = 0.0f, stillHeld = 0.0f;
    game.run(180, [&](int frame) {
        if (frame <= 150) {
            CharacterController& cc = controllerOf(scene, climber);
            cc.climbing    = true;
            cc.climbNormal = {0.0f, 0.0f, -1.0f};
        }
        if (frame == 30) held = feetOf(scene, climber);
        if (frame == 150) stillHeld = feetOf(scene, climber);
    });

    CHECK_NEAR(stillHeld, held, 1e-3f);
    CHECK(feetOf(scene, climber) < stillHeld - 0.5f);
}

TEST("a character held to a face climbs as fast as it is pushed into it, up to climbSpeed, goes down pulled away from it, and moves along it") {
    // How far it goes in a second on a face toward +Z.
    const auto climbed = [](const glm::vec3& input) {
        Game game;
        Scene& scene = game.scene();
        const EntityId climber = addCharacter(scene, {0.0f, 20.0f, 0.0f});
        glm::vec3 from(0.0f), to(0.0f);
        // It has its speed long before frame 30.
        game.run(90, [&](int frame) {
            if (frame == 30) from = positionOf(scene, climber);
            if (frame == 90) to = positionOf(scene, climber);
            CharacterController& cc = controllerOf(scene, climber);
            cc.climbing    = true;
            cc.climbNormal = {0.0f, 0.0f, -1.0f};
            cc.moveInput   = input;
        });
        return to - from;
    };
    const float speed = CharacterController{}.climbSpeed;

    CHECK_NEAR(climbed({0.0f, 0.0f, 0.5f * speed}), glm::vec3(0.0f, 0.5f * speed, 0.0f), 0.05f);
    CHECK_NEAR(climbed({0.0f, 0.0f, 2.0f * speed}), glm::vec3(0.0f, speed, 0.0f), 0.05f);
    CHECK_NEAR(climbed({0.0f, 0.0f, -2.0f * speed}), glm::vec3(0.0f, -speed, 0.0f), 0.05f);
    const glm::vec3 along = climbed({speed, 0.0f, 0.0f});
    CHECK(along.x > 0.05f);
    CHECK_NEAR(along, glm::vec3(along.x, 0.0f, 0.0f), 0.05f);
}

TEST("a character that leaps off a face it holds while standing on the floor is thrown, and from that tick not grounded") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const EntityId climber = addCharacter(scene, {0.0f, 0.0f, 0.0f});

    bool leapt = false;
    bool both  = false;
    game.run(60, [&](int frame) {
        CharacterController& cc = controllerOf(scene, climber);
        leapt = leapt || cc.jumping;
        both  = both || (cc.grounded && cc.jumping);
        if (frame > 30) return;
        cc.climbing      = true;
        cc.climbNormal   = {0.0f, 0.0f, -1.0f};
        cc.jumpRequested = frame == 30;
    });

    CHECK(leapt);
    CHECK(!both);
}

TEST("a character's groundEntity is what it stands on whenever it is grounded: the floor, a deck it steps up onto, none in a jump") {
    Game game;
    Scene& scene = game.scene();
    const EntityId floor = addFloor(scene);
    const EntityId deck = addBody(scene, {8.0f, 0.1f, 0.0f}, box({6.0f, 0.1f, 2.0f}), Physics::Motion::Static);
    const EntityId walker = addCharacter(scene, {0.0f, 0.0f, 0.0f});
    controllerOf(scene, walker).moveInput = {3.0f, 0.0f, 0.0f};

    bool alike = true;
    std::vector<EntityId> stood;
    game.run(200, [&](int frame) {
        CharacterController& c = controllerOf(scene, walker);
        if (frame == 100) c.jumpRequested = true;
        alike = alike && c.grounded == static_cast<bool>(c.groundEntity);
        if (frame == 20 || frame == 80 || frame == 120 || frame == 200) stood.push_back(c.groundEntity);
    });

    CHECK(alike);
    CHECK(stood == std::vector<EntityId>({floor, deck, EntityId{}, deck}));
}

TEST("a character kept on ground that sinks from under its feet stands on it in the tick it touches nothing") {
    // The most that vkmPhysics lifts a body out of its ground in one tick.
    const float lift = Physics::MAX_RECOVERY_SPEED / 60.0f;
    Game game;
    Scene& scene = game.scene();
    const EntityId floor = addFloor(scene);
    const EntityId still = addCharacter(scene, {0.0f, 0.0f, 0.0f});

    bool untouched = false;
    bool keptOn    = true;
    game.run(40, [&](int frame) {
        if (frame == 30) scene.get<Transform>(floor).position.y -= 0.8f * lift;
        if (frame <= 30) return;
        untouched = untouched || !bodyOf(scene, still).supportBody;
        keptOn    = keptOn && controllerOf(scene, still).groundEntity == floor;
    });

    CHECK(untouched);
    CHECK(keptOn);
}

TEST("a character that steps off a drop it could climb is never airborne and lands nothing, and off a deeper one it is until it lands, once") {
    const float climbed = CharacterController{}.stepHeight;
    const float walk    = 3.0f;
    for (const bool deep : {false, true}) {
        const float height = deep ? 3.0f * climbed : climbed;
        Game game;
        Scene& scene = game.scene();
        const EntityId floor = addFloor(scene);
        const glm::vec3 half(2.0f, 0.5f * height, 2.0f);
        addBody(scene, {0.0f, half.y, 0.0f}, box(half), Physics::Motion::Static);
        const EntityId walker = addCharacter(scene, {0.0f, height, 0.0f});
        controllerOf(scene, walker).moveInput = {walk, 0.0f, 0.0f};
        const std::vector<LandingEvent>& landings = landingsIn(game);

        bool airborne = false;
        bool both     = false;
        game.run(120, [&](int) {
            const CharacterController& c = controllerOf(scene, walker);
            airborne = airborne || c.airborne;
            both     = both || (c.airborne && c.grounded);
        });

        CHECK_NEAR(feetOf(scene, walker), 0.0f, 0.05f);
        CHECK(airborne == deep);
        CHECK(!both);
        REQUIRE(landings.size() == (deep ? 1u : 0u));
        if (!deep) continue;
        CHECK(landings[0].entity == walker);
        CHECK(landings[0].ground == floor);
        // Its round bottom rolls off the edge first, which turns some of its walk downward and takes some of the drop.
        const float tick = 9.81f / 60.0f;
        CHECK(landings[0].speed > std::sqrt(2.0f * 9.81f * climbed));
        CHECK(landings[0].speed <= std::sqrt(walk * walk + 2.0f * 9.81f * height) + tick);
    }
}

TEST("a slide off a drop it could climb sails off it, where a walk steps down it") {
    const float height = CharacterController{}.stepHeight;
    for (const bool slides : {false, true}) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        const glm::vec3 half(2.0f, 0.5f * height, 2.0f);
        addBody(scene, {0.0f, half.y, 0.0f}, box(half), Physics::Motion::Static);
        const EntityId walker  = addCharacter(scene, {0.0f, height, 0.0f});
        CharacterController& c = controllerOf(scene, walker);
        c.canSlide  = true;
        c.moveInput = {3.0f, 0.0f, 0.0f};

        bool left = false;
        game.run(90, [&](int frame) {
            if (slides && frame == 10) {
                c.wantedStance   = Stance::Crouched;
                c.slideRequested = true;
                c.moveInput      = glm::vec3(0.0f);
            }
            left = left || !c.grounded;
        });

        CHECK(left == slides);
        CHECK_NEAR(feetOf(scene, walker), 0.0f, 0.05f);
    }
}

TEST("a jump on the spot lands once at about the speed it left with, and as hard on a deck that rises under it") {
    for (const float rising : {0.0f, 2.0f}) {
        Game game;
        Scene& scene = game.scene();
        const ColliderPart slab = box({4.0f, 0.5f, 4.0f});
        const EntityId deck   = addBody(scene, {0.0f, -0.5f, 0.0f}, slab, Physics::Motion::Kinematic);
        const EntityId jumper = addCharacter(scene, {0.0f, 0.0f, 0.0f});
        const std::vector<LandingEvent>& landings = landingsIn(game);

        game.run(120, [&](int frame) {
            scene.get<Transform>(deck).position.y += rising / 60.0f;
            if (frame == 30) controllerOf(scene, jumper).jumpRequested = true;
        });

        REQUIRE(landings.size() == 1);
        CHECK(landings[0].ground == deck);
        // The discrete ticks at its two ends, a tick of gravity each.
        CHECK_NEAR(landings[0].speed, controllerOf(scene, jumper).jumpSpeed, 2.0f * 9.81f / 60.0f);
    }
}

TEST("a character teleported out of its fall onto the ground does not land") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const EntityId faller = addCharacter(scene, {0.0f, 15.0f, 0.0f});
    const std::vector<LandingEvent>& landings = landingsIn(game);
    bool fell = false;
    game.run(90, [&](int frame) {
        if (frame != 40) return;
        fell = controllerOf(scene, faller).airborne;
        Transform to;
        to.position = {5.0f, 0.9f, 0.0f};
        teleport(scene, faller, to);
    });

    CHECK(fell);
    CHECK(controllerOf(scene, faller).grounded);
    CHECK(landings.empty());
}

TEST("a client hears each jump land once, its own through a lag and the server's corrections, and another player's though every other snapshot is lost") {
    Match match;
    Relay relay(match.port, [](size_t index, bool up, std::vector<uint8_t>&) {
        return up || index < 60 || index % 2 == 0;
    }, 20);
    const std::vector<LandingEvent>& landings = landingsIn(match.client);
    Scene& client = match.client.scene();
    const EntityId mine  = client.liveAt(match.walkers[0].slot());
    const EntityId other = client.liveAt(match.walkers[1].slot());
    match.play(300, [&](int frame) {
        if (frame == 150) match.hold(Vkm::Platform::Key::Space);
        if (frame == 152) match.hold(Vkm::Platform::Key::Space, false);
        if (frame == 150) bodyOf(match.server.scene(), match.walkers[1]).linearVelocity.y = 5.0f;
        // Each is corrected by a replay, around the tick in which the jump lands.
        if (frame > 190 && frame < 240) match.server.scene().get<Transform>(match.walkers[0]).position.x += 0.05f;
    }, &relay);

    const auto landedAs = [&](EntityId who) {
        const auto isTheirs = [&](const LandingEvent& one) { return one.entity == who; };
        return std::count_if(landings.begin(), landings.end(), isTheirs);
    };
    CHECK(landedAs(mine) == 1);
    CHECK(landedAs(other) == 1);
    for (const LandingEvent& landing : landings) CHECK_NEAR(landing.speed, 5.0f, 1.0f);
}

TEST("an end that does not simulate a character finds what it stands on under its feet while the server says it is grounded") {
    Match match;
    Scene& client = match.client.scene();
    // The walker no player drives, which only the server moves.
    const EntityId other = client.liveAt(match.walkers[1].slot());
    EntityId floor;
    client.forEach<Rigidbody>([&](EntityId id, Rigidbody& body) {
        if (body.motion == Physics::Motion::Static) floor = id;
    });

    bool simulated = true;
    bool grounded  = false;
    EntityId stood;
    match.play(120, [&](int frame) {
        if (frame != 119) return;
        simulated = match.clientNet().simulates(client, other);
        grounded  = controllerOf(client, other).grounded;
        stood     = controllerOf(client, other).groundEntity;
    });

    CHECK(!simulated);
    CHECK(grounded);
    CHECK(static_cast<bool>(floor));
    CHECK(stood == floor);
}

TEST("an end that does not simulate a character tells its walk from what carries it, as the end that does") {
    const glm::vec3 belt(2.0f, 0.0f, 0.0f);
    Match match([&](Scene& scene) {
        scene.forEach<Rigidbody>([&](EntityId, Rigidbody& body) {
            if (body.motion == Physics::Motion::Static) body.surfaceVelocity = belt;
        });
    });
    Scene& server = match.server.scene();
    Scene& client = match.client.scene();
    // The walker no player drives, which only the server moves.
    const EntityId there = match.walkers[1];
    const EntityId here  = client.liveAt(there.slot());
    server.remove<ScriptComponent>(there);
    controllerOf(server, there).moveInput = {0.0f, 0.0f, 3.0f};

    bool simulated = true;
    CharacterController walks, stands;
    match.play(240, [&](int frame) {
        if (frame == 119) {
            simulated = match.clientNet().simulates(client, here);
            walks     = controllerOf(client, here);
            controllerOf(server, there).moveInput = {0.0f, 0.0f, 0.0f};
        }
        if (frame == 239) stands = controllerOf(client, here);
    });

    CHECK(!simulated);
    CHECK_NEAR(walks.measuredSpeed, 3.0f, 0.02f);
    CHECK_NEAR(walks.groundVelocity, belt, 0.02f);
    CHECK_NEAR(stands.measuredSpeed, 0.0f, 0.02f);
}
