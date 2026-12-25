// A scene's components as debug drawings.

#include <cstddef>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include "base/math/aabb.h"
#include "base/math/axes.h"
#include "core/host_chrome.h"
#include "debug/draw/debug_draw.h"
#include "ecs/component/effect/decal.h"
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

TEST("a category of the scene's components is drawn only while it is shown, and never the camera the frame looks through") {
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
}

TEST("while the focus asks for it, only the focus draws its detail, as many lines as anyone's") {
    Drawn seen;
    const EntityId lamp = seen.at(glm::vec3(0.0f));
    seen.frame.scene.add(lamp, generateLight(LightType::Point));
    seen.draw.setShown(DebugCategory::Lights, true);
    const size_t reach = seen.lines();
    CHECK(reach > 0u);

    // All the detail of a point light is its reach.
    DebugFocus focus;
    focus.detailForFocusOnly = true;
    seen.draw.setFocus(focus);
    CHECK(seen.lines() == 0u);

    focus.entities = {lamp};
    focus.primary  = lamp;
    seen.draw.setFocus(focus);
    CHECK(seen.lines() == reach);
}

TEST("every decal is drawn, its box and the way it lays its material, and the selected one with the decals off too") {
    constexpr size_t DECAL = 12 + 1;
    Drawn seen;
    const EntityId left  = seen.at({-2.0f, 0.0f, 0.0f});
    const EntityId right = seen.at({2.0f, 0.0f, 0.0f});
    for (const EntityId id : {left, right}) seen.frame.scene.add(id, Decal{});
    DebugFocus focus;
    focus.detailForFocusOnly = true;
    focus.entities           = {left};
    focus.primary            = left;
    seen.draw.setFocus(focus);

    seen.draw.setShown(DebugCategory::Selection, true);
    CHECK(seen.lines() == DECAL);
    CHECK(seen.drawn.max.x < 0.0f);
    seen.draw.setShown(DebugCategory::Decals, true);
    CHECK(seen.lines() == 2 * DECAL);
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

TEST("a box goes round each entity in the focus: its mesh and those below it, in view or not, and none where no mesh is") {
    constexpr size_t BOX = 12;
    Drawn seen;
    Scene& scene = seen.frame.scene;
    Mesh cube;
    cube.mesh     = seen.frame.resources.add(engineShape(EngineShapes::CUBE), "test:cube");
    cube.material = seen.frame.resources.add(MaterialAsset{}, "test:plain");
    const EntityId table = seen.at({1.0f, 0.0f, 0.0f});
    const EntityId left  = seen.at({-2.0f, 0.0f, 0.0f});
    const EntityId right = seen.at({2.0f, 0.0f, 0.0f});
    const EntityId bare  = seen.at(glm::vec3(0.0f));
    for (const EntityId part : {left, right}) {
        scene.add(part, cube);
        HierarchyOperations::setParent(scene, part, table);
    }
    seen.draw.setShown(DebugCategory::Selection, true);
    const auto focusOn = [&](std::vector<EntityId> entities) {
        DebugFocus focus;
        focus.entities = std::move(entities);
        seen.draw.setFocus(std::move(focus));
        return seen.lines();
    };

    CHECK(focusOn({}) == 0u);
    CHECK(focusOn({bare}) == 0u);
    CHECK(focusOn({left}) == BOX);
    CHECK(seen.drawn.min == glm::vec3(-1.5f, -0.5f, -0.5f));
    CHECK(seen.drawn.max == glm::vec3(-0.5f, 0.5f, 0.5f));
    CHECK(focusOn({table, left}) == 2u * BOX);

    CHECK(focusOn({table}) == BOX);
    CHECK(seen.drawn.min == glm::vec3(-1.5f, -0.5f, -0.5f));
    CHECK(seen.drawn.max == glm::vec3(3.5f, 0.5f, 0.5f));
    for (const SeenBy seenBy : {SeenBy::EyeOnly, SeenBy::Viewmodel}) {
        scene.get<Mesh>(left).seenBy = seenBy;
        CHECK(focusOn({left}) == BOX);
    }
    scene.get<Mesh>(left).seenBy = SeenBy::All;
    // Past the cubes, the eye sees neither.
    scene.get<Transform>(seen.eye).position.z = -10.0f;
    CHECK(focusOn({table}) == BOX);
}
