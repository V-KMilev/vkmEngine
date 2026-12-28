#include "panels/inspector/cards.h"
#include "panels/inspector/component_cards.h"

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <imgui.h>

#include "mesh/lod_generator.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/follow_camera.h"
#include "ecs/component/render/lod.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/render/outline.h"
#include "actions/asset_actions.h"
#include "actions/component_actions.h"
#include "undo/component_commands.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"
#include "entity_labels.h"
#include "view/view_framing.h"

namespace Vkm::Engine {

namespace {

constexpr float CLIP_PLANE_RATIO = 1.001f;  ///< The far plane is at least this many times as far as the near plane. With equal planes, glm::perspective and the light clusters would divide by zero.

constexpr float LOD_RANGE_STEP = 2.0f;  ///< How many times as far as the level before it a new one starts.

float firstRange(const CardContext& card) {
    const Math::AABB box = ViewFraming::worldBox(card.scene(), card.resources(), card.id);
    return ViewFraming::fitDistance(glm::length(box.max - box.min) * 0.5f, Camera{}.fovY);
}

} // namespace

CardInfo cardInfo(Tag<Mesh>) {
    return {"Mesh", AddSection::Render, "Draws a mesh in a material", EditorIcon::Mesh};
}

void drawCard(Rows<Mesh>& c, CardContext& card) {
    const Mesh& mesh = c.value();
    c.row<&Mesh::mesh>();
    if (const MeshAsset* asset = card.resources().tryGet(mesh.mesh)) {
        const bool boxed     = asset->bounds.valid();
        const glm::vec3 size = boxed ? asset->bounds.max - asset->bounds.min : glm::vec3(0.0f);
        const size_t tris    = asset->indices.size() / 3;
        ImGui::TextDisabled("%zu tris, %.1f x %.1f x %.1f m", tris, size.x, size.y, size.z);
        if (!asset->skin.empty()) {
            const SkeletonHandle rig = card.resources().findByName<SkeletonAsset>(asset->skeleton);
            if (rig) ImGui::TextDisabled("Skinned: %zu bones", card.resources().get(rig).bones.size());
            else     cardNote(Note::Warning, "Its rig '%s' is not loaded.", asset->skeleton.c_str());
        }
    } else {
        cardNote(Note::Danger, "No mesh: this entity draws nothing.");
    }

    c.row<&Mesh::material>();
    if (mesh.material) {
        const float whole = ImGui::GetContentRegionAvail().x;
        const float half  = (whole - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        bool fork = false;
        if (EditorActions::isOfModel(card.resources(), mesh.material)) {
            fork = ImGui::Button("Edit a Copy", ImVec2(whole, 0.0f));
            ImGui::SetItemTooltip("The material is read from its model. The copy is a file of the project, and this entity is drawn in it.");
        } else {
            if (ImGui::Button("Edit Material", ImVec2(half, 0.0f))) {
                card.state().shell.openAssetEditor(AssetType::Material, mesh.material.key);
            }
            ImGui::SameLine();
            fork = ImGui::Button("Duplicate", ImVec2(half, 0.0f));
            ImGui::SetItemTooltip("Fork the material and edit the copy safely");
        }
        // After the card, which first pushes an undo step for anything else that changed.
        const EntityId id = card.id;
        if (fork) {
            card.after = [&card, id] {
                if (!card.scene().has<Mesh>(id)) return;
                const MaterialHandle was = card.scene().get<Mesh>(id).material;
                EditorActions::forkMaterial(card.ec, id, was);
            };
        }
    } else {
        cardNote(Note::Danger, "No material: this entity draws nothing.");
    }
    c.row<&Mesh::color>();

    c.more([&] {
        c.row<&Mesh::castShadows>();
        c.row<&Mesh::seenBy>();
        c.row<&Mesh::movable>();
    });
}

CardInfo cardInfo(Tag<LOD>) {
    return {"LOD", AddSection::Render, "Simpler meshes for when it is far off", EditorIcon::Levels};
}

void drawCard(Rows<LOD>& c, CardContext& card) {
    LOD& lod = c.value();
    c.slider<&LOD::bias>();

    // The entity's Mesh is level 0.
    bool ordered = true;
    c.each<&LOD::levels>([&](Rows<LODLevel>& level, size_t i) {
        const MeshAsset* mesh = card.resources().tryGet(level.value().mesh);
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("Level %zu  -  %zu tris", i + 1, mesh ? mesh->indices.size() / 3 : 0);
        const bool remove = removeButton("remove", "Remove this level");
        level.row<&LODLevel::mesh>();
        level.row<&LODLevel::fromDistance>("%.1f m");
        if (i > 0 && level.value().fromDistance <= lod.levels[i - 1].fromDistance) ordered = false;
        return remove;
    });
    if (!ordered) cardNote(Note::Warning, "Levels run near to far: each further than the last.");
    const Mesh* drawn = card.scene().tryGet<Mesh>(card.id);
    if (ImGui::Button("+  Add Level", ImVec2(-1.0f, 0.0f))) {
        LODLevel    next;
        const bool  first   = lod.levels.empty();
        const float further = first ? 0.0f : lod.levels.back().fromDistance * LOD_RANGE_STEP;
        next.mesh         = first ? (drawn ? drawn->mesh : AssetRef<MeshAsset>{}) : lod.levels.back().mesh;
        next.fromDistance = std::max(further, firstRange(card));
        lod.levels.push_back(next);
        c.edited();
    }

    ImGui::Spacing();
    if (!drawn || !drawn->mesh) {
        cardNote(Note::Info, "Add a Mesh to generate levels from.");
        return;
    }
    const char* levelsTip = "How many coarser levels to build below it";
    propSliderInt(&card.memory.lodLevels, {"Generate", 1, 4, 0.0f, nullptr, levelsTip});
    if (ImGui::Button("Generate Levels", ImVec2(-1.0f, 0.0f))) {
        const auto wanted = static_cast<uint32_t>(card.memory.lodLevels);
        std::vector<LODLevel> made = generateLOD(card.resources(), drawn->mesh, wanted);
        if (made.empty()) {
            card.state().shell.toasts.push(ToastKind::Warning, "This mesh cannot be made simpler");
        } else {
            lod.levels = std::move(made);
            c.edited();
        }
    }
}

CardInfo cardInfo(Tag<Camera>) {
    return {"Camera", AddSection::Render, "A view the game can draw through", EditorIcon::Camera};
}

Camera addedValue(Tag<Camera>) {
    Camera camera;
    camera.active = false;
    return camera;
}

void drawCard(Rows<Camera>& c, CardContext& card) {
    Camera& cam = c.value();
    const bool perspective = cam.projection == ProjectionType::Perspective;
    c.row<&Camera::projection>();
    if (perspective) {
        c.angle<&Camera::fovY>("%.0f deg");
        c.row<&Camera::takesPlayerFov>();
    } else {
        c.row<&Camera::orthoHeight>("%.1f m");
    }

    // With 0, the camera follows the viewport's aspect.
    bool autoAspect = cam.aspect <= 0.0f;
    if (propCheckbox("Auto Aspect", &autoAspect, "Follow the viewport's width over height")) {
        c.custom<&Camera::aspect>() = autoAspect ? 0.0f : 16.0f / 9.0f;
        c.edited<&Camera::aspect>();
    }
    if (!autoAspect) c.row<&Camera::aspect>("%.3f");
    c.row<&Camera::active>();

    const EntityId eye = card.gameEye;
    if (cam.active && eye && eye != card.id && card.scene().has<Camera>(eye)) {
        cardNote(
            Note::Warning,
            "Not the game's eye: it renders from '%s'.",
            entityName(card.scene(), eye).buf
        );
    }
    if (ImGui::Button("Set as Main Camera", ImVec2(-1.0f, 0.0f))) {
        EditorActions::makeMainCamera(card.ec, card.id);
    }
    c.more([&] {
        if (perspective) c.angle<&Camera::viewmodelFovY>("%.0f deg");
        if (c.row<&Camera::zNear>("%.3f")) cam.zNear = std::min(cam.zNear, cam.zFar / CLIP_PLANE_RATIO);
        if (c.row<&Camera::zFar>("%.0f"))  cam.zFar  = std::max(cam.zFar, cam.zNear * CLIP_PLANE_RATIO);
    });
}

CardInfo cardInfo(Tag<FollowCamera>) {
    const char* hint = "Follows a character from behind, pulled in short of walls";
    return {"Follow Camera", AddSection::Render, hint, EditorIcon::Camera};
}

void drawCard(Rows<FollowCamera>& c, CardContext& card) {
    c.row<&FollowCamera::target>();
    c.row<&FollowCamera::distance>("%.2f m");
    c.row<&FollowCamera::height>("%.2f m");
    actionRow<&FollowCamera::lookAction>(c, card);

    const Scene& scene = card.scene();
    if (!scene.has<Camera>(card.id)) cardNote(Note::Danger, "No Camera here: nothing follows.");
    if (HierarchyOperations::parentOf(scene, card.id)) {
        cardNote(Note::Danger, "Under a parent: it places itself in the world, so it belongs at the root.");
    }
    if (!c.value().target) cardNote(Note::Info, "No target: it stays where it is.");
    c.more([&] {
        c.row<&FollowCamera::sensitivity>("%.4f");
        c.angle<&FollowCamera::minPitch>("%.0f deg");
        c.angle<&FollowCamera::maxPitch>("%.0f deg");
        c.row<&FollowCamera::glide>("%.2f s");
    });
}

CardInfo cardInfo(Tag<Outline>) {
    const char* hint = "A rim of color around this mesh, to read it against the scene";
    return {"Outline", AddSection::Render, hint, EditorIcon::Focus};
}

void drawCard(Rows<Outline>& c, CardContext& card) {
    c.row<&Outline::color>();
    c.slider<&Outline::width>("%.1f px");
    c.row<&Outline::throughWalls>();
    c.row<&Outline::enabled>();
    if (!card.scene().has<Mesh>(card.id)) cardNote(Note::Danger, "No Mesh here: this outlines nothing.");
}

VKM_COMPONENT_CARD(Mesh)
VKM_COMPONENT_CARD(LOD)
VKM_COMPONENT_CARD(Camera)
VKM_COMPONENT_CARD(FollowCamera)
VKM_COMPONENT_CARD(Outline)

} // namespace Vkm::Engine
