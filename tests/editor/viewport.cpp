// The viewport as the author clicks and drags in it, with the world running.

#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <imgui.h>

#include "actions/create_entity.h"
#include "actions/edit_actions.h"
#include "actions/ui_rect_drag.h"
#include "core/frame/camera_data.h"
#include "core/frame/ui_draw_data.h"
#include "core/frame/visibility.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/ui_build.h"
#include "input/input_ownership.h"
#include "overlays/faint_screens.h"
#include "overlays/gizmo/gizmo_overlay.h"
#include "overlays/gizmo/gizmo_snap.h"
#include "overlays/terrain_tool_overlay.h"
#include "resource/asset/material_asset.h"
#include "system/ui/ui_system.h"
#include "ui/style/editor_style.h"
#include "undo/component_edit.h"
#include "view/view_placement.h"
#include "vkm_platform/input/input_state.h"
#include "world_stamp.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"
#include "harness/watch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Engine::EditorActions;

namespace {

glm::vec2 onScreen(const FrameContext& ctx, const glm::vec3& world) {
    const glm::vec4 clip = ctx.visibility->camera.viewProjection * glm::vec4(world, 1.0f);
    const glm::vec2 ndc  = glm::vec2(clip) / clip.w;
    return {(ndc.x * 0.5f + 0.5f) * Pointer::WIDTH, (0.5f - ndc.y * 0.5f) * Pointer::HEIGHT};
}

EntityId placed(Desk& desk, EntityKind kind, const glm::vec3& at, const glm::vec3& scale = glm::vec3(1.0f)) {
    const EntityId id = createEntity(desk.ec, kind, {});
    {
        EditScope<Transform> pose(desk.ec, id, "Edit Transform");
        pose->position = at;
        pose->scale    = scale;
    }
    desk.state.document.commands.endGesture();
    return id;
}

// One drag of the transform gizmo to the right, over what `begin` places and selects.
struct GizmoDrag {
    std::function<void(Desk&)> begin;
    std::function<void(Desk&)> each;          ///< Called in every frame that the button is held, if set.
    std::function<void(Desk&)> end;
    float                      from = 40.0f;  ///< Where it is pressed, in pixels to the right of the gizmo's middle.
    float                      by   = 60.0f;  ///< How far it goes, in pixels.
    bool                       alt  = false;
};

void run(const std::vector<GizmoDrag>& drags) {
    constexpr int FRAMES = 12;
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();
    Pointer pointer;
    GizmoOverlay overlay;
    glm::vec2 press(0.0f);
    game.run(FRAMES * static_cast<int>(drags.size()), [&](int frame) {
        const GizmoDrag& drag = drags[static_cast<size_t>((frame - 1) / FRAMES)];
        const int at = (frame - 1) % FRAMES + 1;
        Desk& desk = editor.desk();
        Pointer::aimAt(desk.ec);
        if (at == 1) {
            desk.ec.cameraController.setViewpoint(EditorViewpoint{{0.0f, 1.0f, 8.0f}});
            drag.begin(desk);
        }
        // The view frames what was placed by the third frame.
        if (at < 3) return;
        if (at == 3) {
            const EntityId active = desk.state.document.selection.active();
            const glm::mat4 world = HierarchyOperations::computeWorldMatrix(desk.scene(), active);
            press = onScreen(desk.ec.frame, glm::vec3(world[3])) + glm::vec2(drag.from, 0.0f);
        }
        const bool  held  = at >= 4 && at <= 9;
        const float along = drag.by * static_cast<float>(std::clamp(at - 4, 0, 5)) / 5.0f;
        pointer.moveTo(press + glm::vec2(along, 0.0f));
        pointer.key(ImGuiMod_Alt, held && drag.alt);
        pointer.button(held);
        pointer.frame([&] { overlay.drawTransformGizmo(desk.ec); });
        if (held && drag.each) drag.each(desk);
        if (!held) desk.state.document.commands.endGesture();
        if (at == FRAMES) drag.end(desk);
    }, 0);
}

// A menu of the game in the editor's view, under the author's mouse. The UI's own system lays it out and says what the mouse is on.
struct MenuView : Bench {
    Scene&                    scene    = desk.scene();
    Selection&                selected = desk.state.document.selection;
    UISystem                  ui;
    Vkm::Platform::InputState mouse;
    Visibility                seen;
    Pointer                   pointer;
    GizmoOverlay              overlay;
    EntityId                  canvas;

