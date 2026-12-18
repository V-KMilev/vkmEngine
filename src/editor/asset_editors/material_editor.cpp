#include "asset_editors/material_editor.h"

#include <cstddef>
#include <filesystem>
#include <iterator>
#include <memory>
#include <optional>
#include <string>

#include <imgui.h>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "vkm_log/assert.h"

#include "actions/asset_actions.h"
#include "base/fnv1a.h"
#include "core/frame_context.h"
#include "ui/editor_context.h"
#include "editor_state.h"
#include "io/asset/asset_names.h"
#include "io/asset/asset_loader.h"
#include "io/asset/material_file.h"
#include "io/project/roots.h"
#include "overlays/overlay_strip.h"
#include "preview/asset_pictures.h"
#include "preview/picture_image.h"
#include "preview/preview_assets.h"
#include "preview/preview_cache.h"
#include "resource/resource_manager.h"
#include "system/render/editor_render_hooks.h"
#include "ui/asset/asset_drag.h"
#include "ui/asset/material_maps.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/surfaces.h"
#include "ui/widgets/text_lines.h"
#include "ui/rows.h"
#include "ui/style/editor_icons.h"
#include "ui/style/editor_style.h"
#include "undo/asset_commands.h"

namespace Vkm::Engine {

namespace {

// A slot's tooltip, in design pixels.
constexpr float TIP_PICTURE = 128.0f;
constexpr float TIP_WRAP    = 320.0f;  ///< The width at which its lines wrap.

struct ShapeButton {
    const char*  id;
    const char*  label;
    EditorIcon   icon;
    PreviewShape shape;
};

constexpr ShapeButton SHAPES[] = {
    {"shSphere", "Sphere", EditorIcon::Sphere, PreviewShape::Sphere},
    {"shCube",   "Cube",   EditorIcon::Cube,   PreviewShape::Cube},
    {"shPlane",  "Plane",  EditorIcon::Plane,  PreviewShape::Plane},
};

size_t mapIndex(TextureHandle MaterialAsset::* member) {
    for (size_t i = 0; i < MATERIAL_TEXTURE_FIELDS.size(); ++i) {
        if (MATERIAL_TEXTURE_FIELDS[i].member == member) return i;
    }
    VKM_ASSERT(false, "every map is a row of VKM_MATERIAL_MAPS");
    return 0;
}

const std::string& unresolvedName(const MaterialAsset& mat, TextureHandle MaterialAsset::* member) {
    return mat.unresolvedMaps[mapIndex(member)];
}

bool hasMap(const MaterialAsset& mat, TextureHandle MaterialAsset::* member) {
    return mat.*member || !unresolvedName(mat, member).empty();
}

void setMap(MaterialAsset& mat, TextureHandle MaterialAsset::* member, TextureHandle texture) {
    mat.*member = texture;
    mat.unresolvedMaps[mapIndex(member)].clear();
}

void followUses(MaterialAsset& mat, ResourceManager& resources) {
    for (const TexField& field : MATERIAL_TEXTURE_FIELDS) {
        const TextureAsset* held = resources.tryGet(mat.*field.member);
        const TextureUse    use  = materialMapUse(field.member, mat, resources);
        if (!held || held->use() == use) continue;
        // Copied, because the load can add a texture, which moves the one that held points at.
        const std::string name = held->name();
        if (const TextureHandle again = loadTexture(name, use, resources)) setMap(mat, field.member, again);
    }
}

struct Feature {
    const char* name;
    const char* hint;  ///< Shown while the feature is off.
    bool (*active)(const MaterialAsset& m);
    void (*disable)(MaterialAsset& m);
    void (*body)(Rows<MaterialAsset>& rows);
    TextureHandle MaterialAsset::* mask = nullptr;  ///< The feature's own map, or null for none.
};

constexpr Feature FEATURES[] = {
    {
        "Transmission",
        "Light through the surface, and what the volume behind it absorbs: glass, water, gems",
        [](const MaterialAsset& m) {
            const bool mask = hasMap(m, &MaterialAsset::transmissionTexture);
            return m.transmission > 0.0f || m.thicknessFactor > 0.0f || mask;
        },
        [](MaterialAsset& m) {
            m.transmission        = 0.0f;
            m.thicknessFactor     = 0.0f;
            m.attenuationDistance = 1.0f;
            m.attenuationColor    = glm::vec3(1.0f);
            setMap(m, &MaterialAsset::transmissionTexture, {});
        },
        [](Rows<MaterialAsset>& rows) {
            rows.slider<&MaterialAsset::transmission>();
            rows.row<&MaterialAsset::thicknessFactor>("%.3f m");
            rows.row<&MaterialAsset::attenuationDistance>("%.3f m");
            rows.row<&MaterialAsset::attenuationColor>();
        },
        &MaterialAsset::transmissionTexture,
    },
    {
        "Clearcoat",
        "A thin gloss layer over the base: car paint, lacquer, varnished wood",
        [](const MaterialAsset& m) {
            return m.clearcoat > 0.0f || hasMap(m, &MaterialAsset::clearcoatTexture);
        },
        [](MaterialAsset& m) {
            m.clearcoat          = 0.0f;
            m.clearcoatRoughness = 0.0f;
            setMap(m, &MaterialAsset::clearcoatTexture, {});
        },
        [](Rows<MaterialAsset>& rows) {
            rows.slider<&MaterialAsset::clearcoat>();
            rows.slider<&MaterialAsset::clearcoatRoughness>();
        },
        &MaterialAsset::clearcoatTexture,
    },
    {
        "Subsurface",
        "Light entering and leaving somewhere else: skin, wax, leaves, marble",
        [](const MaterialAsset& m) { return m.subsurface > 0.0f; },
        [](MaterialAsset& m) {
            m.subsurface      = 0.0f;
            m.subsurfaceColor = glm::vec3(1.0f);
        },
        [](Rows<MaterialAsset>& rows) {
            rows.slider<&MaterialAsset::subsurface>();
            rows.row<&MaterialAsset::subsurfaceColor>();
        },
    },
    {
        "Sheen",
        "A soft rim at grazing angles: velvet, fabric, dust on a surface",
        [](const MaterialAsset& m) {
            return m.sheenColor.r > 0.0f || m.sheenColor.g > 0.0f || m.sheenColor.b > 0.0f;
        },
        [](MaterialAsset& m) {
            m.sheenColor     = glm::vec3(0.0f);
            m.sheenRoughness = 0.3f;
        },
        [](Rows<MaterialAsset>& rows) {
            rows.row<&MaterialAsset::sheenColor>();
            rows.slider<&MaterialAsset::sheenRoughness>();
        },
    },
};

std::string slotDetail(
    const ResourceManager& resources,
    const MaterialAsset& mat,
    TextureHandle MaterialAsset::* member
) {
    const TextureHandle& slot = mat.*member;
    if (!slot) {
        const std::string& missing = unresolvedName(mat, member);
        return missing.empty() ? "(none)" : missing + " (not found)";
    }
    const TextureAsset& texture = resources.get(slot);
    // An imported texture's name is its file's path.
    const std::string file = std::filesystem::path(texture.name()).filename().string();
    return file.empty() ? texture.name() : file;
}

const MaterialMap& mapOf(TextureHandle MaterialAsset::* member) {
    for (const MaterialMap& map : MATERIAL_MAPS) {
        if (map.member == member) return map;
    }
    VKM_ASSERT(false, "every map has a row of MATERIAL_MAPS");
    return MATERIAL_MAPS[0];
}

GpuTextureId mapPicture(EditorContext& ec, TextureHandle slot) {
    ResourceManager&    resources = ec.frame.resources;
    const TextureAsset* texture   = resources.tryGet(slot);
    if (!texture) return 0;
    return assetPicture(ec.previews, resources, AssetType::Texture, slot.key, texture->version());
}

GpuTextureId filePicture(EditorContext& ec, const std::string& path) {
    const TextureHandle loaded = ec.frame.resources.findByName<TextureAsset>(path);
    if (loaded) return mapPicture(ec, loaded);
    const uint64_t kept = PreviewCache::libraryKey(AssetType::Texture, path);
    return ec.previews.libraryPicture(kept, AssetType::Texture, path);
}

bool defaultUVs(const MaterialAsset& mat) {
    return mat.uvScale == glm::vec2(1.0f) && mat.uvOffset == glm::vec2(0.0f) && mat.boxMapping == 0.0f;
}

void drawSlotTip(
    const ResourceManager& resources,
    const MaterialAsset& mat,
    TextureHandle MaterialAsset::* member,
    GpuTextureId picture
) {
    const MaterialMap&   map  = mapOf(member);
    const TextureHandle& slot = mat.*member;
    ImGui::BeginTooltip();
    sectionLabel(map.label);
    if (picture) {
        const float big = EditorStyle::px(TIP_PICTURE);
        pictureItem(picture, ImVec2(big, big), EditorStyle::WHITE_U32);
        const TextureAsset& texture = resources.get(slot);
        const char* encoding = texture.isSrgb() ? "  sRGB" : "";
        ImGui::TextDisabled("%ux%u%s", texture.params.width, texture.params.height, encoding);
    }
    if (slot || !unresolvedName(mat, member).empty()) {
        ImGui::TextDisabled("%s", slotDetail(resources, mat, member).c_str());
    }
    ImGui::PushTextWrapPos(EditorStyle::px(TIP_WRAP));
    ImGui::TextDisabled("%s", map.hint);
    const char* action = hasMap(mat, member)
        ? "Click to replace, right-click for more, or drop a texture on it"
        : "Click to bind a texture, right-click for more, or drop one on it";
    ImGui::TextDisabled("%s", action);
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}

} // namespace

MaterialEditor::MaterialEditor(StorageIndex key)
    : AssetEditor(AssetType::Material, key)
    , m_viewport(PreviewCache::viewportKey(AssetType::Material, key))
{}

const Resource* MaterialEditor::asset(const ResourceManager& resources) const {
    return resources.tryGet(MaterialHandle{key()});
}

void MaterialEditor::drawPreview(EditorContext& ec) {
    ResourceManager& resources = ec.frame.resources;
    const ShapeButton& chosen  = SHAPES[m_shape];
    const MeshHandle shape     = previewMesh(resources, chosen.shape);

    const uint64_t fields[] = {material().id(), resources.get(material()).version(), shape.id()};
    const uint64_t version  = fnv1a64Bytes(fields, sizeof(fields));
    const ImVec2 room   = ImGui::GetContentRegionAvail();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2   corner(origin.x + room.x, origin.y + room.y);
    // Framed as on the material's tile.
    const float framed = chosen.shape == PreviewShape::Sphere ? SPHERE_FRAMED : PreviewFraming{}.distance;
    m_viewport.draw(ec, {{shape, material()}}, version, glm::vec2(0.0f), framed);

    const float  side  = ImGui::GetFrameHeight();
    const float  pad   = EditorStyle::px(EditorStyle::PAD);
    const float  inset = OverlayStrip::pad();
    const float  gap   = EditorStyle::px(EditorStyle::TIGHT);
    const auto   count = static_cast<float>(std::size(SHAPES));
    const ImVec2 plate(origin.x + pad, corner.y - pad - side - 2.0f * inset);
    const ImVec2 plateEnd(plate.x + count * side + (count - 1.0f) * gap + 2.0f * inset, corner.y - pad);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(plate, plateEnd, ImGui::GetColorU32(EditorStyle::OVERLAY_BG), OverlayStrip::rounding());
    dl->AddRect(plate, plateEnd, ImGui::GetColorU32(EditorStyle::OVERLAY_EDGE), OverlayStrip::rounding());
    ImGui::SetCursorScreenPos(ImVec2(plate.x + inset, plate.y + inset));
    ImGui::BeginGroup();
    for (int i = 0; i < static_cast<int>(std::size(SHAPES)); ++i) {
        if (i > 0) ImGui::SameLine(0.0f, gap);
        if (iconChoice(SHAPES[i].id, SHAPES[i].icon, m_shape == i, SHAPES[i].label, side)) m_shape = i;
    }
    ImGui::EndGroup();
    drawUsedBy(ec, origin, corner);
    // Leaves the cursor under the picture, as an item of its size would.
    ImGui::SetCursorScreenPos(ImVec2(origin.x, corner.y));
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
}

bool MaterialEditor::textureSlot(
    EditorContext& ec,
    MaterialAsset& mat,
    TextureHandle MaterialAsset::* member
) {
    ResourceManager& resources = ec.frame.resources;
    const MaterialMap& map = mapOf(member);
    bool changed = false;
    ImGui::PushID(map.label);

    const GpuTextureId picture = mapPicture(ec, mat.*member);
    const bool clicked = pictureSlot("thumb", picture, ImGui::GetFrameHeight());
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) drawSlotTip(resources, mat, member, picture);
    if (clicked) openTexturePicker(member, materialMapUse(member, mat, resources).usage);

