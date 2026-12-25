// The viewport as the author clicks and drags in it, with the world running.

#include <algorithm>
#include <cmath>
#include <vector>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>
#include <imgui.h>

#include "actions/create_entity.h"
#include "actions/edit_actions.h"
#include "actions/ui_rect_drag.h"
#include "core/frame/ui_draw_data.h"
#include "core/frame/visibility.h"
#include "ecs/component/effect/decal.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/ui_build.h"
#include "input/input_ownership.h"
#include "overlays/gizmo/click_target.h"
#include "overlays/gizmo/gizmo_overlay.h"
#include "overlays/gizmo/gizmo_snap.h"
#include "overlays/gizmo/shown_kinds.h"
#include "overlays/navigation_axes.h"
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
    const EntityId id = createEntity(desk.ec, kind);
    {
        EditScope<Transform> pose(desk.ec, id, "Edit Transform");
        pose->position = at;
        pose->scale    = scale;
    }
    desk.state.document.commands.endGesture();
    return id;
}

// Whether the frame drew something with a corner within `reach` pixels of `at`.
bool drawnNear(const glm::vec2& at, float reach) {
    const ImDrawData* drawn = ImGui::GetDrawData();
    for (const ImDrawList* list : drawn->CmdLists) {
        for (const ImDrawVert& vertex : list->VtxBuffer) {
            if (glm::length(glm::vec2(vertex.pos.x, vertex.pos.y) - at) < reach) return true;
        }
    }
    return false;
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
            overlay.drawUIRectTool(desk.ec);
            overlay.handleViewportPick(desk.ec);
        });
        if (!down) desk.state.document.commands.endGesture();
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

TEST("a click picks the nearest triangle under the pointer, a meshless entity by its marker, and never a locked one") {
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();
    Pointer pointer;
    GizmoOverlay overlay;

    EntityId front, back, wall, lamp;
    // The button is down for one frame and up in the next.
    struct Click { int frame; glm::vec3 at; EntityId picked; };
    std::vector<Click> clicks;
    game.run(14, [&](int frame) {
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
            clicks = {{3, {0.0f, 1.0f, 0.5f}, {}},
                      // Beside the cone's tip: inside the cone's box, but on none of its triangles.
                      {5, {-3.0f + 0.45f, 1.45f, 0.0f}, {}},
                      {7, {1.5f, 1.0f, 2.0f}, {}},
                      {9, {0.0f, 1.0f, 0.5f}, {}}};
        }
        if (frame == 9) desk.state.document.lockedInView.push_back(front);
        for (Click& click : clicks) {
            if (frame != click.frame && frame != click.frame + 1) continue;
            pointer.moveTo(onScreen(desk.ec.frame, click.at));
            pointer.button(frame == click.frame);
            pointer.frame([&] {
                overlay.markers().draw(desk.ec);
                overlay.handleViewportPick(desk.ec);
            });
            if (frame == click.frame) click.picked = desk.state.document.selection.active();
        }
    }, 0);

    REQUIRE(clicks.size() == 4);
    CHECK(clicks[0].picked == front);
    CHECK(clicks[1].picked == wall);
    CHECK(clicks[2].picked == lamp);
    CHECK(clicks[3].picked == back);
}

TEST("a click picks a thing scaled to zero on an axis where it shows, by its own scale or its parent's") {
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();
    Pointer pointer;
    GizmoOverlay overlay;

    EntityId card, leaf, wall;
    struct Click { glm::vec3 at; EntityId picked; };
    std::vector<Click> clicks = {{{-2.0f, 1.0f, 0.0f}, {}}, {{2.0f, 1.0f, 0.0f}, {}}, {{0.0f, 1.0f, 0.0f}, {}}};
    game.run(2 + 2 * static_cast<int>(clicks.size()), [&](int frame) {
        Desk& desk = editor.desk();
        Pointer::aimAt(desk.ec);
        if (frame == 1) {
            const glm::vec3 flat(1.0f, 1.0f, 0.0f);
            desk.ec.cameraController.setViewpoint(EditorViewpoint{{0.0f, 1.0f, 12.0f}});
            wall = placed(desk, EntityKind::Cube, {0.0f, 1.0f, -10.0f}, {40.0f, 20.0f, 1.0f});
            card = placed(desk, EntityKind::Cube, clicks[0].at, flat);
            leaf = placed(desk, EntityKind::Cube, glm::vec3(0.0f));
            const EntityId parent = placed(desk, EntityKind::Empty, clicks[1].at, flat);
            HierarchyOperations::setParent(desk.scene(), leaf, parent);
            // Turned, so that its own matrix has no column of zeros.
            const glm::vec3 about = glm::normalize(glm::vec3(1.0f, 2.0f, 3.0f));
            desk.scene().get<Transform>(leaf).rotation = glm::angleAxis(0.7f, about);
        }
        // The view stands by frame 3. The button is down for one frame and up in the next.
        if (frame < 3) return;
        Click& click    = clicks[static_cast<size_t>((frame - 3) / 2)];
        const bool down = (frame - 3) % 2 == 0;
        pointer.moveTo(onScreen(desk.ec.frame, click.at));
        pointer.button(down);
        pointer.frame([&] { overlay.handleViewportPick(desk.ec); });
        if (down) click.picked = desk.state.document.selection.active();
    }, 0);

    CHECK(clicks[0].picked == card);
    CHECK(clicks[1].picked == leaf);
    CHECK(clicks[2].picked == wall);
}

