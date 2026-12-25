#pragma once

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"
#include "ecs/entity.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset_ref.h"

namespace Vkm::Engine {

class ResourceManager;
class Scene;

/**
 * @brief What a body sounds like underfoot, and every body below it that has none of its own.
 *
 * A character with Footsteps plays it. A terrain has one for each painted layer (Terrain::groundSounds).
 */
struct GroundSound {
    AssetRef<AudioClipAsset> step;
    AssetRef<AudioClipAsset> land;
};

/**
 * @brief What the ground sounds like at a point: on a terrain its strongest layer's entry there, where it has one, and otherwise the nearest GroundSound on the ground's entity or above it.
 *
 * @param scene     The scene that holds the ground.
 * @param resources Holds a terrain's asset.
 * @param ground    Such as CharacterController::groundEntity. May be null.
 * @param point     In world space. Only a terrain uses it.
 * @return Null when the ground has no sound.
 */
const GroundSound* groundSoundAt(
    const Scene& scene,
    const ResourceManager& resources,
    EntityId ground,
    const glm::vec3& point
);

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::GroundSound)
    VKM_F(step, "Played at each footstep on it; none is silent")
    VKM_F(land, "Played as a character lands on it; none is silent")
VKM_REFLECT_END()