    if (ImGui::BeginDragDropTarget()) {
        const std::optional<AssetDrag> drag = peekAssetDrag();
        const TextureHandle dropped = drag ? TextureHandle{drag->key} : TextureHandle{};
        const bool takes = drag && drag->type == AssetType::Texture && resources.isAlive(dropped);
        if (takes && ImGui::AcceptDragDropPayload(ASSET_DRAG)) {
            // Loaded as this slot reads it, which can differ from how it was loaded before.
            const std::string named = resources.get(dropped).name();
            setMap(
                mat,
                member,
                loadTexture(named, materialMapUse(member, mat, resources), ec.frame.resources)
            );
            changed = true;
        }
        ImGui::EndDragDropTarget();
    }

    if (ImGui::BeginPopupContextItem("##slot")) {
        sectionLabel(map.label);
        ImGui::Separator();
        if (ImGui::MenuItem(hasMap(mat, member) ? "Replace..." : "Bind Texture...")) {
            openTexturePicker(member, materialMapUse(member, mat, resources).usage);
        }
        ImGui::BeginDisabled(!hasMap(mat, member));
        if (ImGui::MenuItem("Clear")) {
            setMap(mat, member, {});
            changed = true;
        }
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }

    ImGui::PopID();
    return changed;
}

bool MaterialEditor::drawParameters(EditorContext& ec, MaterialAsset& mat) {
    Rows<MaterialAsset> rows(mat, {}, nullptr);
    drawSurface(rows);
    drawBase(ec, rows);
    bool changed = drawPackedMaps(ec, mat);
    drawUV(rows);
    changed |= drawLobes(ec, rows);
    return changed || rows.changed();
}

