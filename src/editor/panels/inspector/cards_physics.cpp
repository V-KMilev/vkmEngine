#include "panels/inspector/cards.h"
#include "panels/inspector/component_cards.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string>
#include <utility>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <imgui.h>

#include "actions/component_actions.h"
#include "core/frame/body_pose.h"
#include "ecs/component/animation/animation.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/physics/buoyancy.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/character_eye.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/joint.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/component/landscape/water.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "editor_state.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/resource_manager.h"
#include "system/physics/authoring/collider_fit.h"
#include "system/physics/authoring/ragdoll_build.h"
#include "ui/style/editor_tips.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"
#include "ui/physics_layer_widgets.h"

namespace Vkm::Engine {

namespace {

// The space of the collider's parts has the position and the rotation of the collider's entity but no scale. The nodes below the collider are multiplied on their own, which keeps them exact far from the origin.
glm::mat4 meshPoseInCollider(const Scene& scene, EntityId collider, EntityId meshNode) {
    glm::mat4 below(1.0f);
    HierarchyOperations::forSelfAndAncestors(scene, meshNode, [&](EntityId at) {
        if (at == collider) return false;
        if (const Transform* local = scene.tryGet<Transform>(at)) {
            below = Transform::computeModelMatrix(*local) * below;
        }
        return true;
    });
    const Transform* at    = scene.tryGet<Transform>(collider);
    const glm::mat4 drawn  = HierarchyOperations::computeWorldMatrix(scene, collider);
    const glm::mat3 stands = glm::mat3_cast(worldPoseOf(scene, collider, at ? *at : Transform{}).rotation);
    return glm::mat4(glm::transpose(stands) * glm::mat3(drawn)) * below;
}

MeshAsset trianglesPosed(const MeshAsset& mesh, const glm::mat4& pose) {
    MeshAsset posed;
    posed.vertices = mesh.vertices;
    posed.indices  = mesh.indices;
    for (Vertex& vertex : posed.vertices) {
        vertex.position = glm::vec3(pose * glm::vec4(vertex.position, 1.0f));
    }
    // A mirror turns the triangles over, so their corners are put in the other order.
    if (glm::determinant(glm::mat3(pose)) < 0.0f) {
        for (size_t i = 0; i + 3 <= posed.indices.size(); i += 3) {
            std::swap(posed.indices[i + 1], posed.indices[i + 2]);
        }
    }
    posed.computeAndSetBounds();
    return posed;
}

// A mesh part has only a position and a scale for each axis. A turn that moves the bounds by less than Physics::MIN_SIZE is taken as rounding.
bool fitsMeshPart(const glm::mat4& pose, const Math::AABB& bounds) {
    glm::mat3 slant(pose);
    for (int axis = 0; axis < 3; ++axis) slant[axis][axis] = 0.0f;
    const glm::vec3 reach = glm::max(glm::abs(bounds.min), glm::abs(bounds.max));
    glm::vec3 moved(0.0f);
    for (int axis = 0; axis < 3; ++axis) moved += glm::abs(slant[axis]) * reach[axis];
    return glm::all(glm::lessThan(moved, glm::vec3(Physics::MIN_SIZE)));
}

float capsuleRadiusOf(const Scene& scene, EntityId id) {
    const Collider* collider = scene.tryGet<Collider>(id);
    if (!collider) return 0.0f;
    for (const ColliderPart& part : collider->parts) {
        if (part.shape == ColliderShape::Capsule) return part.radius;
    }
    return 0.0f;
}

// Whether the physics takes no Dynamic body with this collider (Physics::Unfit::DynamicTriangles).
bool hasTriangles(const Collider& collider) {
    return std::any_of(collider.parts.begin(), collider.parts.end(), [](const ColliderPart& part) {
        return part.shape == ColliderShape::Mesh || part.shape == ColliderShape::Terrain;
    });
}

// How the character holds itself, after its footing: nothing while it stands.
const char* postureOf(const CharacterController& cc) {
    if (cc.sliding()) return ", sliding";
    switch (cc.stance) {
        case Stance::Standing: return "";
        case Stance::Crouched: return ", crouched";
        case Stance::Prone:    return ", prone";
        case Stance::Count:    break;
    }
    return "";
}

void drawPartRows(Rows<ColliderPart>& part, CardContext& card) {
    const ColliderPart& p = part.value();
    part.row<&ColliderPart::shape>();
    // A terrain part is always where the terrain is drawn.
    if (p.shape != ColliderShape::Terrain) part.row<&ColliderPart::center>();
    switch (p.shape) {
        case ColliderShape::Capsule:
            part.row<&ColliderPart::radius>("%.3f m");
            part.row<&ColliderPart::halfHeight>("%.3f m");
            ImGui::TextDisabled("%.3f m tall along +Y", (p.halfHeight + p.radius) * 2.0f);
            break;
        case ColliderShape::Mesh: {
            part.row<&ColliderPart::mesh>();
            part.row<&ColliderPart::meshScale>();
            const uint32_t triangles = physicsPartOf(card.scene(), card.id, p).mesh->triangleCount();
            if (triangles == 0) {
                cardNote(Note::Danger, "No triangles: it collides with nothing. Pick a mesh, or make one.");
                break;
            }
            ImGui::TextDisabled("%u triangles", triangles);
            break;
        }
        case ColliderShape::Box:
            part.row<&ColliderPart::halfExtents>();
            break;
        case ColliderShape::Terrain: {
            if (!card.scene().has<Terrain>(card.id)) {
                cardNote(Note::Danger, "No Terrain: this collides with nothing.");
                break;
            }
            const uint32_t triangles = physicsPartOf(card.scene(), card.id, p).grid->triangleCount();
            ImGui::TextDisabled("%u triangles from its Terrain", triangles);
            break;
        }
        case ColliderShape::Count:
            break;
    }
}

// The mesh's place and scale are worked into the parts, because the physics ignores the scale.
void drawFitRows(Rows<Collider>& c, CardContext& card) {
    Collider& col = c.value();
    const EntityId meshNode = HierarchyOperations::findInSelfOrDescendants<Mesh>(card.scene(), card.id);
    const Mesh* source = card.scene().tryGet<Mesh>(meshNode);
    if (!source || !source->mesh) return;
    const MeshAsset& asset = card.resources().get(source->mesh);
    if (!asset.bounds.valid()) return;

    ImGui::Spacing();
    if (const Name* from = meshNode != card.id ? card.scene().tryGet<Name>(meshNode) : nullptr) {
        ImGui::TextDisabled("Mesh to fit: '%s'", from->value);
    }
    const char* detailTip = "1 is one box; higher is a tighter compound of boxes, heavier";
    const FieldSpec<int> detail{"Detail", 1, COLLIDER_FIT_MAX_DETAIL, 0.0f, nullptr, detailTip};
    propSliderInt(&card.memory.colliderFitDetail, detail);
    const glm::mat4 pose = meshPoseInCollider(card.scene(), card.id, meshNode);
    if (ImGui::Button("Fit to Mesh", ImVec2(-1.0f, 0.0f))) {
        const MeshAsset drawn = trianglesPosed(asset, pose);
        col.parts = fitBoxesToMesh(drawn, card.memory.colliderFitDetail, glm::vec3(1.0f));
        c.edited();
    }
    // It replaces the other parts, because both would collide otherwise.
    const bool fits = fitsMeshPart(pose, asset.bounds);
    ImGui::BeginDisabled(!fits);
    const bool make = ImGui::Button("Make Mesh Collider", ImVec2(-1.0f, 0.0f));
    ImGui::EndDisabled();
    if (!fits) {
        itemTip(
            "The mesh is turned or slanted under this entity, which a mesh collider cannot hold.\n"
            "Put the Rigidbody and the Collider on the mesh's own entity, or use Fit to Mesh"
        );
    }
    if (make) {
        Collider built;
        built.parts.clear();
        const glm::vec3 scale(pose[0][0], pose[1][1], pose[2][2]);
        // The old collider is kept when the mesh has no whole triangle.
        const bool empty = addMeshCollider(card.resources(), built, source->mesh, scale) == 0;
        card.memory.meshColliderEmpty = empty ? card.id : EntityId{};
        if (!empty) {
            built.parts.front().center = glm::vec3(pose[3]);
            built.isTrigger            = col.isTrigger;
            built.enabled              = col.enabled;
            col                        = std::move(built);
            c.edited();
        }
    }
    if (card.memory.meshColliderEmpty == card.id) {
        cardNote(Note::Danger, "That mesh has no whole triangle; the collider is unchanged.");
    }
}

} // namespace

CardInfo cardInfo(Tag<Rigidbody>) {
    const char* hint = "Moved by physics: falls, is pushed, collides";
    return {"Rigidbody", AddSection::Physics, hint, EditorIcon::Weight};
}

void drawCard(Rows<Rigidbody>& c, CardContext& card) {
    // A character never turns and never sleeps, and its controller runs its surface, whatever these say.
    const bool character = card.scene().has<CharacterController>(card.id);
    c.row<&Rigidbody::motion>();
    c.row<&Rigidbody::mass>("%.2f kg");
    c.row<&Rigidbody::gravityScale>();
    c.row<&Rigidbody::restitution>();
    c.slider<&Rigidbody::friction>();
    if (!character) c.row<&Rigidbody::surfaceVelocity>();
    if (!character) c.row<&Rigidbody::freezeRotation>();
    c.rowWith<&Rigidbody::layer>([](int& layer, const FieldInfo&, MixedParts mixed) {
        return layerCombo(&layer, mixed);
    });
    c.rowWith<&Rigidbody::collidesWith>([](int& mask, const FieldInfo&, MixedParts mixed) {
        return layerMaskCombo(&mask, mixed);
    });

    if (c.value().motion == Physics::Motion::Dynamic && !card.scene().has<Collider>(card.id)) {
        cardNote(Note::Danger, "No Collider: it falls through everything.");
    }
    const Animation* clip = card.scene().tryGet<Animation>(card.id);
    const bool moved = clip && (!clip->position.keyframes.empty() || !clip->rotation.keyframes.empty());
    if (moved && c.value().motion != Physics::Motion::Kinematic) {
        cardNote(Note::Danger, "Its Animation moves it: make it Kinematic.");
    }
    c.more([&] {
        c.row<&Rigidbody::linearDamping>("%.3f");
        c.row<&Rigidbody::angularDamping>("%.3f");
        c.row<&Rigidbody::linearVelocity>();
        c.row<&Rigidbody::angularVelocity>();
        if (!character) c.row<&Rigidbody::canSleep>();
    });
}

CardInfo cardInfo(Tag<Collider>) {
    return {"Collider", AddSection::Physics, "The shape physics sees", EditorIcon::Colliders};
}

void drawCard(Rows<Collider>& c, CardContext& card) {
    Collider& col = c.value();
    const std::string parts = std::to_string(col.parts.size()) + " parts###parts";
    c.row<&Collider::enabled>();
    if (col.parts.size() == 1) {
        c.each<&Collider::parts>([&](Rows<ColliderPart>& part, size_t) {
            drawPartRows(part, card);
            return false;
        });
    } else if (beginFold(parts.c_str(), false)) {  // Shut at first, because Fit to Mesh can make hundreds.
        c.each<&Collider::parts>([&](Rows<ColliderPart>& part, size_t i) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("Part %zu", i + 1);
            const bool remove = removeButton("remove", "Remove this part");
            drawPartRows(part, card);
            return remove;
        });
        endFold();
    }
    if (ImGui::Button("+  Add Part", ImVec2(-1.0f, 0.0f))) {
        col.parts.emplace_back();
        c.edited();
        openFold(parts.c_str());
    }
    drawFitRows(c, card);
    c.row<&Collider::isTrigger>();

