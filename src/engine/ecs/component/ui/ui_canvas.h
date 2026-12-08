#pragma once

#include <cstdint>
#include <string>

#include "base/reflect/reflect.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;

/**
 * @brief The root of one layer of UI on the screen. The UIElements below it are laid out for a screen of referenceHeight, and scaled to the real view.
 */
struct UICanvas {
    static constexpr float REFERENCE_HEIGHT = 1080.0f;  ///< In pixels.

    float   referenceHeight = REFERENCE_HEIGHT;
    int32_t sortOrder       = 0;

    bool pausesGame = false;

    std::string toggleAction;

    /**
     * @brief How many screen pixels one reference pixel of a canvas takes.
     *
     * @param canvas     One with a referenceHeight of 0 or less has scale 1.
     * @param viewHeight In screen pixels.
     * @return The scale.
     */
    static float scaleIn(const UICanvas& canvas, float viewHeight) {
        return canvas.referenceHeight > 0.0f ? viewHeight / canvas.referenceHeight : 1.0f;
    }
};

/**
 * @brief Whether an entity above @p id has a UICanvas. Without one, an element is never drawn and takes no clicks.
 *
 * @param scene The scene that holds the entity.
 * @param id    The entity.
 * @return True when there is such an ancestor.
 */
bool hasCanvasAncestor(const Scene& scene, EntityId id);

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::UICanvas)
    VKM_F(referenceHeight, 1.0f, 8192.0f, "The height it is laid out at, scaled to the view's")
    VKM_F(sortOrder, -1000.0f, 1000.0f, "Higher draws on top across canvases")
    VKM_F(pausesGame, "While it shows, the world stands still, the cursor is free and the canvases under it hide")
    VKM_F(toggleAction, "An action whose press shows or hides it, such as Menu")
VKM_REFLECT_END()
