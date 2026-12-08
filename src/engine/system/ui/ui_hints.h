#pragma once

#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;

/// Writes the line of each UIHint: the words of the hint at or above @p hovered, the element the pointer is over, and nothing in every other line.
void showHints(Scene& scene, EntityId hovered);

} // namespace Vkm::Engine