    MenuView() {
        openProject();
        frame.chrome.viewport       = {0, 0, 1280, 720};
        frame.chrome.capturePointer = true;
        frame.visibility            = &seen;
        seen.hasCamera              = true;
        Pointer::aimAt(desk.ec);
        desk.state.person.tool = EditorTool::Translate;
        canvas                 = UI::canvas(scene, "Menu");
        // Its reference pixels are the view's.
        scene.get<UICanvas>(canvas).referenceHeight = 720.0f;
    }

    // One frame as the editor runs it.
    void show(const glm::vec2& at, bool down) {
        mouse.moveTo(at.x, at.y);
        frame.input.update(mouse, frame.chrome.capturePointer, frame.chrome.captureKeyboard);
        ui.update(frame);
        mouse.endFrame();
        InputSignals signals;
        signals.viewportHovered = true;
        signals.gizmoHovered    = overlay.isGizmoOver();
        signals.gizmoDragging   = overlay.isGizmoUsing();
        signals.gameUIHovered   = static_cast<bool>(frame.ui->pointerTarget);
        desk.ec.input           = resolveInputOwnership(signals);
        pointer.moveTo(at);
        pointer.button(down);
        pointer.frame([&] {
            overlay.markers().draw(desk.ec);
            overlay.drawTransformGizmo(desk.ec);
            overlay.drawUIRectTool(desk.ec);
            overlay.handleViewportPick(desk.ec);
        });
        if (!down) desk.state.document.commands.endGesture();
        frame.chrome.faintScreens = faintScreens(scene, desk.state);
    }

    // Press at `from`, and let go `by` further on.
    void drag(const glm::vec2& from, const glm::vec2& by) {
        show(from, false);
        show(from, true);
        show(from + by * 0.5f, true);
        show(from + by, true);
        show(from + by, false);
    }

    EntityId button(const glm::vec2& at) {
        return UI::button(scene, canvas, UIElement::at({0.0f, 0.0f}, at, {200.0f, 50.0f}), "");
    }

    glm::vec2 placeOf(EntityId id) const { return scene.get<UIElement>(id).position; }
    size_t steps() const { return desk.state.document.commands.undoDepth(); }
};

} // namespace

TEST("a click picks the nearest thing under the pointer, the whole before a part of it, and nothing that is locked") {
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();
    Pointer pointer;
    GizmoOverlay overlay;

    // The button is down for one frame and up in the next.
    struct Click { int frame; glm::vec3 at; };
    const glm::vec3 onFront(0.0f, 1.0f, 0.5f);
    const glm::vec3 onKnob(6.0f, 1.0f, 0.0f);
    const std::vector<Click> clicks = {{3, onFront},
                                       // Beside the cone's tip: inside the cone's box, but on none of its triangles.
                                       {5, {-3.0f + 0.45f, 1.45f, 0.0f}},
                                       {7, {1.5f, 1.0f, 2.0f}},
                                       // The front cube is locked from here on.
                                       {9, onFront},
                                       {11, onKnob},
                                       {13, onKnob},
                                       {15, onKnob},
                                       {17, {4.0f, 1.0f, 0.0f}},
                                       {19, onFront},
                                       {21, onKnob}};
    EntityId front, back, wall, lamp, house, door, knob;
    std::vector<EntityId> picked;
    game.run(22, [&](int frame) {
        Desk& desk = editor.desk();
        Pointer::aimAt(desk.ec);
        if (frame == 1) {
            desk.ec.cameraController.setViewpoint(EditorViewpoint{{0.0f, 1.0f, 12.0f}});
            front = placed(desk, EntityKind::Cube, {0.0f, 1.0f, 0.0f});
            back  = placed(desk, EntityKind::Cube, {0.0f, 1.0f, -6.0f});
            placed(desk, EntityKind::Cone, {-3.0f, 1.0f, 0.0f});
            wall = placed(desk, EntityKind::Cube, {0.0f, 1.0f, -10.0f}, {40.0f, 20.0f, 1.0f});
            // Beside the rays that pick the cubes and nearer the camera, where a click must pick it only on its marker.
            lamp  = placed(desk, EntityKind::PointLight, {1.5f, 1.0f, 2.0f});
            house = placed(desk, EntityKind::Empty, {4.0f, -3.0f, 0.0f});
            door  = placed(desk, EntityKind::Cube, {0.0f, 4.0f, 0.0f});
            knob  = placed(desk, EntityKind::Cube, {2.0f, 0.0f, 0.0f});
            desk.scene().add(house, PrefabInstance{});
            HierarchyOperations::setParent(desk.scene(), door, house);
            HierarchyOperations::setParent(desk.scene(), knob, door);
        }
        if (frame == 9) desk.state.document.lockedInView.push_back(front);
        for (const Click& click : clicks) {
            if (frame != click.frame && frame != click.frame + 1) continue;
            pointer.moveTo(onScreen(desk.ec.frame, click.at));
            pointer.button(frame == click.frame);
            pointer.frame([&] {
                overlay.markers().draw(desk.ec);
                overlay.handleViewportPick(desk.ec);
            });
            if (frame == click.frame) picked.push_back(desk.state.document.selection.active());
        }
    }, 0);
    CHECK(picked == std::vector<EntityId>{front, wall, lamp, back, house, knob, knob, door, back, house});
}

