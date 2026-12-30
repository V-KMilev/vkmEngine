#pragma once

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"
#include "base/reflect/enum_names.h"

#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset_ref.h"

namespace Vkm::Engine {

/**
 * @brief Where a mesh is drawn: in the eye, which is the scene camera of the frame, and in shadows and captures.
 *
 * The editor's free view draws every mesh.
 */
enum class SeenBy {
    All       = 0,  ///< In the eye, in shadows and in captures.
    AllButEye = 1,  ///< For the body of a first-person character. Its shadow falls on the world, and under the sun on no viewmodel mesh.
    EyeOnly   = 2,  ///< Without a shadow and in no capture, for arms or a weapon.

    /**
     * @brief Like EyeOnly, but with Camera::viewmodelFovY and in front of the world.
     *
     * It casts a shadow under the sun alone, on viewmodel meshes alone.
     */
    Viewmodel = 3,
    Count
};

/// Draws a mesh with a material at the entity.
struct Mesh {
    AssetRef<MeshAsset>     mesh;
    AssetRef<MaterialAsset> material;
    glm::vec3               color       = glm::vec3(1.0f);
    bool                    castShadows = true;
    SeenBy                  seenBy      = SeenBy::All;

    bool movable = true;
};

} // namespace Vkm::Engine

VKM_ENUM_NAMES(::Vkm::Engine::SeenBy, "All", "AllButEye", "EyeOnly", "Viewmodel")

VKM_REFLECT_BEGIN(::Vkm::Engine::Mesh)
    VKM_F(mesh)
    VKM_F(material)
    VKM_F(color, "Multiplies the material's albedo, so one material serves every color")
    VKM_F(castShadows)
    VKM_F(seenBy, "Who draws it through a scene camera; the editor's view draws all")
    VKM_F(movable, "Off for scenery that never moves: the renderer keeps its work, and reflections and baked light show it")
VKM_REFLECT_END()
