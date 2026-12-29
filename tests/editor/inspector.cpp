// The Inspector's cards as a person uses them, through ImGui without a window.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <initializer_list>
#include <optional>
#include <string>
#include <vector>

#include <glm/gtc/quaternion.hpp>
#include <imgui.h>
#include <imgui_internal.h>

#include "core/input_map.h"
#include "ecs/component/animation/animation.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/animation/bone_socket.h"
#include "ecs/component/audio/audio_listener.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/light/irradiance_volume.h"
#include "ecs/component/light/light.h"
#include "ecs/component/net/net_local.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/lod.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/ui/ui_button.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/component/ui/ui_image.h"
#include "ecs/component/ui/ui_text.h"
#include "ecs/hierarchy_operations.h"
#include "io/asset/engine_assets.h"
#include "io/project/project.h"
#include "io/scene/prefab_ref.h"
#include "resource/asset/font_asset.h"
#include "resource/asset/material_asset.h"
#include "resource/asset_ref.h"
#include "actions/edit_actions.h"
#include "actions/prefab_actions.h"
#include "panels/inspector/inspector_panel.h"
#include "ecs/component/script/script_component.h"
#include "system/script/behavior.h"
#include "system/script/behavior_registry.h"
#include "system/script/behaviors.h"
#include "ui/asset/asset_drag.h"
#include "ui/euler_cache.h"
#include "ui/style/editor_style.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/lists.h"
#include "ui/field_label.h"
#include "ui/rows.h"
#include "undo/component_commands.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"
#include "harness/text.h"

namespace EditorInspector {

class Facing : public Vkm::Engine::Behavior<Facing> {
    public:
        glm::quat turn = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
};

class Pace : public Vkm::Engine::Behavior<Pace> {
    public:
        float speed = 2.0f;
};

class Stops : public Vkm::Engine::Behavior<Stops> {
    public:
        std::vector<float> at = {1.0f, 2.0f, 3.0f};
};

class Brush : public Vkm::Engine::Behavior<Brush> {
    public:
        Vkm::Engine::AssetRef<Vkm::Engine::MaterialAsset> paint;
        Vkm::Engine::PrefabRef                            splash;
};

} // namespace EditorInspector

VKM_BEHAVIOR(::EditorInspector::Facing)
    VKM_F(turn, "Which way it faces")
VKM_REFLECT_END()

VKM_BEHAVIOR(::EditorInspector::Pace)
    VKM_F(speed, "How fast it goes")
VKM_REFLECT_END()

VKM_BEHAVIOR(::EditorInspector::Stops)
    VKM_F(at, "Where it stops")
VKM_REFLECT_END()

VKM_BEHAVIOR(::EditorInspector::Brush)
    VKM_F(paint, "What it paints with")
    VKM_F(splash, "What it leaves where it hits")
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;
using EditorInspector::Brush;
using EditorInspector::Facing;
using EditorInspector::Pace;
using EditorInspector::Stops;