TEST("each kind has its marker, and one that View > Show hides has none, so no click picks it") {
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();
    Pointer pointer;
    GizmoOverlay overlay;

    struct Kind { DebugCategory category; EntityKind made; EntityId id; };
    std::vector<Kind> kinds = {
        {DebugCategory::Lights,   EntityKind::PointLight,       {}},
        {DebugCategory::Cameras,  EntityKind::Camera,           {}},
        {DebugCategory::Probes,   EntityKind::IrradianceVolume, {}},
        {DebugCategory::Decals,   EntityKind::Decal,            {}},
        {DebugCategory::Emitters, EntityKind::ParticleEmitter,  {}},
        {DebugCategory::Audio,    EntityKind::AudioSource,      {}},
    };
    // The kinds that had a marker, in the frame where all show, and then where one after another is hidden.
    std::vector<std::vector<DebugCategory>> marked;
    game.run(3 + static_cast<int>(kinds.size()) + 1, [&](int frame) {
        Desk& desk = editor.desk();
        Pointer::aimAt(desk.ec);
        if (frame == 1) {
            desk.ec.cameraController.setViewpoint(EditorViewpoint{{0.0f, 1.0f, 12.0f}});
            for (size_t k = 0; k < kinds.size(); ++k) {
                kinds[k].id = placed(desk, kinds[k].made, {static_cast<float>(k) - 2.5f, 1.0f, 0.0f});
            }
        }
        // The view stands by frame 3.
        const int step = frame - 3;
        if (step < 0 || step > static_cast<int>(kinds.size())) return;
        std::vector<DebugCategory>& hidden = desk.state.project.gizmos.hidden;
        hidden.clear();
        if (step > 0) hidden.push_back(kinds[static_cast<size_t>(step) - 1].category);
        pointer.frame([&] { overlay.markers().draw(desk.ec); });
        marked.emplace_back();
        for (const EntityMarkers::Marker& marker : overlay.markers().drawn()) {
            for (const Kind& kind : kinds) if (kind.id == marker.id) marked.back().push_back(kind.category);
        }
    }, 0);

    REQUIRE(marked.size() == kinds.size() + 1);
    CHECK(marked[0].size() == kinds.size());
    for (size_t k = 0; k < kinds.size(); ++k) {
        CHECK(marked[k + 1].size() == kinds.size() - 1);
        CHECK(!isIn(marked[k + 1], kinds[k].category));
    }
}

TEST("a decal is marked whether it lays paint or not, a click on its mark picks it, and over the game it is marked once its kind is turned on there") {
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();
    Pointer pointer;
    GizmoOverlay overlay;

    EntityId paint, bare;  // The second has no material.
    struct Seen { bool paint = false; bool bare = false; EntityId picked; };
    std::vector<Seen> seen;
    // A look, a click on the paint's mark and its end, the game with the view, the game with the decals turned on, and ejected.
    constexpr int CLICK = 1, IN_PLAY = 3, TURNED_ON = 4, EJECTED = 5, STEPS = 6;
    const glm::vec3 middle(0.0f, 1.0f, 0.0f);
    game.run(3 + STEPS, [&](int frame) {
        Desk& desk = editor.desk();
        Pointer::aimAt(desk.ec);
        if (frame == 1) {
            desk.ec.cameraController.setViewpoint(EditorViewpoint{{0.0f, 1.0f, 12.0f}});
            paint = placed(desk, EntityKind::Decal, middle, glm::vec3(3.0f));
            bare  = placed(desk, EntityKind::Decal, {4.0f, 1.0f, 0.0f});
            desk.scene().get<Decal>(paint).material = desk.resources().add(MaterialAsset{}, "test:paint");
            desk.state.document.selection.clear();
        }
        // The view stands by frame 3.
        const int step = frame - 3;
        if (step < 0 || step >= STEPS) return;
        desk.ec.input.playing = step >= IN_PLAY;
        desk.ec.input.ejected = step >= EJECTED;
        if (step == TURNED_ON) toggle(desk.state.project.gizmos, DebugCategory::Decals, desk.ec.input.gameHasViewport());
        pointer.moveTo(onScreen(desk.ec.frame, middle));
        pointer.button(step == CLICK);
        pointer.frame([&] {
            overlay.markers().draw(desk.ec);
            overlay.handleViewportPick(desk.ec);
        });
        Seen now;
        for (const EntityMarkers::Marker& marker : overlay.markers().drawn()) {
            now.paint |= marker.id == paint;
            now.bare  |= marker.id == bare;
        }
        now.picked = desk.state.document.selection.active();
        seen.push_back(now);
    }, 0);

    REQUIRE(seen.size() == static_cast<size_t>(STEPS));
    CHECK(!seen[0].picked);
    CHECK(seen[CLICK].picked == paint);
    for (int step = 0; step < STEPS; ++step) {
        CHECK(seen[static_cast<size_t>(step)].paint == (step != IN_PLAY));
        CHECK(seen[static_cast<size_t>(step)].bare == (step != IN_PLAY));
    }
}