void MaterialEditor::drawSurface(Rows<MaterialAsset>& rows) {
    MaterialAsset& mat = rows.value();
    if (beginComponentCard("Surface", EditorIcon::None, true)) {
        // A cutoff of 0 would discard nothing.
        const bool retyped = rows.row<&MaterialAsset::type>();
        if (retyped && mat.type == MaterialType::AlphaMask && mat.alphaCutoff <= 0.0f) mat.alphaCutoff = 0.5f;
        rows.row<&MaterialAsset::doubleSided>();
        if (mat.type == MaterialType::AlphaMask) rows.slider<&MaterialAsset::alphaCutoff>();
        rows.row<&MaterialAsset::ior>();
    }
    endComponentCard();
}

void MaterialEditor::drawBase(EditorContext& ec, Rows<MaterialAsset>& rows) {
    MaterialAsset& mat = rows.value();
    if (beginComponentCard("Base", EditorIcon::None, true)) {
        rows.rowWith<&MaterialAsset::albedo>([&](glm::vec4& albedo, const FieldInfo&, MixedParts) {
            const bool mapped = mapAtLeft(ec, mat, &MaterialAsset::albedoTexture);
            return colorField("##v", glm::value_ptr(albedo), 4) || mapped;
        });
        rows.rowWith<&MaterialAsset::metallic>([&](float& metallic, const FieldInfo& info, MixedParts) {
            const bool mapped = mapAtLeft(ec, mat, &MaterialAsset::metallicTexture);
            return sliderFloat(&metallic, {"##v", info.min, info.max, 0.0f, "%.2f"}) || mapped;
        });
        rows.rowWith<&MaterialAsset::roughness>([&](float& roughness, const FieldInfo& info, MixedParts) {
            const bool mapped = mapAtLeft(ec, mat, &MaterialAsset::roughnessTexture);
            return sliderFloat(&roughness, {"##v", info.min, info.max, 0.0f, "%.2f"}) || mapped;
        });
        rows.rowWith<&MaterialAsset::normalScale>([&](float& scale, const FieldInfo& info, MixedParts) {
            const bool mapped = mapAtLeft(ec, mat, &MaterialAsset::normalTexture);
            ImGui::BeginDisabled(!hasMap(mat, &MaterialAsset::normalTexture));
            const bool moved = editFloat(info, scale, {"scale %.2f"});
            ImGui::EndDisabled();
            return moved || mapped;
        });
        rows.rowWith<&MaterialAsset::ao>([&](float& ao, const FieldInfo& info, MixedParts) {
            const bool mapped = mapAtLeft(ec, mat, &MaterialAsset::aoTexture);
            return sliderFloat(&ao, {"##v", info.min, info.max, 0.0f, "%.2f"}) || mapped;
        });
        rows.rowWith<&MaterialAsset::emission>([&](glm::vec3& emission, const FieldInfo&, MixedParts) {
            const bool mapped = mapAtLeft(ec, mat, &MaterialAsset::emissionTexture);
            return colorField("##v", glm::value_ptr(emission), 3) || mapped;
        });
        // The strength multiplies the color, so it does nothing while that is black.
        if (mat.emission.r > 0.0f || mat.emission.g > 0.0f || mat.emission.b > 0.0f) {
            rows.row<&MaterialAsset::emissiveStrength>();
        }
    }
    endComponentCard();
}

