#pragma once

#include <string_view>

#include "ecs/component/render/lod.h"
#include "ui/widgets/lists.h"

namespace Vkm::Engine {

/**
 * @brief Whether a list of assets shows the one called @p name.
 *
 * A mesh's levels are made by the cook and given to an LOD by Generate Levels. So a list leaves them out until its search asks for a level, as ":lod" does.
 *
 * @param name    The asset's whole name.
 * @param search  What was typed in the list's search.
 * @param leveled The mesh whose levels are listed as any other asset is. Empty for none.
 */
inline bool listsAsset(std::string_view name, std::string_view search, std::string_view leveled = {}) {
    const std::string_view mesh = LOD::levelSource(name);
    // A search that finds the mesh itself asks for no level.
    const bool offered = mesh.empty() || mesh == leveled || !matchesFilter(mesh, search);
    return offered && matchesFilter(name, search);
}

} // namespace Vkm::Engine
