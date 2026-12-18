#include "panels/asset_browser/asset_kinds.h"

#include <cstdint>
#include <cstdio>
#include <string>

#include "core/frame_context.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/font_asset.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "ui/editor_context.h"

namespace Vkm::Engine {

namespace {

using Verb = BrowserKind::Verb;

constexpr double MEGABYTE = 1024.0 * 1024.0;

DetailText detailOf(const MaterialAsset& material, const ResourceManager&) {
    const char* surface = "opaque";
    switch (material.type) {
        case MaterialType::Transparent: surface = "transparent"; break;
        case MaterialType::Unlit:       surface = "unlit";       break;
        case MaterialType::AlphaMask:   surface = "alpha mask";  break;
        default: break;
    }
    const double metal = material.metallic;
    const double rough = material.roughness;
    DetailText text;
    std::snprintf(text.buf, sizeof(text.buf), "%s; metal %.2f; rough %.2f", surface, metal, rough);
    return text;
}

DetailText detailOf(const MeshAsset& mesh, const ResourceManager&) {
    // The preview draws the vertices in the bind pose, without the skeleton, and may look odd.
    const char* skin = mesh.skin.empty() ? "" : "; skinned";
    DetailText text;
    std::snprintf(
        text.buf,
        sizeof(text.buf),
        "%zu tris; %zu verts%s",
        mesh.indices.size() / 3,
        mesh.vertices.size(),
        skin
    );
    return text;
}

DetailText detailOf(const TerrainAsset& terrain, const ResourceManager&) {
    const uint32_t side = terrain.resolution;
    const double   size = terrain.size;
    DetailText text;
    std::snprintf(
        text.buf,
        sizeof(text.buf),
        "%u x %u vertices; %.0f m; %zu plant layer(s)",
        side,
        side,
        size,
        terrain.foliage.size()
    );
    return text;
}

DetailText detailOf(const AudioClipAsset& clip, const ResourceManager&) {
    const uint32_t channels = clip.channels();
    char layout[16];
    if      (channels == 1) std::snprintf(layout, sizeof(layout), "mono");
    else if (channels == 2) std::snprintf(layout, sizeof(layout), "stereo");
    else                    std::snprintf(layout, sizeof(layout), "%u ch", channels);
    // A clip with more than one channel does not work well on a source with a position in the world.
    const char*  mono    = channels > 1 ? "\nEach channel sticks to one ear - positioning wants mono" : "";
    const double seconds = clip.duration();
    const double size    = static_cast<double>(clip.sampleCount() * sizeof(int16_t)) / MEGABYTE;
    DetailText text;
    std::snprintf(
        text.buf,
        sizeof(text.buf),
        "%.2fs; %s %u Hz; %.1f MB%s",
        seconds,
        layout,
        clip.sampleRate(),
        size,
        mono
    );
    return text;
}

DetailText detailOf(const TextureAsset& texture, const ResourceManager&) {
    DetailText text;
    // A texture that is still being decoded has no size yet.
    if (texture.loading) {
        std::snprintf(text.buf, sizeof(text.buf), "decoding...");
        return text;
    }
    // Not from the number of bytes, because a cooked texture holds mips and may hold compressed blocks.
    const TextureParams& params = texture.params;
    const char* blocks = isCompressedFormat(params.internalFormat) ? "; block-compressed" : "";
    std::snprintf(
        text.buf,
        sizeof(text.buf),
        "%ux%u; %u ch; %s%s; %u level%s; %.1f MB",
        params.width,
        params.height,
        channelsOf(params.internalFormat),
        Reflect::enumName(texture.usage()),
        blocks,
        params.mipLevels,
        params.mipLevels == 1 ? "" : "s",
        static_cast<double>(texture.pixelData.size()) / MEGABYTE
    );
    return text;
}

DetailText detailOf(const SkeletonAsset& rig, const ResourceManager&) {
    DetailText text;
    if (rig.bones.empty()) {
        std::snprintf(text.buf, sizeof(text.buf), "no bones");
    } else {
        std::snprintf(
            text.buf,
            sizeof(text.buf),
            "%zu bones; root '%s'",
            rig.bones.size(),
            rig.bones.front().name.c_str()
        );
    }
    return text;
}

DetailText detailOf(const AnimationClipAsset& clip, const ResourceManager& resources) {
    size_t channels = 0;
    for (const ClipBone& bone : clip.bones) {
        channels += (bone.position.count != 0) + (bone.rotation.count != 0) + (bone.scale.count != 0);
    }
    char markers[32] = {};
    if (!clip.markers.empty()) std::snprintf(markers, sizeof(markers), "; %zu markers", clip.markers.size());
    // SkeletalAnimationSystem::resolveClip does not play a clip whose skeleton is missing, and nothing else here would show that.
    const bool rigged = static_cast<bool>(resources.findByName<SkeletonAsset>(clip.skeleton));
    const char* absent = rigged ? "" : " is not in this project";
    const char* rig    = clip.skeleton.c_str();
    const double seconds = clip.duration;
    DetailText text;
    std::snprintf(
        text.buf,
        sizeof(text.buf),
        "%.2fs; %zu channels; rig '%s'%s%s",
        seconds,
        channels,
        rig,
        absent,
        markers
    );
    return text;
}

DetailText detailOf(const FontAsset& font, const ResourceManager&) {
    const double   pixels = font.pixelHeight;
    const uint32_t atlas  = font.atlasSize;
    DetailText text;
    std::snprintf(
        text.buf,
        sizeof(text.buf),
        "baked at %.0f px; %ux%u atlas; %zu kerning pairs",
        pixels,
        atlas,
        atlas,
        font.kerning.size()
    );
    return text;
}

const char* textureBadge(const TileContext& tc, StorageIndex key) {
    // The colors of a data map look like a broken picture, so its tile says what it holds.
    const TextureAsset& texture = tc.ec.frame.resources.get(TextureHandle{key});
    if (texture.usage() == TextureUsage::Color) return nullptr;
    if (texture.usage() == TextureUsage::Normal) return "Normal";
    const auto role = tc.roles.find(TextureHandle{key}.id());
    return role != tc.roles.end() ? role->second : "Data";
}

template <typename Asset>
struct KindOps {
    static void rows(const ResourceManager& resources, const RowSink& sink) {
        resources.forEachOfType<Asset>([&](Handle<Asset> h, const Asset& a) {
            if (a.isHidden()) return;  // The editor's own helper assets.
            sink(AssetRow{h.key, a.name(), a.version()});
        });
    }