TEST("a child of a parent scaled to zero keeps its place on the flat axis while its gizmo is dragged along another") {
    const glm::vec3 local(1.0f, 2.0f, 0.0f);
    EntityId child;
    GizmoDrag drag;
    drag.begin = [&](Desk& desk) {
        const EntityId flat = placed(desk, EntityKind::Cube, {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 1.0f});
        child = placed(desk, EntityKind::Cube, local);
        HierarchyOperations::setParent(desk.scene(), child, flat);
        desk.state.document.selection.select(child);
        desk.state.person.tool = EditorTool::Translate;
    };
    drag.end = [&](Desk& desk) {
        const glm::vec3 left = desk.scene().get<Transform>(child).position;
        CHECK(left.x > local.x + 0.2f);
        CHECK_NEAR(left, glm::vec3(left.x, local.y, local.z), 1e-4f);
    };
    run({drag});
}

TEST("an Alt-drag copies in one step, which undo and redo take away and bring back, and makes none where it goes nowhere") {
    const glm::vec3 at(0.0f, 1.0f, 0.0f);
    EntityId box;
    size_t steps = 0;
    GizmoDrag drag;
    drag.alt   = true;
    drag.begin = [&](Desk& desk) {
        box = placed(desk, EntityKind::Cube, at);
        desk.state.document.selection.select(box);
        desk.state.person.tool = EditorTool::Translate;
        steps                  = desk.state.document.commands.undoDepth();
    };
    drag.end = [&](Desk& desk) {
        Scene& scene = desk.scene();
        const EntityId copy = desk.state.document.selection.active();
        CHECK(copy != box);
        const glm::vec3 letGo = scene.get<Transform>(copy).position;
        CHECK(letGo.x > 0.2f);
        CHECK(scene.get<Transform>(box).position == at);
        CHECK(desk.state.document.commands.undoDepth() == steps + 1);

        undo(desk.ec);
        CHECK(!scene.isAlive(copy));
        CHECK(scene.isAlive(box));
        redo(desk.ec);
        const Transform* again = scene.tryGet<Transform>(copy);
        const bool stands = again && again->position == letGo;
        CHECK(stands);
    };

    size_t made   = 0;
    size_t copied = 0;
    GizmoDrag still;
    still.alt   = true;
    still.by    = 0.0f;
    still.begin = [&](Desk& desk) {
        desk.state.document.selection.select(placed(desk, EntityKind::Cube, at));
        desk.state.person.tool = EditorTool::Scale;
        desk.state.document.commands.markSaved();
        made = desk.scene().entityCount();
    };
    still.each = [&](Desk& desk) { copied = std::max(copied, desk.scene().entityCount()); };
    still.end  = [&](Desk& desk) {
        CHECK(copied == made + 1);
        CHECK(desk.scene().entityCount() == made);
        CHECK(!desk.state.document.commands.canRedo());
        CHECK(!desk.state.document.commands.isDirty());
    };
    run({drag, still});
}

