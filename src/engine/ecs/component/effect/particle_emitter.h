#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"
#include "base/reflect/enum_names.h"
#include "base/math/curve.h"
#include "base/math/float_range.h"
#include "ecs/component/render/mesh.h"
#include "resource/asset/texture_asset.h"
#include "resource/asset_ref.h"

namespace Vkm::Engine {

/// Where an emitter's particles are born and which way they leave, in the emitter's own frame.
enum class EmitShape : uint8_t {
    Point,       ///< At the origin, leaving in every direction.
    Sphere,      ///< In a ball of `radius`, leaving away from its center.
    Hemisphere,  ///< In the half of that ball above the XZ plane.
    Cone,        ///< On a disc of `radius` in the XZ plane, leaving up to `angle` away from +Y.
    Box,         ///< In a box of `halfExtents`, leaving up to `angle` away from +Y.
    Disc,        ///< On the disc of a cone, leaving away from its center in the XZ plane.
    Count
};

/// How a particle's color is added to the picture.
enum class ParticleBlend : uint8_t {
    Additive,    ///< Gives off its color. Above 1 it adds to the bloom.
    Alpha,       ///< Its color is an albedo, lit and shadowed by the scene.
    Distortion,  ///< Adds no color but bends the picture behind it.
    Count
};

/// The shape a particle is drawn as.
enum class ParticleRender : uint8_t {
    Billboard,  ///< A card that faces the view.
    Stretched,  ///< A card along the velocity, as long as `stretch` seconds of travel.
    Trail,      ///< A strip through the places of the last `trailLength` seconds.
    Count
};

/// Gives off particles that the CPU simulates: fire, smoke, sparks, impacts, trails, heat haze.
struct ParticleEmitter {
    static constexpr uint32_t MAX_PARTICLES = 50000;  ///< The most particles that an emitter holds, whatever its rates, its lifetime and its burst ask for.

    bool  emitting     = true;
    float rate         = 30.0f;
    float ratePerMeter = 0.0f;

    uint32_t burst        = 0;
    bool     burstOnStart = true;

    bool destroyWhenSpent = false;

    EmitShape shape       = EmitShape::Cone;
    float     radius      = 0.0f;
    float     angle       = glm::radians(25.0f);
    glm::vec3 halfExtents{0.5f};
    bool      fromSurface = false;

    Math::FloatRange lifetime{1.5f, 1.5f};
    Math::FloatRange speed{2.0f, 2.0f};
    float            inheritVelocity = 0.0f;
    float            follow          = 0.0f;
    glm::vec3        acceleration{0.0f, -2.0f, 0.0f};
    float            drag            = 0.0f;
    float            wind            = 1.0f;
    float            turbulence      = 0.0f;
    float            turbulenceScale = 1.0f;

    Math::FloatRange size{0.25f, 0.25f};
    Math::Curve      sizeOverLife{{{0.0f, 1.0f}, {1.0f, 0.08f}}};
    Math::Gradient   color{{{0.0f, {1.0f, 0.8f, 0.4f, 1.0f}}, {1.0f, {1.0f, 0.2f, 0.0f, 0.0f}}}};
    float            intensity = 1.0f;
    Math::FloatRange rotation{0.0f, 0.0f};
    Math::FloatRange spin{0.0f, 0.0f};
    float            softness  = 1.0f;

    ParticleBlend blend      = ParticleBlend::Additive;
    float         emission   = 0.0f;
    float         distortion = 0.03f;

    float     lightIntensity = 0.0f;
    glm::vec3 lightColor{1.0f, 0.6f, 0.3f};
    float     lightRadius    = 8.0f;

    ParticleRender render      = ParticleRender::Billboard;
    float          stretch     = 0.05f;
    float          trailLength = 0.3f;

    AssetRef<TextureAsset> texture;

    AssetRef<TextureAsset> normalMap;

    uint32_t sheetColumns = 1;
    uint32_t sheetRows    = 1;
    float    sheetFps     = 0.0f;
    bool     randomFrame  = false;
    bool     sheetBlend   = false;

    bool  collide       = false;
    float bounce        = 0.3f;
    float lifeLostOnHit = 0.0f;

