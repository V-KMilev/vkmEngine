#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;
struct EditorState;

/// What Copy and Cut took, written as a prefab's entities are (Prefab::writeEntities).
struct EntityClipboard {
    std::string                              entities;   ///< The document's list of entities. Each root has its world pose.
    std::vector<std::pair<size_t, EntityId>> roots;      ///< Each root's place in that list and its parent, null at the top of the scene.
    std::vector<EntityId>                    outside;    ///< What the copied entities refer to beyond themselves, by the numbers after the list's. Null for a part of a copied prefab instance, which the paste builds anew.
    uint64_t                                 world = 0;  ///< The Scene::epoch() in which the parents and what is outside mean something.
};

/**
 * @brief Keep a clipboard usable after Stop, when it was taken in the world that Play copied.
 *
 * A parent that is gone is forgotten, and so is what the copied entities refer to.
 *
 * @param state Holds the clipboard.
 * @param from  The world's epoch when Play began (PlaySnapshot::epochAtCapture).
 * @param scene The world that Stop brought back.
 */
void carryClipboard(EditorState& state, uint64_t from, const Scene& scene);

} // namespace Vkm::Engine
