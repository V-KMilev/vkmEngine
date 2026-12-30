#pragma once

#include <algorithm>
#include <cstdint>
#include <string>

#include <glm/vec2.hpp>

#include "base/reflect/reflect.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;

/**
 * @brief The root of one layer of UI on the screen.
 *
 * The UIElements below it are laid out for a screen of referenceHeight, and of referenceWidth where one is given, and scaled to the real view.
 */
struct UICanvas {
    static constexpr float REFERENCE_HEIGHT = 1080.0f;  ///< In pixels.

    float   referenceHeight = REFERENCE_HEIGHT;
    float   referenceWidth  = 0.0f;
    int32_t sortOrder       = 0;

    bool pausesGame = false;

    std::string toggleAction;
    std::string backAction;

    EntityId openedOver;  ///< The menu that openMenu() hid to show this one, which closeMenu() shows again. Not saved.

    /**
     * @brief How many screen pixels one reference pixel of a canvas takes.
     *
     * @param canvas   One with a referenceHeight of 0 or less has scale 1, or less in a view that is too narrow for its referenceWidth.
     * @param viewSize In screen pixels.
     * @return The scale.
     */
    static float scaleIn(const UICanvas& canvas, glm::vec2 viewSize) {
        const float byHeight = canvas.referenceHeight > 0.0f ? viewSize.y / canvas.referenceHeight : 1.0f;
        return canvas.referenceWidth > 0.0f ? std::min(byHeight, viewSize.x / canvas.referenceWidth) : byHeight;
    }
};

/**
 * @brief Whether an entity above @p id has a UICanvas.
 *
 * Without one, an element is never drawn and takes no clicks.
 *
 * @param scene The scene that holds the entity.
 * @param id    The entity.
 * @return True when there is such an ancestor.
 */
bool hasCanvasAncestor(const Scene& scene, EntityId id);

/**
 * @brief The menu on top: of the shown canvases with pausesGame, the one the UI draws last.
 *
 * @param scene The scene to look in.
 * @return The canvas, or a null id when no menu shows.
 */
EntityId topMenu(const Scene& scene);

/**
 * @brief Show a menu in place of the menu on top, which closing it shows again.
 *
 * @param scene The scene that holds the menu.
 * @param menu  A canvas. One already on top stays as it is.
 */
void openMenu(Scene& scene, EntityId menu);

/**
 * @brief Hide a menu, and show again the menu that openMenu() hid for it.
 *
 * @param scene The scene that holds the menu.
 * @param menu  A canvas.
 */
void closeMenu(Scene& scene, EntityId menu);

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::UICanvas)
    VKM_F(referenceHeight, 0.0f, 8192.0f, "The height it is laid out at, scaled to the view's; 0 draws it at its own size")
    VKM_F(referenceWidth, 0.0f, 8192.0f, "The width that it needs: in a view too narrow for it, all of it is drawn smaller; 0 looks at the height alone")
    VKM_F(sortOrder, -1000.0f, 1000.0f, "Higher draws on top across canvases")
    VKM_F(pausesGame, "While it shows, the world stands still, the cursor is free and the canvases under it hide")
    VKM_F(toggleAction, "An action whose press shows or hides it, such as Menu, unless another menu is on top")
    VKM_F(backAction, "An action whose press closes it while it is the menu on top, back to the menu it was opened over")
VKM_REFLECT_END()