TEST("the transform gizmo stands on what a Transform places, and not on the game's UI") {
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();
    Pointer pointer;
    GizmoOverlay overlay;

    std::vector<EntityId> made;
    std::vector<bool> over;  // For each of them, whether the pointer is on a handle of its gizmo.
    game.run(9, [&](int frame) {
        Desk& desk = editor.desk();
        Pointer::aimAt(desk.ec);
        if (frame == 1) {
            desk.ec.cameraController.setViewpoint(EditorViewpoint{{0.0f, 0.0f, 8.0f}});
            made = {placed(desk, EntityKind::Cube, glm::vec3(0.0f))};
            for (const EntityKind kind : {EntityKind::UICanvas, EntityKind::UIPanel}) {
                made.push_back(createEntity(desk.ec, kind));
                desk.scene().getOrAdd<Transform>(made.back());
            }
            desk.state.person.tool = EditorTool::Translate;
        }
        // The view frames the origin by frame 3, and a gizmo knows its pointer in its second frame.
        const int step = frame - 3;
        if (step < 0 || over.size() == made.size()) return;
        const EntityId shown = made[static_cast<size_t>(step / 2)];
        desk.state.document.selection.select(shown);
        pointer.moveTo(onScreen(desk.ec.frame, glm::vec3(0.0f)) + glm::vec2(40.0f, 0.0f));
        pointer.frame([&] { overlay.drawTransformGizmo(desk.ec); });
        if (step % 2 == 1) over.push_back(overlay.isGizmoOver());
    }, 0);

    CHECK(over == std::vector<bool>{true, false, false});
}

TEST("a thing scaled to zero takes a press on its handles alone, and a drag of one moves it along that handle") {
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();
    Pointer pointer;
    GizmoOverlay overlay;

    struct Flat {
        glm::vec3 scale;
        EntityId  id{};
        bool      taken = false;  // Whether a handle took the pointer while it was far from all of them.
        glm::vec3 left{0.0f};     // Where the thing stood after a press and a drag there.
    };
    std::vector<Flat> flats = {{glm::vec3(0.0f)}, {{0.0f, 1.0f, 1.0f}}, {{1.0f, 1.0f, 0.0f}}};
    // Four frames far from the handles, then four on the shaft of the one to the right.
    game.run(2 + 8 * static_cast<int>(flats.size()), [&](int frame) {
        Desk& desk = editor.desk();
        Pointer::aimAt(desk.ec);
        if (frame == 1) {
            desk.ec.cameraController.setViewpoint(EditorViewpoint{{0.0f, 2.0f, 8.0f}});
            desk.state.person.tool = EditorTool::Translate;
            for (Flat& flat : flats) {
                flat.id = placed(desk, EntityKind::Cube, glm::vec3(0.0f), flat.scale);
                // A quarter turn, so the flattened Z of the last one points to the right.
                const glm::vec3 up(0.0f, 1.0f, 0.0f);
                desk.scene().get<Transform>(flat.id).rotation = glm::angleAxis(glm::half_pi<float>(), up);
            }
        }
        // The view frames the origin by frame 3.
        if (frame < 3) return;
        Flat& flat = flats[static_cast<size_t>((frame - 3) / 8)];
        const bool away = (frame - 3) % 8 < 4;
        const int step = (frame - 3) % 4;
        const float from = away ? 300.0f : 40.0f;
        desk.state.document.selection.select(flat.id);
        // Pressed in the second of the four frames, 60 pixels further in the third, released in the fourth.
        const glm::vec2 along(step >= 2 ? from + 60.0f : from, 0.0f);
        pointer.moveTo(onScreen(desk.ec.frame, glm::vec3(0.0f)) + along);
        pointer.button(step == 1 || step == 2);
        pointer.frame([&] { overlay.drawTransformGizmo(desk.ec); });
        if (!away) return;
        flat.taken = flat.taken || overlay.isGizmoOver() || overlay.isGizmoUsing();
        flat.left  = desk.scene().get<Transform>(flat.id).position;
    }, 0);

    for (const Flat& flat : flats) {
        CHECK(!flat.taken);
        CHECK(flat.left == glm::vec3(0.0f));
        const glm::vec3 moved = editor.desk().scene().get<Transform>(flat.id).position;
        CHECK(moved.x > 0.2f);
        CHECK_NEAR(moved, glm::vec3(moved.x, 0.0f, 0.0f), 1e-3f);
    }
}

TEST("a child of a parent scaled to zero keeps its place on the flat axis while its gizmo is dragged along another") {
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();
    Pointer pointer;
    GizmoOverlay overlay;

    const glm::vec3 local(1.0f, 2.0f, 0.0f);
    EntityId child;
    bool held = false;
    game.run(6, [&](int frame) {
        Desk& desk = editor.desk();
        Pointer::aimAt(desk.ec);
        if (frame == 1) {
            desk.ec.cameraController.setViewpoint(EditorViewpoint{{0.0f, 1.0f, 8.0f}});
            const EntityId flat = placed(desk, EntityKind::Cube, {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 1.0f});
            child = placed(desk, EntityKind::Cube, glm::vec3(0.0f));
            HierarchyOperations::setParent(desk.scene(), child, flat);
            desk.scene().get<Transform>(child).position = local;
            desk.state.document.selection.select(child);
            desk.state.person.tool = EditorTool::Translate;
        }
        // The view frames the child by frame 3, where the flat parent puts it. The X shaft is pressed at frame 4 and dragged at 5 and 6.
        if (frame < 3) return;
        const float along = frame >= 5 ? 100.0f : 40.0f;
        pointer.moveTo(onScreen(desk.ec.frame, {local.x, 1.0f, local.z}) + glm::vec2(along, 0.0f));
        pointer.button(frame >= 4);
        pointer.frame([&] { overlay.drawTransformGizmo(desk.ec); });
        held = overlay.isGizmoUsing();
    }, 0);

    REQUIRE(held);
    const glm::vec3 left = editor.desk().scene().get<Transform>(child).position;
    CHECK(left.x > local.x + 0.2f);
    CHECK_NEAR(left, glm::vec3(left.x, local.y, local.z), 1e-4f);
}

