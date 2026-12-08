#include "loader.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <glm/gtc/constants.hpp>

#include "base/math/axes.h"
#include "base/math/damp.h"
#include "base/math/rotation.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/settings/physics_settings.h"
#include "system/animation/animation_events.h"

#include "marker.h"

using namespace Vkm::Engine;

namespace Paintball {

namespace {

constexpr float STEP     = 1.0f / 120.0f;  ///< Seconds a step of the balls lasts.
constexpr int   PASSES   = 8;              ///< Times a step parts what overlaps. More leaves a deep heap stiffer.
constexpr int   FILLING  = 40;             ///< Steps a filling with no reload takes, all in one frame.
constexpr float HAND     = 20.0f;          ///< How fast a hand passes a change of its speed on to the balls (Math::damp).
constexpr float LID_TIME = 0.1f;           ///< Seconds after which the lid has a tenth of its way left.

} // namespace

void Loader::onStart() {
    m_lid = findPart("Lid");
    EntityId up = HierarchyOperations::parentOf(scene(), entity());
    while (up && !has<Animator>(up)) up = HierarchyOperations::parentOf(scene(), up);
    m_arms = up;
    findSides();
    // The pod tips over the lid: its balls fall in now, and count in the hopper as the reload ends.
    subscribe([this](const AnimationEvent& event) {
        const Ammo* ammo     = tryGet<Ammo>(net().localEntity());
        const Marker* marker = findBehavior<Marker>(net().localEntity());
        if (event.entity != m_arms || event.marker != "pour" || !ammo || !marker || ammo->reloadEnds == 0.0) return;
        m_pouring = marker->reloadCount();
    });
}

void Loader::onUpdate(float dt) {
    const EntityId me = net().localEntity();
    const Ammo* ammo = tryGet<Ammo>(me);
    const Player* player = tryGet<Player>(me);
    const Marker* marker = findBehavior<Marker>(me);
    const Rigidbody* body = tryGet<Rigidbody>(me);
    if (!ammo || !player || !marker || !body || dt <= 0.0f) return;
    if (ammo->reloadEnds == 0.0) m_pouring = 0;
    openLid(m_pouring > 0, dt);

    // They fall as the body that carries them does, or a jump would leave them at the lid.
    const glm::vec3 pulled = pull(scene().physics().gravity * body->gravityScale, dt);
    // The hopper's share of a full loader, rounded up: its last ball is the last one here.
    const int held = std::min(ammo->hopper + m_pouring, marker->hopperHolds);
    const size_t wanted = static_cast<size_t>((full * held + marker->hopperHolds - 1) / marker->hopperHolds);
    m_owed += dt;
    // Balls that no reload pours, at a start or a return, are in before they are seen.
    if (m_pouring == 0 && m_balls.size() < wanted) m_owed += FILLING * STEP;
    for (; m_owed >= STEP; m_owed -= STEP) {
        match(wanted);
        step(pulled);
    }
    paintAll(marker->palette.balls, player->paint);
    const float along = m_owed / STEP;
    for (const Ball& one : m_balls) {
        Transform* shell = tryGet<Transform>(one.shell);
        if (shell) shell->position = glm::mix(one.before, one.at, along);
    }
}

glm::vec3 Loader::pull(const glm::vec3& gravity, float dt) {
    // Where the last frame drew it, which it reached in that frame's own time.
    const glm::mat4 world = resolvedWorldMatrix(scene(), entity(), get<Transform>());
    const glm::vec3 place(world[3]);
    const glm::vec3 velocity = m_place ? (place - *m_place) / m_frame : m_carried;
    m_place = place;
    m_frame = dt;
    glm::vec3 felt   = (velocity - m_carried) * Math::damp(HAND, dt);
    const float most = hardest * dt;
    const float size = glm::length(felt);
    if (size > most) felt *= most / size;
    m_carried += felt;
    return glm::conjugate(Math::worldRotationOf(world)) * (gravity - felt / dt);
}

void Loader::match(size_t wanted) {
    while (m_balls.size() > wanted) {
        const auto lowest = std::min_element(m_balls.begin(), m_balls.end(), [](const Ball& a, const Ball& b) {
            return a.at.y < b.at.y;
        });
        destroy(lowest->shell);
        m_balls.erase(lowest);
    }
    // A ring of as many as the mouth's width takes side by side, turned at random. They press aside what lies there.
    const float across = std::min(2.0f * ballRadius / mouthWidth, 1.0f);
    const float around = glm::two_pi<float>() / std::floor(glm::pi<float>() / std::asin(across));
    const float turned = m_draw.nextFloat(0.0f, glm::two_pi<float>());
    for (float angle = turned; angle < turned + glm::two_pi<float>() - 0.5f * around && m_balls.size() < wanted; angle += around) {
        const glm::vec3 at   = mouth + 0.5f * mouthWidth * glm::vec3(std::cos(angle), 0.0f, std::sin(angle));
        const EntityId shell = instantiate(ball, Transform{}, entity());
        if (!shell) return;
        get<Transform>(shell) = Transform{at};
        m_balls.push_back({shell, at, at, at, glm::vec3(0.0f, -pourSpeed, 0.0f)});
        m_paint.reset();
    }
}

void Loader::step(const glm::vec3& pull) {
    for (Ball& one : m_balls) {
        one.velocity += pull * STEP;
        one.before = one.at;
        one.at += one.velocity * STEP;
        one.aimed = one.at;
    }
    findNear();
    for (int pass = 0; pass < PASSES; ++pass) separate();
    // What pushed a ball from where it aimed presses it: friction takes that times its coefficient off its move, all of it where it lies still (Coulomb).
    for (Ball& one : m_balls) {
        const glm::vec3 moved = one.at - one.before;
        const float length = glm::length(moved);
        const float grip   = friction * glm::distance(one.at, one.aimed);
        one.at       = length > grip ? one.at - moved * (grip / length) : one.before;
        one.velocity = (one.at - one.before) / STEP;
    }
}

void Loader::findSides() {
    for (size_t a = 0; a < inside.size(); ++a) {
        for (size_t b = a + 1; b < inside.size(); ++b) {
            const glm::vec3 toB  = inside[b].middle - inside[a].middle;
            const float length   = glm::length(toB);
            const float narrower = inside[a].radius - inside[b].radius;
            // Else one holds the other.
            if (length > std::abs(narrower)) {
                const float along = narrower / length;
                m_cones.push_back({a, toB / length, along, std::sqrt(1.0f - along * along)});
            }
            for (size_t c = b + 1; c < inside.size(); ++c) {
                // The unit normal n with n . toB = a's radius - b's, and the same for c: a part in the plane of the three, and as much out of it as is left, either way.
                const glm::vec3 toC  = inside[c].middle - inside[a].middle;
                const glm::vec3 out  = glm::cross(toB, toC);
                const float square   = glm::dot(out, out);
                if (square == 0.0f) continue;
                const glm::vec3 within = (narrower * glm::cross(toC, out)
                                          + (inside[a].radius - inside[c].radius) * glm::cross(out, toB)) / square;
                const float left = 1.0f - glm::dot(within, within);
                if (left <= 0.0f) continue;
                for (const float side : {-1.0f, 1.0f}) m_flats.push_back(within + out * (side * std::sqrt(left / square)));
            }
        }
    }
}

void Loader::findNear() {
    // Past touching by half a radius: as far as a pass may push a ball toward another.
    const float reach = 2.5f * ballRadius;
    m_pairs.clear();
    m_walls.clear();
    for (size_t a = 0; a < m_balls.size(); ++a) {
        const glm::vec3 at = m_balls[a].at;
        for (size_t b = a + 1; b < m_balls.size(); ++b) {
            const glm::vec3 apart = at - m_balls[b].at;
            if (glm::dot(apart, apart) < reach * reach) m_pairs.emplace_back(a, b);
        }
        const auto lean = [&](const glm::vec3& normal) {
            float far = std::numeric_limits<float>::lowest();
            for (const Bulge& bulge : inside) far = std::max(far, glm::dot(normal, bulge.middle) + bulge.radius);
            const Wall wall{a, normal, far - ballRadius};
            if (glm::dot(normal, at) - wall.reach > -0.5f * ballRadius) m_walls.push_back(wall);
        };
        // The hull's nearest wall is on one of its spheres, on the cone over two of them, or a flat side over three.
        for (const Bulge& bulge : inside) {
            const glm::vec3 from = at - bulge.middle;
            if (from != glm::vec3(0.0f)) lean(glm::normalize(from));
        }
        for (const Cone& cone : m_cones) {
            const glm::vec3 from   = at - inside[cone.from].middle;
            const glm::vec3 across = from - cone.axis * glm::dot(from, cone.axis);
            if (across != glm::vec3(0.0f)) lean(cone.axis * cone.along + glm::normalize(across) * cone.out);
        }
        for (const glm::vec3& flat : m_flats) lean(flat);
    }
}

void Loader::separate() {
    const float touching = 4.0f * ballRadius * ballRadius;
    for (const auto& [a, b] : m_pairs) {
        const glm::vec3 apart = m_balls[a].at - m_balls[b].at;
        const float square    = glm::dot(apart, apart);
        if (square >= touching) continue;
        // Half of what they overlap, with the root's tangent where they touch in place of the root (Jakobsen 2001).
        const glm::vec3 half = apart * (touching / (square + touching) - 0.5f);
        m_balls[a].at += half;
        m_balls[b].at -= half;
    }
    for (const Wall& wall : m_walls) {
        glm::vec3& at    = m_balls[wall.index].at;
        const float past = glm::dot(wall.normal, at) - wall.reach;
        if (past > 0.0f) at -= wall.normal * past;
    }
}

void Loader::openLid(bool open, float dt) {
    m_open = glm::mix(m_open, open ? 1.0f : 0.0f, Math::damp(std::log(10.0f) / LID_TIME, dt));
    if (Transform* lid = tryGet<Transform>(m_lid)) {
        lid->rotation = glm::angleAxis(-glm::radians(lidTurn) * m_open, Math::WORLD_RIGHT);
    }
}

void Loader::paintAll(const PaintMaterials& each, PaintColor paint) {
    if (m_paint == paint) return;
    m_paint = paint;
    for (const Ball& one : m_balls) {
        if (Mesh* shell = tryGet<Mesh>(one.shell)) shell->material = each.of(paint);
    }
}

} // namespace Paintball
