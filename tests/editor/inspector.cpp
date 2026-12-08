// The Inspector's cards as a person uses them, through ImGui without a window.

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

#include "ecs/component/animation/animation.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/animation/bone_socket.h"
#include "ecs/component/audio/audio_listener.h"
#include "ecs/component/audio/audio_source.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/light/light.h"
#include "ecs/component/net/net_local.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/joint.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/lod.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "engine_defaults.h"
#include "actions/edit_actions.h"
#include "panels/animation_panel.h"
#include "panels/inspector/inspector_panel.h"
#include "ecs/component/script/script_component.h"
#include "system/script/behavior.h"
#include "system/script/behavior_registry.h"
#include "system/script/behaviors.h"
#include "ui/euler_cache.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/lists.h"
#include "ui/field_label.h"
#include "ui/rows.h"
#include "ui/style/editor_style.h"
#include "undo/component_commands.h"

#include "editor/desk.h"
#include "harness/check.h"

namespace EditorInspector {

class Facing : public Vkm::Engine::Behavior<Facing> {
    public:
        glm::quat turn = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
};

class Pace : public Vkm::Engine::Behavior<Pace> {
    public:
        float speed = 2.0f;
};

} // namespace EditorInspector

VKM_BEHAVIOR(::EditorInspector::Facing)
    VKM_F(turn, "Which way it faces")
VKM_REFLECT_END()

VKM_BEHAVIOR(::EditorInspector::Pace)
    VKM_F(speed, "How fast it goes")
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;
using EditorInspector::Facing;
using EditorInspector::Pace;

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

void press(Pointer& pointer, ImGuiID id, const std::function<void()>& draw) {
    ImGui::ActivateItemByID(id);
    pointer.frame(draw);
}

