// The Inspector's cards as a person uses them, through ImGui without a window.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <glm/gtc/quaternion.hpp>
#include <imgui.h>
#include <imgui_internal.h>

#include "core/input_map.h"
#include "ecs/component/animation/animation.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/animation/bone_socket.h"
#include "ecs/component/audio/audio_listener.h"
#include "ecs/component/audio/audio_source.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/light/irradiance_volume.h"
#include "ecs/component/light/light.h"
#include "ecs/component/net/net_local.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/joint.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/lod.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/ui/ui_button.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/component/ui/ui_image.h"
#include "ecs/component/ui/ui_setting.h"
#include "ecs/component/ui/ui_stats.h"
#include "ecs/component/ui/ui_text.h"
#include "ecs/hierarchy_operations.h"
#include "io/asset/engine_assets.h"
#include "io/project/project.h"
#include "io/scene/prefab_ref.h"
#include "resource/asset/font_asset.h"
#include "resource/asset/material_asset.h"
#include "resource/asset_ref.h"
#include "actions/edit_actions.h"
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

namespace EditorInspector {

class Facing : public Vkm::Engine::Behavior<Facing> {
    public:
        glm::quat turn = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
};

class Lantern : public Vkm::Engine::Behavior<Lantern> {
    public:
        Vkm::Engine::LightType                            shape = Vkm::Engine::LightType::Point;
        Vkm::Engine::AssetRef<Vkm::Engine::MaterialAsset> glass;
        float                                             brightnessWhileNobodyIsNear = 1.0f;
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

VKM_BEHAVIOR(::EditorInspector::Lantern)
    VKM_F(shape, "How the light leaves it")
    VKM_F(glass, "What the light goes through")
    VKM_F(brightnessWhileNobodyIsNear, "Its share until somebody comes")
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

TEST("Looping ticked on one of several Animators selected carries the loop, not that one's speed") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    std::vector<EntityId> rigs;
    for (const float speed : {2.0f, 1.0f}) {
        rigs.push_back(scene.createEntity());
        Animator animator;
        animator.speed = speed;
        scene.add(rigs.back(), animator);
        desk.state.document.selection.add(rigs.back());
    }
    desk.state.document.selection.makeActive(rigs.back());
    const bool looping = scene.get<Animator>(rigs.front()).looping;
    Pointer pointer;
    InspectorPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    ImGuiID loop = 0;
    pointer.frame([&] {
        draw();
        ImGui::PushID("Animator");
        ImGui::PushID("looping");
        loop = ImGui::GetID("##v");
        ImGui::PopID();
        ImGui::PopID();
    });
    ImGui::ActivateItemByID(loop);
    pointer.frame(draw);

