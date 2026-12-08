#pragma once

// What the two translation units of the type-id test share.

#include "base/container/type_id.h"

namespace TypeIdProbe {

struct Named {};

/// Its name begins like the Itanium ABI's mark of internal linkage.
struct ZL1Cache {};

template<int N>
struct Sized {};

/**
 * @brief The ids that the other translation unit got.
 */
struct Seen {
    Vkm::Engine::TypeId local = 0;  ///< Of its own `Local`, which each unit has in an anonymous namespace.
    Vkm::Engine::TypeId named = 0;
    Vkm::Engine::TypeId cache = 0;
    Vkm::Engine::TypeId sized = 0;  ///< Of Sized<3>.
};

/// Asks the other translation unit.
Seen seenByOtherUnit();

} // namespace TypeIdProbe