bool MaterialEditor::drawPackedMaps(EditorContext& ec, MaterialAsset& mat) {
    const bool packed = hasMap(mat, &MaterialAsset::metallicRoughnessTexture)
        || hasMap(mat, &MaterialAsset::aoMetallicRoughnessTexture);
    bool changed = false;
    if (beginComponentCard("Packed Maps", EditorIcon::None, packed)) {
        changed |= mapRow(ec, mat, &MaterialAsset::metallicRoughnessTexture);
        changed |= mapRow(ec, mat, &MaterialAsset::aoMetallicRoughnessTexture);
    }
    endComponentCard();
    return changed;
}

void MaterialEditor::drawUV(Rows<MaterialAsset>& rows) {
    if (beginComponentCard("UV", EditorIcon::None, !defaultUVs(rows.value()))) {
        rows.row<&MaterialAsset::uvScale>();
        rows.row<&MaterialAsset::uvOffset>("%.3f");
        rows.row<&MaterialAsset::boxMapping>("%.2f m");
    }
    endComponentCard();
}

bool MaterialEditor::drawLobes(EditorContext& ec, Rows<MaterialAsset>& rows) {
    MaterialAsset& mat = rows.value();
    bool changed = false;
    for (const Feature& feature : FEATURES) {
        const bool active = feature.active(mat);
        bool reset = false;
        if (beginComponentCard(feature.name, EditorIcon::None, active, active ? "##FeatureMenu" : nullptr)) {
            if (!active) cardNote(Note::Info, "%s", feature.hint);
            feature.body(rows);
            if (feature.mask) changed |= mapRow(ec, mat, feature.mask);
        }
        if (active && ImGui::BeginPopup("##FeatureMenu")) {
            if (ImGui::MenuItem("Reset")) reset = true;
            ImGui::EndPopup();
        }
        endComponentCard();
        if (reset) {
            feature.disable(mat);
            changed = true;
        }
    }
    return changed;
}