    SeenBy seenBy = SeenBy::All;

    bool bursting = false;  ///< Set it to fire the burst. The engine clears it once the burst has fired. Not saved.
    bool started  = false;  ///< Whether burstOnStart has fired it. Not saved.
};

inline constexpr uint32_t PARTICLE_SHEET_SIDE_MAX = 16384;  ///< The width of the widest texture that the graphics API guarantees. Its square fits a uint32_t.

/**
 * @brief The columns or rows of a sheet, within their limits.
 *
 * A scene file may hold any number.
 *
 * @param side sheetColumns or sheetRows.
 * @return The number, clamped to 1..PARTICLE_SHEET_SIDE_MAX.
 */
inline uint32_t sheetSide(uint32_t side) {
    return std::clamp(side, 1u, PARTICLE_SHEET_SIDE_MAX);
}

/**
 * @brief How many frames an emitter's sheet has.
 *
 * @param emitter Its sheetColumns and sheetRows may have any value.
 * @return The frame count, at least 1.
 */
inline uint32_t sheetFrames(const ParticleEmitter& emitter) {
    return sheetSide(emitter.sheetColumns) * sheetSide(emitter.sheetRows);
}

/// Which frame of its sheet a particle shows, and how far it has faded into the next.
struct SheetFrame {
    uint32_t frame = 0;
    uint32_t next  = 0;
    float    blend = 0.0f;  ///< How much of `next` shows, 0 to 1. It is 0 unless sheetBlend is on.
};

/**
 * @brief The frame that a particle shows at an age.
 *
 * The sheet plays at sheetFps, or once over the life when that is 0.
 *
 * @param emitter  The emitter the particle came from.
 * @param age      Seconds since the particle was born.
 * @param lifetime How many seconds it lives.
 * @param start    The frame the particle was born on.
 * @return The two frames and the fade between them.
 */
inline SheetFrame sheetFrameAt(const ParticleEmitter& emitter, float age, float lifetime, uint32_t start) {
    const uint32_t frames = sheetFrames(emitter);
    const auto count = static_cast<float>(frames);
    const bool loops = emitter.sheetFps > 0.0f;
    float position = 0.0f;
    if (loops) {
        position = std::fmod(std::max(age * emitter.sheetFps, 0.0f), count);
    } else {
        const float share = lifetime > 0.0f ? std::clamp(age / lifetime, 0.0f, 1.0f) : 1.0f;
        position = share * (emitter.sheetBlend ? count - 1.0f : count);
    }
    // At the end of a life the share is one.
    const uint32_t ahead = std::min(static_cast<uint32_t>(position), frames - 1);
    const uint32_t after = loops ? (ahead + 1) % frames : std::min(ahead + 1, frames - 1);

    SheetFrame sheet;
    sheet.frame = (start + ahead) % frames;
    sheet.next  = (start + after) % frames;
    sheet.blend = emitter.sheetBlend && after != ahead ? position - static_cast<float>(ahead) : 0.0f;
    return sheet;
}

} // namespace Vkm::Engine

VKM_ENUM_NAMES(::Vkm::Engine::EmitShape, "Point", "Sphere", "Hemisphere", "Cone", "Box", "Disc")
VKM_ENUM_NAMES(::Vkm::Engine::ParticleBlend, "Additive", "Alpha", "Distortion")
VKM_ENUM_NAMES(::Vkm::Engine::ParticleRender, "Billboard", "Stretched", "Trail")