TEST("a typed rotation axis lands on the rotation as it is, after any turn from outside, however small") {
    EulerCache<int> euler;
    euler.sync(1, glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
    // A gizmo turns it a degree and a half about Y, then X is typed.
    const glm::quat turned = glm::angleAxis(glm::radians(1.5f), glm::vec3(0.0f, 1.0f, 0.0f));
    euler.sync(1, turned);
    euler.degrees()[0] = 10.0f;
    const glm::quat typed = euler.toQuat();
    const glm::quat meant = glm::quat(glm::radians(glm::vec3(10.0f, 1.5f, 0.0f)));
    CHECK(glm::abs(glm::dot(typed, meant)) > 1.0f - 1e-6f);

    // As they were typed, not as the rotation converts back to angles.
    euler.degrees()[0] = 90.0f;
    euler.degrees()[1] = 30.0f;
    const glm::quat upright = euler.toQuat();
    euler.sync(1, upright);
    CHECK(euler.degrees()[0] == 90.0f);
    CHECK(euler.degrees()[1] == 30.0f);
}

TEST("a rotation reads as the angles that turn least, a half turn about Y as 180 about Y alone") {
    const auto read = [](const glm::quat& q) {
        EulerCache<int> euler;
        euler.sync(1, q);
        CHECK(glm::abs(glm::dot(euler.toQuat(), q)) > 1.0f - 1e-6f);
        return glm::vec3(euler.degrees()[0], euler.degrees()[1], euler.degrees()[2]);
    };
    for (const glm::vec3& typed : {
        glm::vec3(0.0f, 180.0f, 0.0f),
        glm::vec3(0.0f, 120.0f, 0.0f),
        glm::vec3(0.0f, -135.0f, 0.0f),
        glm::vec3(0.0f, -90.0f, 0.0f),
        glm::vec3(180.0f, 0.0f, 0.0f),
        glm::vec3(0.0f, 0.0f, 180.0f),
        glm::vec3(-20.0f, 150.0f, 0.0f),
        glm::vec3(170.0f, 0.0f, 0.0f),
        glm::vec3(30.0f, 45.0f, 60.0f),
    }) {
        // Stored either way: q and -q are one rotation.
        const glm::quat q(glm::radians(typed));
        for (const glm::quat& stored : {q, -q}) {
            const glm::vec3 shown = read(stored);
            for (int axis = 0; axis < 3; ++axis) CHECK_NEAR(shown[axis], typed[axis], 0.01f);
        }
    }

    // A step of float off a quarter turn about Y, where X and Z turn as one, the angles are still that rotation's.
    for (int steps = 0; steps < 81; ++steps) {
        glm::quat q(glm::radians(glm::vec3(75.0f, -90.0f, 75.0f)));
        for (int part = 0, left = steps; part < 4; ++part, left /= 3) {
            if (left % 3 > 0) q[part] = std::nextafter(q[part], left % 3 == 1 ? 1.0f : -1.0f);
        }
        read(q);
    }
}

namespace {

ImGuiID inspectorId(std::initializer_list<const char*> path) {
    const char* const* last = path.end() - 1;
    for (const char* const* part = path.begin(); part != last; ++part) ImGui::PushID(*part);
    const ImGuiID id = ImGui::GetID(*last);
    for (const char* const* part = path.begin(); part != last; ++part) ImGui::PopID();
    return id;
}

// The field of number @p index in a row of several.
ImGuiID numberId(std::initializer_list<const char*> row, int index) {
    for (const char* part : row) ImGui::PushID(part);
    ImGui::PushID(index);
    const ImGuiID id = ImGui::GetID("##v");
    ImGui::PopID();
    for (size_t i = 0; i < row.size(); ++i) ImGui::PopID();
    return id;
}

void press(Pointer& pointer, ImGuiID id, const std::function<void()>& draw) {
    ImGui::ActivateItemByID(id);
    pointer.frame(draw);
}

// Types a number over the field's own, as after a double click on it, and gives it by Enter.
void type(Pointer& pointer, ImGuiID field, const char* number, const std::function<void()>& draw) {
    ImGui::ActivateItemByID(field);
    ImGui::GetCurrentContext()->NavNextActivateFlags = ImGuiActivateFlags_PreferInput;
    pointer.frame(draw);
    ImGui::GetIO().AddInputCharactersUTF8(number);
    pointer.frame(draw);
    pointer.key(ImGuiKey_Enter, true);
    pointer.frame(draw);
    pointer.key(ImGuiKey_Enter, false);
    pointer.frame(draw);
}

// Resets a row by its menu, as after a right click on its label.
void resetRow(Pointer& pointer, const char* card, const char* label, const std::function<void()>& draw) {
    const auto inRow = [&](const auto& then) {
        pointer.frame([&] {
            draw();
            ImGui::PushID(card);
            ImGui::PushID(label);
            then();
            ImGui::PopID();
            ImGui::PopID();
        });
    };
    inRow([] { ImGui::OpenPopupEx(ImGui::GetID("##rowMenu")); });
    ImGuiID reset = 0;
    inRow([&] {
        if (!ImGui::BeginPopup("##rowMenu")) return;
        reset = ImGui::GetID("Reset to Default");
        ImGui::EndPopup();
    });
    REQUIRE(reset != 0);
    press(pointer, reset, draw);
}

bool tipShowsAt(
    Pointer& pointer,
    const glm::vec2& at,
    const std::string& tip,
    const std::function<void()>& draw
) {
    // A few long frames without movement last longer than the tooltip's delay.
    ImGui::GetIO().DeltaTime = 0.25f;
    pointer.moveTo(at);
    bool tipped = false;
    for (int rest = 0; rest < 3 && !tipped; ++rest) {
        pointer.frame([&] {
            ImGui::LogToBuffer();
            draw();
            const std::string text = ImGui::GetCurrentContext()->LogBuffer.c_str();
            tipped = text.find(tip) != std::string::npos;
            ImGui::LogFinish();
        });
    }
    return tipped;
}

// Whether the tip shows over a label of the Inspector.
bool tipShows(Desk& desk, const std::string& tip) {
    Pointer pointer;
    InspectorPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };
    pointer.frame(draw);
    for (float y = 0.0f; y < Pointer::HEIGHT; y += 4.0f) {
        for (float x = 12.0f; x < 100.0f; x += 24.0f) {
            if (tipShowsAt(pointer, {x, y}, tip, draw)) return true;
        }
    }
    return false;
}

std::string inspectorText(Desk& desk, InspectorPanel& panel, Pointer& pointer) {
    std::string text;
    pointer.frame([&] {
        ImGui::LogToBuffer();
        panel.draw(desk.ec);
        text = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
    });
    return text;
}

template <typename Dress>
std::vector<EntityId> lamps(Desk& desk, const std::vector<glm::vec3>& places, Dress&& dress) {
    Scene& scene = desk.scene();
    std::vector<EntityId> made;
    for (size_t i = 0; i < places.size(); ++i) {
        made.push_back(scene.createEntity());
        Transform pose;
        pose.position = places[i];
        scene.add(made.back(), pose);
        Light light = generateLight(LightType::Point);
        dress(light, i);
        scene.add(made.back(), light);
        desk.state.document.selection.add(made.back());
    }
    return made;
}

} // namespace

