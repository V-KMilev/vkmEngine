// The editor's view: it flies, orbits, turns orthographic and frames what is selected.

#include <cmath>
#include <vector>

#include "actions/create_entity.h"
#include "actions/edit_actions.h"
#include "actions/editor_commands.h"
#include "base/math/aabb.h"
#include "base/math/rotation.h"
#include "core/clock.h"
#include "core/frame/host_view.h"
#include "core/frame/visibility.h"
#include "ecs/component/render/camera.h"
#include "ecs/hierarchy_operations.h"
#include "vkm_platform/input/input_state.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Platform;
using namespace Vkm::Engine::EditorActions;

namespace {

struct Flying : Bench {
    glm::vec2 cursor{640.0f, 360.0f};

    Flying() {
        frame.clock.setPaused(true);
        frame.clock.beginFrame();
    }

    InputState& hand() { return frame.device; }

    void step(const glm::vec2& move = glm::vec2(0.0f)) {
        cursor += move;
        hand().moveTo(cursor.x, cursor.y);
        frame.clock.requestStep(1);
        frame.clock.beginFrame();
        while (frame.clock.consumeFixedStep()) {}
        frame.input.update(hand(), frame.chrome.capturePointer, frame.chrome.captureKeyboard);
        view.update(frame);
        hand().endFrame();
    }

    int second() const { return static_cast<int>(1.0f / frame.clock.fixedStep() + 0.5f); }

    glm::vec3 forward() const {
        return Math::computeForward(Math::fromYawPitch(view.viewpoint().yaw, view.viewpoint().pitch));
    }
};

EditorViewpoint at(const glm::vec3& position) {
    EditorViewpoint viewpoint;
    viewpoint.position = position;
    return viewpoint;
}

} // namespace

TEST("the view flies only while the right button is held, orbits what it is on, and writes nothing in the scene") {
    Flying flying;
    openProject();
    flying.view.setViewpoint(at({0.0f, 0.0f, 0.0f}));
    const float speed = flying.view.settings().moveSpeed;

    flying.hand().setKey(Key::W, true);
    for (int frame = 0; frame < flying.second(); ++frame) flying.step();
    CHECK(flying.view.viewpoint().position == glm::vec3(0.0f));

    flying.hand().setButton(MouseButton::Right, true);
    for (int frame = 0; frame < flying.second(); ++frame) flying.step();
    CHECK_NEAR(flying.view.viewpoint().position, glm::vec3(0.0f, 0.0f, -speed), 1e-3f);
    // While it flies it holds the cursor, which the editor then hides (EditorSystem's hold).
    CHECK(flying.view.isNavigating());

    flying.hand().setKey(Key::W, false);
    flying.hand().setKey(Key::D, true);
    flying.hand().setKey(Key::LeftShift, true);
    for (int frame = 0; frame < flying.second(); ++frame) flying.step();
    const float boost = flying.view.settings().speedBoost;
    CHECK_NEAR(flying.view.viewpoint().position, glm::vec3(speed * boost, 0.0f, -speed), 1e-3f);

    flying.step({200.0f, 0.0f});
    CHECK(flying.forward().x > 0.1f);

    flying.hand().setButton(MouseButton::Right, false);
    flying.step();
    CHECK(!flying.view.isNavigating());

    // Alt and a left drag orbit.
    flying.hand().setKey(Key::D, false);
    flying.hand().setKey(Key::LeftShift, false);
    const glm::vec3 focus(5.0f, 1.0f, -3.0f);
    flying.view.setViewpoint(at({5.0f, 1.0f, 9.0f}));
    flying.view.focusOn(focus, 12.0f, 0.0f);
    flying.step();
    flying.hand().setKey(Key::LeftAlt, true);
    flying.hand().setButton(MouseButton::Left, true);
    for (int frame = 0; frame < 20; ++frame) flying.step({25.0f, -8.0f});
    flying.hand().setButton(MouseButton::Left, false);
    flying.step();
    const glm::vec3 position = flying.view.viewpoint().position;
    CHECK(glm::length(position - glm::vec3(5.0f, 1.0f, 9.0f)) > 5.0f);
    CHECK_NEAR(glm::length(position - focus), 12.0f, 1e-3f);
    CHECK_NEAR(position + flying.forward() * 12.0f, focus, 1e-3f);

    CHECK(flying.frame.scene.entityCount() == 0u);
    CHECK(!flying.desk.state.document.commands.isDirty());
}

