#include "harness/world.h"

#include <chrono>
#include <utility>

#include "core/frame/arrival/scene_change.h"
#include "core/frame_work.h"
#include "core/services.h"
#include "core/system.h"
#include "ecs/component/physics/collider.h"

#include "harness/check.h"

using namespace Vkm::Engine;

namespace Vkm::Test {

World::World()
    : World(std::make_unique<Services>())
{}

World::World(std::unique_ptr<Services> services)
    : FrameContext(*services)
    , m_services(std::move(services))
{}

World::~World() = default;

void World::tick(System& system, int ticks) {
    clock.setPaused(true);
    for (int i = 0; i < ticks; ++i) {
        clock.requestStep(1);
        clock.beginFrame();
        while (clock.consumeFixedStep()) {
            events.flush();
            system.fixedUpdate(*this);
        }
    }
    events.flush();
}

void beginWork(FrameContext& frame, float refresh) {
    frame.work.beginFrame(std::chrono::steady_clock::now(), refresh, frame.sceneChange.covered());
}

void awaitColliders(Scene& scene, const ResourceManager& resources) {
    const auto building = [&] {
        bool any = false;
        scene.forEach<Collider>([&](EntityId, const Collider& collider) {
            for (const ColliderPart& part : collider.parts) any = any || !colliderPartBuilt(scene, part);
        });
        return any;
    };
    const auto built = [&] {
        buildColliderTriangles(scene, resources);
        return !building();
    };
    // Every build ends (CollisionMeshes::request).
    WAIT_FOR(built());
}

} // namespace Vkm::Test