TEST("the scale gizmo grows each selected box along its own axes, its collider with it, and one undo puts them all back") {
    const glm::vec3 at(0.0f, 1.0f, 0.0f);
    EntityId box;
    std::vector<glm::vec2> drawn;  // For each frame of the drag, the box's X scale and its collider's half width.
    GizmoDrag solid;
    solid.by    = 40.0f;
    solid.begin = [&](Desk& desk) {
        box = placed(desk, EntityKind::Cube, at);
        desk.scene().add(box, Collider{});
        desk.state.document.selection.select(box);
        desk.state.person.tool = EditorTool::Scale;
    };
    solid.each = [&](Desk& desk) {
        const float wide = desk.scene().get<Transform>(box).scale.x;
        drawn.emplace_back(wide, desk.scene().get<Collider>(box).parts[0].halfExtents.x);
    };
    solid.end = [&](Desk& desk) {
        const auto halfExtents = [&] { return desk.scene().get<Collider>(box).parts[0].halfExtents; };
        CHECK(drawn.back().x > 1.5f);
        for (const glm::vec2& seen : drawn) CHECK_NEAR(seen.y, 0.5f * seen.x, 1e-5f);
        CHECK_NEAR(halfExtents(), glm::vec3(0.5f * drawn.back().x, 0.5f, 0.5f), 1e-5f);
        undo(desk.ec);
        CHECK(desk.scene().get<Transform>(box).scale == glm::vec3(1.0f));
        CHECK(halfExtents() == glm::vec3(0.5f));
        redo(desk.ec);
        CHECK_NEAR(halfExtents().x, 0.5f * drawn.back().x, 1e-5f);
    };

    // The handles follow the box in World space too. Its own Z points along the world's X, to the right of the view.
    GizmoDrag turned;
    turned.by    = 40.0f;
    turned.begin = [&](Desk& desk) {
        box = placed(desk, EntityKind::Cube, at);
        desk.scene().get<Transform>(box).rotation = glm::angleAxis(glm::half_pi<float>(), glm::vec3(0.0f, 1.0f, 0.0f));
        desk.state.document.selection.select(box);
        desk.state.person.gizmoMode = GizmoMode::World;
    };
    turned.end = [&](Desk& desk) {
        const glm::vec3 scale = desk.scene().get<Transform>(box).scale;
        CHECK(scale.z > 1.5f);
        CHECK(scale.x == 1.0f);
        CHECK(scale.y == 1.0f);
    };

    // The middle of the gizmo scales all of them alike.
    constexpr float SNAP = 0.5f;
    const glm::vec3 slabScale(2.0f, 1.0f, 0.5f);
    EntityId slab;
    GizmoDrag several;
    several.from  = 0.0f;
    several.begin = [&](Desk& desk) {
        desk.ec.cameraController.setViewpoint(EditorViewpoint{{0.0f, 1.0f, 12.0f}});
        box  = placed(desk, EntityKind::Cube, {-3.0f, 1.0f, 0.0f});
        slab = placed(desk, EntityKind::Cube, at, slabScale);
        desk.state.document.selection.select(box);
        desk.state.document.selection.add(slab);
        desk.state.person.gizmoMode         = GizmoMode::Local;
        desk.state.person.prefs.snapEnabled = true;
        desk.state.person.prefs.snapScale   = SNAP;
    };
    several.end = [&](Desk& desk) {
        const Scene& scene = desk.scene();
        // The slab's longest side stands on a step, and every other side of both has grown as much.
        const glm::vec3 grown = scene.get<Transform>(slab).scale;
        const float by = grown.x / slabScale.x;
        CHECK(by > 1.0f);
        CHECK_NEAR(grown.x, SNAP * std::round(grown.x / SNAP), 1e-4f);
        CHECK_NEAR(grown, slabScale * by, 1e-4f);
        CHECK_NEAR(scene.get<Transform>(box).scale, glm::vec3(by), 1e-4f);
        undo(desk.ec);
        CHECK(scene.get<Transform>(slab).scale == slabScale);
        CHECK(scene.get<Transform>(box).scale == glm::vec3(1.0f));
    };
    run({solid, turned, several});
}