TEST("the Scale tool's handles stay on a very small thing while one of them is dragged") {
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();
    Pointer pointer;
    GizmoOverlay overlay;

    const glm::vec3 stands(2.0f, 1.0f, 0.0f);
    EntityId tiny;
    std::vector<bool> on;  // For each frame of the drag, whether the middle handle is drawn on the thing.
    game.run(6, [&](int frame) {
        Desk& desk = editor.desk();
        Pointer::aimAt(desk.ec);
        if (frame == 1) {
            desk.ec.cameraController.setViewpoint(EditorViewpoint{{0.0f, 1.0f, 8.0f}});
            tiny = placed(desk, EntityKind::Cube, stands, glm::vec3(0.001f));
            desk.state.document.selection.select(tiny);
            desk.state.person.tool = EditorTool::Scale;
        }
        // The view frames the thing by frame 3. The X shaft is pressed at frame 4 and dragged at 5 and 6.
        if (frame < 3) return;
        const glm::vec2 middle = onScreen(desk.ec.frame, stands);
        pointer.moveTo(middle + glm::vec2(frame >= 5 ? 80.0f : 40.0f, 0.0f));
        pointer.button(frame >= 4);
        pointer.frame([&] { overlay.drawTransformGizmo(desk.ec); });
        if (frame >= 5) on.push_back(drawnNear(middle, EditorStyle::px(10.0f)));
    }, 0);

    CHECK(on == std::vector<bool>{true, true});
    CHECK(editor.desk().scene().get<Transform>(tiny).scale.x > 0.0015f);
}

TEST("a click on an end of the corner's axes keeps what the view looks at in its middle, or takes the selected entity there") {
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();
    Pointer pointer;
    NavigationAxes axes;

    // Both away from the world's origin.
    const glm::vec3 work(300.0f, 40.0f, -200.0f);
    const glm::vec3 beside = work + glm::vec3(0.0f, 0.0f, 5.0f);
    // After a click with nothing selected, then after one with a cube selected.
    std::vector<ViewAim> aims;
    game.run(8, [&](int frame) {
        Desk& desk = editor.desk();
        Pointer::aimAt(desk.ec);
        if (frame == 1) {
            EditorViewpoint eye;
            eye.position = work + glm::vec3(0.0f, 0.0f, eye.focus);
            desk.ec.cameraController.setViewpoint(eye);
        }
        if (frame == 5) placed(desk, EntityKind::Cube, beside);
        if (frame != 4 && frame != 7) return;
        const auto draw = [&] { axes.draw(desk.ec, true); };
        // From the right, the pointer first meets the end that points right.
        const float reach = NavigationAxes::extent();
        for (float x = Pointer::WIDTH; !axes.isHovered() && x > Pointer::WIDTH - reach; x -= 4.0f) {
            for (float y = Pointer::HEIGHT; !axes.isHovered() && y > Pointer::HEIGHT - reach; y -= 4.0f) {
                pointer.moveTo({x, y});
                pointer.frame(draw);
            }
        }
        pointer.button(true);
        pointer.frame(draw);
        pointer.button(false);
        pointer.frame(draw);
        aims.push_back(desk.ec.cameraController.aim(desk.scene()));
    }, 0);

    REQUIRE(aims.size() == 2);
    const auto middle = [](const ViewAim& aim) { return aim.ray.origin + aim.ray.direction * aim.focus; };
    // The view stands where the end points: at +X, and seen from there the end on the right is -Z.
    CHECK_NEAR(aims[0].ray.direction, glm::vec3(-1.0f, 0.0f, 0.0f), 1e-3f);
    CHECK_NEAR(middle(aims[0]), work, 1e-2f);
    CHECK_NEAR(aims[1].ray.direction, glm::vec3(0.0f, 0.0f, 1.0f), 1e-3f);
    CHECK_NEAR(middle(aims[1]), beside, 1e-2f);
}