    // PhysicsSystem uses a Collider only together with a Rigidbody on the same entity.
    if (const Rigidbody* rb = card.scene().tryGet<Rigidbody>(card.id)) {
        const bool dynamic = rb->motion == Physics::Motion::Dynamic;
        if (dynamic && hasTriangles(col)) {
            cardNote(Note::Danger, "Dynamic with a part of triangles: physics leaves it out. Use boxes, or make it Static.");
        } else if (!dynamic && !col.isTrigger && card.scene().has<Water>(card.id)) {
            cardNote(Note::Info, "It is the ice of the water here: it stops things only while the water is frozen over.");
        }
    } else if (col.isTrigger) {
        cardNote(Note::Danger, "No Rigidbody: it senses nothing. Add one, Static where it stays put.");
    } else {
        cardNote(Note::Danger, "No Rigidbody: nothing hits it.");
    }
}

CardInfo cardInfo(Tag<CharacterController>) {
    const char* hint = "Walks, climbs steps and jumps under a player's input";
    return {"Character Controller", AddSection::Physics, hint, EditorIcon::Character};
}

void drawCard(Rows<CharacterController>& c, CardContext& card) {
    const CharacterController& cc = c.value();
    c.row<&CharacterController::jumpSpeed>("%.2f m/s");
    c.row<&CharacterController::acceleration>("%.1f m/s2");
    c.row<&CharacterController::airControl>();
    c.row<&CharacterController::maxSlopeAngle>("%.0f deg");
    c.row<&CharacterController::stepHeight>("%.2f m");
    c.row<&CharacterController::canCrouch>();
    if (cc.canCrouch) c.row<&CharacterController::crouchHeight>("%.2f m");
    c.row<&CharacterController::canGoProne>();
    if (cc.canGoProne) c.row<&CharacterController::proneHeight>("%.2f m");
    c.row<&CharacterController::canSlide>();
    if (cc.canSlide) c.row<&CharacterController::slideSpeed>("%.2f m/s");
    c.row<&CharacterController::canBeShoved>();
    if (cc.canBeShoved || cc.canSlide) c.row<&CharacterController::coastDrag>("%.1f m/s2");

    // The capsule's round bottom gets over an edge up to this height without a step up.
    if (const float radius = capsuleRadiusOf(card.scene(), card.id); radius > 0.0f) {
        const float limit = glm::radians(glm::clamp(cc.maxSlopeAngle, 0.0f, 90.0f));
        ImGui::TextDisabled("Rolls over steps up to %.2f m unaided", radius * (1.0f - std::cos(limit)));
    }

    const char* footing = cc.grounded ? "Grounded" : cc.airborne ? "Airborne" : "Off the ground";
    ImGui::TextDisabled("%s%s", footing, postureOf(cc));
    const auto shown = [](float part) { return plainZero(part, "%.2f"); };
    if (cc.coasting()) ImGui::TextDisabled("Coasting at %.2f m/s", glm::length(cc.coastVelocity));
    if (glm::dot(cc.groundVelocity, cc.groundVelocity) > 0.0f) {
        const glm::vec3 carry = cc.groundVelocity;
        ImGui::TextDisabled("Carried at %.2f, %.2f, %.2f m/s", shown(carry.x), shown(carry.y), shown(carry.z));
    }
    if (cc.grounded) {
        const float slope = glm::degrees(std::acos(glm::clamp(cc.groundNormal.y, -1.0f, 1.0f)));
        ImGui::TextDisabled("Ground %.0f deg from flat", slope);
    }
    const glm::vec3 input = cc.moveInput;
    ImGui::TextDisabled("Move input %.2f, %.2f, %.2f", shown(input.x), shown(input.y), shown(input.z));

    if (!card.scene().has<Rigidbody>(card.id)) {
        cardNote(Note::Danger, "No Rigidbody: nothing to drive.");
    }
    if (!card.scene().has<Collider>(card.id)) {
        cardNote(Note::Danger, "No Collider: it will never be grounded.");
    }
    c.more([&] {
        c.row<&CharacterController::stepClimbTime>("%.2f s");
        c.row<&CharacterController::climbSpeed>("%.2f m/s");
    });
}

