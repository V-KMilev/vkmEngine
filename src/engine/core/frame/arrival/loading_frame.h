#pragma once

#include <cstddef>
#include <cstdint>

#include <glm/glm.hpp>

#include "core/frame/arrival/arrival.h"
#include "core/frame/named_image.h"
#include "ecs/component/ui/ui_rect.h"

namespace Vkm::Engine {

/**
 * @brief What the loading screen draws under its steps and words (FrameContext::cover): its shade, a glow and a picture.
 *
 * Colors are as the display shows them.
 */
struct LoadingBackdrop {
    glm::vec4 shade{0.0f, 0.0f, 0.0f, 1.0f};
    glm::vec4 glow{0.0f};        ///< At its middle; it fades out by its reach. Alpha 0 for none.
    glm::vec2 glowMiddle{0.0f};  ///< In the viewport's pixels from its top left.
    glm::vec2 glowReach{1.0f};   ///< How far it reaches across and down, in pixels.
    bool      fills = false;     ///< Whether the picture fills the viewport, cropped about its middle; else it stands whole in pictureBox, about the box's middle.
    UIRect    pictureBox;        ///< In the viewport's pixels from its top left.
    glm::vec4 tint{1.0f};        ///< Multiplies the picture.

    NamedImage picture;  ///< The one the backend holds: it reads it as soon as it is named, shown or not, and lets the one before it go.
};

/**
 * @brief What the loading screen shows this frame, or nothing: the arrival, faded in and out by LoadingSystem.
 */
struct LoadingFrame : Arrival {
    float opacity = 0.0f;  ///< 0..1; 0 shows nothing.
    float content = 0.0f;  ///< 0..1: how far the screen's content has come in after a splash, and once its picture is up.

    LoadingBackdrop backdrop;

    bool isShowing() const { return opacity > 0.0f; }

    /// Whether it hides the whole frame (SceneChange::covered).
    bool covers() const { return opacity >= 1.0f; }
};

/// The words @p stage is said in, as "Compiling shaders".
const char* stageWords(Arrival::Stage stage);

/**
 * @brief The arrival in one line: the words of the stage the world is at, and its count, as "Compiling shaders 34 / 80".
 *
 * @param arrival What it says.
 * @param line  Written, cut short at @p size.
 * @param size  The bytes @p line holds.
 */
void statusLine(const Arrival& arrival, char* line, size_t size);

} // namespace Vkm::Engine