TEST("a value the rest of the selection holds differently shows a dash in its place, a vector's by number, never a list's") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const std::vector<glm::vec3> places = {{1.5f, 3.25f, 4.75f}, {9.5f, 3.25f, 4.75f}};
    const std::vector<EntityId> made = lamps(desk, places, [](Light& light, size_t i) {
        light.intensity = i == 0 ? 2.5f : 7.25f;
    });
    // A list is never compared, so the card shows only its own entity's parts.
    for (size_t i = 0; i < made.size(); ++i) {
        Collider collider;
        collider.parts[0].center = {0.0f, i == 0 ? 0.625f : 1.875f, 0.0f};
        scene.add(made[i], collider);
        UIElement element;
        element.position = {611.5f, i == 0 ? 8.5f : 22.5f};
        scene.add(made[i], element);
    }
    Pointer pointer;
    InspectorPanel panel;

    // ImGui logs a field's own text too, which it draws transparent under the editor's, so a value the editor shows is in the log twice.
    const std::string shown = inspectorText(desk, panel, pointer);
    CHECK(countIn(shown, MIXED_DASH) == 3);
    CHECK(countIn(shown, "7.25") == 1);
    CHECK(countIn(shown, "9.50") == 1);
    CHECK(countIn(shown, "3.25") == 2);
    CHECK(countIn(shown, "4.75") == 2);
    CHECK(countIn(shown, "1.88") == 2);
    CHECK(countIn(shown, "611.5") == 2);
    CHECK(countIn(shown, "22.5") == 1);
}

TEST("a number typed in a row of several reaches the rest of the selection alone, so each keeps its others, in one step") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const std::vector<glm::vec2> column = {{10.0f, 20.0f}, {12.0f, 60.0f}, {17.0f, 100.0f}};
    std::vector<EntityId> buttons;
    for (size_t i = 0; i < column.size(); ++i) {
        buttons.push_back(scene.createEntity());
        UIElement element;
        element.position = column[i];
        scene.add(buttons.back(), element);
        UIButton button;
        button.shape.borderWidth = static_cast<float>(i);
        scene.add(buttons.back(), button);
        ParticleEmitter sparks;
        sparks.size = {0.1f, 1.0f + static_cast<float>(i)};
        scene.add(buttons.back(), sparks);
        desk.state.document.selection.add(buttons.back());
    }
    Pointer pointer;
    InspectorPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    // The X of a position, the rounding in a button's shape, and the low end of a range, which takes its high end along.
    ImGuiID across   = 0;
    ImGuiID rounding = 0;
    ImGuiID least    = 0;
    pointer.frame([&] {
        draw();
        across   = numberId({"UI Element", "position"}, 0);
        rounding = inspectorId({"UI Button", "cornerRadius", "##v"});
        least    = inspectorId({"Particle Emitter", "size", "##min"});
    });
    type(pointer, across, "40", draw);
    type(pointer, rounding, "6", draw);
    type(pointer, least, "0.5", draw);
    for (size_t i = 0; i < buttons.size(); ++i) {
        CHECK(scene.get<UIElement>(buttons[i]).position == glm::vec2(40.0f, column[i].y));
        CHECK(scene.get<UIButton>(buttons[i]).shape.cornerRadius == 6.0f);
        CHECK(scene.get<UIButton>(buttons[i]).shape.borderWidth == static_cast<float>(i));
        CHECK(scene.get<ParticleEmitter>(buttons[i]).size.min == 0.5f);
        CHECK(scene.get<ParticleEmitter>(buttons[i]).size.max == 3.0f);
    }

    for (int step = 0; step < 3; ++step) EditorActions::undo(desk.ec);
    CHECK(!desk.state.document.commands.canUndo());
    for (size_t i = 0; i < buttons.size(); ++i) {
        CHECK(scene.get<UIElement>(buttons[i]).position == column[i]);
    }
}

TEST("an alpha typed for several pictures leaves each its own hue, and a hex code each its own alpha, one step each") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const std::vector<glm::vec4> tints = {{1.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f, 0.8f}, {0.0f, 0.0f, 1.0f, 0.6f}};
    std::vector<EntityId> pictures;
    for (const glm::vec4& tint : tints) {
        pictures.push_back(scene.createEntity());
        scene.add(pictures.back(), UIElement{});
        scene.add(pictures.back(), UIImage{}).color = tint;
        desk.state.document.selection.add(pictures.back());
    }
    Pointer pointer;
    InspectorPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    ImGuiID swatch = 0;
    pointer.frame([&] {
        draw();
        swatch = inspectorId({"UI Image", "color", "##v", "##swatch"});
    });
    press(pointer, swatch, draw);
    pointer.frame(draw);
    pointer.frame(draw);
    ImGuiContext& g = *ImGui::GetCurrentContext();
    REQUIRE(g.OpenPopupStack.Size == 1);
    ImGuiWindow& picker = *g.OpenPopupStack[0].Window;

    type(pointer, ImHashStr("##v", 0, picker.GetID(3)), "0.25", draw);
    desk.state.document.commands.endGesture();
    for (size_t i = 0; i < pictures.size(); ++i) {
        CHECK(scene.get<UIImage>(pictures[i]).color == glm::vec4(glm::vec3(tints[i]), 0.25f));
    }
    EditorActions::undo(desk.ec);

    type(pointer, picker.GetID("##hex"), "#FFFF00", draw);
    desk.state.document.commands.endGesture();
    for (size_t i = 0; i < pictures.size(); ++i) {
        CHECK(scene.get<UIImage>(pictures[i]).color == glm::vec4(1.0f, 1.0f, 0.0f, tints[i].w));
    }
    EditorActions::undo(desk.ec);
    for (size_t i = 0; i < pictures.size(); ++i) CHECK(scene.get<UIImage>(pictures[i]).color == tints[i]);
    CHECK(!desk.state.document.commands.canUndo());
}