CardInfo cardInfo(Tag<CharacterEye>) {
    const char* hint = "Lowers a first-person eye smoothly as its character crouches";
    return {"Character Eye", AddSection::Physics, hint, EditorIcon::Camera};
}

void drawCard(Rows<CharacterEye>& c, CardContext& card) {
    c.row<&CharacterEye::easeTime>("%.2f s");
    if (!card.scene().has<CharacterController>(HierarchyOperations::parentOf(card.scene(), card.id))) {
        cardNote(Note::Danger, "No Character Controller on its parent: it stays where it is.");
    }
}

CardInfo cardInfo(Tag<Buoyancy>) {
    return {"Buoyancy", AddSection::Physics, "Floats on water and is carried by a river", EditorIcon::Water};
}

void drawCard(Rows<Buoyancy>& c, CardContext& card) {
    c.row<&Buoyancy::buoyancy>("%.2f g");
    c.row<&Buoyancy::drag>("%.2f /s");
    c.row<&Buoyancy::righting>("%.1f /s");

    const Rigidbody* body = card.scene().tryGet<Rigidbody>(card.id);
    if (!body || body->motion != Physics::Motion::Dynamic) {
        cardNote(Note::Danger, "Needs a Dynamic Rigidbody: nothing here floats.");
    } else if (!card.scene().has<Collider>(card.id)) {
        cardNote(Note::Danger, "Needs a Collider: its box is what floats.");
    }
}

