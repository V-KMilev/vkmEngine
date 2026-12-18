#pragma once

#include <string>

#include "ui/widgets/fields.h"

namespace Vkm::Engine {

/**
 * @brief The name shown for a physics layer, which has none of its own.
 *
 * @param bit The layer's bit, from 0.
 * @return "Layer <bit + 1>".
 */
std::string physicsLayerName(int bit);

/**
 * @brief Draw a combo that picks the one physics layer a body is on, or None.
 *
 * @param layer A mask with one bit set, or 0 for none. Written on a pick.
 * @param mixed Not 0 when the selection's layers differ. Picking the active entity's own layer then counts as a change.
 * @return Whether a pick changed the layer.
 */
bool layerCombo(int* layer, MixedParts mixed);

/**
 * @brief Draw a combo with a checkbox for each physics layer that a body collides with.
 *
 * @param mask  One bit for each layer. Written as the boxes are ticked.
 * @param mixed Not 0 when the selection's masks differ. Picking the active entity's own "Everything" or "Nothing" then counts as a change.
 * @return Whether the mask changed.
 */
bool layerMaskCombo(int* mask, MixedParts mixed);

} // namespace Vkm::Engine
