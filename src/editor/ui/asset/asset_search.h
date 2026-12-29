#pragma once

#include <string_view>

#include "io/asset/asset_names.h"
#include "ui/widgets/lists.h"

namespace Vkm::Engine {

/**
 * @brief Whether a list of assets shows the one called @p name.
 *
 * The coarser copies of a mesh are drawn in its place without being picked. So a list leaves them out until its search asks for one, as ":lod" does.
 *
 * @param name   The asset's whole name.
 * @param search What was typed in the list's search.
 */
inline bool listsAsset(std::string_view name, std::string_view search) {
    const std::string_view mesh = AssetName::levelSource(name);
    // A search that finds the mesh itself asks for no copy.
    const bool offered = mesh.empty() || !matchesFilter(mesh, search);
    return offered && matchesFilter(name, search);
}

} // namespace Vkm::Engine