    CHECK(scene.get<Animator>(rigs.front()).looping != looping);
    CHECK(scene.get<Animator>(rigs.front()).speed == 2.0f);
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

// At how many of six places across the fields of an emitter's row its tip shows.
template <auto Member>
int placesWithTip(Pointer& pointer) {
    ParticleEmitter emitter;
    glm::vec2 from(0.0f);
    float across = 0.0f;
    const auto draw = [&] {
        // About as wide as the Inspector, where a hex code takes a good part of its row.
        ImGui::BeginChild("##card", ImVec2(320.0f, 0.0f));
        const float  label = EditorStyle::labelWidth();
        const ImVec2 at    = ImGui::GetCursorScreenPos();
        from   = {at.x + label, at.y + ImGui::GetFrameHeight() * 0.5f};
        across = ImGui::GetContentRegionAvail().x - label;
        Rows<ParticleEmitter> rows(emitter, {}, nullptr);
        rows.row<Member>();
        ImGui::EndChild();
    };
    pointer.frame(draw);
    int places = 0;
    for (int i = 0; i < 6; ++i) {
        const float along = across * (static_cast<float>(i) + 0.5f) / 6.0f;
        places += tipShowsAt(pointer, {from.x + along, from.y}, Rows<ParticleEmitter>::infoOf<Member>().tip, draw);
    }
    return places;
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

size_t occurrences(const std::string& text, const std::string& part) {
    size_t count = 0;
    size_t at    = text.find(part);
    while (at != std::string::npos) {
        ++count;
        at = text.find(part, at + part.size());
    }
    return count;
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

TEST("a row under More that the selection holds differently marks the More row") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    const std::vector<glm::vec3> places = {{0.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}};
    lamps(desk, places, [](Light& light, size_t i) { light.flicker = i == 0 ? 0.0f : 0.5f; });
    CHECK(tipShows(desk, "Some of these differ across the selection"));
}

TEST("values are compared once for a selection, however many, and again when a step of the history is whole, in play never") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const std::vector<glm::vec3> together(2, glm::vec3(0.0f));
    const std::vector<EntityId> made = lamps(desk, together, [](Light&, size_t) {});
    Pointer pointer;
    InspectorPanel panel;
    CHECK(occurrences(inspectorText(desk, panel, pointer), MIXED_DASH) == 0);

    // A write that goes around the history is seen when the history next moves.
    Light& other    = scene.get<Light>(made[0]);
    const Light was = other;
    other.intensity = 40.0f;
    CHECK(occurrences(inspectorText(desk, panel, pointer), MIXED_DASH) == 0);
    auto step = std::make_unique<ComponentEditCommand<Light>>(made[0], was, other, "Edit Light");
    desk.state.document.commands.push(std::move(step));
    CHECK(occurrences(inspectorText(desk, panel, pointer), MIXED_DASH) == 0);
    desk.state.document.commands.endGesture();
    CHECK(occurrences(inspectorText(desk, panel, pointer), MIXED_DASH) == 1);

    // In play the world changes outside the history, so the marks stay until another selection is made.
    desk.startPlay();
    CHECK(occurrences(inspectorText(desk, panel, pointer), MIXED_DASH) == 1);
    scene.get<Light>(made[0]).radius = 3.0f;
    CHECK(occurrences(inspectorText(desk, panel, pointer), MIXED_DASH) == 1);
    desk.stop();

    const std::vector<glm::vec3> many(300, glm::vec3(0.0f));
    lamps(desk, many, [](Light& light, size_t i) { light.intensity = i == 0 ? 5.0f : 6.0f; });
    REQUIRE(desk.state.document.selection.entities().size() > 300);
    CHECK(occurrences(inspectorText(desk, panel, pointer), MIXED_DASH) == 1);
}

TEST("a card's rarely touched rows wait under More until it is opened, and it opens for every card of the type") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId first  = scene.createEntity();
    const EntityId second = scene.createEntity();
    scene.add(first, Rigidbody{});
    scene.add(second, Rigidbody{});
    desk.state.document.selection.select(first);
    const bool sleeps = Rigidbody{}.canSleep;
    Pointer pointer;
    InspectorPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    // Under More in the Rigidbody card.
    ImGuiID canSleep = 0;
    ImGuiID more     = 0;
    pointer.frame([&] {
        draw();
        canSleep = inspectorId({"Rigidbody", "canSleep", "##v"});
        more     = inspectorId({"Rigidbody", "##more"});
    });
    press(pointer, canSleep, draw);
    CHECK(scene.get<Rigidbody>(first).canSleep == sleeps);

    press(pointer, more, draw);
    press(pointer, canSleep, draw);
    CHECK(scene.get<Rigidbody>(first).canSleep != sleeps);

    desk.state.document.selection.select(second);
    pointer.frame(draw);
    press(pointer, canSleep, draw);
    CHECK(scene.get<Rigidbody>(second).canSleep != sleeps);
}

TEST("a Joint's card shows under More how fast its hold brings the angle back, while it has a hold") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId id = scene.createEntity();
    Joint joint;
    joint.holdHertz = 12.5f;
    scene.add(id, joint);
    desk.state.document.selection.select(id);
    Pointer pointer;
    InspectorPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    ImGuiID more = 0;
    pointer.frame([&] {
        draw();
        more = inspectorId({"Joint", "##more"});
    });
    press(pointer, more, draw);
    CHECK(occurrences(inspectorText(desk, panel, pointer), "12.5 Hz") == 0);

    scene.get<Joint>(id).holdTorque = 5.0f;
    CHECK(occurrences(inspectorText(desk, panel, pointer), "12.5 Hz") >= 1);
}

TEST("a Particle Emitter's Shape is a section folded until opened, its Emission one open") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId id = scene.createEntity();
    scene.add(id, ParticleEmitter{});
    desk.state.document.selection.select(id);
    const ParticleEmitter made;
    Pointer pointer;
    InspectorPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    ImGuiID emitting    = 0;
    ImGuiID fromSurface = 0;
    ImGuiID shape       = 0;
    pointer.frame([&] {
        draw();
        emitting    = inspectorId({"Particle Emitter", "emitting", "##v"});
        fromSurface = inspectorId({"Particle Emitter", "fromSurface", "##v"});
        shape       = inspectorId({"Particle Emitter", "Shape", "##fold"});
    });
    press(pointer, emitting, draw);
    press(pointer, fromSurface, draw);
    CHECK(scene.get<ParticleEmitter>(id).emitting != made.emitting);
    CHECK(scene.get<ParticleEmitter>(id).fromSurface == made.fromSurface);

    press(pointer, shape, draw);
    press(pointer, fromSurface, draw);
    CHECK(scene.get<ParticleEmitter>(id).fromSurface != made.fromSurface);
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