TEST("a position's axis typed as the active one already has it lines the rest of the selection up with it") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const std::vector<glm::vec3> places = {{1.0f, 5.0f, -2.0f}, {4.0f, 3.0f, -6.0f}};
    const std::vector<EntityId> made = lamps(desk, places, [](Light&, size_t) {});
    Pointer pointer;
    InspectorPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    ImGuiID up = 0;
    pointer.frame([&] {
        draw();
        up = numberId({"Transform", "position"}, 1);
    });
    type(pointer, up, "3", draw);
    CHECK(scene.get<Transform>(made[0]).position == glm::vec3(1.0f, 3.0f, -2.0f));
    CHECK(scene.get<Transform>(made[1]).position == places[1]);
}

TEST("an angle typed for several turns each alike, and Reset to Default on their rotation sets each, one step each, in a Bone Socket's offset too") {
    for (const bool socket : {false, true}) {
        const char* card = socket ? "Bone Socket" : "Transform";
        Bench bench;
        Desk& desk = bench.desk;
        openProject();
        Scene& scene = desk.scene();
        const std::vector<glm::vec3> places = {{0.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}};
        const std::vector<EntityId> made = lamps(desk, places, [](Light&, size_t) {});
        for (const EntityId id : made) scene.add(id, BoneSocket{});
        const auto rotationOf = [&](EntityId id) -> glm::quat& {
            return socket ? scene.get<BoneSocket>(id).offset.rotation : scene.get<Transform>(id).rotation;
        };
        const auto about = [](float degrees) {
            return glm::angleAxis(glm::radians(degrees), glm::vec3(0.0f, 1.0f, 0.0f));
        };
        // Whether the first and the second stand turned by these angles about Y.
        const auto turned = [&](float first, float second) {
            const auto stands = [&](EntityId id, float degrees) {
                return glm::abs(glm::dot(rotationOf(id), about(degrees))) > 1.0f - 1e-5f;
            };
            return stands(made[0], first) && stands(made[1], second);
        };
        rotationOf(made[0]) = about(90.0f);
        rotationOf(made[1]) = about(30.0f);
        Pointer pointer;
        InspectorPanel panel;
        const auto draw = [&] { panel.draw(desk.ec); };

        ImGuiID yaw = 0;
        pointer.frame([&] {
            draw();
            yaw = numberId({card, "rotation"}, 1);
        });
        type(pointer, yaw, "40", draw);
        desk.state.document.commands.endGesture();
        CHECK(turned(100.0f, 40.0f));
        resetRow(pointer, card, "Rotation", draw);
        desk.state.document.commands.endGesture();
        CHECK(turned(0.0f, 0.0f));

        EditorActions::undo(desk.ec);
        CHECK(turned(100.0f, 40.0f));
        EditorActions::undo(desk.ec);
        CHECK(turned(90.0f, 30.0f));
        CHECK(!desk.state.document.commands.canUndo());
    }
}

TEST("Auto Aspect ticked on one of several cameras selected is ticked for all") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    std::vector<EntityId> cameras;
    for (const float aspect : {1.0f, 2.0f}) {
        cameras.push_back(scene.createEntity());
        scene.add(cameras.back(), Camera{}).aspect = aspect;
        desk.state.document.selection.add(cameras.back());
    }
    Pointer pointer;
    InspectorPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    ImGuiID automatic = 0;
    pointer.frame([&] {
        draw();
        automatic = inspectorId({"Camera", "Auto Aspect", "##v"});
    });
    press(pointer, automatic, draw);
    for (const EntityId camera : cameras) CHECK(scene.get<Camera>(camera).aspect == 0.0f);
}

TEST("a box the selection holds differently turns on for each at a click, one step") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const std::vector<glm::vec3> places = {{0.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}};
    const std::vector<EntityId> made = lamps(desk, places, [](Light&, size_t) {});
    for (size_t i = 0; i < made.size(); ++i) {
        Collider collider;
        collider.enabled = i == 1;
        scene.add(made[i], collider);
    }
    Pointer pointer;
    InspectorPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    ImGuiID enabled = 0;
    pointer.frame([&] {
        draw();
        enabled = inspectorId({"Collider", "enabled", "##v"});
    });
    press(pointer, enabled, draw);
    CHECK(scene.get<Collider>(made[0]).enabled);
    CHECK(scene.get<Collider>(made[1]).enabled);

    EditorActions::undo(desk.ec);
    CHECK(!scene.get<Collider>(made[0]).enabled);
    CHECK(scene.get<Collider>(made[1]).enabled);
}