TEST("orthographic shows the focus the size perspective did, either way, and a view down an axis turns back when turned") {
    Flying flying;
    openProject();
    CameraControllerSystem& view = flying.view;
    view.setViewpoint(at({0.0f, 0.0f, 0.0f}));
    view.focusOn(glm::vec3(0.0f, 0.0f, -10.0f), 10.0f, 0.0f);
    flying.step();
    const float halfHeight = std::tan(view.fieldOfView() * 0.5f);

    // The eye stays, and the view is as tall at the focus as perspective showed it.
    const glm::vec3 eye = view.viewpoint().position;
    view.setOrthographic(true);
    CHECK(view.viewpoint().position == eye);
    CHECK_NEAR(view.viewpoint().orthoHeight, 10.0f * halfHeight, 1e-4f);

    // Zoomed in to half the size, the eye moves to where perspective shows the focus at that size.
    EditorViewpoint zoomed = view.viewpoint();
    zoomed.orthoHeight *= 0.5f;
    view.setViewpoint(zoomed);
    view.setOrthographic(false);
    CHECK(!view.isOrthographic());
    CHECK_NEAR(view.viewpoint().focus, 5.0f, 1e-3f);
    CHECK_NEAR(view.viewpoint().position, glm::vec3(0.0f, 0.0f, -5.0f), 1e-3f);

    // A view down an axis stays orthographic while it only flies. Turning it makes it perspective again.
    view.viewAlongAxis(glm::vec3(0.0f), glm::vec3(1.0f, 0.0f, 0.0f), 10.0f, 1.0f);
    CHECK(view.isOrthographic());
    flying.hand().setButton(MouseButton::Right, true);
    flying.hand().setKey(Key::W, true);
    flying.step();
    CHECK(view.isOrthographic());
    flying.hand().setKey(Key::W, false);
    const EditorViewpoint kept = view.viewpoint();
    flying.step({40.0f, 0.0f});
    CHECK(!view.isOrthographic());

    // It does so too once its scene is left and opened again. A scene first seen is in perspective.
    view.startFrom(flying.desk.scene());
    view.setViewpoint(kept);
    CHECK(view.isOrthographic());
    flying.step({40.0f, 0.0f});
    CHECK(!view.isOrthographic());
    view.setViewpoint(kept);
    view.startFrom(flying.desk.scene());
    CHECK(!view.isOrthographic());
}

TEST("Frame puts all that is selected in view, be it tiny or huge, and with nothing selected all that is drawn") {
    Flying flying;
    openProject();
    Desk& desk = flying.desk;
    desk.state.project.open = true;
    const auto frame = [&] {
        flying.view.setViewpoint(at({0.0f, 0.0f, 0.0f}));
        REQUIRE(runCommand(desk.ec, EditorCommand::Frame));
        return flying.view.viewpoint().position + flying.forward() * flying.view.viewpoint().focus;
    };

    Visibility drawn;
    drawn.objects.bounds.push_back(Math::AABB{{-10.0f, 0.0f, -32.0f}, {-8.0f, 2.0f, -30.0f}});
    drawn.objects.bounds.push_back(Math::AABB{{12.0f, 0.0f, -32.0f}, {14.0f, 2.0f, -30.0f}});
    drawn.objects.scene = {0, 1};
    drawn.entities.assign(2, EntityId{});
    flying.frame.visibility = &drawn;
    // Also from where the camera sees one of them or none, as F is the way back to them.
    for (const std::vector<uint32_t>& seen : std::vector<std::vector<uint32_t>>{{0, 1}, {0}, {}}) {
        drawn.objects.visible = seen;
        CHECK_NEAR(frame(), glm::vec3(2.0f, 1.0f, -31.0f), 1e-3f);
    }

    std::vector<EntityId> cubes;
    for (const float x : {-10.0f, 14.0f}) {
        cubes.push_back(createEntity(desk.ec, EntityKind::Cube, {}));
        desk.scene().get<Transform>(cubes.back()).position = {x, 2.0f, -30.0f};
    }
    desk.state.document.selection.select(cubes[0]);
    desk.state.document.selection.add(cubes[1]);
    CHECK_NEAR(frame(), glm::vec3(2.0f, 2.0f, -30.0f), 1e-3f);
    const glm::vec3 eye   = flying.view.viewpoint().position;
    const float halfAngle = flying.view.fieldOfView() * 0.5f;
    for (const EntityId cube : cubes) {
        const glm::vec3 center = desk.scene().get<Transform>(cube).position;
        for (int corner = 0; corner < 8; ++corner) {
            const glm::vec3 point = center + glm::vec3(
                corner & 1 ? 0.5f : -0.5f,
                corner & 2 ? 0.5f : -0.5f,
                corner & 4 ? 0.5f : -0.5f
            );
            const float off = std::acos(glm::dot(glm::normalize(point - eye), flying.forward()));
            CHECK(off < halfAngle);
        }
    }

    // All of it is between the near and the far plane.
    const glm::vec3 place(40.0f, 0.0f, -70.0f);
    const auto framedFrom = [&](EntityId entity, float radius) {
        desk.state.document.selection.select(entity);
        frame();
        flying.step();
        REQUIRE(flying.frame.hostView);
        const HostView& seen = *flying.frame.hostView;
        const float away     = glm::length(seen.position - place);
        CHECK(away - radius > seen.camera.zNear);
        CHECK(away + radius < seen.camera.zFar);
        return away;
    };
    for (const float side : {0.02f, 8.0f, 8000.0f}) {
        const EntityId cube = createEntity(desk.ec, EntityKind::Cube, {});
        Transform& pose     = desk.scene().get<Transform>(cube);
        pose.position = place;
        pose.scale    = glm::vec3(side);
        framedFrom(cube, side * std::sqrt(0.75f));
    }

    // A lamp has no size. The view does not back away from it.
    const EntityId lamp = createEntity(desk.ec, EntityKind::PointLight, {});
    desk.scene().get<Transform>(lamp).position = place;
    CHECK(framedFrom(lamp, 0.0f) > 0.5f);
    flying.view.setViewpoint(at(place + glm::vec3(0.0f, 0.0f, 0.5f)));
    REQUIRE(runCommand(desk.ec, EditorCommand::Frame));
    CHECK_NEAR(glm::length(flying.view.viewpoint().position - place), 0.5f, 1e-4f);
}

