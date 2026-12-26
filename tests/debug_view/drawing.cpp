// A scene's components as debug drawings.

#include <cstddef>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include "base/math/aabb.h"
#include "base/math/axes.h"
#include "core/host_chrome.h"
#include "debug/draw/debug_draw.h"
#include "ecs/component/light/light.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "io/asset/engine_assets.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "system/debug_view/debug_view_system.h"
#include "system/hierarchy/hierarchy_system.h"
#include "system/visibility/visibility_system.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

struct Drawn {
    World            frame;
    HierarchySystem  hierarchy;
    VisibilitySystem cull;
    DebugViewSystem  view;
    DebugDraw        draw;
    EntityId         eye;
    Math::AABB       drawn;  ///< Around all that the last lines() drew.

    Drawn() {
        frame.chrome.viewport = {0, 0, 320, 180};
        frame.debug           = &draw;
        for (size_t c = 0; c < static_cast<size_t>(DebugCategory::Count); ++c) {
            draw.setShown(static_cast<DebugCategory>(c), false);
        }
        eye = at({0.0f, 0.0f, 10.0f});
        frame.scene.add(eye, Camera{});
    }

    EntityId at(const glm::vec3& position) {
        const EntityId id = frame.scene.createEntity();
        Transform pose;
        pose.position = position;
        frame.scene.add(id, pose);
        return id;
    }

    size_t lines() {
        beginWork(frame);
        hierarchy.update(frame);
        cull.update(frame);
        view.update(frame);
        draw.collect(1.0f / 60.0f, frame.scene.epoch());
        const size_t count = draw.lines().size();
        drawn = Math::AABB::empty();
        for (const DebugLine& line : draw.lines()) {
            drawn.expand(line.a);
            drawn.expand(line.b);
        }
        draw.endFrame();
        return count;
    }
};

} // namespace

TEST("a category of the scene's components is drawn while it is shown, else for the focus alone, and never the camera the frame looks through") {
    Drawn seen;
    const EntityId lamp = seen.at(glm::vec3(0.0f));
    seen.frame.scene.add(lamp, generateLight(LightType::Point));
    CHECK(seen.lines() == 0u);

    seen.draw.setShown(DebugCategory::Lights, true);
    CHECK(seen.lines() > 0u);

    // The frame looks through this camera, so it draws no frustum.
    seen.draw.setShown(DebugCategory::Lights, false);
    seen.draw.setShown(DebugCategory::Cameras, true);
    CHECK(seen.lines() == 0u);
    Camera off;
    off.active = false;
    seen.frame.scene.add(seen.at({5.0f, 0.0f, 0.0f}), off);
    CHECK(seen.lines() > 0u);

    seen.draw.setShown(DebugCategory::Cameras, false);
    seen.frame.scene.add(seen.at({50.0f, 0.0f, 0.0f}), generateLight(LightType::Point));
    seen.draw.setShown(DebugCategory::Selection, true);
    CHECK(seen.lines() == 0u);
    DebugFocus focus;
    focus.entities = {lamp};
    seen.draw.setFocus(focus);
    CHECK(seen.lines() > 0u);
    // Around the lamp in the focus, and nothing of the other.
    CHECK(glm::distance(seen.drawn.center(), glm::vec3(0.0f)) < 1e-3f);
}

TEST("a mesh collider is drawn by the edges of its shape, where the collider stands") {
    Drawn seen;
    ColliderPart part;
    part.shape  = ColliderShape::Mesh;
    part.mesh   = seen.frame.resources.add(engineShape(EngineShapes::CUBE), "test:cube");
    part.center = {0.0f, 1.0f, 0.0f};
    const EntityId crate = seen.at({3.0f, 0.0f, 0.0f});
    seen.frame.scene.get<Transform>(crate).rotation = glm::angleAxis(glm::quarter_pi<float>(), Math::WORLD_FORWARD);
    seen.frame.scene.add(crate, Collider{{part}});
    awaitColliders(seen.frame.scene, seen.frame.resources);

    seen.draw.setShown(DebugCategory::Colliders, true);
    size_t edges = 0;
    WAIT_FOR((edges = seen.lines()) > 0);
    CHECK(edges == 12u);
    // The cube stands on an edge, and its center lies as far to the side as up.
    const float half = glm::root_two<float>() * 0.5f;
    CHECK(glm::distance(seen.drawn.min, glm::vec3(3.0f, 0.0f, -0.5f)) < 1e-4f);
    CHECK(glm::distance(seen.drawn.max, glm::vec3(3.0f + 2.0f * half, 2.0f * half, 0.5f)) < 1e-4f);
}
