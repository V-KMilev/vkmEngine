// A capsule that walks, climbs steps, jumps, rides what it stands on, and says what that is.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <utility>
#include <vector>

#include "vkm_physics/tolerance.h"
#include "vkm_platform/input/key.h"

#include "core/clock.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/character_eye.h"
#include "ecs/component/script/script_component.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "ecs/settings/physics_settings.h"
#include "system/physics/character_controller_system.h"
#include "system/physics/drawn_ahead.h"
#include "system/physics/physics_events.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/lockstep.h"
#include "harness/match.h"
#include "harness/scratch.h"

namespace CharacterPlay {

using namespace Vkm::Engine;

// Crouches while its player walks back, and notes how high its eye is in each tick, where a shot would leave from.
class Ducker : public Behavior<Ducker> {
    public:
        void onFixedUpdate(float) override {
            if (!isSimulated()) return;
            get<CharacterController>().wantedStance = axis("Move/Forward") < 0.0f ? Stance::Crouched : Stance::Standing;
            if (isReplaying()) return;
            (isMine() ? atPlayer : atServer)[worldTick()] = get<Transform>(findPartWith<CharacterEye>()).position.y;
        }

        static inline std::map<uint64_t, float> atPlayer;
        static inline std::map<uint64_t, float> atServer;
};

} // namespace CharacterPlay

VKM_BEHAVIOR(::CharacterPlay::Ducker)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace Physics = Vkm::Physics;