TEST("the Hierarchy's eye hides a subtree whole while the editor authors: its canvas draws nothing, its lamp has no marker") {
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();
    Pointer pointer;
    GizmoOverlay overlay;
    Watch& seen = watch(game);
    const glm::vec4 green(0.0f, 1.0f, 0.0f, 1.0f);

    // The eye hides the room after frame 1 and shows it after frame 2.
    EntityId lamp;
    std::vector<bool> drawn;
    std::vector<long> marked;
    game.run(3, [&](int frame) {
        Desk& desk = editor.desk();
        FrameContext& ctx = seen.frame();
        Pointer::aimAt(desk.ec);
        Scene& scene = desk.scene();
        if (frame == 1) {
            ctx.chrome.viewport = {0, 0, 1280, 720};
            desk.ec.cameraController.setViewpoint(EditorViewpoint{{0.0f, 1.0f, 12.0f}});
            const EntityId room = scene.createEntity();
            scene.add(room, Transform{});
            lamp = placed(desk, EntityKind::PointLight, {0.0f, 1.0f, 0.0f});
            HierarchyOperations::setParent(scene, lamp, room);
            const EntityId menu = UI::canvas(scene, "Menu");
            HierarchyOperations::setParent(scene, menu, room);
            UI::panel(scene, menu, UIElement::at({0.0f, 0.0f}, {0.0f, 0.0f}, {200.0f, 100.0f}), green);
            desk.state.document.hiddenInView = {room};
        } else {
            const std::vector<UIQuad>& quads = ctx.ui->quads;
            drawn.push_back(
                std::any_of(quads.begin(), quads.end(), [&](const UIQuad& q) { return q.top == green; })
            );
            pointer.frame([&] { overlay.markers().draw(desk.ec); });
            const auto& shown = overlay.markers().drawn();
            marked.push_back(
                std::count_if(shown.begin(), shown.end(), [&](const auto& m) { return m.id == lamp; })
            );
            desk.state.document.hiddenInView.clear();
        }
        // EditorSystem gives the next frame its chrome, and the editor here does not.
        ctx.chrome.authoring    = true;
        ctx.chrome.hiddenInView = desk.state.document.hiddenInView;
    }, 0);

    REQUIRE(drawn.size() == 2);
    CHECK(!drawn[0]);
    CHECK(marked[0] == 0);
    CHECK(drawn[1]);
    CHECK(marked[1] == 1);
}

TEST("a click on the game's UI selects the element under it, unless the Hierarchy's lock holds it") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    const EntityId button = desk.scene().createEntity();
    Visibility seen;
    seen.hasCamera = true;
    UIDrawData drawn;
    drawn.pointerTarget      = button;
    desk.ec.frame.visibility = &seen;
    desk.ec.frame.ui         = &drawn;
    Pointer pointer;
    GizmoOverlay overlay;
    Pointer::aimAt(desk.ec);
    desk.ec.input.pointer = PointerOwner::GameUI;
    const auto click = [&] {
        pointer.button(true);
        pointer.frame([&] { overlay.handleViewportPick(desk.ec); });
        pointer.button(false);
        pointer.frame([] {});
    };

    desk.state.document.lockedInView = {button};
    click();
    CHECK(desk.state.document.selection.active() != button);
    desk.state.document.lockedInView.clear();
    click();
    CHECK(desk.state.document.selection.active() == button);
}

TEST("an Alt copy never dragged off its original is taken back whole, the unsaved mark too") {
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();
    Pointer pointer;
    GizmoOverlay overlay;

    EntityId box;
    size_t made   = 0;
    size_t copied = 0;
    game.run(8, [&](int frame) {
        Desk& desk = editor.desk();
        Pointer::aimAt(desk.ec);
        if (frame == 1) {
            desk.ec.cameraController.setViewpoint(EditorViewpoint{{0.0f, 1.0f, 8.0f}});
            box = placed(desk, EntityKind::Cube, {0.0f, 1.0f, 0.0f});
            desk.state.document.selection.select(box);
            desk.state.person.tool = EditorTool::Scale;
            desk.state.document.commands.markSaved();
            made = desk.scene().entityCount();
        }
        // The view frames the box by frame 3.
        if (frame < 3) return;
        // The X handle's shaft with Alt held, pressed at frame 4 and released at frame 6, without moving.
        pointer.moveTo(onScreen(desk.ec.frame, {0.0f, 1.0f, 0.0f}) + glm::vec2(40.0f, 0.0f));
        pointer.key(ImGuiMod_Alt, frame >= 4 && frame <= 6);
        pointer.button(frame >= 4 && frame <= 5);
        pointer.frame([&] { overlay.drawTransformGizmo(desk.ec); });
        copied = std::max(copied, desk.scene().entityCount());
    }, 0);

    Desk& desk = editor.desk();
    REQUIRE(copied == made + 1);
    CHECK(desk.scene().entityCount() == made);
    CHECK(!desk.state.document.commands.canRedo());
    CHECK(!desk.state.document.commands.isDirty());
}

