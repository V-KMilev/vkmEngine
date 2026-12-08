#include "marker.h"

#include <algorithm>
#include <cmath>
#include <optional>

#include "base/math/random.h"
#include "ecs/component/effect/decal.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/physics/stance.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/render/outline.h"
#include "ecs/component/scene/transform.h"
#include "ecs/settings/physics_settings.h"

#include "ball.h"
#include "match.h"
#include "runner.h"
#include "view_model.h"

using namespace Vkm::Engine;

namespace Paintball {

namespace {

constexpr int   ARC_SEGMENTS = 8;      ///< The straight casts a ball's arc is judged by.
constexpr float SHOT_SPREAD  = 0.1f;   ///< How much a shot's sound varies.
constexpr float OUT_DIM      = 0.35f;  ///< An out player's outline, as a share of their paint.
constexpr float PULSE_SPEED  = 8.0f;   ///< How fast a protected player's outline pulses white, radians a second.

} // namespace

void Marker::onStart() {
    // Every end gives it, so the first snapshot finds it here.
    if (!has<Ammo>()) fill();
    m_jersey = findPart("Jersey");
    m_balls  = findPart("Balls");
    forEachPartWith<Outline>([this](EntityId part, Outline&) { m_outlines.push_back(part); });
}

void Marker::onFixedUpdate(float) {
    Ammo* ammo = tryGet<Ammo>();
    const Player* player = tryGet<Player>();
    const Match* match = findInScene<Match>();
    const double now = worldTime();
    if (isAuthority()) land(now);
    if (!ammo || !player || !isSimulated()) return;
    if (player->state == PlayerState::Out || (match && !match->live())) {
        ammo->reloadEnds = 0.0;
        return;
    }
    if (ammo->reloadEnds > 0.0 && now >= ammo->reloadEnds) {
        const int moved = reloadCount();
        ammo->hopper    += moved;
        ammo->pods      -= moved;
        ammo->reloadEnds = 0.0;
    }
    // One ball a press, no faster than `rate`, while the body holds it steady. An empty hopper clicks, and reloads.
    const bool ready = steady() && ammo->reloadEnds == 0.0 && now >= ammo->nextShot;
    if (pressed("Fire") && ready && ammo->hopper > 0) {
        --ammo->hopper;
        ammo->nextShot = now + 1.0 / rate;
        fire(now);
    } else if (pressed("Fire") && ready) {
        if (isMine()) playSound(dry);
        startReload(*ammo, now);
    }
    if (pressed("Reload")) startReload(*ammo, now);
}

void Marker::onUpdate(float) {
    const Player* player = tryGet<Player>();
    const Ammo*   ammo   = tryGet<Ammo>();
    const Shots*  shots  = tryGet<Shots>();
    if (!player || !ammo) return;
    // Every ball since this end last looked, oldest first, as far back as the Shots keep them. Its own player's end flew theirs at the press, and the server shows none.
    const size_t fired = shots ? std::min<size_t>(m_shots.rise(shots->count), shots->latest.size()) : 0;
    for (size_t back = fired; back > 0 && !isMine() && net().role() != NetRole::Server; --back) {
        playSound(shot, 1.0f, SHOT_SPREAD);
        fly(shots->latest[back - 1], player->paint);
    }
    if (isMine() && m_hits.rise(player->hits) > 0) playFlatSound(hit);
    // The others hear a reload as it starts. Its own player heard it at the press.
    if (!isMine() && ammo->reloadEnds > 0.0 && ammo->reloadEnds != m_reloadHeard) playSound(reload);
    m_reloadHeard = ammo->reloadEnds;
    // Back in, they wear none of the paint of the life before.
    if (player->taken < m_taken) {
        forEachPartWith<Decal>([this](EntityId paint, Decal&) { destroy(HierarchyOperations::parentOf(scene(), paint)); });
    }
    m_taken = player->taken;

    // The jersey, the balls and the outline in the player's paint: the outline dim while out, pulsing white while protected.
    if (Mesh* jersey = tryGet<Mesh>(m_jersey)) jersey->material = palette.jerseys.of(player->paint);
    if (Mesh* balls = tryGet<Mesh>(m_balls)) balls->material = palette.balls.of(player->paint);
    const glm::vec3 paint(palette.of(player->paint));
    const float pulse   = 0.5f + 0.5f * static_cast<float>(std::sin(worldTime() * PULSE_SPEED));
    const glm::vec3 rim = player->state == PlayerState::Out ? paint * OUT_DIM
        : player->state == PlayerState::Protected ? glm::mix(paint, glm::vec3(1.0f), pulse) : paint;
    for (const EntityId part : m_outlines) get<Outline>(part).color = rim;
}

bool Marker::steady() const {
    const CharacterController* walk = tryGet<CharacterController>();
    const Moves* moves = tryGet<Moves>();
    const bool settling = moves && worldTime() < moves->steadyAt;
    const bool moving   = axis("Move/Right") != 0.0f || axis("Move/Forward") != 0.0f;
    const bool crawling = walk && walk->stance == Stance::Prone && moving;
    return !settling && !crawling;
}

void Marker::fill() {
    getOrAdd<Ammo>() = {hopperHolds, podsHold};
}

int Marker::reloadCount() const {
    const Ammo& ammo = get<Ammo>();
    return std::min(hopperHolds - ammo.hopper, ammo.pods);
}

void Marker::startReload(Ammo& ammo, double now) {
    if (ammo.reloadEnds > 0.0 || reloadCount() <= 0) return;
    ammo.reloadEnds = now + reloadTime;
    if (isMine()) playSound(reload);
}

void Marker::fire(double now) {
    // A tick that is run again takes its round again, and has shown its shot.
    if (isReplaying()) return;
    Shot fired;
    {
        const NetSession::Rewind rewound = net().rewind(entity());
        Runner* runner = findBehavior<Runner>(entity());
        fired = judge(runner ? runner->eyeAtTick() : worldPosition(findPart(EYE)), aim(now) * speed);
    }
    if (isAuthority()) count(fired);
    // Its player sees and hears a press at once, at their own end.
    if (!isMine()) return;
    playSound(shot, 1.0f, SHOT_SPREAD);
    fly(fired, get<Player>().paint);
    if (ViewModel* view = findInScene<ViewModel>()) view->fired();
}

// The same at the shooter's end and the server's, as both draw it from the tick and the paint.
glm::vec3 Marker::aim(double now) {
    const CharacterController& walk = get<CharacterController>();
    const auto tick = static_cast<uint64_t>(std::llround(now / clock().fixedStep()));

    float cone = (spread + movingSpread * walk.measuredSpeed) * (walk.grounded ? 1.0f : airSpread);
    if (walk.stance == Stance::Prone)                            cone *= proneSpread;
    else if (walk.stance == Stance::Crouched && !walk.sliding()) cone *= crouchedSpread;
    if (held("Aim"))                                             cone *= aimedSpread;
    Math::Rng   draw(tick, static_cast<uint64_t>(get<Player>().paint));
    const float turn = draw.nextFloat(0.0f, glm::two_pi<float>());
    const float off  = glm::radians(cone) * std::sqrt(draw.nextFloat());
    const glm::vec3 local(std::sin(off) * std::cos(turn), std::sin(off) * std::sin(turn), -std::cos(off));
    return command().view * local;
}

// Along the arc, a segment at a time, to the first thing it strikes. On something that moves it is kept in that thing's frame, so every end lays the paint on it there.
Shot Marker::judge(const glm::vec3& from, const glm::vec3& velocity) {
    const glm::vec3 gravity = scene().physics().gravity;
    const float lost = range / speed;

    Shot fired;
    fired.from     = from;
    fired.velocity = velocity;
    fired.flight   = lost;
    fired.landed   = fired.at(lost, gravity);
    for (int segment = 0; segment < ARC_SEGMENTS; ++segment) {
        const float start = lost * static_cast<float>(segment) / ARC_SEGMENTS;
        const float end   = lost * static_cast<float>(segment + 1) / ARC_SEGMENTS;
        const glm::vec3 chord = fired.at(end, gravity) - fired.at(start, gravity);
        const std::optional<RayHit> struck = cast(fired.at(start, gravity), chord, glm::length(chord));
        if (!struck) continue;
        const Rigidbody* body = tryGet<Rigidbody>(struck->entity);
        fired.flight  = start + (end - start) * struck->distance / glm::length(chord);
        fired.struck  = struck->entity;
        fired.onMover = body && body->motion != Vkm::Physics::Motion::Static;
        const glm::mat4 toFrame = fired.onMover
            ? glm::inverse(HierarchyOperations::computeWorldMatrix(scene(), struck->entity))
            : glm::mat4(1.0f);
        fired.landed = toFrame * glm::vec4(struck->point, 1.0f);
        // A ball on a player the match does not count lays no paint.
        const Match* match = findInScene<Match>();
        const bool paints  = !has<Player>(struck->entity) || (match && match->counts(struck->entity));
        if (paints) fired.normal = glm::mat3(toFrame) * struck->normal;
        break;
    }
    return fired;
}

// The server's word, as the ball leaves. A ball on a player the match counts paints them as it gets there.
void Marker::count(const Shot& fired) {
    Player& player = get<Player>();
    Shots&  shots  = getOrAdd<Shots>();
    if (player.state == PlayerState::Protected) player.state = PlayerState::Playing;
    const bool paints = fired.normal != glm::vec3(0.0f);
    if (paints && has<Player>(fired.struck)) m_landing.push_back({fired.struck, worldTime() + fired.flight});
    if (fired.struck) events().emit(Struck{fired.struck, fired.flight});
    ++shots.count;
    shots.latest.insert(shots.latest.begin(), fired);
    if (shots.latest.size() > Shots::KEPT) shots.latest.pop_back();
}

// Each ball that has got there paints its player, unless another put them out first.
void Marker::land(double now) {
    Match* match = findInScene<Match>();
    const auto there = std::partition(m_landing.begin(), m_landing.end(), [&](const Landing& landing) {
        return now < landing.at;
    });
    for (auto landing = there; landing != m_landing.end() && match; ++landing) match->paint(landing->victim, entity());
    m_landing.erase(there, m_landing.end());
}

// From the marker this end shows: the one in view at its player's own end, else the one in its hands.
void Marker::fly(const Shot& fired, PaintColor paint) {
    ViewModel* view = isMine() ? findInScene<ViewModel>() : nullptr;
    const EntityId inHand = findPart(MUZZLE);

    const Transform at{view ? view->muzzle() : inHand ? worldPosition(inHand) : fired.from};
    Ball* flown = findBehavior<Ball>(instantiate(ball, at));
    if (flown) flown->fly(fired, at.position, palette.of(paint));
}

} // namespace Paintball