TEST("Fit to Mesh and Make Mesh Collider put the shape where a child node draws the mesh, moved, turned and scaled, and one a mesh part cannot hold is not offered") {
    openProject();
    Bench bench;
    Desk& desk   = bench.desk;
    Scene& scene = desk.scene();
    // As an import leaves it: the geometry is on a node below the one that the physics moves. The parent is turned and far from the origin.
    const EntityId crate    = scene.createEntity();
    const EntityId shell    = scene.createEntity();
    const glm::quat quarter = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    scene.add(crate, Transform{{40.0f, 2.0f, -7.0f}, glm::angleAxis(0.7f, glm::vec3(0.0f, 1.0f, 0.0f))});
    scene.add(shell, Transform{{1.0f, 0.5f, 0.0f}, quarter, {4.0f, 1.0f, 2.0f}});
    HierarchyOperations::setParent(scene, shell, crate);
    const MeshHandle cube = desk.resources().add(engineShape(EngineShapes::CUBE), "test:cube");
    scene.add(shell, Mesh{cube, {}});
    scene.add(crate, Collider{});
    desk.state.document.selection.select(crate);
    const auto pressButton = [&](const char* name) {
        Pointer pointer;
        InspectorPanel panel;
        const auto draw = [&] { panel.draw(desk.ec); };
        ImGuiID button = 0;
        pointer.frame([&] {
            draw();
            button = inspectorId({"Collider", name});
        });
        press(pointer, button, draw);
    };

    // The cube is 4 by 1 by 2 and turned a quarter about Y, so it is 2 by 1 by 4 around its node.
    pressButton("Fit to Mesh");
    glm::vec3 least(1e9f), most(-1e9f);
    for (const ColliderPart& part : scene.get<Collider>(crate).parts) {
        least = glm::min(least, part.center - part.halfExtents);
        most  = glm::max(most, part.center + part.halfExtents);
    }
    CHECK_NEAR(least, glm::vec3(0.0f, 0.0f, -2.0f), 1e-4f);
    CHECK_NEAR(most, glm::vec3(2.0f, 1.0f, 2.0f), 1e-4f);
    CHECK(tipShows(desk, "which a mesh collider cannot hold"));

    // Without the turn, it is a position and a scale for each axis. A mirrored axis keeps its sign.
    scene.get<Transform>(shell).rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    scene.get<Transform>(shell).scale.z  = -2.0f;
    pressButton("Make Mesh Collider");
    const std::vector<ColliderPart>& parts = scene.get<Collider>(crate).parts;
    REQUIRE(parts.size() == 1);
    CHECK(parts[0].shape == ColliderShape::Mesh);
    CHECK_NEAR(parts[0].center, glm::vec3(1.0f, 0.5f, 0.0f), 1e-5f);
    CHECK_NEAR(parts[0].meshScale, glm::vec3(4.0f, 1.0f, -2.0f), 1e-5f);
}

TEST("a collider lists its parts in a fold that starts shut, a cross takes a part out and Add Part puts a new one last and opens the fold, each one step") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId stool = scene.createEntity();
    Collider& collider = scene.add(stool, Collider{});
    collider.parts.resize(2);
    collider.parts[0].center.x = 1.0f;
    collider.parts[1].center.x = 2.0f;
    const auto places = [&] {
        std::vector<float> at;
        for (const ColliderPart& part : scene.get<Collider>(stool).parts) at.push_back(part.center.x);
        return at;
    };
    desk.state.document.selection.select(stool);
    Pointer pointer;
    InspectorPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };
    const auto partsShown = [&] { return countIn(inspectorText(desk, panel, pointer), "Half Extents"); };

    ImGuiID cross = 0;  // Of the second part.
    ImGuiID add   = 0;
    pointer.frame([&] {
        draw();
        add = inspectorId({"Collider", "+  Add Part"});
        ImGui::PushID("Collider");
        ImGui::PushID("2 parts###parts");
        ImGui::PushID(1);
        cross = ImGui::GetID("remove");
        ImGui::PopID();
        ImGui::PopID();
        ImGui::PopID();
    });
    const auto click = [&](ImGuiID id) {
        press(pointer, id, draw);
        desk.state.document.commands.endGesture();
    };

    CHECK(partsShown() == 0);
    click(add);
    CHECK(partsShown() == 3);
    CHECK(places() == std::vector<float>{1.0f, 2.0f, 0.0f});
    click(cross);
    CHECK(places() == std::vector<float>{1.0f, 0.0f});
    EditorActions::undo(desk.ec);
    CHECK(places() == std::vector<float>{1.0f, 2.0f, 0.0f});
    EditorActions::undo(desk.ec);
    CHECK(places() == std::vector<float>{1.0f, 2.0f});
}

TEST("a collider's card says that the physics leaves out a Dynamic body with a part of triangles, a mesh's or a terrain's, in its shut fold too, and not a Static one") {
    Bench bench;
    Desk& desk = bench.desk;
    Scene& scene = desk.scene();
    const EntityId rock = scene.createEntity();
    scene.add(rock, Transform{});
    scene.add(rock, Rigidbody{});
    std::vector<ColliderPart>& parts = scene.add(rock, Collider{}).parts;
    desk.state.document.selection.select(rock);
    const auto saysLeftOut = [&] {
        Pointer pointer;
        InspectorPanel panel;
        return inspectorText(desk, panel, pointer).find("physics leaves it out") != std::string::npos;
    };
    CHECK(!saysLeftOut());
    for (const ColliderShape triangles : {ColliderShape::Mesh, ColliderShape::Terrain}) {
        parts[0].shape = triangles;
        CHECK(saysLeftOut());
    }
    parts.emplace_back();
    CHECK(saysLeftOut());
    scene.get<Rigidbody>(rock).motion = Vkm::Physics::Motion::Static;
    CHECK(!saysLeftOut());
}