CardInfo cardInfo(Tag<Joint>) {
    return {"Joint", AddSection::Physics, "Ties this body to another: a hinge, a rope", EditorIcon::Joint};
}

void drawCard(Rows<Joint>& c, CardContext& card) {
    const Joint& joint = c.value();
    c.row<&Joint::type>();
    c.row<&Joint::connected>();
    c.row<&Joint::anchor>();
    c.row<&Joint::connectedAnchor>();
    if (joint.type == Physics::JointType::Distance) {
        c.row<&Joint::distance>("%.3f m");
        if (joint.distance < 0.0f && joint.resolvedDistance >= 0.0f) {
            ImGui::TextDisabled("Holding %.3f m, measured on the first tick.", joint.resolvedDistance);
        }
    }
    c.row<&Joint::stiffness>();

    if (!joint.connected) cardNote(Note::Danger, "No connected body: this holds nothing.");
    if (!card.scene().has<Rigidbody>(card.id)) cardNote(Note::Danger, "No Rigidbody: it is not simulated.");
    c.more([&] {
        c.row<&Joint::holdTorque>("%.1f N m");
        if (joint.holdTorque > 0.0f) c.row<&Joint::holdHertz>("%.1f Hz");
        c.row<&Joint::collideConnected>();
    });
}

namespace {

void showRagdollBones(Rows<Ragdoll>& c, size_t bones) {
    if (bones == 0 || !beginFold("Bones", false)) return;
    ImGui::BeginDisabled();
    c.each<&Ragdoll::bones>([](Rows<RagdollBone>& bone, size_t) {
        bone.row<&RagdollBone::bone>();
        bone.row<&RagdollBone::body>();
        const glm::vec3 offset(bone.custom<&RagdollBone::bodyFromBone>()[3]);
        ImGui::TextDisabled("The body %.2f, %.2f, %.2f from its bone", offset.x, offset.y, offset.z);
        return false;
    });
    ImGui::EndDisabled();
    endFold();
}

} // namespace

