// The editor's view: it flies, orbits, turns orthographic and frames what is selected.

#include <cmath>
#include <vector>

#include "actions/create_entity.h"
#include "actions/edit_actions.h"
#include "actions/editor_commands.h"
#include "base/math/aabb.h"
#include "base/math/axes.h"
#include "base/math/rotation.h"
#include "core/clock.h"
#include "core/frame/host_view.h"
#include "core/frame/visibility.h"
#include "ecs/component/render/camera.h"
#include "ecs/hierarchy_operations.h"
#include "input/editor_keybinds.h"
#include "vkm_platform/input/input_state.h"
#include "undo/component_edit.h"
#include "view/view_framing.h"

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

TEST("the view flies on the keys only while the right button holds it, and writes nothing in the scene") {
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
    int entities = 0;
    flying.frame.scene.forEachEntity([&](EntityId) { ++entities; });
    CHECK(entities == 0);
    CHECK(!flying.desk.state.document.commands.isDirty());
}

TEST("a key struck and let go within one poll moves the view that frame, though the game's input read it first") {
    Flying flying;
    openProject();
    flying.view.setViewpoint(at({0.0f, 0.0f, 0.0f}));
    flying.hand().setButton(MouseButton::Right, true);
    flying.step();

    flying.hand().setKey(Key::W, true);
    flying.hand().setKey(Key::W, false);
    flying.step();
    CHECK(flying.view.viewpoint().position.z < 0.0f);
}

TEST("Alt and a left drag orbit the view about what it is on, which stays in the middle of it") {
    Flying flying;
    openProject();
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

TEST("a view from above or from below has +X at its right, as the default view does") {
    Flying flying;
    CameraControllerSystem& view = flying.view;
    for (const glm::vec3& up : {Math::WORLD_UP, -Math::WORLD_UP}) {
        view.viewAlongAxis(glm::vec3(0.0f), up, 10.0f, 1.0f);
        const glm::quat rotation = Math::fromYawPitch(view.viewpoint().yaw, view.viewpoint().pitch);
        CHECK_NEAR(flying.forward(), -up, 1e-5f);
        CHECK_NEAR(Math::computeRight(rotation), Math::WORLD_RIGHT, 1e-5f);
    }
}

TEST("Frame Selected puts the whole selection in view, and a view held still or stood down refuses to move") {
    Flying flying;
    openProject();
    Desk& desk = flying.desk;
    std::vector<EntityId> cubes;
    for (const float x : {-10.0f, 14.0f}) {
        cubes.push_back(createEntity(desk.ec, EntityKind::Cube));
        EditScope<Transform> pose(desk.ec, cubes.back(), "Edit Transform");
        pose->position = {x, 2.0f, -30.0f};
    }
    flying.view.setViewpoint(at({0.0f, 0.0f, 0.0f}));

    ViewFraming::frameSelected(flying.frame, cubes, flying.view);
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
    CHECK_NEAR(eye + flying.forward() * flying.view.viewpoint().focus, glm::vec3(2.0f, 2.0f, -30.0f), 1e-3f);

    // While a world opens, the view does not move, but the frame is still drawn from it. In play the view gives the frame no eye.
    using Stance = CameraControllerSystem::Stance;
    for (const Stance stance : {Stance::Still, Stance::Off}) {
        flying.view.setStance(stance);
        flying.frame.hostView = nullptr;
        flying.view.focusOn(glm::vec3(100.0f), 5.0f, 0.0f);
        flying.hand().setButton(MouseButton::Right, true);
        flying.hand().setKey(Key::W, true);
        for (int frame = 0; frame < 10; ++frame) flying.step();
        CHECK(flying.view.viewpoint().position == eye);
        CHECK(!flying.view.isNavigating());
        CHECK((flying.frame.hostView != nullptr) == (stance == Stance::Still));
    }
}

TEST("Frame, on F, frames the selection, and with nothing selected everything the frame draws") {
    Flying flying;
    openProject();
    Desk& desk = flying.desk;
    desk.state.project.open = true;
    const auto aim = [&] {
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
        flying.view.setViewpoint(at({0.0f, 0.0f, 0.0f}));
        REQUIRE(runCommand(desk.ec, EditorCommand::Frame));
        CHECK_NEAR(aim(), glm::vec3(2.0f, 1.0f, -31.0f), 1e-3f);
    }

    const EntityId cube = createEntity(desk.ec, EntityKind::Cube);
    {
        EditScope<Transform> pose(desk.ec, cube, "Edit Transform");
        pose->position = {30.0f, 2.0f, -30.0f};
    }
    desk.state.document.selection.select(cube);
    flying.view.setViewpoint(at({0.0f, 0.0f, 0.0f}));
    REQUIRE(runCommand(desk.ec, EditorCommand::Frame));
    CHECK_NEAR(aim(), glm::vec3(30.0f, 2.0f, -30.0f), 1e-3f);

    // Frame with nothing selected already frames everything, so no second key does that.
    for (const KeybindEntry& entry : KEYBINDS) {
        CHECK(desk.state.person.prefs.keybinds.*entry.field != KeyBind{Key::F, KEY_MOD_SHIFT});
    }
}

TEST("Frame does not turn the view: not to a thing beside it, not from inside a large one, nor from above") {
    Flying flying;
    openProject();
    Desk& desk = flying.desk;
    const EntityId cube = createEntity(desk.ec, EntityKind::Cube);
    Transform& pose = desk.scene().get<Transform>(cube);
    const auto framed = [&](const glm::vec3& place, float side) {
        const EditorViewpoint before = flying.view.viewpoint();

        pose.position = place;
        pose.scale    = glm::vec3(side);
        ViewFraming::frameSelected(flying.frame, {cube}, flying.view);
        const EditorViewpoint& now = flying.view.viewpoint();
        CHECK(now.yaw == before.yaw);
        CHECK(now.pitch == before.pitch);
        CHECK_NEAR(now.position + flying.forward() * now.focus, place, 1e-3f * side);
    };
    EditorViewpoint low = at({6.0f, 7.0f, -3.0f});
    low.yaw   = 2.8f;
    low.pitch = -0.25f;
    flying.view.setViewpoint(low);
    framed({40.0f, 0.5f, 3.0f}, 1.0f);
    // The middle of the large one is above the view, which looks down.
    flying.view.setViewpoint(low);
    framed({0.0f, 20.0f, 0.0f}, 500.0f);
    CHECK(flying.view.viewpoint().position.y > 20.0f);

    flying.view.viewAlongAxis(glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f), 10.0f, 1.0f);
    framed({6.0f, 0.5f, -9.0f}, 1.0f);
    CHECK(flying.view.isOrthographic());
}