TEST("a mesh in its model's own material is offered Edit a Copy alone, which gives it a material file to edit, in one step") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    Scene& scene = desk.scene();
    ResourceManager& resources = desk.resources();
    const MaterialHandle own = resources.add(MaterialAsset{}, "assets/models/chair.gltf:mat0");
    const EntityId chair = scene.createEntity();
    scene.add(chair, Mesh{{}, own});
    desk.state.document.selection.select(chair);
    Pointer pointer;
    InspectorPanel panel;
    std::string text = inspectorText(desk, panel, pointer);
    CHECK(text.find("Edit a Copy") != std::string::npos);
    CHECK(text.find("Edit Material") == std::string::npos);

    const auto draw = [&] { panel.draw(desk.ec); };
    ImGuiID button = 0;
    pointer.frame([&] {
        draw();
        button = inspectorId({"Mesh", "Edit a Copy"});
    });
    press(pointer, button, draw);
    const MaterialHandle copy = scene.get<Mesh>(chair).material;
    REQUIRE(resources.isAlive(copy));
    CHECK(resources.get(copy).name() == "assets/materials/chair mat0 copy.material");
    const std::optional<AssetToEdit> opened = desk.state.shell.requests.consume<AssetToEdit>();
    REQUIRE(opened);
    CHECK(opened->key == copy.key);

    text = inspectorText(desk, panel, pointer);
    CHECK(text.find("Edit a Copy") == std::string::npos);
    CHECK(text.find("Edit Material") != std::string::npos);
    CHECK(text.find("Duplicate") != std::string::npos);

    desk.state.document.commands.endGesture();
    CHECK(desk.state.document.commands.undoDepth() == 1u);
    EditorActions::undo(desk.ec);
    CHECK(scene.get<Mesh>(chair).material == own);
}

TEST("Generate Levels gives the card its levels and leaves its Bias, and a mesh that cannot be made simpler keeps those it has, with a toast") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    Scene& scene = desk.scene();
    const EntityId rock = scene.createEntity();
    scene.add(rock, Mesh{});
    scene.add(rock, LOD{}).bias = 2.0f;
    desk.state.document.selection.select(rock);
    const auto generateFrom = [&](const char* shape) {
        scene.get<Mesh>(rock).mesh = desk.resources().add(engineShape(shape), shape);
        Pointer pointer;
        InspectorPanel panel;
        const auto draw = [&] { panel.draw(desk.ec); };
        ImGuiID button = 0;
        pointer.frame([&] {
            draw();
            button = inspectorId({"LOD", "Generate Levels"});
        });
        press(pointer, button, draw);
        return scene.get<LOD>(rock);
    };

    const LOD made = generateFrom(EngineShapes::SPHERE);
    CHECK(made.levels.size() == 2u);
    CHECK(made.bias == 2.0f);

    const LOD kept = generateFrom(EngineShapes::TRIANGLE);
    CHECK(kept.levels.size() == 2u);
    CHECK(desk.said("This mesh cannot be made simpler"));
}

TEST("Add gives every selected entity that lacks it the component, and each a behavior, and a component's Remove takes it from all, each one step") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const std::vector<EntityId> crates = {scene.createEntity(), scene.createEntity(), scene.createEntity()};
    for (const EntityId crate : crates) {
        scene.add(crate, NetLocal{});
        desk.state.document.selection.add(crate);
    }
    // On the active one, whose cards show, and still offered for the others.
    Rigidbody heavy;
    heavy.mass = 9.0f;
    scene.add(crates.back(), heavy);
    Pointer pointer;
    InspectorPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };
    const auto held = [&](const auto& has) { return std::count_if(crates.begin(), crates.end(), has); };
    const auto bodies  = [&](EntityId id) { return scene.has<Rigidbody>(id); };
    const auto scripts = [&](EntityId id) { return scene.has<ScriptComponent>(id); };
    const auto locals  = [&](EntityId id) { return scene.has<NetLocal>(id); };

    // The search has the keyboard as the list opens, and Enter takes the first match.
    const auto add = [&](const char* what) {
        ImGuiID button = 0;
        pointer.frame([&] {
            draw();
            button = ImGui::GetID("+  Add");
        });
        press(pointer, button, draw);
        pointer.frame(draw);
        ImGui::GetIO().AddInputCharactersUTF8(what);
        pointer.frame(draw);
        pointer.key(ImGuiKey_Enter, true);
        pointer.frame(draw);
        pointer.key(ImGuiKey_Enter, false);
        pointer.frame(draw);
        desk.state.document.commands.endGesture();
    };
    add("Rigidbody");
    CHECK(held(bodies) == 3);
    CHECK(scene.get<Rigidbody>(crates.back()).mass == 9.0f);
    add("Pace");
    CHECK(held(scripts) == 3);

    ImGuiID cross = 0;
    pointer.frame([&] {
        draw();
        cross = inspectorId({"Net Local", "##remove"});
    });
    press(pointer, cross, draw);
    CHECK(held(locals) == 0);

    CHECK(desk.state.document.commands.undoDepth() == 3);
    EditorActions::undo(desk.ec);
    CHECK(held(locals) == 3);
    EditorActions::undo(desk.ec);
    CHECK(held(scripts) == 0);
    EditorActions::undo(desk.ec);
    CHECK(held(bodies) == 1);
}