TEST("a scene a hundred times smaller or larger is framed, copied in and added to as one of any size is") {
    struct Seen {
        glm::vec3 eye, copy, lamp;
    };
    const auto worked = [](float scale) {
        Flying flying;
        openProject();
        Desk& desk = flying.desk;
        desk.state.project.open = true;
        const EntityId box = createEntity(desk.ec, EntityKind::Cube, {});
        Transform& pose    = desk.scene().get<Transform>(box);
        pose.position = glm::vec3(4.0f, 2.0f, -30.0f) * scale;
        pose.scale    = glm::vec3(3.0f, 1.0f, 1.0f) * scale;
        desk.state.document.selection.select(box);
        flying.view.setViewpoint(at(glm::vec3(0.0f, 1.0f, 3.0f) * scale));
        REQUIRE(runCommand(desk.ec, EditorCommand::Frame));

        Seen seen;
        seen.eye = flying.view.viewpoint().position / scale;
        duplicateSelection(desk.ec);
        seen.copy = desk.scene().get<Transform>(desk.state.document.selection.active()).position / scale;

        // Looking up, the view meets no ground.
        EditorViewpoint up = flying.view.viewpoint();
        up.pitch = 1.0f;
        flying.view.setViewpoint(up);
        desk.state.shell.viewAim = flying.view.aim(desk.scene());
        const EntityId lamp = createEntity(desk.ec, EntityKind::PointLight, desk.state.shell.viewAim);
        seen.lamp = desk.scene().get<Transform>(lamp).position / scale;
        return seen;
    };
    const Seen usual = worked(1.0f);
    CHECK_NEAR(usual.copy, glm::vec3(7.0f, 2.0f, -30.0f), 1e-4f);
    for (const float scale : {0.01f, 100.0f}) {
        const Seen other = worked(scale);
        CHECK_NEAR(other.eye, usual.eye, 1e-2f);
        CHECK_NEAR(other.copy, usual.copy, 1e-2f);
        CHECK_NEAR(other.lamp, usual.lamp, 1e-2f);
    }
}

TEST("a view that is held still, stood down or looking through a scene camera does not move, nor does that camera") {
    Flying flying;
    openProject();
    Desk& desk = flying.desk;
    const EntityId camera = createEntity(desk.ec, EntityKind::Camera, {});
    const Transform pose = desk.scene().get<Transform>(camera);
    const glm::vec3 eye(0.0f);
    flying.view.setViewpoint(at(eye));
    const auto fly = [&] {
        flying.hand().setButton(MouseButton::Right, true);
        flying.hand().setKey(Key::W, true);
        for (int frame = 0; frame < 30; ++frame) flying.step({10.0f, 0.0f});
        CHECK(!flying.view.isNavigating());
    };

    // While a world opens, the view does not move, but the frame is still drawn from it. In play the view gives the frame no eye.
    using Stance = CameraControllerSystem::Stance;
    for (const Stance stance : {Stance::Still, Stance::Off}) {
        flying.view.setStance(stance);
        flying.frame.hostView = nullptr;
        flying.view.focusOn(glm::vec3(100.0f), 5.0f, 0.0f);
        fly();
        CHECK(flying.view.viewpoint().position == eye);
        CHECK((flying.frame.hostView != nullptr) == (stance == Stance::Still));
    }

    flying.view.setStance(Stance::Flies);
    flying.view.lookThrough(camera);
    fly();
    CHECK(flying.view.viewpoint().position == eye);
    CHECK(desk.scene().get<Transform>(camera).position == pose.position);
    CHECK(desk.scene().get<Transform>(camera).rotation == pose.rotation);
    REQUIRE(flying.frame.hostView);
    CHECK(flying.frame.hostView->through == camera);

    deleteEntity(desk.scene(), desk.state, camera);
    flying.step();
    CHECK(flying.view.lookingThrough() == EntityId{});
    flying.step();
    CHECK(flying.view.viewpoint().position != eye);
}