bool tipShows(Desk& desk, const std::string& tip) {
    Pointer pointer;
    InspectorPanel panel;
    pointer.frame([&] { panel.draw(desk.ec); });
    // A few long frames without movement last longer than the tooltip's delay.
    ImGui::GetIO().DeltaTime = 0.25f;
    bool tipped = false;
    for (float y = 0.0f; y < Pointer::HEIGHT && !tipped; y += 4.0f) {
        for (float x = 12.0f; x < 100.0f && !tipped; x += 24.0f) {
            pointer.moveTo({x, y});
            for (int rest = 0; rest < 3 && !tipped; ++rest) {
                pointer.frame([&] {
                    ImGui::LogToBuffer();
                    panel.draw(desk.ec);
                    const std::string text = ImGui::GetCurrentContext()->LogBuffer.c_str();
                    tipped = text.find(tip) != std::string::npos;
                    ImGui::LogFinish();
                });
            }
        }
    }
    return tipped;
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

TEST("a value the rest of the selection holds differently shows a dash in its place, a Transform's by axis, never a list's") {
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
    }
    Pointer pointer;
    InspectorPanel panel;

    // ImGui logs a field's own text too, which it draws transparent under the editor's, so a value the editor shows is in the log twice.
    const std::string shown = inspectorText(desk, panel, pointer);
    CHECK(occurrences(shown, MIXED_DASH) == 2);
    CHECK(occurrences(shown, "7.25") == 1);
    CHECK(occurrences(shown, "9.50") == 1);
    CHECK(occurrences(shown, "3.25") == 2);
    CHECK(occurrences(shown, "4.75") == 2);
    CHECK(occurrences(shown, "1.88") == 2);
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

    EditorActions::undo(scene, desk.state);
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
    Desk& desk = bench.desk;
    Scene& scene = desk.scene();
    // As an import leaves it: the geometry is on a node below the one that the physics moves. The parent is turned and far from the origin.
    const EntityId crate = scene.createEntity();
    const EntityId shell = scene.createEntity();
    const glm::quat quarter = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    scene.add(crate, Transform{{40.0f, 2.0f, -7.0f}, glm::angleAxis(0.7f, glm::vec3(0.0f, 1.0f, 0.0f))});
    scene.add(shell, Transform{{1.0f, 0.5f, 0.0f}, quarter, {4.0f, 1.0f, 2.0f}});
    HierarchyOperations::setParent(scene, shell, crate);
    const MeshHandle cube = desk.resources().add(engineShape(EngineDefaults::Shapes::CUBE), "test:cube");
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

TEST("a mesh's first coarser level starts at the mesh's own size away, and the next twice as far") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    Scene& scene = desk.scene();
    const MeshHandle cube = desk.resources().add(engineShape(EngineDefaults::Shapes::CUBE), "test:cube");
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

TEST("a Ragdoll's Bones fold opens, its rows read and not edited") {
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
    CHECK(occurrences(inspectorText(desk, panel, pointer), "from its bone") == 0);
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

    EditorActions::undo(scene, desk.state);
    CHECK(scene.has<NetLocal>(id));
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
    EditorActions::undo(scene, desk.state);
    CHECK(speedOf(walker) == 5.0f);

    pick("Copy");
    desk.state.document.selection.select(runner);
    pick("Paste Values");
    CHECK(speedOf(runner) == 5.0f);

    pick("Remove Behavior");
    CHECK(!scene.has<ScriptComponent>(runner));
    EditorActions::undo(scene, desk.state);
    REQUIRE(scene.has<ScriptComponent>(runner));
    CHECK(speedOf(runner) == 5.0f);
}

TEST("an instance's override of a list marks each of its rows, and a Revert asked on one reverts the list") {
    Pointer pointer;
    Collider collider;
    std::optional<std::string> asked;
    const auto partRows = [](Rows<ColliderPart>& part, size_t) { part.row<&ColliderPart::radius>(); };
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
    offerAdditions(picker, scene, id);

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

TEST("the Animation panel's lanes share the height its transport leaves, a row to two each, and its speed, loop and length are the card's") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId id = scene.createEntity();
    scene.add(id, Transform{});
    scene.add(id, Animation{});
    desk.state.document.selection.select(id);
    Pointer pointer;
    AnimationPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    const float row = EditorStyle::px(EditorStyle::LIST_ROW);
    CHECK(AnimationPanel::laneHeight(0.0f) == row);
    CHECK(AnimationPanel::laneHeight(row * 5.0f) > row);
    CHECK(AnimationPanel::laneHeight(row * 5.0f) < row * 2.0f);
    CHECK(AnimationPanel::laneHeight(row * 100.0f) == row * 2.0f);

    // The card's Speed is not a row of the panel, so asking it to take the keyboard has no effect.
    ImGuiID speed = 0;
    pointer.frame([&] {
        draw();
        ImGui::PushID("speed");
        speed = ImGui::GetID("##v");
        ImGui::PopID();
    });
    ImGui::ActivateItemByID(speed);
    pointer.frame(draw);
    ImGuiID active = 0;
    pointer.frame([&] {
        draw();
        active = ImGui::GetActiveID();
    });
    CHECK(active != speed);
}

TEST("an Animation added from the Animation panel is the one Add Component adds") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId id = scene.createEntity();
    scene.add(id, Transform{});
    desk.state.document.selection.select(id);
    Pointer pointer;
    AnimationPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    ImGuiID add = 0;
    pointer.frame([&] {
        draw();
        add = ImGui::GetID("Add Animation Component");
    });
    ImGui::ActivateItemByID(add);
    pointer.frame(draw);

    REQUIRE(scene.has<Animation>(id));
    CHECK(scene.get<Animation>(id).length == Animation{}.length);
}

TEST("the Animation panel's Stop is its card's: the clip stops at its start and poses the transform there, one step") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId id = scene.createEntity();
    scene.add(id, Transform{});
    Animation clip;
    clip.position.setKeyframe(0.0f, glm::vec3(1.0f, 2.0f, 3.0f));
    clip.position.setKeyframe(1.0f, glm::vec3(4.0f, 5.0f, 6.0f));
    clip.time    = 0.5f;
    clip.playing = true;
    scene.add(id, clip);
    desk.state.document.selection.select(id);
    Pointer pointer;
    AnimationPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    // The Stop of clipTransport, under the panel's prefix.
    ImGuiID stop = 0;
    pointer.frame([&] {
        draw();
        ImGui::PushID("an");
        stop = ImGui::GetID("###stop");
        ImGui::PopID();
    });
    ImGui::ActivateItemByID(stop);
    pointer.frame(draw);

    const Animation& stopped = scene.get<Animation>(id);
    CHECK(!stopped.playing);
    CHECK(stopped.time == 0.0f);
    CHECK(scene.get<Transform>(id).position == glm::vec3(1.0f, 2.0f, 3.0f));
    CHECK(desk.state.document.commands.canUndo());
}