TEST("an Alt-drag is one undo step: undo takes the copy away, and redo puts it back where it was let go") {
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();
    Pointer pointer;
    GizmoOverlay overlay;

    EntityId box;
    glm::vec2 press(0.0f);
    size_t steps = 0;
    game.run(12, [&](int frame) {
        Desk& desk = editor.desk();
        Pointer::aimAt(desk.ec);
        if (frame == 1) {
            desk.ec.cameraController.setViewpoint(EditorViewpoint{{0.0f, 1.0f, 8.0f}});
            box = placed(desk, EntityKind::Cube, {0.0f, 1.0f, 0.0f});
            desk.state.document.selection.select(box);
            desk.state.person.tool = EditorTool::Translate;
            steps                  = desk.state.document.commands.undoDepth();
        }
        // The view frames the box by frame 3.
        if (frame < 3) return;
        // The X shaft with Alt held, pressed at frame 4, 60 pixels to the right by 9, released at 10.
        if (frame == 3) press = onScreen(desk.ec.frame, {0.0f, 1.0f, 0.0f}) + glm::vec2(40.0f, 0.0f);
        const float along = 60.0f * static_cast<float>(std::clamp(frame - 4, 0, 5)) / 5.0f;
        const bool held   = frame >= 4 && frame <= 9;
        pointer.moveTo(press + glm::vec2(along, 0.0f));
        pointer.key(ImGuiMod_Alt, held);
        pointer.button(held);
        pointer.frame([&] { overlay.drawTransformGizmo(desk.ec); });
        if (!held) desk.state.document.commands.endGesture();
    }, 0);

    Desk& desk = editor.desk();
    Scene& scene = desk.scene();
    const EntityId copy = desk.state.document.selection.active();
    REQUIRE(copy != box);
    const glm::vec3 letGo = scene.get<Transform>(copy).position;
    CHECK(letGo.x > 0.2f);
    CHECK(scene.get<Transform>(box).position == glm::vec3(0.0f, 1.0f, 0.0f));
    CHECK(desk.state.document.commands.undoDepth() == steps + 1);

    undo(desk.ec);
    CHECK(!scene.isAlive(copy));
    CHECK(scene.isAlive(box));
    redo(desk.ec);
    REQUIRE(scene.isAlive(copy));
    CHECK(scene.get<Transform>(copy).position == letGo);
}

TEST("a box the gizmo scales takes its collider with it as it goes, and one undo puts both back") {
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();
    Pointer pointer;
    GizmoOverlay overlay;

    EntityId box;
    glm::vec2 origin(0.0f);
    std::vector<glm::vec2> drawn;  // For each frame of the drag, the box's X scale and its collider's half width.
    game.run(14, [&](int frame) {
        Desk& desk = editor.desk();
        Pointer::aimAt(desk.ec);
        if (frame == 1) {
            desk.ec.cameraController.setViewpoint(EditorViewpoint{{0.0f, 1.0f, 8.0f}});
            box = placed(desk, EntityKind::Cube, {0.0f, 1.0f, 0.0f});
            desk.scene().add(box, Collider{});
            desk.state.document.selection.select(box);
            desk.state.person.tool = EditorTool::Scale;
        }
        // The view frames the box by frame 3.
        if (frame < 3) return;
        origin = onScreen(desk.ec.frame, {0.0f, 1.0f, 0.0f});
        // The X handle's shaft, pressed at frame 4. By 9 the pointer is twice as far out, and it releases at 10.
        const float along = 40.0f + 40.0f * static_cast<float>(std::clamp(frame - 4, 0, 5)) / 5.0f;
        pointer.moveTo(origin + glm::vec2(along, 0.0f));
        pointer.button(frame >= 4 && frame <= 9);
        pointer.frame([&] { overlay.drawTransformGizmo(desk.ec); });
        if (frame >= 5 && frame <= 9) {
            const float wide = desk.scene().get<Transform>(box).scale.x;
            drawn.emplace_back(wide, desk.scene().get<Collider>(box).parts[0].halfExtents.x);
        }
    }, 0);

    Desk& desk = editor.desk();
    REQUIRE(drawn.size() == 5);
    CHECK(drawn.back().x > 1.5f);
    for (const glm::vec2& seen : drawn) CHECK_NEAR(seen.y, 0.5f * seen.x, 1e-5f);
    const Collider& scaled = desk.scene().get<Collider>(box);
    CHECK_NEAR(scaled.parts[0].halfExtents, glm::vec3(0.5f * drawn.back().x, 0.5f, 0.5f), 1e-5f);

    undo(desk.ec);
    CHECK(desk.scene().get<Transform>(box).scale == glm::vec3(1.0f));
    CHECK(desk.scene().get<Collider>(box).parts[0].halfExtents == glm::vec3(0.5f));
    redo(desk.ec);
    CHECK_NEAR(desk.scene().get<Collider>(box).parts[0].halfExtents.x, 0.5f * drawn.back().x, 1e-5f);
}

TEST("in World space too the Scale tool's handles follow a turned box, which grows along the one that is dragged") {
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
            // The box's own Z then points along the world's X, to the right of the view.
            const glm::vec3 up(0.0f, 1.0f, 0.0f);
            desk.scene().get<Transform>(box).rotation = glm::angleAxis(glm::half_pi<float>(), up);
            desk.state.document.selection.select(box);
            desk.state.person.tool      = EditorTool::Scale;
            desk.state.person.gizmoMode = GizmoMode::World;
        }
        // The view frames the box by frame 3.
        if (frame < 3) return;
        // The shaft of the handle to the right, pressed at frame 4. By 9 the pointer is twice as far out, and it releases at 10.
        const float along = 40.0f + 40.0f * static_cast<float>(std::clamp(frame - 4, 0, 5)) / 5.0f;
        pointer.moveTo(onScreen(desk.ec.frame, {0.0f, 1.0f, 0.0f}) + glm::vec2(along, 0.0f));
        pointer.button(frame >= 4 && frame <= 9);
        pointer.frame([&] { overlay.drawTransformGizmo(desk.ec); });
    }, 0);

    const glm::vec3 scale = editor.desk().scene().get<Transform>(box).scale;
    CHECK(scale.z > 1.5f);
    CHECK(scale.x == 1.0f);
    CHECK(scale.y == 1.0f);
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
            ground = createEntity(desk.ec, EntityKind::Terrain);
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