    static DetailText detail(const ResourceManager& resources, StorageIndex key) {
        return detailOf(resources.get(Handle<Asset>{key}), resources);
    }

    static StorageIndex find(const ResourceManager& resources, const std::string& name) {
        return resources.findByName<Asset>(name).key;
    }
};

template <typename Asset>
constexpr BrowserKind kind(
    const char* label,
    BrowserKind::Empty empty,
    BrowserKind::Action action,
    BrowserKind::Assign assign,
    BrowserKind::BadgeFn badge = nullptr
) {
    return {
        ASSET_TYPE<Asset>,
        label,
        empty,
        action,
        assign,
        &KindOps<Asset>::rows,
        &KindOps<Asset>::detail,
        &KindOps<Asset>::find,
        badge
    };
}

} // namespace

const BrowserKind BROWSER_KINDS[] = {
    kind<MaterialAsset>(
        "Materials",
        {"No materials yet", "New makes a blank one; From Folder builds one from a folder of maps."},
        {"New", "Create a blank material and open it in a window of its own", Verb::NewMaterial},
        {"Assign to selected entity", "(select a mesh entity to assign)"}
    ),
    kind<TextureAsset>(
        "Textures",
        {"No textures yet", "Import brings in an image of the project, or drop one on the window from elsewhere."},
        {"Import...", "Import an image as color - PNG, JPG, TGA or BMP", Verb::ImportTexture},
        {},
        &textureBadge
    ),
    kind<MeshAsset>(
        "Meshes",
        {"No meshes yet", "Import brings in a model's meshes, or drop a model on the window from elsewhere."},
        {"Import...", "Import a model - glTF, GLB, OBJ or FBX", Verb::ImportModel},
        {"Assign to selected entity", "(select a mesh entity to assign)"}
    ),
    kind<SkeletonAsset>(
        "Skeletons",
        {"No skeletons yet", "A rigged model brings its skeleton: Import one."},
        {"Import...", "Import a rigged model - glTF, GLB or FBX", Verb::ImportModel},
        {"Assign to selected Animator", "(select an entity with an Animator)"}
    ),
    kind<AnimationClipAsset>(
        "Clips",
        {"No clips yet", "An animated model brings its clips: Import one."},
        {"Import...", "Import an animated model - glTF, GLB or FBX", Verb::ImportModel},
        {"Assign to selected Animator", "(select an entity with an Animator)"}
    ),
    kind<AudioClipAsset>(
        "Sounds",
        {"No sounds yet", "Import brings in a WAV, MP3 or FLAC file, or drop one on the window from elsewhere."},
        {"Import...", "Import a sound - WAV, MP3 or FLAC", Verb::ImportSound},
        {"Assign to selected Audio Source", "(select an entity with an Audio Source)"}
    ),
    kind<TerrainAsset>(
        "Terrains",
        {"No terrains yet", "New makes a flat one to sculpt, paint and plant."},
        {"New", "Create a terrain entity on a new terrain and open the Terrain window", Verb::NewTerrain},
        {"Assign to selected entity", "(select a terrain entity to assign)"}
    ),
    kind<FontAsset>(
        "Fonts",
        {"No fonts yet", "Import brings in a TrueType font; Project Settings lists those the game's text draws in."},
        {"Import...", "Import a font - TTF or OTF", Verb::ImportFont},
        {}
    ),
};  ///< Textures have no Assign item, because a material has several slots and an entity cannot tell which is meant.

const BrowserKind* kindOf(AssetType type) {
    for (const BrowserKind& k : BROWSER_KINDS) {
        if (k.type == type) return &k;
    }
    return nullptr;
}

} // namespace Vkm::Engine