TEST("a character's card shows a move input that rounds to zero with no minus") {
    Bench bench;
    Desk& desk = bench.desk;
    CharacterController walks;
    walks.moveInput = glm::vec3(-0.0f, -0.004f, -1.0f);
    const EntityId walker = desk.scene().createEntity();
    desk.scene().add(walker, Transform{});
    desk.scene().add(walker, walks);
    desk.state.document.selection.select(walker);
    Pointer pointer;
    InspectorPanel panel;
    const std::string text = inspectorText(desk, panel, pointer);
    CHECK(text.find("Move input 0.00, 0.00, -1.00") != std::string::npos);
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

TEST("a mesh's first coarser level starts at the mesh's own size away, and the next twice as far") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    Scene& scene = desk.scene();
    const MeshHandle cube = desk.resources().add(engineShape(EngineShapes::CUBE), "test:cube");
    const auto levels = [&](float side) {
        const EntityId box = scene.createEntity();
        scene.add(box, Transform{glm::vec3(0.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(side)});
        scene.add(box, Mesh{cube, {}});
        scene.add(box, LOD{});
        desk.state.document.selection.select(box);
        Pointer pointer;
        InspectorPanel panel;
        const auto draw = [&] { panel.draw(desk.ec); };
        ImGuiID button = 0;
        pointer.frame([&] {
            draw();
            button = inspectorId({"LOD", "+  Add Level"});
        });
        press(pointer, button, draw);
        press(pointer, button, draw);
        return scene.get<LOD>(box).levels;
    };
    const std::vector<LODLevel> ring     = levels(0.02f);
    const std::vector<LODLevel> mountain = levels(2000.0f);
    REQUIRE(ring.size() == 2u);
    REQUIRE(mountain.size() == 2u);
    CHECK(ring[0].fromDistance > 0.02f);
    CHECK(ring[0].fromDistance < 0.2f);
    CHECK_NEAR(mountain[0].fromDistance / 2000.0f, ring[0].fromDistance / 0.02f, 1e-3f);
    CHECK(ring[1].fromDistance == 2.0f * ring[0].fromDistance);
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

TEST("a positioned sound is said to be silent only with neither a listener nor a camera to hear it") {
    Bench bench;
    Desk& desk = bench.desk;
    Scene& scene = desk.scene();
    const EntityId bell = scene.createEntity();
    const EntityId ear  = scene.createEntity();
    scene.add(bell, Transform{});
    scene.add(bell, AudioSource{}).spatial = true;
    scene.add(ear, Transform{});
    desk.state.document.selection.select(bell);
    const auto saysSilent = [&] {
        Pointer pointer;
        InspectorPanel panel;
        return inspectorText(desk, panel, pointer).find("this is silent") != std::string::npos;
    };
    CHECK(saysSilent());
    // Without a listener the active camera hears.
    scene.add(ear, Camera{}).active = true;
    CHECK(!saysSilent());
    scene.remove<Camera>(ear);
    CHECK(saysSilent());
    scene.add(ear, AudioListener{}).active = true;
    CHECK(!saysSilent());
}

TEST("a Rigidbody's card says to make it Kinematic while a clip on the entity moves or turns it, and not for one that only scales it") {
    Bench bench;
    Desk& desk = bench.desk;
    Scene& scene = desk.scene();
    const EntityId lift = scene.createEntity();
    scene.add(lift, Transform{});
    scene.add(lift, Rigidbody{});
    Animation& clip = scene.add(lift, Animation{});
    desk.state.document.selection.select(lift);
    const auto asksForKinematic = [&] {
        Pointer pointer;
        InspectorPanel panel;
        return inspectorText(desk, panel, pointer).find("make it Kinematic") != std::string::npos;
    };
    clip.scale.addKeyframe(1.0f, glm::vec3(2.0f));
    CHECK(!asksForKinematic());
    clip.rotation.addKeyframe(1.0f, glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
    CHECK(asksForKinematic());
    clip.rotation.keyframes.clear();
    clip.position.addKeyframe(1.0f, glm::vec3(0.0f, 3.0f, 0.0f));
    CHECK(asksForKinematic());
    scene.get<Rigidbody>(lift).motion = Vkm::Physics::Motion::Static;
    CHECK(asksForKinematic());
    scene.get<Rigidbody>(lift).motion = Vkm::Physics::Motion::Kinematic;
    CHECK(!asksForKinematic());
}

TEST("an Irradiance Volume's card shows the grid that its spacing comes to, and how far apart the probes stand where a limit widens it") {
    Bench bench;
    Desk& desk = bench.desk;
    Scene& scene = desk.scene();
    const EntityId id = scene.createEntity();
    scene.add(id, Transform{});
    IrradianceVolume volume;
    volume.halfExtents = {10.0f, 5.0f, 10.0f};
    volume.spacing     = 2.5f;
    scene.add(id, volume);
    desk.state.document.selection.select(id);
    Pointer pointer;
    InspectorPanel panel;
    const std::string asAsked = inspectorText(desk, panel, pointer);
    CHECK(countIn(asAsked, "8 x 4 x 8: 256 probes") == 1);
    CHECK(countIn(asAsked, "m apart") == 0);

    scene.get<IrradianceVolume>(id).spacing = 0.5f;
    const std::string widened = inspectorText(desk, panel, pointer);
    CHECK(countIn(widened, "20 x 10 x 20: 4000 probes") == 1);
    CHECK(countIn(widened, "1.00 m apart") == 1);
}

TEST("a Ragdoll's card names its bones' layer as a Layer row does, and its Bones fold opens, its rows read and not edited") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId id = scene.createEntity();
    Ragdoll ragdoll;
    ragdoll.bones.push_back(RagdollBone{});
    scene.add(id, ragdoll);
    desk.state.document.selection.select(id);
    Pointer pointer;
    InspectorPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    ImGuiID bones = 0;
    pointer.frame([&] {
        draw();
        bones = inspectorId({"Ragdoll", "Bones", "##fold"});
    });
    const std::string text = inspectorText(desk, panel, pointer);
    CHECK(countIn(text, "1 simulated bones on Layer 2, built at scale 1.00") == 1);
    CHECK(countIn(text, "from its bone") == 0);
    press(pointer, bones, draw);
    CHECK(occurrences(inspectorText(desk, panel, pointer), "from its bone") == 1);
}

TEST("a shut section marks a row in it the selection holds differently, as More does") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    // Drag is in the Motion section, which is closed until someone opens it.
    for (const float drag : {0.0f, 1.5f}) {
        const EntityId id = scene.createEntity();
        scene.add(id, Transform{});
        ParticleEmitter emitter;
        emitter.drag = drag;
        scene.add(id, emitter);
        desk.state.document.selection.add(id);
    }
    CHECK(tipShows(desk, "Some of these differ across the selection"));
}

TEST("a component with no rows is a chip under the name, whose cross takes it away in one step") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId id = scene.createEntity();
    scene.add(id, NetLocal{});
    desk.state.document.selection.select(id);
    Pointer pointer;
    InspectorPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    ImGuiID cross = 0;
    pointer.frame([&] {
        draw();
        cross = inspectorId({"Net Local", "##remove"});
    });
    press(pointer, cross, draw);
    CHECK(!scene.has<NetLocal>(id));

    EditorActions::undo(desk.ec);
    CHECK(scene.has<NetLocal>(id));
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

TEST("the cross on a component's list takes that element out as one step, and the rest stay in their order") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId rock = scene.createEntity();
    LOD& lod = scene.add(rock, LOD{});
    for (const float from : {10.0f, 20.0f, 30.0f}) lod.levels.push_back({{}, from});
    const auto ranges = [&] {
        std::vector<float> from;
        for (const LODLevel& level : scene.get<LOD>(rock).levels) from.push_back(level.fromDistance);
        return from;
    };
    desk.state.document.selection.select(rock);
    Pointer pointer;
    InspectorPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    ImGuiID cross = 0;  // Of the second level.
    pointer.frame([&] {
        draw();
        ImGui::PushID("LOD");
        ImGui::PushID(1);
        cross = ImGui::GetID("remove");
        ImGui::PopID();
        ImGui::PopID();
    });
    press(pointer, cross, draw);
    CHECK(ranges() == std::vector<float>{10.0f, 30.0f});
    EditorActions::undo(desk.ec);
    CHECK(ranges() == std::vector<float>{10.0f, 20.0f, 30.0f});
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

TEST("a row is labeled by its field's name in words, and a field named for a color edits as one") {
    CHECK(fieldLabel("degreesPerSecond") == "Degrees Per Second");
    CHECK(fieldLabel("speed") == "Speed");
    // A run of capitals stays one word, and ends where the next word begins.
    CHECK(fieldLabel("maxHPValue") == "Max HP Value");
    CHECK(fieldLabel("HDRColor") == "HDR Color");
    CHECK(fieldLabel("lod2Bias") == "Lod2 Bias");
    CHECK(fieldLabel("jump_height") == "Jump Height");
    // An abbreviation is written in capitals, or spelled in full.
    CHECK(fieldLabel("msaaSamples") == "MSAA Samples");
    CHECK(fieldLabel("fovY") == "FOV Y");
    CHECK(fieldLabel("valign") == "Vertical Align");
    CHECK(fieldLabel("fpsCap") == "FPS Cap");
    CHECK(fieldLabel("Gpu") == "GPU");
    CHECK(fieldLabel("VSync") == "VSync");
    CHECK(fieldLabel("Low1") == "1% Low");

    CHECK(namesAColor("tintColor"));
    CHECK(namesAColor("color"));
    CHECK(namesAColor("COLOR"));
    CHECK(!namesAColor("colorful"));
    CHECK(!namesAColor("velocity"));
}

TEST("a behavior's rotation shows its field's tip over its label, as its other fields do") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId id = scene.createEntity();
    addBehavior<Facing>(scene, id);
    desk.state.document.selection.select(id);
    CHECK(tipShows(desk, "Which way it faces"));
}

