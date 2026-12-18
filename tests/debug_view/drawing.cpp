// A scene's components as debug drawings.

#include <cstddef>

#include "debug/draw/debug_draw.h"
#include "ecs/component/light/light.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/scene/transform.h"
#include "system/debug_view/debug_view_system.h"
#include "system/visibility/visibility_system.h"

#include "harness/check.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

struct Drawn {
    World            frame;
    VisibilitySystem cull;
    DebugViewSystem  view;
    DebugDraw        draw;
    EntityId         eye;

    Drawn() {
        frame.chrome.viewport = {0, 0, 320, 180};
        frame.ctx.debug       = &draw;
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
        cull.update(frame.ctx);
        view.update(frame.ctx);
        draw.collect(1.0f / 60.0f, frame.scene.epoch());
        const size_t count = draw.lines().size();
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