TEST("a terrain stroke held over many frames is one undo step") {
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();
    Pointer pointer;
    TerrainToolOverlay brush;

    EntityId ground;
    TerrainHandle land;
    std::vector<float> flat, raised;
    game.run(16, [&](int frame) {
        Desk& desk = editor.desk();
        Pointer::aimAt(desk.ec);
        if (frame == 1) {
            ground = createEntity(desk.ec, EntityKind::Terrain, {});
            desk.state.document.commands.endGesture();
            land = desk.scene().get<Terrain>(ground).terrain;
            flat = desk.resources().get(land).heights;
            desk.ec.cameraController.setViewpoint(EditorViewpoint{{0.0f, 30.0f, 9.0f}, 0.0f, -1.28f});
            desk.state.person.panels.showTerrain = true;
            desk.state.shell.terrainTool.tool    = TerrainTool::Raise;
            desk.state.document.terrainTarget    = ground;
        }
        if (frame < 3) return;
        // Held from frame 3 to 12 while the pointer drifts across the ground, and released at 13.
        pointer.moveTo(onScreen(desk.ec.frame, {static_cast<float>(frame - 8), 0.0f, 0.0f}));
        pointer.button(frame <= 12);
        pointer.frame([&] { brush.update(desk.ec); });
        // What waits for the world to settle waits for the stroke's end.
        if (brush.stroking()) CHECK(!settled(desk.state.document.commands, false));
        if (frame == 13) raised = desk.resources().get(land).heights;
    }, 0);

    Desk& desk = editor.desk();
    REQUIRE(!raised.empty());
    CHECK(raised != flat);
    CHECK(*std::max_element(raised.begin(), raised.end()) > 0.0f);
    CHECK(desk.state.document.commands.undoDepth() == 2);
    undo(desk.ec);
    CHECK(desk.resources().get(land).heights == flat);
    redo(desk.ec);
    CHECK(desk.resources().get(land).heights == raised);
}

TEST("a drag round the ring facing the view turns the box as far about its axis, and one undo puts it back") {
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();
    Pointer pointer;
    GizmoOverlay overlay;

    EntityId box;
    game.run(12, [&](int frame) {
        Desk& desk = editor.desk();
        Pointer::aimAt(desk.ec);
        if (frame == 1) {
            desk.ec.cameraController.setViewpoint(EditorViewpoint{{0.0f, 1.0f, 8.0f}});
            box = placed(desk, EntityKind::Cube, {0.0f, 1.0f, 0.0f});
            desk.state.document.selection.select(box);
            desk.state.person.tool = EditorTool::Rotate;
        }
        // The view frames the box by frame 3, and ImGui has measured its font by then.
        if (frame < 3) {
            pointer.frame([] {});
            return;
        }
        // The Z ring faces the view and is as wide as the gizmo. Pressed on its right at frame 4, a quarter turn to its top by 9, released at 10.
        const glm::vec2 center = onScreen(desk.ec.frame, {0.0f, 1.0f, 0.0f});
        const float radius = EditorStyle::px(127.0f);
        const float share  = static_cast<float>(std::clamp(frame - 4, 0, 5)) / 5.0f;
        const float turned = glm::half_pi<float>() * share;
        pointer.moveTo(center + radius * glm::vec2(std::cos(turned), -std::sin(turned)));
        pointer.button(frame >= 4 && frame <= 9);
        pointer.frame([&] { overlay.drawTransformGizmo(desk.ec); });
    }, 0);

    Desk& desk = editor.desk();
    const glm::quat turn = desk.scene().get<Transform>(box).rotation;
    CHECK_NEAR(turn * glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f), 0.05f);
    CHECK_NEAR(turn * glm::vec3(0.0f, 0.0f, 1.0f), glm::vec3(0.0f, 0.0f, 1.0f), 0.05f);
    undo(desk.ec);
    CHECK(desk.scene().get<Transform>(box).rotation == glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
}