TEST("a stroke drawn cornerwise is undone and redone over the ground along it, not all of the box about it") {
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();
    Pointer pointer;
    TerrainToolOverlay brush;

    TerrainHandle land;
    std::vector<float> flat;
    GridRegion box;  // Around every dab.
    game.run(16, [&](int frame) {
        Desk& desk = editor.desk();
        Pointer::aimAt(desk.ec);
        if (frame == 1) {
            const EntityId ground = placed(desk, EntityKind::Terrain, glm::vec3(0.0f));
            land = desk.scene().get<Terrain>(ground).terrain;
            flat = desk.resources().get(land).heights;
            // High over the middle of the ground, looking down at it.
            desk.ec.cameraController.setViewpoint(EditorViewpoint{{0.0f, 30.0f, 9.0f}, 0.0f, -1.28f});
            desk.state.person.panels.showTerrain = true;
            desk.state.shell.terrainTool.tool    = TerrainTool::Raise;
            desk.state.shell.terrainTool.radius  = 1.5f;
            desk.state.document.terrainTarget    = ground;
        }
        if (frame < 3) return;
        // One dab a frame from 3 to 12, each further along than the last, and the release at 13.
        const float along = 2.0f * (static_cast<float>(frame) - 7.5f);
        pointer.moveTo(onScreen(desk.ec.frame, {along, 0.0f, 0.5f * along}));
        pointer.button(frame <= 12);
        const uint64_t was = desk.resources().get(land).version();
        pointer.frame([&] { brush.update(desk.ec); });
        const auto dabbed = desk.resources().get(land).changedSince(was);
        REQUIRE(dabbed);
        for (const GridRegion& region : *dabbed) box.add(region);
    }, 0);

    Desk& desk = editor.desk();
    const std::vector<float> raised = desk.resources().get(land).heights;
    REQUIRE(raised != flat);
    const auto takesTo = [&](const auto& act, const std::vector<float>& heights) {
        const uint64_t was = desk.resources().get(land).version();
        act(desk.ec);
        CHECK(desk.resources().get(land).heights == heights);
        const auto said = desk.resources().get(land).changedSince(was);
        REQUIRE(said);
        int64_t cells = 0;
        for (const GridRegion& region : *said) cells += region.cells();
        CHECK(cells > 0);
        CHECK(2 * cells < box.cells());
    };
    takesTo(undo, flat);
    takesTo(redo, raised);
}