TEST("F on a ring of two centimeters, a house or a mountain puts all of it between the view's near and far planes, and a lamp in front of them") {
    Flying flying;
    openProject();
    Desk& desk = flying.desk;
    const glm::vec3 place(40.0f, 0.0f, -70.0f);
    const auto framed = [&](EntityId entity, float radius) {
        flying.view.setViewpoint(at({0.0f, 2.0f, 6.0f}));
        ViewFraming::frameSelected(flying.frame, {entity}, flying.view);
        flying.step();
        REQUIRE(flying.frame.hostView);
        const HostView& seen = *flying.frame.hostView;
        const float away     = glm::length(seen.position - place);
        CHECK(away - radius > seen.camera.zNear);
        CHECK(away + radius < seen.camera.zFar);
        return away;
    };
    for (const float side : {0.02f, 8.0f, 8000.0f}) {
        const EntityId cube = createEntity(desk.ec, EntityKind::Cube);
        Transform& pose     = desk.scene().get<Transform>(cube);
        pose.position = place;
        pose.scale    = glm::vec3(side);
        framed(cube, side * std::sqrt(0.75f));
    }

    // A lamp has no size. The view does not back away from it.
    const EntityId lamp = createEntity(desk.ec, EntityKind::PointLight);
    desk.scene().get<Transform>(lamp).position = place;
    const float far = framed(lamp, 0.0f);
    flying.view.setViewpoint(at(place + glm::vec3(0.0f, 0.0f, 0.5f)));
    ViewFraming::frameSelected(flying.frame, {lamp}, flying.view);
    const float near = glm::length(flying.view.viewpoint().position - place);
    CHECK(near < far);
    CHECK_NEAR(near, 0.5f, 1e-4f);
}

TEST("F in an orthographic view stands clear of every box the frame draws, and shows the thing as large as if there were no other") {
    Flying flying;
    openProject();
    Desk& desk = flying.desk;
    const glm::vec3 place(6.0f, 0.5f, -9.0f);
    const EntityId cube = createEntity(desk.ec, EntityKind::Cube);
    const EntityId lamp = createEntity(desk.ec, EntityKind::PointLight);
    for (const EntityId entity : {cube, lamp}) desk.scene().get<Transform>(entity).position = place;

    const Math::AABB roof{{-20.0f, 60.0f, -20.0f}, {20.0f, 61.0f, 20.0f}};
    Visibility drawn;
    drawn.objects.bounds.push_back(roof);
    drawn.objects.scene = {0};
    drawn.entities.assign(1, EntityId{});
    flying.frame.visibility = &drawn;

    const auto framed = [&](EntityId entity) {
        ViewFraming::frameSelected(flying.frame, {entity}, flying.view);
        flying.step();
        return flying.view.viewpoint();
    };
    const float distance = ViewFraming::fitDistance(std::sqrt(0.75f), flying.view.fieldOfView());

    flying.view.viewAlongAxis(glm::vec3(0.0f), Math::WORLD_UP, 10.0f, 1.0f);
    const EditorViewpoint above = framed(cube);
    REQUIRE(flying.frame.hostView);
    const Camera& planes = flying.frame.hostView->camera;
    CHECK(above.position.y - planes.zNear > roof.max.y);
    CHECK(above.position.y - planes.zFar < 0.0f);
    CHECK_NEAR(flying.forward(), -Math::WORLD_UP, 1e-5f);
    CHECK_NEAR(above.position + flying.forward() * above.focus, place, 1e-3f);
    CHECK_NEAR(above.orthoHeight, distance * std::tan(flying.view.fieldOfView() * 0.5f), 1e-4f);

    // A lamp has no size, so the view stays zoomed in as far as it is, however often F is struck.
    for (int press = 0; press < 2; ++press) CHECK_NEAR(framed(lamp).orthoHeight, above.orthoHeight, 1e-4f);

    // A perspective view comes as near as the thing fits in it.
    flying.view.setOrthographic(false);
    CHECK_NEAR(framed(cube).focus, distance, 1e-4f);
}