TEST("a row of several numbers shows its tip over every one of them, a range over both its ends and a color over its hex code") {
    Pointer pointer;
    applyEditorTheme(1.0f);
    CHECK(placesWithTip<&ParticleEmitter::acceleration>(pointer) == 6);
    CHECK(placesWithTip<&ParticleEmitter::speed>(pointer) == 6);
    CHECK(placesWithTip<&ParticleEmitter::lightColor>(pointer) == 6);
}

TEST("a behavior's enum and its asset show their tips over their labels, and a label that the column cuts is whole above its tip") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId id = scene.createEntity();
    addBehavior<EditorInspector::Lantern>(scene, id);
    desk.state.document.selection.select(id);
    CHECK(tipShows(desk, "How the light leaves it"));
    CHECK(tipShows(desk, "What the light goes through"));
    CHECK(tipShows(desk, "Brightness While Nobody Is Near"));
    CHECK(tipShows(desk, "Its share until somebody comes"));
}

TEST("a bone socket's offset rows show the offset field's tip") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId id = scene.createEntity();
    scene.add(id, Transform{});
    scene.add(id, BoneSocket{});
    desk.state.document.selection.select(id);
    CHECK(tipShows(desk, "Where it sits on that bone"));
}

TEST("Add Component offers the project's behaviors first, then Render, Physics and Light, and nothing the entity has") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId id = scene.createEntity();
    scene.add(id, Transform{});
    scene.add(id, Mesh{});
    SectionedPicker picker;
    offerAdditions(picker, scene, {id});

    REQUIRE(picker.sections.size() > 3);
    CHECK(std::string(picker.sections[0]) == "Behaviors");
    CHECK(std::string(picker.sections[1]) == "Render");
    CHECK(std::string(picker.sections[2]) == "Physics");
    CHECK(std::string(picker.sections[3]) == "Light");
    const auto offered = [&](const std::string& title) {
        for (const PickerItem& item : picker.items) {
            if (item.label == title) return std::string(picker.sections[static_cast<size_t>(item.section)]);
        }
        return std::string();
    };
    CHECK(offered("Rigidbody") == "Physics");
    CHECK(offered("Camera") == "Render");
    CHECK(offered("Mesh").empty());
    CHECK(offered("Transform").empty());
}