TEST("the brush's rim is drawn in the frame the pointer is in, round the point under it") {
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();
    Pointer pointer;
    TerrainToolOverlay brush;

    // The frames whose own drawing holds a rim around the point the pointer is on.
    int rimmed = 0;
    int aimed  = 0;
    game.run(8, [&](int frame) {
        Desk& desk = editor.desk();
        Pointer::aimAt(desk.ec);
        if (frame == 1) {
            const EntityId ground = placed(desk, EntityKind::Terrain, glm::vec3(0.0f));
            // High over the middle of the ground, looking down at it.
            desk.ec.cameraController.setViewpoint(EditorViewpoint{{0.0f, 30.0f, 9.0f}, 0.0f, -1.28f});
            desk.state.person.panels.showTerrain = true;
            desk.state.shell.terrainTool.tool    = TerrainTool::Raise;
            desk.state.document.terrainTarget    = ground;
        }
        if (frame < 3) return;
        const glm::vec3 under(static_cast<float>(frame - 5) * 3.0f, 0.0f, 0.0f);
        pointer.moveTo(onScreen(desk.ec.frame, under));
        pointer.frame([&] { brush.update(desk.ec); });

        // The rim's point toward +X, which a line of this frame must pass through.
        const float reach = desk.state.shell.terrainTool.radius;
        ++aimed;
        if (drawnNear(onScreen(desk.ec.frame, under + glm::vec3(reach, 0.0f, 0.0f)), 4.0f)) ++rimmed;

        if (frame != 8) return;
        // A brush takes at least a step of the ground's grid, and at most half of the ground.
        const Terrain& ground = desk.scene().get<Terrain>(desk.state.document.terrainTarget);
        const TerrainAsset& land = desk.resources().get(ground.terrain);
        float& radius = desk.state.shell.terrainTool.radius;
        for (const auto& [asked, taken] : {std::pair(0.0f, land.spacing()), std::pair(1e9f, land.size * 0.5f)}) {
            radius = asked;
            pointer.frame([&] { brush.update(desk.ec); });
            CHECK(radius == taken);
        }
    }, 0);

    REQUIRE(aimed == 6);
    CHECK(rimmed == aimed);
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

TEST("the middle of the scale gizmo scales every selected box alike on all axes, snapped by the largest, and one undo puts them back") {
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();
    Pointer pointer;
    GizmoOverlay overlay;

    constexpr float SNAP = 0.5f;
    const glm::vec3 slabScale(2.0f, 1.0f, 0.5f);
    EntityId box, slab;
    glm::vec2 press(0.0f);
    game.run(12, [&](int frame) {
        Desk& desk = editor.desk();
        Pointer::aimAt(desk.ec);
        if (frame == 1) {
            desk.ec.cameraController.setViewpoint(EditorViewpoint{{0.0f, 1.0f, 12.0f}});
            box  = placed(desk, EntityKind::Cube, {-3.0f, 1.0f, 0.0f});
            slab = placed(desk, EntityKind::Cube, {0.0f, 1.0f, 0.0f}, slabScale);
            desk.state.document.selection.select(box);
            desk.state.document.selection.add(slab);
            desk.state.person.tool              = EditorTool::Scale;
            desk.state.person.prefs.snapEnabled = true;
            desk.state.person.prefs.snapScale   = SNAP;
        }
        // The view frames the boxes by frame 3.
        if (frame < 3) return;
        // Pressed on the slab's middle at frame 4, 60 pixels to the right by 9, released at 10.
        if (frame == 3) press = onScreen(desk.ec.frame, {0.0f, 1.0f, 0.0f});
        const float along = 60.0f * static_cast<float>(std::clamp(frame - 4, 0, 5)) / 5.0f;
        pointer.moveTo(press + glm::vec2(along, 0.0f));
        pointer.button(frame >= 4 && frame <= 9);
        pointer.frame([&] { overlay.drawTransformGizmo(desk.ec); });
    }, 0);

    Desk& desk   = editor.desk();
    Scene& scene = desk.scene();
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
}

TEST("a drag of several moves each once: the roots alike, a child under a selected parent along with it") {
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();
    Pointer pointer;
    GizmoOverlay overlay;

    EntityId left, right, child;
    glm::vec3 childLocal(0.0f);
    glm::vec2 press(0.0f);
    game.run(12, [&](int frame) {
        Desk& desk = editor.desk();
        Pointer::aimAt(desk.ec);
        if (frame == 1) {
            desk.ec.cameraController.setViewpoint(EditorViewpoint{{0.0f, 1.0f, 12.0f}});
            left  = placed(desk, EntityKind::Cube, {-2.0f, 1.0f, 0.0f});
            right = placed(desk, EntityKind::Cube, {2.0f, 1.0f, 0.0f});
            child = placed(desk, EntityKind::Cube, {0.0f, 2.0f, 0.0f});
            HierarchyOperations::setParent(desk.scene(), child, left);
            childLocal = desk.scene().get<Transform>(child).position;
            desk.state.document.selection.select(left);
            desk.state.document.selection.add(right);
            desk.state.document.selection.add(child);
            desk.state.document.selection.makeActive(child);
            desk.state.person.tool      = EditorTool::Translate;
            desk.state.person.gizmoMode = GizmoMode::World;
        }
        if (frame < 3) return;
        // The X shaft of the child's gizmo, pressed at frame 4, dragged 60 pixels by 9, released at 10.
        if (frame == 3) {
            const glm::vec3 at = glm::vec3(HierarchyOperations::computeWorldMatrix(desk.scene(), child)[3]);
            press = onScreen(desk.ec.frame, at) + glm::vec2(40.0f, 0.0f);
        }
        const float along = 60.0f * static_cast<float>(std::clamp(frame - 4, 0, 5)) / 5.0f;
        pointer.moveTo(press + glm::vec2(along, 0.0f));
        pointer.button(frame >= 4 && frame <= 9);
        pointer.frame([&] { overlay.drawTransformGizmo(desk.ec); });
    }, 0);

    Desk& desk = editor.desk();
    const float leftMoved  = desk.scene().get<Transform>(left).position.x + 2.0f;
    const float rightMoved = desk.scene().get<Transform>(right).position.x - 2.0f;
    CHECK(leftMoved > 0.2f);
    CHECK_NEAR(leftMoved, rightMoved, 1e-4f);
    CHECK(desk.scene().get<Transform>(child).position == childLocal);
    undo(desk.ec);
    CHECK(desk.scene().get<Transform>(left).position == glm::vec3(-2.0f, 1.0f, 0.0f));
    CHECK(desk.scene().get<Transform>(right).position == glm::vec3(2.0f, 1.0f, 0.0f));
}

TEST("a click on a part of a placed thing selects the thing first, and the next click the part") {
    Scene scene;
    const EntityId house = scene.createEntity();
    const EntityId door  = scene.createEntity();
    const EntityId knob  = scene.createEntity();
    const EntityId loose = scene.createEntity();
    scene.add(house, PrefabInstance{});
    HierarchyOperations::setParent(scene, door, house);
    HierarchyOperations::setParent(scene, knob, door);

    CHECK(clickTarget(scene, knob, {}) == house);
    CHECK(clickTarget(scene, knob, house) == knob);
    CHECK(clickTarget(scene, knob, knob) == knob);
    CHECK(clickTarget(scene, door, knob) == door);
    // After a click on something else, a click starts at the outermost thing again.
    CHECK(clickTarget(scene, knob, loose) == house);
    CHECK(clickTarget(scene, loose, house) == loose);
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

    // The size of an element stretched across its parent is an inset, so the least size of one pixel does not hold for it.
    UIElement stretched;
    stretched.relativeSize = {1.0f, 0.0f};
    stretched.size.x       = -40.0f;
    CHECK(dragRect(stretched, RectHandle::Left, {10.0f, 0.0f}).size.x == -50.0f);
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
