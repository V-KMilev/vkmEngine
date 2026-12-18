#pragma once

#include <vector>

#include "base/container/paged_array.h"
#include "core/frame/camera_data.h"
#include "core/frame/render_objects.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

/**
 * @brief VisibilitySystem's product each frame: the camera, every scene mesh, and which of them the camera sees.
 */
struct Visibility {
    RenderObjects objects;

    PagedArray<EntityId> entities;  ///< Per object, its entity. Beside the columns of `objects`, not in them, as the backend never reads it.

    uint32_t meshFirst = 0;  ///< The object the meshes begin at: the Mesh at index i of its storage is object meshFirst + i.

    CameraData camera;             ///< Meaningful while hasCamera.
    bool       hasCamera = false;  ///< A camera resolved on a frame that reads the world; without one `objects` lists nothing.

    EntityId cameraEntity{};  ///< The scene camera rendered through; empty for a host's free view (HostView) or no camera.
};

} // namespace Vkm::Engine