TEST("a drag of several moves each once: the roots alike, a child under a selected parent along with it") {
    EntityId left, right, child;
    GizmoDrag drag;
    drag.begin = [&](Desk& desk) {
        desk.ec.cameraController.setViewpoint(EditorViewpoint{{0.0f, 1.0f, 12.0f}});
        left  = placed(desk, EntityKind::Cube, {-2.0f, 1.0f, 0.0f});
        right = placed(desk, EntityKind::Cube, {2.0f, 1.0f, 0.0f});
        child = placed(desk, EntityKind::Cube, {0.0f, 2.0f, 0.0f});
        HierarchyOperations::setParent(desk.scene(), child, left);
        desk.state.document.selection.select(left);
        desk.state.document.selection.add(right);
        desk.state.document.selection.add(child);
        desk.state.document.selection.makeActive(child);
        desk.state.person.tool      = EditorTool::Translate;
        desk.state.person.gizmoMode = GizmoMode::World;
    };
    drag.end = [&](Desk& desk) {
        const auto placeOf = [&](EntityId id) { return desk.scene().get<Transform>(id).position; };
        const float leftMoved  = placeOf(left).x + 2.0f;
        const float rightMoved = placeOf(right).x - 2.0f;
        CHECK(leftMoved > 0.2f);
        CHECK_NEAR(leftMoved, rightMoved, 1e-4f);
        CHECK(placeOf(child) == glm::vec3(0.0f, 2.0f, 0.0f));
        undo(desk.ec);
        CHECK(placeOf(left) == glm::vec3(-2.0f, 1.0f, 0.0f));
        CHECK(placeOf(right) == glm::vec3(2.0f, 1.0f, 0.0f));
    };
    run({drag});
}

TEST("a UI element's rect resizes from the side held, its body moves it to whole pixels") {
    UIElement start;  // The pivot is at the center, and the size is 100 by 100.
    const auto leftEdge  = [](const UIElement& e) { return e.position.x - e.pivot.x * e.size.x; };
    const auto rightEdge = [&](const UIElement& e) { return leftEdge(e) + e.size.x; };

    const UIElement wider = dragRect(start, RectHandle::Right, {20.0f, 0.0f});
    CHECK(wider.size.x == 120.0f);
    CHECK(leftEdge(wider) == leftEdge(start));
    const UIElement narrower = dragRect(start, RectHandle::Left, {30.0f, 0.0f});
    CHECK(narrower.size.x == 70.0f);
    CHECK(rightEdge(narrower) == rightEdge(start));
    CHECK(dragRect(start, RectHandle::BottomRight, {10.0f, 20.0f}).size == glm::vec2(110.0f, 120.0f));
    const UIElement moved = dragRect(start, RectHandle::Body, {3.4f, -7.6f});
    CHECK(moved.position == glm::vec2(3.0f, -8.0f));
    CHECK(moved.size == start.size);
    CHECK(dragRect(start, RectHandle::Left, {500.0f, 0.0f}).size.x == 1.0f);

    // The size of an element stretched across its parent, or of one that fits its content, is a margin, so the least size of one pixel does not hold for it.
    UIElement stretched, fitted;
    stretched.relativeSize = {1.0f, 0.0f};
    fitted.fit             = UIElement::Fit::Width;
    for (UIElement margin : {stretched, fitted}) {
        margin.size.x = -40.0f;
        CHECK(dragRect(margin, RectHandle::Left, {10.0f, 0.0f}).size.x == -50.0f);
    }
}

TEST("a drag of a UI element's rectangle moves every selected one alike, a child with its parent, and an edge resizes each, one step a drag") {
    MenuView view;
    // One canvas is laid out for the view's height, and one for twice that, which is drawn at half its size.
    const EntityId half = UI::canvas(view.scene, "Half");
    view.scene.get<UICanvas>(half).referenceHeight = 1440.0f;
    const UIElement corner = UIElement::at({0.0f, 0.0f}, {0.0f, 0.0f}, {200.0f, 50.0f});
    const EntityId button  = view.button({400.0f, 300.0f});
    const EntityId label   = UI::text(view.scene, button, corner, "");
    const EntityId other   = UI::text(view.scene, half, corner, "");
    for (const EntityId id : {view.canvas, label, other, button}) view.selected.add(id);
    const auto sizeOf = [&](EntityId id) { return view.scene.get<UIElement>(id).size; };

    // Held by its body.
    view.drag({500.0f, 325.0f}, {30.0f, 40.0f});
    CHECK(view.placeOf(button) == glm::vec2(430.0f, 340.0f));
    CHECK(view.placeOf(other) == glm::vec2(60.0f, 80.0f));
    CHECK(view.placeOf(label) == glm::vec2(0.0f));
    CHECK(view.steps() == 1);

    // Held by its right edge.
    view.drag({630.0f, 365.0f}, {20.0f, 0.0f});
    CHECK(sizeOf(button) == glm::vec2(220.0f, 50.0f));
    CHECK(sizeOf(label) == glm::vec2(220.0f, 50.0f));
    CHECK(sizeOf(other) == glm::vec2(240.0f, 50.0f));
    CHECK(view.steps() == 2);

    EditorActions::undo(view.desk.ec);
    EditorActions::undo(view.desk.ec);
    CHECK(view.placeOf(button) == glm::vec2(400.0f, 300.0f));
    CHECK(view.placeOf(other) == glm::vec2(0.0f));
    for (const EntityId id : {button, label, other}) CHECK(sizeOf(id) == glm::vec2(200.0f, 50.0f));
}