TEST("a behavior is a card of its own, whose menu resets, copies and pastes it, and whose Remove takes its Script with the last") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId walker = scene.createEntity();
    const EntityId runner = scene.createEntity();
    addBehavior<Pace>(scene, walker).speed = 5.0f;
    addBehavior<Pace>(scene, runner).speed = 7.0f;
    const auto speedOf = [&](EntityId id) {
        return static_cast<const Pace&>(*scene.get<ScriptComponent>(id).behaviors.front()).speed;
    };
    desk.state.document.selection.select(walker);
    Pointer pointer;
    InspectorPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    // Open the Pace card's menu as its "..." does, then click the item.
    const auto pick = [&](const char* item) {
        const auto inCard = [](const auto& then) {
            ImGui::PushID(0);
            ImGui::PushID("Pace");
            then();
            ImGui::PopID();
            ImGui::PopID();
        };
        pointer.frame([&] {
            draw();
            inCard([] { ImGui::OpenPopupEx(ImGui::GetID("##CardMenu")); });
        });
        ImGuiID id = 0;
        pointer.frame([&] {
            draw();
            inCard([&] {
                if (!ImGui::BeginPopup("##CardMenu")) return;
                id = ImGui::GetID(item);
                ImGui::EndPopup();
            });
        });
        REQUIRE(id != 0);
        press(pointer, id, draw);
        // As the editor's frame does after a click, so the next step stands alone.
        desk.state.document.commands.endGesture();
    };

    pick("Reset");
    CHECK(speedOf(walker) == Pace{}.speed);
    EditorActions::undo(desk.ec);
    CHECK(speedOf(walker) == 5.0f);

    pick("Copy");
    desk.state.document.selection.select(runner);
    pick("Paste Values");
    CHECK(speedOf(runner) == 5.0f);

    pick("Remove Behavior");
    CHECK(!scene.has<ScriptComponent>(runner));
    EditorActions::undo(desk.ec);
    REQUIRE(scene.has<ScriptComponent>(runner));
    CHECK(speedOf(runner) == 5.0f);
}

TEST("a behavior's list shows each element under its number, a cross takes one out and Add puts a new one last, each one step") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId bus = scene.createEntity();
    addBehavior<Stops>(scene, bus);
    const auto stops = [&] {
        return static_cast<const Stops&>(*scene.get<ScriptComponent>(bus).behaviors.front()).at;
    };
    desk.state.document.selection.select(bus);
    Pointer pointer;
    InspectorPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    // In the card, then in the list's fold: the second element's cross, and the button below the elements.
    ImGuiID cross = 0;
    ImGuiID add   = 0;
    pointer.frame([&] {
        draw();
        ImGui::PushID(0);
        ImGui::PushID("Stops");
        ImGui::PushID("At###at");
        add = ImGui::GetID("+  Add");
        ImGui::PushID(1);
        cross = ImGui::GetID("remove");
        ImGui::PopID();
        ImGui::PopID();
        ImGui::PopID();
        ImGui::PopID();
    });
    const auto click = [&](ImGuiID id) {
        press(pointer, id, draw);
        desk.state.document.commands.endGesture();
    };

    click(cross);
    CHECK(stops() == std::vector<float>{1.0f, 3.0f});
    click(add);
    CHECK(stops() == std::vector<float>{1.0f, 3.0f, 0.0f});
    EditorActions::undo(desk.ec);
    CHECK(stops() == std::vector<float>{1.0f, 3.0f});
    EditorActions::undo(desk.ec);
    CHECK(stops() == std::vector<float>{1.0f, 2.0f, 3.0f});
}