TEST("an enum's values are listed in words, and each read of a UI Stats starts in the value column") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId setting = scene.createEntity();
    scene.add(setting, UISetting{});
    const EntityId stats = scene.createEntity();
    scene.add(stats, UIStats{}).reads = {UIStats::Read::FrameRate, UIStats::Read::Ping};
    Pointer pointer;
    InspectorPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    ImGuiID choice   = 0;
    ImGuiID reads[2] = {};
    desk.state.document.selection.select(stats);
    pointer.frame([&] {
        draw();
        choice = inspectorId({"UI Setting", "choice", "##v"});
        ImGui::PushID("UI Stats");
        ImGui::PushID("reads");
        for (int i = 0; i < 2; ++i) {
            ImGui::PushID(i);
            reads[i] = ImGui::GetID("##read");
            ImGui::PopID();
        }
        ImGui::PopID();
        ImGui::PopID();
    });

    // How far left each pick begins.
    const auto leftOf = [&](ImGuiID pick) {
        for (float y = 0.0f; y < Pointer::HEIGHT; y += 6.0f) {
            for (float x = 0.0f; x < Pointer::WIDTH; x += 6.0f) {
                pointer.moveTo({x, y});
                pointer.frame(draw);
                if (ImGui::GetCurrentContext()->HoveredId == pick) return x;
            }
        }
        return -1.0f;
    };
    const float first = leftOf(reads[0]);
    CHECK(first >= 0.0f);
    CHECK(leftOf(reads[1]) == first);

    const auto listed = [&](ImGuiID combo) {
        press(pointer, combo, draw);
        pointer.frame(draw);
        const std::string text = inspectorText(desk, panel, pointer);
        pointer.key(ImGuiKey_Escape, true);
        pointer.frame(draw);
        pointer.key(ImGuiKey_Escape, false);
        pointer.frame(draw);
        return text;
    };
    const std::string stat = listed(reads[0]);
    CHECK(occurrences(stat, "0.1% Low") == 1);
    CHECK(occurrences(stat, "Latency") == 1);
    desk.state.document.selection.select(setting);
    pointer.frame(draw);
    const std::string choices = listed(choice);
    CHECK(occurrences(choices, "Field Of View") == 1);
    CHECK(occurrences(choices, "VSync") == 1);
}