bool MaterialEditor::mapAtLeft(EditorContext& ec, MaterialAsset& mat, TextureHandle MaterialAsset::* member) {
    const bool changed = textureSlot(ec, mat, member);
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::SetNextItemWidth(-FLT_MIN);
    return changed;
}

bool MaterialEditor::mapRow(EditorContext& ec, MaterialAsset& mat, TextureHandle MaterialAsset::* member) {
    const MaterialMap& map = mapOf(member);
    return propRow(map.label, map.hint, [&] {
        const bool changed = mapAtLeft(ec, mat, member);
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", slotDetail(ec.frame.resources, mat, member).c_str());
        return changed;
    });
}

void MaterialEditor::openTexturePicker(TextureHandle MaterialAsset::* member, TextureUsage usage) {
    FilePicker::Options options;
    options.title      = "Pick Texture";
    options.root       = Roots::assets();
    options.recursive  = true;
    options.extensions.assign(IMAGE_EXTENSIONS.begin(), IMAGE_EXTENSIONS.end());
    options.hint       = std::string("Read as ") + Reflect::enumName(usage);
    options.glyph      = EditorIcon::Texture;
    m_texturePicker.open(options);

    m_pendingSlot = member;
}

void MaterialEditor::serviceTexturePicker(EditorContext& ec) {
    std::string picked;
    const auto  pictureOf = [&](const std::string& path) { return filePicture(ec, path); };
    if (!m_texturePicker.draw(picked, pictureOf) || !m_pendingSlot) return;

    ResourceManager& resources = ec.frame.resources;
    const TextureUse use = materialMapUse(m_pendingSlot, resources.get(material()), resources);
    const TextureHandle bound = loadTexture(Roots::toProjectRelative(picked), use, resources);
    if (!bound) {
        ec.state.shell.toasts.push(ToastKind::Error, "Could not read " + picked + " as a texture");
    } else {
        const MaterialAsset before = resources.get(material());
        MaterialAsset& mat = resources.edit(material());
        setMap(mat, m_pendingSlot, bound);
        followUses(mat, resources);
        resources.commit(material());
        auto bind = std::make_unique<MaterialEditCommand>(
            resources,
            material(),
            before,
            resources.get(material()),
            "Bind Texture"
        );
        ec.state.document.commands.push(std::move(bind));
    }
    m_pendingSlot = nullptr;
}

