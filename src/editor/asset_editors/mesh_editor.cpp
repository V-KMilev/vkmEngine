#include "asset_editors/mesh_editor.h"

#include <cstdio>

#include <imgui.h>

#include "preview/preview_cache.h"
#include "base/fnv1a.h"
#include "actions/create_entity.h"
#include "core/frame_context.h"
#include "ui/editor_context.h"
#include "editor_state.h"
#include "view/view_placement.h"
#include "preview/asset_pictures.h"
#include "preview/preview_assets.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "ui/asset/asset_combo.h"
#include "ui/style/editor_style.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/text_lines.h"

namespace Vkm::Engine {

MeshEditor::MeshEditor(StorageIndex key)
    : AssetEditor(AssetType::Mesh, key)
    , m_viewport(PreviewCache::viewportKey(AssetType::Mesh, key))
{}

const Resource* MeshEditor::asset(const ResourceManager& resources) const {
    return resources.tryGet(MeshHandle{key()});
}

void MeshEditor::draw(EditorContext& ec) {
    ResourceManager& resources = ec.frame.resources;
    if (!m_opened) {
        m_look   = ownMaterial(resources, resources.get(MeshHandle{key()}).material);
        m_opened = true;
    }
    if (m_look && !resources.tryGet(m_look)) m_look = {};
    const MaterialHandle shown = m_look ? MaterialHandle(m_look) : neutralPreviewMaterial(resources);
    const MeshAsset& mesh = resources.get(MeshHandle{key()});
    const MaterialAsset& look = resources.get(shown);

    const auto view = [&] {
        const uint64_t versions[] = {mesh.version(), look.version(), shown.id()};
        const uint64_t version    = fnv1a64Bytes(versions, sizeof(versions));
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 room   = ImGui::GetContentRegionAvail();
        m_viewport.draw(ec, {{MeshHandle{key()}, shown}}, version, glm::vec2(0.0f));
        drawUsedBy(ec, origin, ImVec2(origin.x + room.x, origin.y + room.y));
    };
    viewAndDetails(view, [&] { drawDetails(ec); });
}

void MeshEditor::drawDetails(EditorContext& ec) {
    ResourceManager& resources = ec.frame.resources;
    const MeshAsset& mesh = resources.get(MeshHandle{key()});

    sectionLabel("Geometry");
    char line[96];
    std::snprintf(line, sizeof(line), "%zu", mesh.indices.size() / 3);
    factRow("Triangles", line);
    std::snprintf(line, sizeof(line), "%zu", mesh.vertices.size());
    factRow("Vertices", line);
    const glm::vec3 size = mesh.bounds.max - mesh.bounds.min;
    std::snprintf(line, sizeof(line), "%.2f x %.2f x %.2f m", size.x, size.y, size.z);
    factRow("Size", line);
    factRow("Rig", mesh.skin.empty() ? "None" : mesh.skeleton.c_str());
    factRow("Lightmap UVs", mesh.lightmapUVs.empty() ? "None" : "Unwrapped");

    ImGui::Spacing();
    sectionLabel("Preview");
    pickAsset({"##look", "Material"}, resources, ec.previews, ec.state.shell.toasts, m_look);
    ImGui::SetItemTooltip("What the preview draws it in; (none) is a plain clay");

    ImGui::Spacing();
    sectionLabel("Scene");
    if (ImGui::Button("Place in Scene", ImVec2(-1.0f, 0.0f))) {
        const Scene& scene = ec.world();
        const float base   = ViewPlacement::meshBase(resources, MeshHandle{key()});
        const glm::vec3 at = ViewPlacement::placeInView(scene, resources, ec.state.shell.viewAim, base);
        EditorActions::createFromAsset(ec, AssetType::Mesh, key(), at);
    }
    ImGui::SetItemTooltip("Add an entity drawing it where the viewport looks, and select it");
}

} // namespace Vkm::Engine
