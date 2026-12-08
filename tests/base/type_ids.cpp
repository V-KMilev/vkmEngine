// A type has one id in every module, and two private types that share a name have two.

#include "base/type_ids.h"

#include "harness/check.h"

namespace {

struct Local {};

} // namespace

TEST("a type named alike in two translation units' anonymous namespaces is two types, and a named type is one") {
    using namespace TypeIdProbe;
    using Vkm::Engine::typeId;

    const Seen there = seenByOtherUnit();
    CHECK(typeId<Local>() != there.local);
    CHECK(typeId<Named>() == there.named);
    CHECK(typeId<ZL1Cache>() == there.cache);
    CHECK(typeId<Sized<3>>() == there.sized);
    CHECK(typeId<Sized<4>>() != there.sized);
}