TEST("a UI Text picks among the project's fonts alone, and is told when its font is none of them, though it is loaded") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    const std::string title = "assets/fonts/title.ttf";
    const std::string tried = "assets/fonts/tried.ttf";
    for (const std::string& font : {title, tried}) desk.resources().add(FontAsset{}, font);
    desk.ec.frame.project.fonts = {title};
    Scene& scene = desk.scene();
    const EntityId label = scene.createEntity();
    scene.add(label, UIText{}).font = title;
    desk.state.document.selection.select(label);
    Pointer pointer;
    InspectorPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };
    const char* missing = "None of the project's fonts";
    CHECK(countIn(inspectorText(desk, panel, pointer), missing) == 0);

    ImGuiID font = 0;
    pointer.frame([&] {
        draw();
        font = inspectorId({"UI Text", "font", "##v"});
    });
    press(pointer, font, draw);
    pointer.frame(draw);
    const std::string offered = inspectorText(desk, panel, pointer);
    CHECK(countIn(offered, title) == 1);
    CHECK(countIn(offered, tried) == 0);

    scene.get<UIText>(label).font = tried;
    CHECK(countIn(inspectorText(desk, panel, pointer), missing) == 1);
}

TEST("a row that names an input action picks among the project's and the engine's click, and says when its name is none of them") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    desk.ec.frame.project.actions = {{"Menu", {}}, {"Move/Jump", {}}};
    Scene& scene = desk.scene();
    const EntityId pause = scene.createEntity();
    scene.add(pause, UICanvas{}).toggleAction = "Munu";
    desk.state.document.selection.select(pause);
    Pointer pointer;
    InspectorPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };
    const char* unknown = "None of the project's actions";
    CHECK(countIn(inspectorText(desk, panel, pointer), unknown) == 1);

    ImGuiID toggle = 0;
    pointer.frame([&] {
        draw();
        toggle = inspectorId({"UI Canvas", "toggleAction", "##v"});
    });
    press(pointer, toggle, draw);
    pointer.frame(draw);
    const std::string offered = inspectorText(desk, panel, pointer);
    CHECK(countIn(offered, "Move/Jump") == 1);
    CHECK(countIn(offered, InputActions::UI_CLICK) == 1);
    const ImGuiWindow* list = ImGui::FindWindowByName("##Combo_00");
    REQUIRE(list != nullptr);
    press(pointer, ImHashStr("Menu", 0, list->ID), draw);
    CHECK(scene.get<UICanvas>(pause).toggleAction == "Menu");
    CHECK(countIn(inspectorText(desk, panel, pointer), unknown) == 0);

    CHECK(desk.state.document.commands.undoDepth() == 1);
    EditorActions::undo(desk.ec);
    CHECK(scene.get<UICanvas>(pause).toggleAction == "Munu");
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
