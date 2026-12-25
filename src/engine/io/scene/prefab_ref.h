#pragma once

#include <string>

namespace Vkm::Engine {

/**
 * @brief A prefab file, for a field that is set in the editor, such as a behavior's `PrefabRef impact;`.
 */
struct PrefabRef {
    std::string path;  ///< Relative to the project, e.g. "prefabs/impact.json". Empty for none.

    /// Whether this names no prefab.
    bool empty() const { return path.empty(); }
};

} // namespace Vkm::Engine