TEST("a press on any selected UI element drags them all, and one that drags nothing is a click on that element") {
    MenuView view;
    const EntityId play   = view.button({100.0f, 100.0f});
    const EntityId levels = view.button({100.0f, 200.0f});
    const EntityId quit   = view.button({100.0f, 300.0f});
    const UIElement foot  = UIElement::at({0.0f, 0.0f}, {100.0f, 400.0f}, {200.0f, 50.0f});
    const EntityId note   = UI::text(view.scene, view.canvas, foot, "");
    view.selected.add(play);
    view.selected.add(levels);

    view.drag({180.0f, 130.0f}, {30.0f, 40.0f});
    CHECK(view.placeOf(play) == glm::vec2(130.0f, 140.0f));
    CHECK(view.placeOf(levels) == glm::vec2(130.0f, 240.0f));
    CHECK(view.placeOf(quit) == glm::vec2(100.0f, 300.0f));
    CHECK(view.selected.entities() == std::vector<EntityId>{play, levels});
    CHECK(view.selected.active() == levels);
    CHECK(view.steps() == 1);

    // The hand shakes a little.
    const glm::vec2 shake(3.0f, -2.0f);
    view.pointer.key(ImGuiMod_Ctrl, true);
    view.drag({180.0f, 260.0f}, shake);
    CHECK(view.selected.entities() == std::vector<EntityId>{play});
    view.drag({180.0f, 260.0f}, shake);
    CHECK(view.selected.entities() == std::vector<EntityId>{play, levels});
    view.pointer.key(ImGuiMod_Ctrl, false);
    view.drag({180.0f, 160.0f}, shake);
    CHECK(view.selected.entities() == std::vector<EntityId>{play});
    // Nothing there stops the mouse.
    view.selected.add(note);
    view.drag({180.0f, 425.0f}, shake);
    CHECK(view.selected.entities() == std::vector<EntityId>{note});
    CHECK(view.placeOf(play) == glm::vec2(130.0f, 140.0f));
    CHECK(view.steps() == 1);
}

TEST("a selected text is dragged by its body whatever it stands on, and a click still selects a button on a selected shade") {
    MenuView view;
    UIElement whole;
    whole.relativeSize = {1.0f, 1.0f};
    whole.size         = {0.0f, 0.0f};
    const EntityId shade   = UI::panel(view.scene, view.canvas, whole, glm::vec4(0.5f));
    const EntityId play    = view.button({100.0f, 200.0f});
    const EntityId caption = UI::text(view.scene, play, whole, "Play");
    const UIElement head   = UIElement::at({0.0f, 0.0f}, {100.0f, 50.0f}, {400.0f, 80.0f});
    const EntityId title   = UI::text(view.scene, view.canvas, head, "Title");
    const glm::vec2 by(30.0f, 40.0f);
    view.selected.add(title);
    view.selected.add(caption);

    // What stops the mouse is the button that its caption fills, and the shade under the title.
    view.drag({200.0f, 225.0f}, by);
    CHECK(view.placeOf(title) == head.position + by);
    CHECK(view.placeOf(caption) == by);
    view.drag({330.0f, 130.0f}, -by);
    CHECK(view.placeOf(title) == head.position);
    CHECK(view.placeOf(caption) == glm::vec2(0.0f));
    CHECK(view.placeOf(shade) == glm::vec2(0.0f));
    CHECK(view.steps() == 2);
    view.drag({200.0f, 225.0f}, glm::vec2(0.0f));
    CHECK(view.selected.entities() == std::vector<EntityId>{play});

    view.selected.select(shade);
    view.drag({200.0f, 225.0f}, by);
    CHECK(view.selected.entities() == std::vector<EntityId>{play});
    CHECK(view.steps() == 2);

    // A locked one lets the press through.
    view.selected.select(shade);
    view.desk.state.document.lockedInView = {play};
    view.drag({200.0f, 225.0f}, by);
    CHECK(view.placeOf(shade) == by);
    CHECK(view.steps() == 3);
}

