// The other translation unit of the type-id test (type_ids.cpp).

#include "base/type_ids.h"

namespace {

struct Local {};

} // namespace

namespace TypeIdProbe {

Seen seenByOtherUnit() {
    using Vkm::Engine::typeId;
    return {typeId<Local>(), typeId<Named>(), typeId<ZL1Cache>(), typeId<Sized<3>>()};
}

} // namespace TypeIdProbe
