#include "marker.h"

#include <algorithm>
#include <cmath>
#include <optional>

#include "match.h"

using namespace Vkm::Engine;

namespace Paintball {

namespace {

constexpr float SPREAD = 0.1f;  ///< How much a shot's sound varies.

constexpr float SPLAT_TURN = 2.39996f;  ///< The golden angle, in radians: how much further each splat turns about its face than the last, the same at every end.

} // namespace

void Marker::onFixedUpdate(float) {
    if (!pressed("Fire")) return;
    // Its player hears it at once, the others when the server's count reaches them.
    if (isMine() && !isReplaying()) playSound(shot, 1.0f, SPREAD);
    Match* match = findInScene<Match>();
    if (isAuthority() && match && !match->winner()) fire();
}

void Marker::onUpdate(float) {
    const Score* score = tryGet<Score>();
    const Paint* paint = tryGet<Paint>();
    if (!score || !paint) return;
    // Every shot since this end last looked, oldest first, as far back as the score keeps them.
    const size_t fired = std::min<size_t>(m_shots.rise(score->shots), score->latest.size());
    for (size_t back = fired; back > 0; --back) {
        showShot(score->latest[back - 1], score->shots - static_cast<uint32_t>(back - 1), paint->color);
    }

    if (Outline* outline = scene().tryGet<Outline>(findPartWith<Outline>())) {
        outline->color = glm::vec3(colorOf(paint->color));
    }
}

glm::vec4 Marker::colorOf(PaintColor color) const {
    switch (color) {
        case PaintColor::Red:    return glm::vec4(redColor, 1.0f);
        case PaintColor::Blue:   return glm::vec4(blueColor, 1.0f);
        case PaintColor::Green:  return glm::vec4(greenColor, 1.0f);
        case PaintColor::Yellow: return glm::vec4(yellowColor, 1.0f);
        case PaintColor::Count:  break;
    }
    return glm::vec4(redColor, 1.0f);
}

void Marker::fire() {
    Score* score = tryGet<Score>();
    if (!score) return;
    const glm::vec3 eye = HierarchyOperations::computeWorldMatrix(scene(), findPart(EYE))[3];
    const glm::vec3 aim = Math::computeForward(command().view);
    ++score->shots;
    score->latest.insert(score->latest.begin(), Shot{});
    if (score->latest.size() > Score::KEPT) score->latest.pop_back();
    Shot& judged = score->latest.front();
    judged.landed = eye + aim * range;

    const NetSession::Rewind rewound   = net().rewind(scene(), entity());
    const std::optional<RayHit> struck = cast(eye, aim, range);
    if (!struck) return;
    // A hit on a player is kept in that player's frame, so every end lays it there on them.
    glm::mat4 toFrame(1.0f);
    if (scene().has<Score>(struck->entity)) {
        ++score->hits;
        judged.struck   = struck->entity;
        judged.onPlayer = true;
        toFrame         = glm::inverse(HierarchyOperations::computeWorldMatrix(scene(), struck->entity));
    }
    judged.landed = toFrame * glm::vec4(struck->point, 1.0f);
    judged.normal = glm::mat3(toFrame) * struck->normal;
}

void Marker::showShot(const Shot& fired, uint32_t number, PaintColor color) {
    if (net().role() == NetRole::Server) return;
    if (!isMine()) playSound(shot, 1.0f, SPREAD);
    if (fired.normal == glm::vec3(0.0f)) return;
    // A player this end does not hold has nowhere to wear it.
    glm::mat4 frame(1.0f);
    if (fired.onPlayer) {
        if (!scene().has<Transform>(fired.struck)) return;
        frame = HierarchyOperations::computeWorldMatrix(scene(), fired.struck);
        playSoundAt(hit, frame * glm::vec4(fired.landed, 1.0f));
    }

    // Into the face. A floor's own up would be parallel to it.
    const glm::vec3 normal = glm::normalize(glm::mat3(frame) * fired.normal);
    const glm::vec3 up     = std::abs(normal.y) > 0.99f ? Math::WORLD_FORWARD : Math::WORLD_UP;
    Transform at;
    at.position = frame * glm::vec4(fired.landed, 1.0f);
    at.rotation = Math::lookRotation(-normal, up)
        * glm::angleAxis(SPLAT_TURN * static_cast<float>(number), Math::WORLD_FORWARD);
    const EntityId splatted = instantiate(splat, at, fired.onPlayer ? fired.struck : EntityId{});

    const glm::vec4 paint = colorOf(color);
    const EntityId  stain = HierarchyOperations::findInSelfOrDescendants<Decal>(scene(), splatted);
    if (Decal* decal = scene().tryGet<Decal>(stain)) decal->color = glm::vec3(paint);
    const EntityId burst = HierarchyOperations::findInSelfOrDescendants<ParticleEmitter>(scene(), splatted);
    if (ParticleEmitter* emitter = scene().tryGet<ParticleEmitter>(burst)) {
        for (Math::GradientKey& key : emitter->color.keys) key.color *= paint;
    }
}

} // namespace Paintball
