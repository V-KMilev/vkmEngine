#include "play/lamplighter.h"

#include <cmath>
#include <limits>

#include "core/clock.h"
#include "core/frame/arrival/scene_change.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/scene.h"
#include "io/project/project.h"
#include "system/async_loader/async_loader_system.h"

#include "harness/check.h"
#include "harness/watch.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using Vkm::Platform::Key;

namespace Vkm::Test {

namespace {

constexpr float NEARER = 0.05f;  ///< In meters. Less than this is no way made.
constexpr float STUCK  = 1.5f;   ///< Seconds without way made after which there is no way on.

const CharacterController* walkerOf(Scene& scene, EntityId* entity = nullptr) {
    const CharacterController* found = nullptr;
    scene.forEach<CharacterController>([&](EntityId id, const CharacterController& walker) {
        found = &walker;
        if (entity) *entity = id;
    });
    return found;
}

} // namespace

const Way SQUARE = {
    {Leg::Does::Lamp, {-11.0f, -2.0f}, POLE},
    {Leg::Does::Walk, {8.2f, -4.4f}, 0.7f},     // The foot of the balcony's stair.
    {Leg::Does::Lamp, {14.05f, -4.58f}, POLE},
    {Leg::Does::Walk, {8.7f, -4.4f}, 0.6f},
    {Leg::Does::Walk, {8.7f, 9.0f}, 1.0f},      // Past the stall.
    {Leg::Does::Lamp, {11.0f, 17.0f}, POLE},
    {Leg::Does::Lamp, {-11.0f, 17.0f}, POLE},
    {Leg::Does::Walk, {-3.4f, 20.4f}, 0.7f},    // Round the planter.
    {Leg::Does::Walk, {-1.5f, 21.2f}, 0.5f},    // Between the bollards.
    {Leg::Does::Lamp, {-2.3f, 26.5f}, POLE},
    {Leg::Does::Lamp, {2.3f, 40.7f}, POLE},
};

const Way HARBOR = {
    {Leg::Does::Walk, {-5.29f, 52.43f}, 1.6f},
    {Leg::Does::Walk, {-12.4f, 51.6f}, 0.7f},   // Along the boathouse.
    {Leg::Does::Hop,  {-13.9f, 49.8f}, 0.5f},   // A lower crate, from its side.
    {Leg::Does::Hop,  {-10.9f, 49.6f}, 0.6f},
    {Leg::Does::Lamp, {-9.4f, 49.6f}, POLE},    // On the roof.
    {Leg::Does::Walk, {-0.12f, 52.03f}, 1.0f},  // The quay.
    {Leg::Does::Walk, {-0.55f, 57.03f}, 0.66f}, // From here on past the pier's crates.
    {Leg::Does::Walk, {0.1f, 65.29f}, 0.81f},
    {Leg::Does::Lamp, {0.95f, 72.0f}, POLE},
    {Leg::Does::Walk, {-0.88f, 76.04f}, 2.2f},
    {Leg::Does::Lamp, {-0.95f, 82.0f}, 1.9f},   // Less than the pole's, past a lantern.
    {Leg::Does::Walk, {0.49f, 85.17f}, 0.81f},
    {Leg::Does::Lamp, {0.0f, 93.0f}, POLE},     // The lighthouse.
};

Lamplighter::Lamplighter(const Project& project)
    : Seat(project)
    , m_watch(watch(game()))
{
    // The host's pause would keep Escape from the game.
    game().clock().setGamePaused(true);
    frame();
    REQUIRE(until(1.0f, [&] { return menu() == "Main Menu"; }));
}

Lamplighter::~Lamplighter() = default;

void Lamplighter::frame() {
    bool ran = false;
    REQUIRE(game().engine().runUntil([&] {
        if (ran) return true;
        ran = true;
        CHECK(awaitAsyncLoads(game().resources()));
        awaitColliders(scene(), game().resources());
        if (menu().empty()) game().clock().requestStep(1);
        return false;
    }));
    if (seen) seen();
}

void Lamplighter::wait(float seconds) {
    until(seconds, [] { return false; });
}

bool Lamplighter::until(float most, const std::function<bool()>& done) {
    float left = most;
    while (true) {
        const SceneChange& change = m_watch.frame().sceneChange;
        const bool here = !change.covered() && !change.arrival().waiting();
        if (here && done()) return true;
        if (left <= 0.0f) return false;
        frame();
        if (here) left -= game().clock().fixedStep();
    }
}

std::string Lamplighter::menu() {
    const Name* name = scene().tryGet<Name>(topMenu(scene()));
    return name ? name->value : std::string();
}

void Lamplighter::tap(InputControl control) {
    hold(control);
    frame();
    hold(control, false);
    frame();
}

void Lamplighter::click(std::string_view path) {
    pointAt(path);
    frame();
    tap(Platform::MouseButton::Left);
    // The next frame lays out what the click opened.
    frame();
}

void Lamplighter::go(std::string_view path, std::string_view to) {
    click(path);
    if (!until(1.0f, [&] { return menu() == to; })) giveUp("'" + std::string(path) + "' leads to '" + menu() + "'");
}

void Lamplighter::playAlone(std::string_view row) {
    go("Main Menu/Levels", "Levels");
    go("Levels/" + std::string(row), "");
}

glm::vec3 Lamplighter::feet() {
    EntityId walker;
    REQUIRE(walkerOf(scene(), &walker));
    return scene().get<Transform>(walker).position;
}

bool Lamplighter::reach(const Leg& leg, bool sprint) {
    const bool lights = leg.does == Leg::Does::Lamp || leg.does == Leg::Does::Lantern;
    float nearest = std::numeric_limits<float>::max();
    float since   = 0.0f;
    bool came  = false;
    bool jumps = false;
    while (!came && since < STUCK) {
        const glm::vec3 at  = feet();
        const glm::vec2 way = leg.to - glm::vec2(at.x, at.z);
        const float away    = glm::length(way);
        came = away <= leg.within && (!lights || shows("HUD/Prompt"));
        if (came) break;

        look({way.x, 0.0f, way.y});
        jumps = leg.does == Leg::Does::Hop && !jumps && walkerOf(scene())->grounded;
        hold(Key::W);
        hold(Key::LeftShift, sprint);
        hold(Key::Space, jumps);
        frame();
        since += game().clock().fixedStep();
        if (away > nearest - NEARER) continue;
        nearest = away;
        since   = 0.0f;
    }
    for (const Key key : {Key::W, Key::LeftShift, Key::Space}) hold(key, false);
    return came;
}

void Lamplighter::walk(const Way& way, bool sprint) {
    for (const Leg& leg : way) {
        if (!reach(leg, sprint)) giveUp("no way on to " + show(leg.to) + " from " + show(feet()));
        if (leg.does == Leg::Does::Walk || leg.does == Leg::Does::Hop) continue;
        const char* count = leg.does == Leg::Does::Lamp ? "HUD/Lamps" : "HUD/Lanterns";
        const std::string before = words(count);
        tap(Key::E);
        if (!until(1.0f, [&] { return words(count) != before; })) giveUp("nothing was lit at " + show(leg.to) + " from " + show(feet()));
    }
}

void Lamplighter::throughTheGate() {
    walkTo({0.0f, 42.6f});
    look({0.0f, 0.0f, 1.0f});
    hold(Key::W);
    const bool there = until(5.0f, [&] { return words("HUD/Lamps") == "LAMPS 0 / 4"; });
    hold(Key::W, false);
    REQUIRE(there);
    frame();
}

} // namespace Vkm::Test