namespace {

constexpr float EYE = 1.62f;  ///< How high a standing character's eye is over its feet, 0.9 m under its origin.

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

EntityId addEye(Scene& scene, EntityId character) {
    const EntityId eye = scene.createEntity();
    Transform at;
    at.position.y = EYE - 0.9f;
    scene.add(eye, at);
    scene.add(eye, CharacterEye{});
    HierarchyOperations::setParent(scene, eye, character);
    return eye;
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

TEST("a character that walks into a corner, however sharp, is not dragged into its walls, and jumps straight up there") {
    for (const float degrees : {30.0f, 45.0f, 60.0f}) {
        std::printf("  %.0f degrees\n", static_cast<double>(degrees));
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        // A crate stands turned, with one corner at the wall, whose face is at z = 0.
        const float yaw    = glm::radians(degrees);
        const float corner = 0.5f * (std::cos(yaw) + std::sin(yaw));
        addBody(scene, {0.0f, 1.0f, -0.5f}, box({6.0f, 1.0f, 0.5f}), Physics::Motion::Static);
        addBody(scene, {0.0f, 0.5f, corner}, box(glm::vec3(0.5f)), Physics::Motion::Static, glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)));
        const EntityId walker = addCharacter(scene, {-3.0f, 0.0f, 0.35f});
        const float radius    = scene.get<Collider>(walker).parts[0].radius;
        controllerOf(scene, walker).moveInput = {3.0f, 0.0f, 0.0f};
        glm::vec3 from(0.0f);
        float peak = 0.0f, aside = 0.0f;
        game.run(280, [&](int frame) {
            CharacterController& cc = controllerOf(scene, walker);
            const glm::vec3 at = positionOf(scene, walker);
            if (frame == 240) {
                CHECK(at.x > -1.5f);
                CHECK(at.z > radius - 0.01f);
                from             = at;
                cc.moveInput     = glm::vec3(0.0f);
                cc.jumpRequested = true;
            }
            if (frame <= 240) return;
            peak  = std::max(peak, at.y - from.y);
            aside = std::max(aside, glm::length(glm::vec2(at.x - from.x, at.z - from.z)));
        });
        CHECK(peak > 1.0f);
        CHECK(aside < 0.1f);
    }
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

TEST("a character jumps when asked, from the ground or a face it holds, not in the air, and lands once as hard as it left") {
    // The same on a deck at rest and on one that rises under it.
    for (const float rising : {0.0f, 2.0f}) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        const EntityId deck   = addBody(scene, {30.0f, -0.5f, 0.0f}, box({4.0f, 0.5f, 4.0f}), Physics::Motion::Kinematic);
        const EntityId jumper = addCharacter(scene, {30.0f, 0.0f, 0.0f});
        // Holds on to a face while it stands on the floor, and is still in the air as the game ends.
        const EntityId climber = addCharacter(scene, {0.0f, 0.0f, 0.0f});
        const std::vector<LandingEvent>& landings = landingsIn(game);

        float peak = 0.0f, secondPeak = 0.0f;
        bool leapt = false, both = false;
        game.run(150, [&](int frame) {
            float& deckY = scene.get<Transform>(deck).position.y;
            const float height = feetOf(scene, jumper) - (deckY + 0.5f);
            if (frame < 100) peak = std::max(peak, height);
            else secondPeak = std::max(secondPeak, height);
            deckY += rising / 60.0f;
            // The second request comes in mid-air.
            if (frame == 20 || frame == 30) controllerOf(scene, jumper).jumpRequested = true;

            CharacterController& cc = controllerOf(scene, climber);
            leapt = leapt || cc.jumping;
            both  = both || (cc.jumping && cc.grounded);
            if (frame > 120) return;
            cc.climbing      = true;
            cc.climbNormal   = {0.0f, 0.0f, -1.0f};
            cc.jumpRequested = frame == 120;
        });

        // v^2 / 2g at 5 m/s.
        CHECK_NEAR(peak, 1.27f, 0.1f);
        CHECK(secondPeak < 0.05f);
        CHECK(controllerOf(scene, jumper).grounded);
        REQUIRE(landings.size() == 1);
        CHECK(landings[0].ground == deck);
        // The discrete ticks at its two ends, a tick of gravity each.
        CHECK_NEAR(landings[0].speed, controllerOf(scene, jumper).jumpSpeed, 2.0f * 9.81f / 60.0f);
        CHECK(leapt);
        CHECK(!both);
    }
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

TEST("a pad slower than a character's run throws it as high where the run meets a curb, a low edge, a ramp or a stair, up or down") {
    constexpr float PAD = 4.0f;
    struct Ground {
        std::function<void(Scene&)> lay;
        glm::vec3                   from{0.0f};
        float                       run = 6.0f;
    };
    const auto block = [](float height) {
        return [height](Scene& scene) {
            addBody(scene, {5.0f, height / 2.0f, 0.0f}, box({2.0f, height / 2.0f, 2.0f}), Physics::Motion::Static);
        };
    };
    const auto ramp = [](Scene& scene) {
        const glm::quat tip = glm::angleAxis(glm::radians(25.0f), glm::vec3(0.0f, 0.0f, 1.0f));
        addBody(scene, {5.0f, 0.0f, 0.0f}, box({2.5f, 0.5f, 2.0f}), Physics::Motion::Static, tip);
    };
    // Eight steps down from 1.6 m, each 0.2 high and 0.3 deep, below a landing.
    const auto stair = [](Scene& scene) {
        for (int step = 0; step < 8; ++step) {
            const float half = step == 0 ? 0.65f : 0.15f;
            const float top  = 1.6f - 0.2f * static_cast<float>(step);
            addBody(scene, {0.8f + 0.3f * static_cast<float>(step) - (step == 0 ? 0.5f : 0.0f), top / 2.0f, 0.0f}, box({half, top / 2.0f, 1.0f}), Physics::Motion::Static);
        }
    };
    const Ground grounds[] = {{[](Scene&) {}}, {block(0.3f)}, {block(0.08f)}, {ramp}, {stair, {0.0f, 1.62f, 0.0f}, 3.0f}};
    for (const Ground& ground : grounds) {
        // In each tick from before it meets it until it is on it.
        for (int when = 18; when < 50; when += 2) {
            Game game;
            Scene& scene = game.scene();
            addFloor(scene);
            ground.lay(scene);
            const EntityId runner = addCharacter(scene, ground.from);
            controllerOf(scene, runner).moveInput = {ground.run, 0.0f, 0.0f};

            float from  = 0.0f, peak = 0.0f;
            bool thrown = false;
            game.run(when + 30, [&](int frame) {
                if (frame == when) {
                    from = feetOf(scene, runner);
                    bodyOf(scene, runner).linearVelocity.y += PAD;
                }
                if (frame <= when) return;
                if (frame == when + 1) thrown = controllerOf(scene, runner).jumping;
                peak = std::max(peak, feetOf(scene, runner));
            });
            CHECK(thrown);
            CHECK(peak - from > PAD * PAD / (2.0f * 9.81f) - 0.05f);
            // An edge can turn its run upward too, and nothing else adds to the pad.
            CHECK(peak - from < (PAD * PAD + ground.run * ground.run) / (2.0f * 9.81f));
        }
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

TEST("a character mounts a curb within its step height once, whichever way it walks into it, and not one it walks away from") {
    constexpr float TOUCHING = -Physics::MAX_SINK / 2.0f;
    struct Walk {
        float degrees;       // Off the curb's line, toward it.
        float speed;
        float gap   = 0.0f;  // Between its side and the curb as it starts.
        float wall  = 0.0f;  // How far ahead along the curb a wall stands, or 0 for none.
        int   rests = 0;     // The ticks before it is asked to walk.
    };
    const Walk walks[] = {
        {90.0f, 2.0f, 0.7f},
        {45.0f, 2.0f, 0.7f},
        {20.0f, 2.0f, 0.7f},
        // Touching a wall beside it: straight along that, and pressing into it.
        {90.0f, 2.0f, 0.7f, 0.3f},
        {81.5f, 2.0f, 0.7f, 0.3f},
        // From rest against the curb, at a walk and at a run.
        {90.0f, 1.0f, TOUCHING, 0.0f, 30},
        {90.0f, 4.0f, TOUCHING, 0.0f, 30},
        // Slowly, nearly along the curb, and toward a wall ahead.
        {90.0f, 0.2f},
        {10.0f, 2.0f},
        {1.0f, 2.0f},
        {1.0f, 2.0f, 0.0f, 5.0f},
        {5.0f, 2.0f, 0.0f, 5.0f},
        // Away from it.
        {-90.0f, 2.0f, TOUCHING},
    };
    const float rise  = 0.9f * CharacterController{}.stepHeight;
    const float front = 1.0f;
    for (const Walk& walk : walks) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        addBody(scene, {front + 20.0f, rise / 2.0f, 0.0f}, box({20.0f, rise / 2.0f, 20.0f}), Physics::Motion::Static);
        const float z = -3.0f;
        if (walk.wall > 0.0f) addBody(scene, {front, 1.0f, z + walk.wall + 0.5f}, box({15.0f, 1.0f, 0.5f}), Physics::Motion::Static);
        const EntityId walker = addCharacter(scene, {front - 0.3f - walk.gap, 0.0f, z});
        const float a = glm::radians(walk.degrees);

        int downs = 0;
        bool up = false, off = false;
        float highest = 0.0f;
        game.run(300, [&](int frame) {
            CharacterController& c = controllerOf(scene, walker);
            if (frame > walk.rests) c.moveInput = walk.speed * glm::vec3(std::sin(a), 0.0f, std::cos(a));
            if (walk.rests > 0) off = off || (frame > walk.rests && !c.grounded);
            const float feet = feetOf(scene, walker);
            highest = std::max(highest, feet);
            downs  += up && feet <= rise / 2.0f;
            up = feet > rise / 2.0f;
        });

        CHECK(downs == 0);
        CHECK(!off);
        CHECK(controllerOf(scene, walker).grounded);
        // Its speed and way name the walk that fails.
        const bool away = walk.degrees < 0.0f;
        CHECK_NEAR(glm::vec3(away ? highest : feetOf(scene, walker), walk.degrees, walk.speed), glm::vec3(away ? 0.0f : rise, walk.degrees, walk.speed), 0.03f);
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

TEST("a character that runs onto a low curb or a ramp, up to a sprint, stays on the ground, as neither throws it") {
    const float along = 30.0f;
    struct Rise {
        float degrees;
        float height;  // Of its foot, over the floor.
        float run;
    };
    // A curb climbed as a step, one low enough that the foot walks over it, and ramps.
    const float step = CharacterController{}.stepHeight;
    const Rise rises[] = {
        {0.0f, 0.3f * step, 4.0f}, {0.0f, 0.3f * step, 9.0f}, {0.0f, 0.2f * step, 4.0f}, {0.0f, 0.2f * step, 9.0f},
        {30.0f, 0.0f, 9.0f}, {30.0f, 0.0f, 12.0f}, {40.0f, 0.0f, 9.0f}, {40.0f, 0.0f, 12.0f}, {45.0f, 0.0f, 9.0f}, {45.0f, 0.0f, 12.0f},
    };
    for (const Rise& rise : rises) {
        // Where along a tick's run it is met.
        for (const float place : {0.0f, 0.25f, 0.5f, 0.75f}) {
            Game game;
            Scene& scene = game.scene();
            addFloor(scene);
            // It begins at x = 1.
            const float a = glm::radians(rise.degrees);
            const glm::quat tip = glm::angleAxis(a, glm::vec3(0.0f, 0.0f, 1.0f));
            const glm::vec3 middle(1.0f + 0.5f * along * std::cos(a), rise.height + 0.5f * along * std::sin(a), 0.0f);
            addBody(scene, middle + tip * glm::vec3(0.0f, -0.25f, 0.0f), box({0.5f * along, 0.25f, 2.0f}), Physics::Motion::Static, tip);
            const EntityId walker = addCharacter(scene, {-3.0f - place * rise.run * game.clock().fixedStep(), 0.0f, 0.0f});
            controllerOf(scene, walker).moveInput = {rise.run, 0.0f, 0.0f};

            bool  grounded = false, off = false;
            float slowest  = rise.run;
            game.run(75, [&](int frame) {
                const CharacterController& cc = controllerOf(scene, walker);
                off      = off || (grounded && !cc.grounded);
                grounded = grounded || cc.grounded;
                if (frame >= 20) slowest = std::min(slowest, bodyOf(scene, walker).linearVelocity.x);
            });

            CHECK(!off);
            if (rise.degrees > 0.0f) CHECK_NEAR(slowest, rise.run, 0.01f);
            else                     CHECK_NEAR(feetOf(scene, walker), rise.height, 0.03f);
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

TEST("a character walks up and down a stair whose risers are within its step height on the ground all the way, at a walk and a run, from any place across a tread, lands nothing and steps at the pace of its walk") {
    const float rise  = 0.45f * CharacterController{}.stepHeight;
    const float front = 1.0f;
    const int steps = 8;
    constexpr float STEEPEST_STAIR = 60.0f;
    for (const bool down : {true, false}) {
        for (const float degrees : {30.0f, 40.0f, 50.0f, STEEPEST_STAIR}) {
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
                    // Down a step no faster than a whole one in stepClimbTime, or the walk down the steepest stair, and a tick of gravity.
                    const CharacterController& cc = controllerOf(scene, walker);
                    const float pace = std::max(cc.stepHeight / cc.stepClimbTime, walk * std::tan(glm::radians(STEEPEST_STAIR)));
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

TEST("a crouched character stands up beside a wall it touches, and under a ceiling's edge only once it is clear of it") {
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
        const auto halfOf = [&](EntityId id) { return scene.get<Collider>(id).parts[0].halfHeight; };

        game.run(120, [&](int frame) {
            // Between the crouched top, at 4 radii, and the standing one, at 6.
            const glm::vec3 half(1.0f, 0.25f, 2.0f * radius);
            const glm::vec3 at(radius - HAIR + half.x, 5.0f * radius + half.y, apart);
            if (frame == 20) addBody(scene, at, box(half), Physics::Motion::Static);
            if (frame == 30) {
                CHECK(controllerOf(scene, underEdge).stance == Stance::Crouched);
                CHECK_NEAR(halfOf(underEdge), radius, 1e-4f);
                CHECK(std::fabs(feetOf(scene, underEdge)) < 0.03f);
                for (const EntityId id : {byWall, underEdge}) controllerOf(scene, id).wantedStance = Stance::Standing;
            }
            if (frame == 60) {
                CHECK(controllerOf(scene, byWall).stance == Stance::Standing);
                CHECK(controllerOf(scene, underEdge).stance == Stance::Crouched);
                controllerOf(scene, underEdge).moveInput = {-3.0f, 0.0f, 0.0f};
            }
        });

        CHECK(controllerOf(scene, underEdge).stance == Stance::Standing);
        CHECK_NEAR(halfOf(underEdge), 2.0f * radius, 1e-4f);
        CHECK(std::fabs(feetOf(scene, underEdge)) < 0.03f);
    }
}

TEST("a character that jumps into a gap narrower than itself comes down on the ground again and walks out") {
    constexpr float RUN = 6.0f;
    constexpr float GAP = 0.4f;
    constexpr int LETS = 90;     // Go of the key.
    constexpr int BACK = 150;    // It turns round.
    const float yaw = glm::radians(20.0f);
    const glm::quat turned = glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f));
    // From a box's middle to its corner that stands out the most.
    const float corner = 0.5f * (std::cos(yaw) + std::sin(yaw));
    for (int jump = 5; jump < 40; jump += 5) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        for (const float side : {-1.0f, 1.0f}) {
            addBody(scene, {side * (GAP / 2.0f + corner), 1.5f, 0.0f}, box({0.5f, 1.5f, 0.5f}), Physics::Motion::Static, turned);
        }
        const EntityId jumper = addCharacter(scene, {0.1f, 0.0f, 4.0f});
        controllerOf(scene, jumper).moveInput = {0.0f, 0.0f, -RUN};
        float from = 0.0f;
        game.run(BACK + 60, [&](int frame) {
            CharacterController& cc = controllerOf(scene, jumper);
            if (frame == jump) cc.jumpRequested = true;
            if (frame == LETS) cc.moveInput     = {0.0f, 0.0f, 0.0f};
            if (frame != BACK) return;
            from = positionOf(scene, jumper).z;
            CHECK(from < 1.0f);
            CHECK(cc.grounded);
            CHECK_NEAR(feetOf(scene, jumper), 0.0f, 0.02f);
            cc.moveInput = {0.0f, 0.0f, RUN};
        });
        CHECK(positionOf(scene, jumper).z > from + RUN / 2.0f);
    }
}

TEST("a character over a gap that it does not fit through stands on both edges, or on one and a wall, jumps there and walks on") {
    constexpr int RESTS = 200;
    constexpr int GOES  = 280;
    for (const float gap : {0.48f, 0.56f}) {
        for (const float farTop : {1.0f, 3.0f}) {
            std::printf("  %.2f m wide, the far side %.0f m high\n", static_cast<double>(gap), static_cast<double>(farTop));
            Game game;
            Scene& scene = game.scene();
            addFloor(scene);
            addBody(scene, {-gap / 2.0f - 1.5f, 0.5f, 0.0f}, box({1.5f, 0.5f, 1.0f}), Physics::Motion::Static);
            addBody(scene, {gap / 2.0f + 1.5f, farTop / 2.0f, 0.0f}, box({1.5f, farTop / 2.0f, 1.0f}), Physics::Motion::Static);
            const EntityId walker = addCharacter(scene, {-1.5f, 1.0f, 0.0f});
            controllerOf(scene, walker).moveInput = {1.0f, 0.0f, 0.0f};
            float from = 0.0f, peak = 0.0f;
            game.run(GOES + 60, [&](int frame) {
                CharacterController& cc = controllerOf(scene, walker);
                if (frame < RESTS && positionOf(scene, walker).x > -0.06f) cc.moveInput = glm::vec3(0.0f);
                if (frame == RESTS) {
                    CHECK(cc.grounded);
                    from             = feetOf(scene, walker);
                    cc.jumpRequested = true;
                }
                if (frame > RESTS) peak = std::max(peak, feetOf(scene, walker) - from);
                if (frame == GOES) cc.moveInput = {-2.0f, 0.0f, 0.0f};
            });
            CHECK(peak > 1.0f);
            CHECK(positionOf(scene, walker).x < -1.0f);
        }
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
            float     upward = 0.0f;  // Asked too, though only the level part steers.
        };
        const Walk walks[] = {
            {glm::vec3(0.0f), {1.0f, 0.0f, 0.0f}, 1.5f},
            {onRamp(0.9f, 0.0f) + lift, {-1.0f, 0.0f, 0.0f}, -1.5f},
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
            controllerOf(scene, walker).moveInput = asked * walk.way + glm::vec3(0.0f, walk.upward, 0.0f);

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

TEST("a character is carried by ground that moves, turns or runs under it, walks on it at its own speed, and is never shoved by it") {
    constexpr float RUN = 2.0f, SPIN = 0.5f;
    Game game;
    Scene& scene = game.scene();
    addFloor(scene, -5.0f);
    const auto addDeck = [&](const glm::vec3& at, Physics::Motion motion) {
        return addBody(scene, at - glm::vec3(0.0f, 0.25f, 0.0f), box({4.0f, 0.25f, 4.0f}), motion);
    };
    const EntityId cart  = addDeck({0.0f, 0.0f, 0.0f}, Physics::Motion::Kinematic);
    const EntityId train = addDeck({0.0f, 0.0f, 12.0f}, Physics::Motion::Kinematic);
    const EntityId wheel = addDeck({20.0f, 0.0f, 0.0f}, Physics::Motion::Kinematic);
    const EntityId belt  = addDeck({0.0f, 0.0f, -12.0f}, Physics::Motion::Static);
    bodyOf(scene, belt).surfaceVelocity = {RUN, 0.0f, 0.0f};

    const EntityId driven  = addCharacter(scene, {2.0f, 0.0f, 0.0f});
    const EntityId crosses = addCharacter(scene, {-2.0f, 0.0f, -3.0f});
    const EntityId seated  = addCharacter(scene, {0.0f, 0.0f, 11.0f});
    const EntityId lands   = addCharacter(scene, {0.0f, 4.0f, 13.0f});
    const EntityId spun    = addCharacter(scene, {22.0f, 0.0f, 0.0f});
    const EntityId stands  = addCharacter(scene, {-2.0f, 0.0f, -13.0f});
    const EntityId walks   = addCharacter(scene, {2.0f, 0.0f, -11.0f});
    controllerOf(scene, crosses).moveInput = {0.0f, 0.0f, 3.0f};
    controllerOf(scene, walks).moveInput   = {-3.0f, 0.0f, 0.0f};
    const std::vector<EntityId> shoveable = {driven, crosses, seated, lands, stands, walks};
    for (const EntityId id : shoveable) controllerOf(scene, id).canBeShoved = true;

    bool shoved = false;
    glm::vec3 crossesFrom(0.0f), standsFrom(0.0f), walksFrom(0.0f);
    game.run(120, [&](int frame) {
        const float t = frame / 60.0f;
        // The physics measures their speed from their poses. The cart starts at once, faster than its grip passes to a body in a tick.
        scene.get<Transform>(cart).position.x  = RUN * glm::max(t - 0.5f, 0.0f);
        scene.get<Transform>(train).position.x = t * t;
        scene.get<Transform>(wheel).rotation   = glm::angleAxis(SPIN * t, glm::vec3(0.0f, 1.0f, 0.0f));
        for (const EntityId id : shoveable) shoved = shoved || controllerOf(scene, id).coasting();
        if (frame != 60) return;
        crossesFrom = positionOf(scene, crosses);
        standsFrom  = positionOf(scene, stands);
        walksFrom   = positionOf(scene, walks);
    });

    CHECK(!shoved);
    CHECK(controllerOf(scene, driven).groundEntity == cart);
    CHECK_NEAR(positionOf(scene, driven).x, 2.0f + 1.5f * RUN, 0.1f);
    CHECK_NEAR(controllerOf(scene, driven).groundVelocity, glm::vec3(RUN, 0.0f, 0.0f), 0.05f);
    CHECK(controllerOf(scene, lands).groundEntity == train);
    CHECK_NEAR(positionOf(scene, seated).x, 4.0f, 0.15f);
    // The wheel turned by a radian, with its rider 2 m from its center.
    const glm::vec3 round = positionOf(scene, spun) - glm::vec3(20.0f, 0.0f, 0.0f);
    CHECK_NEAR(glm::length(glm::vec2(round.x, round.z)), 2.0f, 0.1f);
    CHECK_NEAR(std::atan2(-round.z, round.x), 1.0f, 0.1f);
    CHECK_NEAR(controllerOf(scene, spun).groundSpin, SPIN, 0.01f);
    // How far each came in the last second.
    CHECK_NEAR(positionOf(scene, crosses).z - crossesFrom.z, 3.0f, Physics::MAX_SINK);
    CHECK(controllerOf(scene, stands).groundEntity == belt);
    CHECK_NEAR(positionOf(scene, stands).x - standsFrom.x, RUN, Physics::MAX_SINK);
    CHECK_NEAR(positionOf(scene, walks).x - walksFrom.x, RUN - 3.0f, Physics::MAX_SINK);
}

TEST("a character takes only the stances its game turned on, its feet in place, and rises as far as it has room") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    // A roof at 0.8 m over 2 < x < 4, between the prone and the crouched height, and one at 1.4 m over 4 < x < 7.
    addBody(scene, {3.0f, 1.05f, 0.0f}, box({1.0f, 0.25f, 2.0f}), Physics::Motion::Static);
    addBody(scene, {5.5f, 1.65f, 0.0f}, box({1.5f, 0.25f, 2.0f}), Physics::Motion::Static);
    // One that lies and crouches, one that only lies, one that only crouches, and one that only stands.
    const EntityId lying   = addCharacter(scene, {0.0f, 0.0f, -1.0f});
    const EntityId flat    = addCharacter(scene, {0.0f, 0.0f, 1.0f});
    const EntityId plain   = addCharacter(scene, {0.0f, 0.0f, -6.0f});
    const EntityId upright = addCharacter(scene, {0.0f, 0.0f, -4.0f});
    for (const EntityId id : {lying, flat}) controllerOf(scene, id).canGoProne = true;
    for (const EntityId id : {flat, upright}) controllerOf(scene, id).canCrouch = false;
    const auto halfOf = [&](EntityId id) { return scene.get<Collider>(id).parts[0].halfHeight; };
    const float standing = halfOf(plain);

    game.run(400, [&](int frame) {
        for (const EntityId id : {lying, flat}) {
            CharacterController& c = controllerOf(scene, id);
            const float x = positionOf(scene, id).x;
            if (frame == 10) {
                c.wantedStance = Stance::Prone;
                c.moveInput    = {2.0f, 0.0f, 0.0f};
            }
            if (frame == 100) {
                CHECK(c.stance == Stance::Prone);
                CHECK(halfOf(id) < 1e-4f);
                CHECK(std::fabs(feetOf(scene, id)) < 0.03f);
                CHECK(x > 2.3f);
                c.wantedStance = Stance::Standing;
                c.moveInput    = {0.0f, 0.0f, 0.0f};
            }
            if (frame == 130) c.jumpRequested = true;
            if (frame == 131) CHECK(!c.jumping);
            if (frame == 150) {
                CHECK(c.stance == Stance::Prone);
                c.moveInput = {2.0f, 0.0f, 0.0f};
            }
            if (x > 4.6f && x < 6.4f) CHECK(c.stance == (id == lying ? Stance::Crouched : Stance::Prone));
        }

        CharacterController& p = controllerOf(scene, plain);
        if (frame == 10) {
            p.wantedStance = Stance::Prone;
            p.moveInput    = {5.0f, 0.0f, 0.0f};
            controllerOf(scene, upright).wantedStance = Stance::Crouched;
        }
        if (frame == 60) {
            CHECK(p.stance == Stance::Standing);
            CHECK(halfOf(plain) == standing);
            p.wantedStance   = Stance::Crouched;
            p.slideRequested = true;
        }
        if (frame == 61) {
            CHECK(p.stance == Stance::Crouched);
            CHECK(!p.sliding());
            p.moveInput = {0.0f, 0.0f, 0.0f};
        }
    });

    CHECK(controllerOf(scene, upright).stance == Stance::Standing);
    CHECK(halfOf(upright) == standing);
    for (const EntityId id : {lying, flat}) {
        CHECK(positionOf(scene, id).x > 7.5f);
        CHECK(controllerOf(scene, id).stance == Stance::Standing);
        CHECK_NEAR(halfOf(id), standing, 1e-4f);
        CHECK(std::fabs(feetOf(scene, id)) < 0.03f);
    }
}

TEST("the eye of a character moves smoothly to its share of a lower stance and back, and a frame draws it on the way that the next tick goes on") {
    struct Move {
        Stance stance;
        float  drop;
        float  to;
    };
    constexpr int   REST = 10;
    constexpr int   EACH = 60;
    constexpr float DROP = 0.2f;
    const float crouched = EYE * CharacterController{}.crouchHeight / 1.8f;
    const Move moves[] = {
        {Stance::Standing, 0.0f, EYE},
        {Stance::Crouched, 0.0f, crouched},
        {Stance::Crouched, DROP, crouched - DROP},
        {Stance::Standing, 0.0f, EYE},
    };
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    const EntityId person = addCharacter(scene, {0.0f, 0.0f, 0.0f});
    const EntityId eye    = addEye(scene, person);

    const Move* move = moves;
    float last = EYE, way = 0.0f, drawn = EYE;
    std::vector<float> left;
    game.run(REST + 3 * EACH, [&](int frame) {
        const float now = scene.get<Transform>(eye).position.y + 0.9f;
        // The tick that a stance changes in goes another way than the frame before it was drawn.
        if (move == moves || !left.empty()) CHECK_NEAR(now, drawn, 1e-5f);
        if (move != moves) {
            CHECK(std::abs(now - last) < 0.25f * std::abs(way));
            left.push_back((move->to - now) / way);
        }
        if (frame >= REST && (frame - REST) % EACH == 0) {
            CHECK_NEAR(now, move->to, 1e-4f);
            // A tenth of the way is left after easeTime, in the eighth tick.
            if (move != moves) CHECK(left[6] > 0.1f);
            if (move != moves) CHECK(left[7] < 0.1f);
            if (frame == REST + 3 * EACH) return;
            ++move;
            way = move->to - now;
            left.clear();
            controllerOf(scene, person).wantedStance = move->stance;
            scene.get<CharacterEye>(eye).drop        = move->drop;
        }
        last = now;

        std::vector<DrawnPose> eyes;
        CharacterControllerSystem::gatherDrawnEyes(scene, game.clock().fixedStep(), eyes);
        drawn = eyes.empty() ? now : eyes[0].local.position.y + 0.9f;
    });
}

TEST("a player's eye is as high in each tick at their own end as at the server, through a lag and corrections, and another player's gets down at every end") {
    CharacterPlay::Ducker::atPlayer.clear();
    CharacterPlay::Ducker::atServer.clear();
    Match match;
    std::vector<EntityId> eyes;
    for (Game* game : {&match.server, &match.client}) {
        Scene& scene = game->scene();
        for (const EntityId walker : match.walkers) eyes.push_back(addEye(scene, scene.liveAt(walker.slot())));
        addBehavior<CharacterPlay::Ducker>(scene, scene.liveAt(match.walkers[0].slot()));
    }
    Relay relay(match.port, {}, 20);
    Walker::replayed = 0;
    match.play(400, [&](int frame) {
        // Down for a third of a second, again and again, and corrected all the while.
        match.hold(Vkm::Platform::Key::S, frame > 150 && frame % 40 < 20);
        if (frame > 150) match.server.scene().get<Transform>(match.walkers[0]).position.x += 0.05f;
        if (frame == 200) controllerOf(match.server.scene(), match.walkers[1]).wantedStance = Stance::Crouched;
    }, &relay);

    CHECK(Walker::replayed > 100);
    const float crouched = EYE * CharacterController{}.crouchHeight / 1.8f - 0.9f;
    int compared = 0, between = 0;
    for (const auto& [tick, height] : CharacterPlay::Ducker::atPlayer) {
        const auto there = CharacterPlay::Ducker::atServer.find(tick);
        if (there == CharacterPlay::Ducker::atServer.end()) continue;
        CHECK_NEAR(height, there->second, 1e-4f);
        ++compared;
        between += height > crouched + 0.01f && height < EYE - 0.9f - 0.01f;
    }
    CHECK(compared > 200);
    CHECK(between > 50);
    // The other player's, at the server and at the client.
    CHECK_NEAR(match.server.scene().get<Transform>(eyes[1]).position.y, crouched, 1e-3f);
    CHECK_NEAR(match.client.scene().get<Transform>(eyes[3]).position.y, crouched, 1e-3f);
}

TEST("a slide starts at its speed, and the ground's grip slows it to the speed asked while steering only turns it") {
    struct Slide {
        int       began  = 0;   // Frames.
        int       ended  = 0;
        bool      low    = true;
        float     first  = 0.0f;
        float     length = 0.0f;
        float     after  = 0.0f;
        glm::vec3 coast{0.0f};  // 20 ticks after it was asked for.
    };
    const auto slide = [](const glm::vec3& asked) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        const EntityId slider  = addCharacter(scene, {-15.0f, 0.0f, 0.0f});
        CharacterController& c = controllerOf(scene, slider);
        c.canSlide  = true;
        c.moveInput = {5.0f, 0.0f, 0.0f};

        Slide one;
        float from = 0.0f;
        game.run(240, [&](int frame) {
            const float x = positionOf(scene, slider).x;
            if (frame == 60) {
                c.wantedStance   = Stance::Crouched;
                c.slideRequested = true;
                c.moveInput      = asked;
                from             = x;
            }
            if (frame == 61) one.first = c.measuredSpeed;
            if (frame == 80) one.coast = c.coastVelocity;
            if (frame == 230) one.after = c.measuredSpeed;
            if (c.sliding() && !one.began) one.began = frame;
            if (!one.began || one.ended) return;
            one.low = one.low && c.stance == Stance::Crouched;
            if (c.sliding()) return;
            one.ended  = frame;
            one.length = x - from;
        });
        CHECK(!c.slideRequested);
        return one;
    };
    Game game;
    const CharacterController defaults;
    const float tick  = game.clock().fixedStep();
    const float speed = defaults.slideSpeed;
    // The contact's grip takes g times the two bodies' friction, the default of both, off its speed each second.
    const float grip = glm::length(game.scene().physics().gravity) * Rigidbody{}.friction;
    for (const float asked : {1.0f, 0.0f}) {
        const Slide one = slide({asked, 0.0f, 0.0f});
        CHECK(one.began == 61);
        CHECK_NEAR(one.first, speed, grip * tick + 1e-3f);
        CHECK(one.low);
        REQUIRE(one.ended > one.began);
        CHECK_NEAR(static_cast<float>(one.ended - one.began) * tick, (speed - asked) / grip, 3.0f * tick);
        // Each end is found to a tick, at a tick's travel or less.
        CHECK_NEAR(one.length, (speed * speed - asked * asked) / (2.0f * grip), 2.0f * speed * tick);
        CHECK_NEAR(one.after, asked, 1e-3f * asked);
    }

    const glm::vec3 alone = slide(glm::vec3(0.0f)).coast;
    const glm::vec3 side  = slide({0.0f, 0.0f, 1.0f}).coast;
    REQUIRE(alone.x > 1.0f);
    CHECK_NEAR(slide({-1.0f, 0.0f, 0.0f}).coast, alone, 1e-3f);
    CHECK_NEAR(glm::length(side), glm::length(alone), 1e-3f);
    // Turned in each of its 20 ticks as fast as in the air, never past the side asked for.
    const float turn = defaults.acceleration * defaults.airControl * tick;
    CHECK(side.z > 15.0f * turn);
    CHECK(side.z < 21.0f * turn);
}

TEST("a slide goes farther down a slope and less far up one, and starts only from a walk, crouching on the ground") {
    // The level reach of a slide down a ramp, from a walk or from a standstill with nothing asked.
    const auto reach = [](float degrees, bool walks) {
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
        c.canSlide    = true;
        c.moveInput.x = walks ? 5.0f : 0.0f;
        float from = 0.0f, to = 0.0f;
        game.run(300, [&](int frame) {
            if (frame == 60) {
                c.wantedStance   = Stance::Crouched;
                c.slideRequested = true;
                c.moveInput.x    = walks ? 1.0f : 0.0f;
                from             = positionOf(scene, slider).x;
                to               = from;
            }
            if (frame > 60 && c.sliding()) to = positionOf(scene, slider).x;
        });
        return to - from;
    };
    const float up = reach(-10.0f, true), flat = reach(0.0f, true), down = reach(10.0f, true);
    CHECK(up < flat - 0.5f);
    CHECK(down > flat + 0.5f);
    CHECK(reach(0.0f, false) == 0.0f);
    CHECK(reach(20.0f, false) == 0.0f);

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

TEST("a slide climbs a curb within its step height, stops at a wall, and goes on along one that it meets aslant") {
    struct Slide {
        std::vector<glm::vec3> coasts;
        std::vector<float>     xs;
        float                  feet = 0.0f;
    };
    const auto slide = [](const glm::vec3& at, const glm::vec3& half, const glm::vec3& way) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        addBody(scene, at, box(half), Physics::Motion::Static);
        const EntityId slider  = addCharacter(scene, glm::vec3(-14.0f, 0.0f, 0.0f) - way * 3.0f);
        CharacterController& c = controllerOf(scene, slider);
        c.canSlide  = true;
        c.moveInput = way * 3.0f;
        Slide one;
        game.run(150, [&](int frame) {
            // Nothing asked, so only the coast can carry it on.
            if (frame == 60) {
                c.wantedStance   = Stance::Crouched;
                c.slideRequested = true;
                c.moveInput      = glm::vec3(0.0f);
            }
            if (frame <= 60) return;
            one.coasts.push_back(c.coastVelocity);
            one.xs.push_back(positionOf(scene, slider).x);
        });
        one.feet = feetOf(scene, slider);
        return one;
    };
    // The curb's and the square wall's faces are at x = -11, and the other wall's along the way at z = -1. The curb is higher than the capsule's round end, so that its edge meets the straight side as a wall.
    constexpr float RISE = 0.35f;
    const glm::vec3 ahead(1.0f, 0.0f, 0.0f);
    const Slide curb   = slide({-6.0f, RISE / 2.0f, 0.0f}, {5.0f, RISE / 2.0f, 3.0f}, ahead);
    const Slide square = slide({-10.5f, 1.0f, 0.0f}, {0.5f, 1.0f, 3.0f}, ahead);
    const Slide aslant = slide({-5.0f, 1.0f, -1.5f}, {12.0f, 1.0f, 0.5f}, glm::normalize(glm::vec3(1.0f, 0.0f, -1.0f)));

    CHECK(curb.coasts.front().x > 0.0f);
    CHECK_NEAR(curb.feet, RISE, 0.03f);
    CHECK(curb.xs.back() > -10.5f);

    // It reaches the square wall and stops there. The contact's bounce moves it back a little; a coast on it would carry it off.
    CHECK(square.coasts.back() == glm::vec3(0.0f));
    const float farthest = *std::max_element(square.xs.begin(), square.xs.end());
    CHECK(farthest > -11.35f);
    CHECK(square.xs.back() > farthest - 0.05f);

    // Aslant, the tick it meets the wall loses the part across, and along the wall no more than the ground's grip.
    const auto met = std::find_if(aslant.coasts.begin(), aslant.coasts.end(), [](const glm::vec3& v) { return v.z > -1e-4f; });
    REQUIRE(met != aslant.coasts.end());
    REQUIRE(met != aslant.coasts.begin());
    const glm::vec3 before = *(met - 1);
    Game game;
    // Both bodies have the default friction.
    const float grip = glm::length(game.scene().physics().gravity) * Rigidbody{}.friction * game.clock().fixedStep();
    CHECK(std::fabs(met->z) < 1e-4f);
    CHECK(met->x > before.x - 2.0f * grip);
    CHECK(met->x <= before.x + 1e-4f);
}

TEST("a slide along a wall that it touches ends where one in the open does") {
    float far[2];
    for (const bool byWall : {false, true}) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        if (byWall) addBody(scene, {0.0f, 1.0f, -1.0f}, box({18.0f, 1.0f, 0.7f}), Physics::Motion::Static);
        const EntityId slider  = addCharacter(scene, {-14.0f, 0.0f, 0.0f});
        CharacterController& c = controllerOf(scene, slider);
        c.canSlide  = true;
        c.moveInput = {3.0f, 0.0f, 0.0f};
        float from = 0.0f;
        game.run(300, [&](int frame) {
            if (frame != 60) return;
            from             = positionOf(scene, slider).x;
            c.wantedStance   = Stance::Crouched;
            c.slideRequested = true;
            c.moveInput      = glm::vec3(0.0f);
        });
        far[byWall] = positionOf(scene, slider).x - from;
        std::printf("  %s: %.2f m\n", byWall ? "by a wall" : "in the open", static_cast<double>(far[byWall]));
    }
    CHECK(far[0] > 3.0f);
    CHECK_NEAR(far[1], far[0], 0.1f * far[0]);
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

TEST("a character leaves a loose deck that it crosses or stands on where it lies") {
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

TEST("characters stood on one another's heads stay there while the lowest walks on as with nobody on it, whatever order they were made in") {
    // Each takes the velocity of the one under it, so the order of the steps matters. Each stands `ahead` meters ahead of the one under it, as nobody lands in the middle.
    const auto ride = [](bool topFirst, float ahead) {
        Game game;
        Scene& scene = game.scene();
        addFloor(scene);
        std::vector<EntityId> stack;
        for (int k = 0; k < 3; ++k) stack.push_back(scene.createEntity());
        // The stores hold them in either order, and the slots stay the same.
        for (int k = 0; k < 3; ++k) {
            const int level   = topFirst ? 2 - k : k;
            const EntityId id = stack[level];
            Transform at;
            at.position = {ahead * level, 1.8f * level + 0.9f, 0.0f};
            scene.add(id, at);
            Rigidbody body;
            body.mass = 70.0f;
            scene.add(id, body);
            Collider collider;
            collider.parts = {capsule(0.3f, 0.6f)};
            scene.add(id, collider);
            scene.add(id, CharacterController{});
        }
        bool stayed = true;
        game.run(360, [&](int frame) {
            if (frame == 60) controllerOf(scene, stack[0]).moveInput = {4.0f, 0.0f, 0.0f};
            if (frame < 60) return;
            for (size_t k = 1; k < stack.size(); ++k) stayed = stayed && controllerOf(scene, stack[k]).groundEntity == stack[k - 1];
        });
        CHECK(stayed);
        // Four and a half of the five seconds at 4 m/s, as it is up to speed in a tenth.
        CHECK(positionOf(scene, stack[0]).x > 18.0f);
        for (size_t k = 1; k < stack.size(); ++k) {
            CHECK_NEAR(positionOf(scene, stack[k]).x - positionOf(scene, stack[k - 1]).x, ahead, Physics::MAX_SINK);
        }
        return positionOf(scene, stack.back());
    };

    for (const float ahead : {0.0f, 0.05f}) {
        const glm::vec3 lowestFirst = ride(false, ahead);
        CHECK(ride(true, ahead) == lowestFirst);
    }
}

TEST("a character held to a face goes the way it is pushed, up to climbSpeed, hangs still otherwise, and falls once let go") {
    // How far it goes in a second on a face toward +Z.
    const auto climbed = [](const glm::vec3& input) {
        Game game;
        Scene& scene = game.scene();
        const EntityId climber = addCharacter(scene, {0.0f, 20.0f, 0.0f});
        glm::vec3 from(0.0f), to(0.0f);
        // It has its speed long before frame 30.
        game.run(120, [&](int frame) {
            if (frame == 30) from = positionOf(scene, climber);
            if (frame == 90) to = positionOf(scene, climber);
            if (frame >= 90) return;
            CharacterController& cc = controllerOf(scene, climber);
            cc.climbing    = true;
            cc.climbNormal = {0.0f, 0.0f, -1.0f};
            cc.moveInput   = input;
        });
        CHECK(bodyOf(scene, climber).linearVelocity.y < -1.0f);
        return to - from;
    };
    const float speed = CharacterController{}.climbSpeed;

    CHECK_NEAR(climbed(glm::vec3(0.0f)), glm::vec3(0.0f), 0.5e-3f);
    CHECK_NEAR(climbed({0.0f, 0.0f, 0.5f * speed}), glm::vec3(0.0f, 0.5f * speed, 0.0f), 0.05f);
    CHECK_NEAR(climbed({0.0f, 0.0f, 2.0f * speed}), glm::vec3(0.0f, speed, 0.0f), 0.05f);
    CHECK_NEAR(climbed({0.0f, 0.0f, -2.0f * speed}), glm::vec3(0.0f, -speed, 0.0f), 0.05f);
    const glm::vec3 along = climbed({speed, 0.0f, 0.0f});
    CHECK(along.x > 0.05f);
    CHECK_NEAR(along, glm::vec3(along.x, 0.0f, 0.0f), 0.05f);
}

TEST("a character knows what it stands on, and only one that steps off a drop too deep to climb is airborne, and lands once") {
    const float climbed = CharacterController{}.stepHeight;
    const float walk    = 3.0f;
    for (const bool deep : {false, true}) {
        const float height = deep ? 3.0f * climbed : climbed;
        Game game;
        Scene& scene = game.scene();
        const EntityId floor = addFloor(scene);
        const glm::vec3 half(2.0f, 0.5f * height, 2.0f);
        const EntityId block  = addBody(scene, {0.0f, half.y, 0.0f}, box(half), Physics::Motion::Static);
        const EntityId walker = addCharacter(scene, {0.0f, height, 0.0f});
        controllerOf(scene, walker).moveInput = {walk, 0.0f, 0.0f};
        const std::vector<LandingEvent>& landings = landingsIn(game);

        bool airborne = false, both = false, alike = true;
        std::vector<EntityId> stood;
        game.run(120, [&](int) {
            const CharacterController& c = controllerOf(scene, walker);
            airborne = airborne || c.airborne;
            both     = both || (c.airborne && c.grounded);
            alike    = alike && c.grounded == static_cast<bool>(c.groundEntity);
            if (c.grounded && (stood.empty() || stood.back() != c.groundEntity)) stood.push_back(c.groundEntity);
        });

        CHECK_NEAR(feetOf(scene, walker), 0.0f, 0.05f);
        CHECK(airborne == deep);
        CHECK(!both);
        CHECK(alike);
        CHECK(stood == std::vector<EntityId>({block, floor}));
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

TEST("an end that does not simulate a character knows what it stands on, and tells its walk from what carries it") {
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

    EntityId floor;
    client.forEach<Rigidbody>([&](EntityId id, Rigidbody& body) {
        if (body.motion == Physics::Motion::Static) floor = id;
    });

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
    CHECK(static_cast<bool>(floor));
    CHECK(walks.grounded);
    CHECK(walks.groundEntity == floor);
    CHECK_NEAR(walks.measuredSpeed, 3.0f, 0.02f);
    CHECK_NEAR(walks.groundVelocity, belt, 0.02f);
    CHECK_NEAR(stands.measuredSpeed, 0.0f, 0.02f);
}
