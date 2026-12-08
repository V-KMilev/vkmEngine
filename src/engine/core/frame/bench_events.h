#pragma once

#include <string>

namespace Vkm::Engine {

/**
 * @brief Fired as a bench (`--bench`) begins a view's run, in that view's world, once for each tier.
 *
 * Delivered on the EventBus's next flush, before the run is timed.
 *
 * A game sets up here what a view should find, such as every lamp lit. A later view in the same world finds it so too.
 */
struct BenchViewEvent {
    std::string view;  ///< Its name in bench.json.
};

} // namespace Vkm::Engine