TEST("a behavior's asset field is the slot of a component's: a tile sets it, an asset dropped on it is taken and one of another kind is not, and its prefab field takes a dropped prefab, each one step") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const MaterialHandle red  = desk.resources().add(MaterialAsset{}, "assets/materials/Red.material");
    const MaterialHandle blue = desk.resources().add(MaterialAsset{}, "assets/materials/Blue.material");
    const MeshHandle cube = desk.resources().add(engineShape(EngineShapes::CUBE), "test:cube");
    const EntityId painter = scene.createEntity();
    addBehavior<Brush>(scene, painter);
    const auto brush = [&]() -> const Brush& {
        return static_cast<const Brush&>(*scene.get<ScriptComponent>(painter).behaviors.front());
    };
    desk.state.document.selection.select(painter);
    Pointer pointer;
    InspectorPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    ImGuiID paint  = 0;
    ImGuiID splash = 0;
    pointer.frame([&] {
        draw();
        ImGui::PushID(0);
        paint  = inspectorId({"Brush", "Paint", "##v"});
        splash = inspectorId({"Brush", "Splash", "##v"});
        ImGui::PopID();
    });
    // Carries the payload down over the fields until @p onto lights up, and lets go of it there. Returns whether it lit up.
    const auto drop = [&](ImGuiID onto, const char* type, const void* data, size_t size) {
        bool lit = false;
        for (float y = 0.0f; y < Pointer::HEIGHT && !lit; y += 4.0f) {
            pointer.moveTo({Pointer::WIDTH * 0.75f, y});
            pointer.frame([&] {
                ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceExtern | ImGuiDragDropFlags_SourceNoPreviewTooltip);
                ImGui::SetDragDropPayload(type, data, size);
                ImGui::EndDragDropSource();
                draw();
            });
            lit = ImGui::GetCurrentContext()->DragDropAcceptIdCurr == onto;
        }
        pointer.frame(draw);
        desk.state.document.commands.endGesture();
        return lit;
    };
    const auto dropAsset = [&](AssetType type, StorageIndex key) {
        const AssetDrag drag{type, key};
        return drop(paint, ASSET_DRAG, &drag, sizeof(drag));
    };

    // The list's first tile is for none. Its search takes the keyboard in the frame after the list opens.
    press(pointer, paint, draw);
    pointer.frame(draw);
    const ImGuiWindow* list = ImGui::FindWindowByName("##Combo_00");
    REQUIRE(list != nullptr);
    const int     first = 1;
    const ImGuiID tile  = ImHashStr("tile", 0, ImHashData(&first, sizeof(first), list->ID));
    press(pointer, ImHashStr("##face", 0, tile), draw);
    desk.state.document.commands.endGesture();
    CHECK(brush().paint == red);

    CHECK(dropAsset(AssetType::Material, blue.key));
    CHECK(brush().paint == blue);
    CHECK(!dropAsset(AssetType::Mesh, cube.key));
    CHECK(brush().paint == blue);

    const std::string blot = "prefabs/blot.json";
    CHECK(drop(splash, PREFAB_DRAG, blot.c_str(), blot.size() + 1));
    CHECK(brush().splash.path == blot);

    CHECK(desk.state.document.commands.undoDepth() == 3);
    EditorActions::undo(desk.ec);
    CHECK(brush().splash.empty());
    EditorActions::undo(desk.ec);
    CHECK(brush().paint == red);
    EditorActions::undo(desk.ec);
    CHECK(!brush().paint);
}

TEST("an instance's override of a list marks each of its rows, and a Revert asked on one reverts the list") {
    Pointer pointer;
    Collider collider;
    std::optional<std::string> asked;
    const auto partRows = [](Rows<ColliderPart>& part, size_t) {
        part.row<&ColliderPart::radius>();
        return false;
    };
    const auto draw = [&] {
        Rows<Collider> rows(collider, {"parts"}, nullptr);
        rows.each<&Collider::parts>(partRows);
        asked = rows.fieldToRevert();
    };
    // Inside the first part, where its Radius row keeps its menu.
    const auto inRadius = [](const auto& then) {
        ImGui::PushID(0);
        ImGui::PushID("Radius");
        then();
        ImGui::PopID();
        ImGui::PopID();
    };

    // As a right click on its label does.
    pointer.frame([&] {
        draw();
        inRadius([] { ImGui::OpenPopupEx(ImGui::GetID("##rowMenu")); });
    });
    ImGuiID revert = 0;
    pointer.frame([&] {
        draw();
        inRadius([&] {
            if (!ImGui::BeginPopup("##rowMenu")) return;
            revert = ImGui::GetID("Revert to Prefab");
            ImGui::EndPopup();
        });
    });
    REQUIRE(revert != 0);
    ImGui::ActivateItemByID(revert);
    pointer.frame(draw);

    CHECK(asked == std::optional<std::string>("parts"));
}

TEST("Enter starts the next line of a UI Text's words, all typed in one step, and words that differ across the selection show a dash") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId title = scene.createEntity();
    scene.add(title, UIText{});
    desk.state.document.selection.select(title);
    Pointer pointer;
    InspectorPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    ImGuiID words = 0;
    pointer.frame([&] {
        draw();
        words = inspectorId({"UI Text", "text", "##v"});
    });
    press(pointer, words, draw);
    ImGui::GetIO().AddInputCharactersUTF8("Red");
    pointer.frame(draw);
    pointer.key(ImGuiKey_Enter, true);
    pointer.frame(draw);
    pointer.key(ImGuiKey_Enter, false);
    pointer.frame(draw);
    ImGui::GetIO().AddInputCharactersUTF8("team");
    pointer.frame(draw);
    CHECK(scene.get<UIText>(title).text == "Red\nteam");
    CHECK(desk.state.document.commands.undoDepth() == 1);
    // As a click elsewhere leaves the field.
    pointer.frame([&] {
        ImGui::ClearActiveID();
        draw();
    });
    CHECK(scene.get<UIText>(title).text == "Red\nteam");

    const EntityId other = scene.createEntity();
    scene.add(other, UIText{}).text = "Blue team";
    desk.state.document.selection.add(other);
    CHECK(countIn(inspectorText(desk, panel, pointer), MIXED_DASH) > 0);
}
