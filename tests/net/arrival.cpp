// What a world's arrival spends on the session's taking it up (NetSession::setWorld): it names the world's entities and notes what was loaded, a block each, whatever the world's size.

#include <cstdint>

#include "ecs/scene.h"
#include "net/net_session.h"

#include "harness/check.h"
#include "harness/scratch.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr uint32_t FEW  = 1;
constexpr uint32_t MANY = 1u << 16;  // As many as a crowd places.

uint64_t takenUp(uint32_t entities) {
    World frame;
    for (uint32_t i = 0; i < entities; ++i) frame.scene.createEntity();
    const uint64_t before = allocations();
    frame.net.setWorld(0, frame.scene);
    return allocations() - before;
}

} // namespace

TEST("the session takes up a world of many entities in as many allocations as one of a single entity") {
    // The first pays what only a process's first does.
    takenUp(FEW);
    const uint64_t one = takenUp(FEW);
    CHECK(takenUp(MANY) == one);
}