VKM_REFLECT_BEGIN(::Vkm::Engine::ParticleEmitter)
    VKM_F(emitting)
    VKM_F(rate, 0.0f, 5000.0f, "Particles a second")
    VKM_F(ratePerMeter, 0.0f, 1000.0f, "Particles a meter it travels, besides the rate: a trail behind a mover")
    VKM_F(burst, 0.0f, ParticleEmitter::MAX_PARTICLES, "Particles born at once, besides the rates")
    VKM_F(burstOnStart, "Fires the burst by itself as the emitter appears; off, it waits for a behavior to set bursting")
    VKM_F(destroyWhenSpent, "Once spent, the entity and everything under it go")
    VKM_F(shape, "Where particles are born, and which way they leave, in its own frame")
    VKM_F(radius, 0.0f, 100.0f, "The shape's radius")
    VKM_F(angle, 0.0f, 3.1416f, "The widest off +Y one leaves; 0 sends each straight up")
    VKM_F(halfExtents, 0.0f, 100.0f, "The box's half sizes")
    VKM_F(fromSurface, "Born on the shape's surface or rim, not inside it")
    VKM_F(lifetime, 0.01f, 60.0f, "How long each lives, picked between the two")
    VKM_F(speed, 0.0f, 200.0f, "How fast each leaves, picked between the two")
    VKM_F(inheritVelocity, 0.0f, 1.0f, "The share of the emitter's own velocity it is born with")
    VKM_F(follow, 0.0f, 1.0f, "How much of the emitter's way the living ones go along: near 1 for the flame of a torch in a hand")
    VKM_F(acceleration, -100.0f, 100.0f, "A world-space push on each, as gravity")
    VKM_F(drag, 0.0f, 50.0f, "It keeps exp(-drag) of its velocity through the air a second. The wind carries only what has some")
    VKM_F(wind, 0.0f, 1.0f, "How much of the scene's wind blows here: 1 in the open, 0 indoors. The drag carries them along with it")
    VKM_F(turbulence, 0.0f, 200.0f, "How hard the swirls push")
    VKM_F(turbulenceScale, 0.01f, 100.0f, "How far the swirls span")
    VKM_F(size, 0.0f, 50.0f, "Half a card's width at birth, picked between the two")
    VKM_F(sizeOverLife, 0.0f, 10.0f, "Multiplies the size it was born with")
    VKM_F(color, "Its color over its life; alpha fades it")
    VKM_F(intensity, 0.0f, 1000.0f, "Multiplies the color; past 1, what it gives off blooms")
    VKM_F(rotation, -6.2832f, 6.2832f, "How far each is turned at birth, about the view")
    VKM_F(spin, -62.832f, 62.832f, "How fast each turns")
    VKM_F(softness, 0.0f, 1.0f, "How softly it ends at a surface, and at the disc's edge: 1 soft, 0 hard")
    VKM_F(blend, "Additive for fire, Alpha for lit smoke, Distortion for heat haze")
    VKM_F(emission, 0.0f, 1.0f, "The share of its color an Alpha one gives off, as fire does; the rest is lit")
    VKM_F(distortion, 0.0f, 0.5f, "How far a Distortion one bends the view, in view heights")
    VKM_F(lightIntensity, 0.0f, 10000.0f, "Light each live particle gives off; 0 none, no shadow")
    VKM_F(lightColor, "The color of the light its particles give off")
    VKM_F(lightRadius, 0.1f, 200.0f, "How far the light reaches")
    VKM_F(render, "A card facing the view, stretched along its travel, or a trail")
    VKM_F(stretch, 0.0f, 2.0f, "Seconds of its travel it spans")
    VKM_F(trailLength, 0.01f, 10.0f, "Seconds it trails")
    VKM_F(texture, "What each particle shows, tinted by its color; none draws a soft disc")
    VKM_F(normalMap, "An Alpha one's normal map, frame for frame: each puff lit by its own folds, not as a ball")
    VKM_F(sheetColumns, 1.0f, PARTICLE_SHEET_SIDE_MAX, "The texture as a sheet of frames, read left to right from the top")
    VKM_F(sheetRows, 1.0f, PARTICLE_SHEET_SIDE_MAX, "The texture as a sheet of frames, read left to right from the top")
    VKM_F(sheetFps, 0.0f, 120.0f, "Frames a second, looping; 0 plays the sheet once a life")
    VKM_F(randomFrame, "Each particle starts on a frame of its own")
    VKM_F(sheetBlend, "Each frame fades into the next: a slow flipbook moves smoothly")
    VKM_F(collide, "Strikes the physics world's bodies, a ray each step")
    VKM_F(bounce, 0.0f, 1.0f, "The share of its speed into a surface it keeps")
    VKM_F(lifeLostOnHit, 0.0f, 1.0f, "The share of its whole life a strike takes; 1 ends it")
    VKM_F(seenBy, "Who draws its particles, as for a Mesh")
VKM_REFLECT_END()