TEST("a screen of the game is faint until something of it is selected: a click goes through it, and a double click takes a control but no shade") {
    MenuView view;
    UIElement whole;
    whole.relativeSize = {1.0f, 1.0f};
    whole.size         = {0.0f, 0.0f};
    UI::panel(view.scene, view.canvas, whole, glm::vec4(0.5f));
    const EntityId play    = view.button({100.0f, 200.0f});
    const EntityId quit    = view.button({100.0f, 300.0f});
    const EntityId hud     = UI::canvas(view.scene, "HUD");
    const EntityId screens = view.scene.createEntity();
    HierarchyOperations::setParent(view.scene, view.canvas, screens);
    HierarchyOperations::setParent(view.scene, hud, screens);
    const auto click = [&](const glm::vec2& at) {
        view.drag(at, glm::vec2(0.0f));
        return view.selected.active();
    };
    const std::vector<EntityId>& faint = view.frame.chrome.faintScreens;

    const glm::vec2 onShade(800.0f, 500.0f), onPlay(200.0f, 225.0f), onQuit(200.0f, 325.0f);
    // What is faint is said at the end of a frame.
    view.show(onShade, false);
    CHECK(!click(onShade));
    CHECK(!click(onShade));
    CHECK(!click(onPlay));
    CHECK(faint == std::vector<EntityId>{view.canvas, hud});
    CHECK(click(onPlay) == play);
    CHECK(faint == std::vector<EntityId>{hud});
    CHECK(click(onQuit) == quit);

    view.selected.select(screens);
    CHECK(faintScreens(view.scene, view.desk.state).empty());
}

TEST("a double click takes a control of a faint screen though its first click selected a lamp behind it, whose handles then lie under the pointer") {
    MenuView view;
    const glm::vec3 eye(0.0f, 0.0f, 8.0f);
    const glm::mat4 lens = glm::perspective(1.0f, Pointer::WIDTH / Pointer::HEIGHT, 0.1f, 100.0f);
    view.seen.camera = CameraData::from(glm::translate(glm::mat4(1.0f), -eye), lens, eye);
    const EntityId lamp = placed(view.desk, EntityKind::PointLight, {0.0f, 0.0f, 0.0f});
    const EntityId play = view.button({540.0f, 335.0f});
    view.selected.clear();
    const size_t steps = view.steps();

    const glm::vec2 onBoth(640.0f, 360.0f);
    view.show(onBoth, false);
    view.drag(onBoth, glm::vec2(0.0f));
    CHECK(view.selected.active() == lamp);
    REQUIRE(view.overlay.isGizmoOver());
    view.drag(onBoth, glm::vec2(0.0f));
    CHECK(view.selected.active() == play);
    CHECK(!view.overlay.isGizmoUsing());
    CHECK(view.steps() == steps);
}

TEST("a snapped drag travels in whole steps from where it began, and a scale never snaps to zero") {
    CHECK_NEAR(snapTravel(0.26f, 0.1f), 0.3f, 1e-5f);
    CHECK(snapTravel(0.26f, 0.0f) == 0.26f);
    // A scale that is off the grid steps from its own value.
    CHECK_NEAR(snapScale(0.25f, 0.37f, 0.1f), 0.35f, 1e-5f);
    CHECK_NEAR(snapScale(0.01f, 0.0101f, 0.1f), 0.01f, 1e-5f);
    // A step down never reaches zero, and from above one step it never goes below one step.
    CHECK(snapScale(0.3f, 0.003f, 0.1f) >= 0.1f - 1e-4f);
    CHECK(snapScale(0.25f, 0.02f, 0.1f) >= 0.1f - 1e-4f);
}
