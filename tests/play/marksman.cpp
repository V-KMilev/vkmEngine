#include "play/marksman.h"

#include <limits>

#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "ecs/settings/physics_settings.h"
#include "net/net_session.h"
#include "system/physics/query.h"

#include "harness/bodies.h"

#include "play/paintball_types.h"

using namespace Vkm::Engine;
using Paintball::Ammo;
using Paintball::Player;
using Paintball::PlayerState;
using Vkm::Platform::Key;

namespace Vkm::Test {

namespace {

constexpr float     BALL_SPEED = 85.0f;                ///< The marker's, in m/s.
constexpr glm::vec3 CHEST      = {0.0f, 1.15f, 0.0f};  ///< Above the feet, where it aims.
constexpr glm::vec3 POD_BOX    = {0.0f, 0.0f, 0.0f};
constexpr int       LOW        = 10;                   ///< Balls in the hopper at which it reloads, and in the pods at which it fetches more.
constexpr int       LOOK       = 6;                    ///< Frames from one look to the next, and from one press to the next, as one ball leaves a press.
constexpr int       WAY        = 5 * LOOK;             ///< Frames for which it follows a way before it finds another, as those it hunts move.
constexpr float     PASSED     = 0.5f;                 ///< How near it passes a point of its way, in meters.

} // namespace

Marksman::Marksman(Yard& yard, size_t which)
    : m_yard(yard)
    , m_seat(yard.player(which))
{}

void Marksman::press(const Keys& keys) {
    ++m_frame;
    m_seat.hold(Key::W, keys.run);
    m_seat.hold(Key::LeftShift, keys.run);
    m_seat.hold(Key::R, keys.reload);
    m_seat.hold(Platform::MouseButton::Left, keys.fire);
}

EntityId Marksman::me() { return m_seat.game().engine().net().localEntity(); }

// @p seen asks for one with nothing in the way.
EntityId Marksman::nearest(bool seen) {
    Scene& scene = m_seat.scene();
    const glm::vec3 eye = m_seat.eye();
    QueryFilter cover;
    cover.hitDynamic = false;
    EntityId best;
    float least = std::numeric_limits<float>::max();
    scene.forEach<Player, Transform>([&](EntityId id, const Player& player, const Transform& at) {
        const glm::vec3 way = at.position + CHEST - eye;
        const float away    = glm::length(way);
        if (id == me() || player.state == PlayerState::Out || away >= least) return;
        if (seen && raycast(scene, eye, way, away, cover)) return;
        least = away;
        best  = id;
    });
    return best;
}

// Over them by what the ball falls on its way.
void Marksman::aimAt(EntityId player) {
    Scene& scene = m_seat.scene();
    const glm::vec3 to = positionOf(scene, player) + CHEST - m_seat.eye();
    const float flight = glm::length(to) / BALL_SPEED;
    m_seat.look(to - 0.5f * scene.physics().gravity * flight * flight);
}

void Marksman::runTo(const glm::vec3& to) {
    const glm::vec3 at = positionOf(m_seat.scene(), me());
    if (m_way.empty() || m_frame % WAY == 0) m_way = m_yard.ground().way(at, to);
    const auto from = [&](const glm::vec3& point) { return glm::vec3(point.x - at.x, 0.0f, point.z - at.z); };
    while (!m_way.empty() && glm::length(from(m_way.front())) < PASSED) m_way.erase(m_way.begin());
    if (!m_way.empty()) m_seat.look(from(m_way.front()));
    press({!m_way.empty(), false, false});
}

void Marksman::play() {
    Scene& scene = m_seat.scene();
    const Player* mine = scene.tryGet<Player>(me());
    const Ammo* ammo = scene.tryGet<Ammo>(me());
    if (!mine || !ammo) return rest();

    const bool pressing = m_frame % LOOK < LOOK / 2;
    // It tries to go on, which the game should not let it.
    if (mine->state == PlayerState::Out) return press({true, pressing, false});

    if (m_frame % LOOK == 0) m_target = nearest(true);
    const Player* target = scene.tryGet<Player>(m_target);
    if (target && target->state != PlayerState::Out) {
        m_way.clear();
        aimAt(m_target);
        return press({false, pressing, false});
    }
    const EntityId prey = nearest(false);
    if (ammo->pods < LOW) runTo(POD_BOX);
    else if (prey) runTo(positionOf(scene, prey));
    else rest();
    m_seat.hold(Key::R, ammo->hopper < LOW && pressing);
}

} // namespace Vkm::Test