CardInfo cardInfo(Tag<Ragdoll>) {
    return {"Ragdoll", AddSection::Physics, "Bodies on a rig's bones, to fall limp", EditorIcon::Ragdoll};
}

void drawCard(Rows<Ragdoll>& c, CardContext& card) {
    enum class Pending { None, Build, Clear };
    Pending pending = Pending::None;

    c.row<&Ragdoll::active>();
    const float scale  = c.custom<&Ragdoll::rigScale>();
    const size_t bones = c.custom<&Ragdoll::bones>().size();
    ImGui::TextDisabled(
        "%zu simulated bones on %s, built at scale %.2f",
        bones,
        physicsLayerName(glm::findLSB(Ragdoll::BONE_LAYER)).c_str(),
        scale
    );
    ImGui::BeginDisabled();
    c.row<&Ragdoll::root>();
    ImGui::EndDisabled();
    showRagdollBones(c, bones);
    // Before the search for the rig, which Clear does not need.
    if (ImGui::Button("Clear", ImVec2(-1.0f, 0.0f))) pending = Pending::Clear;
    itemTip("Remove the ragdoll and its bones together");

    const EntityId  rigNode = ragdollRig(card.scene(), card.id);
    const Animator* rig     = card.scene().tryGet<Animator>(rigNode);
    if (!rig || !card.resources().tryGet(rig->skeleton)) {
        cardNote(Note::Danger, "No Animator with a skeleton here or below: nothing to build from.");
    } else {
        if (const Name* named = rigNode != card.id ? card.scene().tryGet<Name>(rigNode) : nullptr) {
            ImGui::TextDisabled("Rig from '%s'", named->value);
        }
        RagdollSettings& settings = card.memory.ragdollSettings;
        const char* thicknessTip  = "Limb radius as a share of its length: a rig never says how solid it is";
        propDrag(&settings.thickness, {"Thickness", 0.02f, 1.0f, 0.01f, "%.2f", thicknessTip});
        const char* weighings[] = {"A person", "By volume"};
        const char* weighingTip = "A person's mass is shared as a body's segments share theirs, each bone's "
            "found by its name; any other rig's by its bodies' volumes";
        const int weighingCount = static_cast<int>(std::size(weighings));
        int weighing = settings.weighing == RagdollWeighing::Volume ? 1 : 0;
        if (propIndexCombo("Weighed As", weighings, weighingCount, &weighing, weighingTip)) {
            settings.weighing = weighing == 1 ? RagdollWeighing::Volume : RagdollWeighing::Person;
        }
        const char* massTip = "Shared out as Weighed As says";
        propDrag(&settings.mass, {"Mass", 0.1f, 1000.0f, 1.0f, "%.0f kg", massTip});
        const char* muscleTip = "How much of its shape it keeps once limp: each joint's Hold Torque";
        propSlider(&settings.muscle, {"Muscle", 0.0f, 1.0f, 0.0f, "%.2f", muscleTip});
        if (ImGui::Button("Build", ImVec2(-1.0f, 0.0f))) pending = Pending::Build;
    }
    if (pending == Pending::None) return;

    // After the card, because both actions remove the Ragdoll that the rows above read.
    EditorCoreContext& ec = card.ec;
    const EntityId     id = card.id;
    if (pending == Pending::Clear) {
        card.after = [&ec, id] { EditorActions::clearRagdoll(ec, id); };
    } else {
        const RagdollSettings& settings = card.memory.ragdollSettings;
        card.after = [&ec, &settings, id, rigNode] {
            EditorActions::buildRagdoll(ec, id, rigNode, settings);
        };
    }
}

VKM_COMPONENT_CARD(Rigidbody)
VKM_COMPONENT_CARD(Collider)
VKM_COMPONENT_CARD(CharacterController)
VKM_COMPONENT_CARD(CharacterEye)
VKM_COMPONENT_CARD(Buoyancy)
VKM_COMPONENT_CARD(Joint)
VKM_COMPONENT_CARD(Ragdoll)

} // namespace Vkm::Engine