TEST("the wheel turned in and as far back leaves the view where it was, near a thing or far from it") {
    for (const float focus : {0.02f, 10.0f, 20000.0f}) {
        for (const bool flat : {false, true}) {
            Flying flying;
            openProject();
            flying.view.setViewpoint(at({0.0f, 0.0f, focus}));
            flying.view.focusOn(glm::vec3(0.0f), focus, 0.0f);
            flying.view.setOrthographic(flat);
            flying.step();
            const EditorViewpoint before = flying.view.viewpoint();
            const auto reach = [&] {
                const EditorViewpoint& now = flying.view.viewpoint();
                return flat ? now.orthoHeight / before.orthoHeight : now.focus / before.focus;
            };
            for (int notch = 0; notch < 10; ++notch) {
                flying.hand().addScroll(1.0);
                flying.step();
            }
            CHECK(reach() < 0.5f);
            for (int notch = 0; notch < 10; ++notch) {
                flying.hand().addScroll(-1.0);
                flying.step();
            }
            CHECK_NEAR(reach(), 1.0f, 1e-3f);
            CHECK_NEAR(flying.view.viewpoint().position / focus, before.position / focus, 1e-3f);
        }
    }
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
        const EntityId box = createEntity(desk.ec, EntityKind::Cube);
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
        const EntityId lamp = createEntity(desk.ec, EntityKind::PointLight);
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

TEST("a view down an axis stands clear of every box the frame draws, in view or not, and of none a free slot keeps") {
    Flying flying;
    // Two boxes that are drawn, one of them out of view, and a far one in a slot that nothing draws.
    Visibility drawn;
    drawn.objects.bounds.push_back(Math::AABB{{1.0f, 0.0f, 0.0f}, {2.0f, 1.0f, 1.0f}});
    drawn.objects.bounds.push_back(Math::AABB{{-4.0f, 0.0f, 0.0f}, {-3.0f, 1.0f, 1.0f}});
    drawn.objects.bounds.push_back(Math::AABB{{500.0f, 0.0f, 0.0f}, {501.0f, 1.0f, 1.0f}});
    drawn.objects.scene     = {0, 1};
    drawn.objects.visible   = {0};
    flying.frame.visibility = &drawn;

    // The furthest corner of the box that is out of view.
    CHECK_NEAR(ViewFraming::clearance(flying.frame, glm::vec3(0.0f)), std::sqrt(18.0f), 1e-5f);
}

TEST("a scene first seen is seen from its camera's pose, before any frame has placed it in the world") {
    Flying flying;
    openProject();
    Desk& desk = flying.desk;
    Scene& scene = desk.scene();
    const EntityId camera = createEntity(desk.ec, EntityKind::Camera);
    // The camera's world pose is only computed in the next frame.
    HierarchyOperations::setParent(scene, scene.createEntity(), camera);
    Transform& pose = scene.get<Transform>(camera);
    pose.position = glm::vec3(0.0f, 9.0f, 21.0f);
    pose.rotation = Math::fromYawPitch(0.5f, -0.4f);

    flying.view.startFrom(scene);
    CHECK_NEAR(flying.view.viewpoint().position, pose.position, 1e-4f);
    CHECK_NEAR(flying.view.viewpoint().yaw, 0.5f, 1e-4f);
    CHECK_NEAR(flying.view.viewpoint().pitch, -0.4f, 1e-4f);
}

TEST("looking through a scene camera shows it read-only: the view does not fly and the camera does not move") {
    Flying flying;
    openProject();
    Desk& desk = flying.desk;
    const EntityId camera = createEntity(desk.ec, EntityKind::Camera);
    const Transform pose = desk.scene().get<Transform>(camera);
    flying.view.setViewpoint(at({0.0f, 0.0f, 0.0f}));

    flying.view.lookThrough(camera);
    flying.hand().setButton(MouseButton::Right, true);
    flying.hand().setKey(Key::W, true);
    for (int frame = 0; frame < 30; ++frame) flying.step({10.0f, 0.0f});
    CHECK(flying.view.viewpoint().position == glm::vec3(0.0f));
    CHECK(desk.scene().get<Transform>(camera).position == pose.position);
    CHECK(desk.scene().get<Transform>(camera).rotation == pose.rotation);
    CHECK(flying.frame.hostView);
    CHECK(flying.frame.hostView->through == camera);

    deleteEntity(desk.scene(), desk.state, camera);
    flying.step();
    CHECK(flying.view.lookingThrough() == EntityId{});
    flying.step();
    CHECK(flying.view.viewpoint().position != glm::vec3(0.0f));
}