void MaterialEditor::draw(EditorContext& ec) {
    ResourceManager& resources = ec.frame.resources;
    // A model's own material is read from the model's file, so it is edited as a copy.
    const bool ofModel = !AssetName::partOf(resources.get(material()).name()).empty();
    const auto parameters = [&] {
        if (ofModel) {
            ImGui::TextDisabled("Read from its model.");
            ImGui::SameLine();
            if (ImGui::SmallButton("Copy to Edit")) EditorActions::copyMaterialToEdit(
                resources,
                ec.state,
                material()
            );
        }
        ImGui::BeginDisabled(ofModel);
        const ImVec2 rowGap(ImGui::GetStyle().ItemSpacing.x, EditorStyle::px(EditorStyle::PAD));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, rowGap);
        // Copied every frame, because a widget reports a change only after it has made it.
        MaterialAsset& mat = resources.edit(material());
        const MaterialAsset before = mat;
        if (drawParameters(ec, mat)) {
            followUses(mat, resources);
            resources.commit(material());
            ec.state.document.commands.push(
                std::make_unique<MaterialEditCommand>(resources, material(), before, mat, "Edit Material")
            );
        }
        ImGui::PopStyleVar();
        ImGui::EndDisabled();
    };
    viewAndDetails([&] { drawPreview(ec); }, parameters);

    // Outside the two columns, because ImGui opens and draws a popup by the current window.
    serviceTexturePicker(ec);
}

} // namespace Vkm::Engine
