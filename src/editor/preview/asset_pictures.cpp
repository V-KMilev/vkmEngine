#include "preview/asset_pictures.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <utility>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <nlohmann/json.hpp>

#include "base/math/axes.h"
#include "cook/cook.h"
#include "core/frame/pose_buffer.h"
#include "core/frame/terrain_frame.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/hierarchy_operations.h"
#include "base/fnv1a.h"
#include "ecs/scene.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/scene/prefab.h"
#include "io/scene/scene_names.h"
#include "preview/kept_pictures.h"
#include "preview/preview_assets.h"
#include "preview/preview_cache.h"
#include "preview/preview_framing.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "session/asset/editor_cook.h"
#include "system/animation/pose/clip_pose.h"
#include "system/animation/pose/scene_pose.h"
#include "system/terrain/terrain_chunks.h"
#include "system/terrain/terrain_window.h"

namespace Vkm::Engine {

namespace {

constexpr float BONE_WAIST = 0.2f;  ///< The bone's widest point, as a share of its length from the parent's joint.
constexpr float BONE_GIRTH = 0.1f;  ///< Its largest half-width, as a share of its length.

constexpr int   SOUND_BARS  = 28;
constexpr float SOUND_FLOOR = -48.0f;  ///< The level of an empty bar, in decibels below full scale.
constexpr float SOUND_FILL  = 0.62f;   ///< The share of its slot that a bar fills.
constexpr float SOUND_REACH = 0.30f;   ///< How far a full bar reaches above and below the middle line, as a share of the picture's height.
constexpr float SOUND_RISE  = 0.08f;   ///< How far that line is above the middle of the picture, as a share of its height.

const glm::vec3 SOUND_BACK = displayRGB(PREVIEW_SHADE) * 255.0f;  ///< The channels go from 0 to 255.
const glm::vec3 SOUND_BAR(232.0f, 135.0f, 92.0f);                 ///< The accent color.

void addFace(MeshAsset& mesh, glm::vec3 a, glm::vec3 b, glm::vec3 c, const glm::vec3& inside) {
    glm::vec3 normal = glm::cross(b - a, c - a);
    if (glm::dot(normal, (a + b + c) / 3.0f - inside) < 0.0f) {
        std::swap(b, c);
        normal = -normal;
    }
    normal = glm::normalize(normal);
    const glm::vec4 tangent(glm::normalize(b - a), 1.0f);
    for (const glm::vec3& corner : {a, b, c}) {
        mesh.indices.push_back(static_cast<uint32_t>(mesh.vertices.size()));
        mesh.vertices.push_back(Vertex{corner, normal, glm::vec2(0.0f), tangent});
    }
}

std::vector<glm::mat4> paletteOf(const PoseBuffer& poses, const PoseSlice& posed) {
    const auto from = poses.palette().begin() + posed.first;
    return std::vector<glm::mat4>(from, from + posed.count);
}

} // namespace

MaterialHandle ownMaterial(ResourceManager& resources, const std::string& name) {
    const MaterialHandle loaded = resources.findByName<MaterialAsset>(name);
    if (loaded || !servingRow(AssetFolder::project(), AssetType::Material, name, {})) return loaded;
    return loadAsset<MaterialAsset>(name, resources);
}

std::vector<PreviewDraw> posedFigure(
    const ResourceManager& resources,
    const SkeletonAsset& rig,
    const PoseSample& sample,
    PoseBuffer& pose
) {
    pose.clear();
    const uint32_t slice = pose.addSlice(static_cast<uint32_t>(rig.bones.size()));
    composePose(rig, sample, pose.writeTo(slice));
    const std::vector<glm::mat4> bones = paletteOf(pose, pose.slices()[slice]);

    std::vector<PreviewDraw> draws;
    resources.forEachOfType<MeshAsset>([&](MeshHandle mesh, const MeshAsset& asset) {
        if (asset.isHidden() || asset.skin.empty() || asset.skeleton != rig.name()) return;
        draws.push_back({mesh, {}, glm::mat4(1.0f), bones});
    });
    return draws;
}

PreviewDraw boneFigure(ResourceManager& resources, const SkeletonAsset& rig, PoseBuffer& pose) {
    pose.clear();
    const uint32_t slice = pose.addSlice(static_cast<uint32_t>(rig.bones.size()));
    composePose(rig, PoseSample{}, pose.writeTo(slice));
    const PoseSlice& posed = pose.slices()[slice];
    const auto joint = [&](size_t bone) { return glm::vec3(pose.global()[posed.first + bone][3]); };

    MeshAsset figure;
    for (size_t bone = 0; bone < rig.bones.size(); ++bone) {
        const int32_t parent = rig.bones[bone].parent;
        if (parent < 0) continue;
        const glm::vec3 head   = joint(static_cast<size_t>(parent));
        const glm::vec3 tail   = joint(bone);
        const float     length = glm::length(tail - head);
        if (length <= 0.0f) continue;

        const glm::vec3 along = (tail - head) / length;
        const glm::vec3 side = glm::normalize(glm::cross(along, Math::stableUp(along))) * (length * BONE_GIRTH);
        const glm::vec3 up = glm::normalize(glm::cross(side, along)) * (length * BONE_GIRTH);
        const glm::vec3 waist = head + along * (length * BONE_WAIST);
        const std::array<glm::vec3, 4> ring = {waist + side, waist + up, waist - side, waist - up};
        const glm::vec3 inside = waist;
        for (size_t k = 0; k < ring.size(); ++k) {
            const glm::vec3& a = ring[k];
            const glm::vec3& b = ring[(k + 1) % ring.size()];
            addFace(figure, head, a, b, inside);
            addFace(figure, tail, b, a, inside);
        }
    }
    if (figure.vertices.empty()) return {};
    figure.computeAndSetBounds();
    return {
        resources.addPrivate(std::move(figure), "preview:bones:" + rig.name()),
        bonePreviewMaterial(resources)
    };
}

std::vector<PreviewDraw> terrainGround(ResourceManager& resources, TerrainHandle handle) {
    const TerrainAsset& terrain = resources.get(handle);
    const std::string base = "preview:terrain:" + terrain.name() + ":";

    const TextureHandle weights = resources.addPrivate(
        TerrainChunks::weightMap(terrain.resolution, terrain.weights),
        base + "weights"
    );
    const MaterialHandle ground = resources.addPrivate(
        TerrainChunks::material(terrain, weights),
        base + "material"
    );

    const uint32_t per = TerrainChunks::perSide(terrain.resolution);
    const auto last = static_cast<int>(terrain.resolution) - 1;
    const TerrainWindow whole = TerrainWindow::of(terrain, {0, 0, last, last});
    std::vector<PreviewDraw> draws;
    draws.reserve(static_cast<size_t>(per) * per);
    for (uint32_t c = 0; c < per * per; ++c) {
        MeshAsset chunk = TerrainChunks::build(whole, c % per, c / per, TerrainChunks::LEVELS - 1);
        const MeshHandle mesh = resources.addPrivate(std::move(chunk), base + std::to_string(c));
        draws.push_back({mesh, ground});
    }
    return draws;
}

std::vector<uint8_t> soundPicture(const AudioClipAsset& clip, uint32_t side) {
    // The level of a bar: the root mean square of its stretch of time over all channels.
    std::array<float, SOUND_BARS> level{};
    const size_t frames   = clip.frameCount();
    const size_t channels = clip.channels();
    if (frames > 0 && channels > 0) {
        const std::vector<int16_t>& samples = clip.samples();
        for (size_t bar = 0; bar < level.size(); ++bar) {
            const size_t from = frames * bar / level.size();
            const size_t to   = std::max(from + 1, frames * (bar + 1) / level.size());
            double sum = 0.0;
            for (size_t i = from * channels; i < to * channels; ++i) {
                const double s = samples[i] / 32768.0;
                sum += s * s;
            }
            const double rms = std::sqrt(sum / static_cast<double>((to - from) * channels));
            const float  db  = rms > 0.0 ? 20.0f * static_cast<float>(std::log10(rms)) : SOUND_FLOOR;
            level[bar] = std::clamp(1.0f - db / SOUND_FLOOR, 0.0f, 1.0f);
        }
    }

    // Each pixel gets the share of it that its bar covers, so that the edges are smooth.
    std::vector<uint8_t> pixels(static_cast<size_t>(side) * side * 4);
    const float slot   = static_cast<float>(side) / SOUND_BARS;
    const float half   = slot * SOUND_FILL * 0.5f;
    const float middle = static_cast<float>(side) * (0.5f + SOUND_RISE);
    for (uint32_t x = 0; x < side; ++x) {
        const auto  bar    = std::min(static_cast<size_t>(static_cast<float>(x) / slot), level.size() - 1);
        const float within = static_cast<float>(x) + 0.5f - slot * static_cast<float>(bar) - slot * 0.5f;
        const float across = std::clamp(half - std::abs(within) + 0.5f, 0.0f, 1.0f);
        const float reach  = std::max(1.0f, level[bar] * SOUND_REACH * static_cast<float>(side));
        for (uint32_t y = 0; y < side; ++y) {
            const float off  = std::abs(static_cast<float>(y) + 0.5f - middle);
            const float down = std::clamp(reach - off + 0.5f, 0.0f, 1.0f);
            const glm::vec3 color = glm::mix(SOUND_BACK, SOUND_BAR, across * down);
            uint8_t* texel = &pixels[(static_cast<size_t>(y) * side + x) * 4];
            texel[0] = static_cast<uint8_t>(color.x + 0.5f);
            texel[1] = static_cast<uint8_t>(color.y + 0.5f);
            texel[2] = static_cast<uint8_t>(color.z + 0.5f);
            texel[3] = 255;
        }
    }
    return pixels;
}

namespace {

// By words, because the tiles in view hash every bone of their rigs in each frame.
uint64_t hashMatrix(const glm::mat4& matrix, uint64_t seed) {
    std::array<uint64_t, sizeof(glm::mat4) / sizeof(uint64_t)> words;
    std::memcpy(words.data(), &matrix, sizeof(matrix));
    return fnv1a64Words(words.data(), words.size(), seed);
}

} // namespace

PrefabFigure prefabFigure(ResourceManager& resources, const std::string& path) {
    Scene built;
    if (!Prefab::instantiate(built, resources, path)) return {};
    PoseBuffer poses;
    poseAtRest(built, resources, poses);
    PrefabFigure figure;
    built.forEach<Mesh>([&](EntityId entity, const Mesh& mesh) {
        if (!mesh.mesh || !mesh.material || isHidden(built, entity)) return;
        // A mesh with no skin passes the bones over.
        const PoseSlice* posed = poses.sliceOf(entity);
        figure.draws.push_back({
            mesh.mesh,
            mesh.material,
            HierarchyOperations::computeWorldMatrix(built, entity),
            posed ? paletteOf(poses, *posed) : std::vector<glm::mat4>(),
            mesh.color
        });
    });
    built.forEach<Animator>([&](EntityId, const Animator& animator) {
        const SkeletonAsset* skeleton  = resources.tryGet(animator.skeleton);
        const AnimationClipAsset* clip = resources.tryGet(animator.clip);
        if (skeleton) figure.skeletons.emplace_back(animator.skeleton, skeleton->version());
        if (clip) figure.clips.emplace_back(animator.clip, clip->version());
    });
    if (figure.skeletons.empty()) return figure;
    // A character faces -Z in a scene, and the stage is seen from +Z.
    const glm::mat4 turned = glm::rotate(glm::mat4(1.0f), glm::pi<float>(), Math::WORLD_UP);
    for (PreviewDraw& draw : figure.draws) draw.model = turned * draw.model;
    return figure;
}

namespace {

bool stands(const ResourceManager& resources, const PrefabFigure& figure) {
    const auto isDrawable = [&](const PreviewDraw& draw) {
        return resources.isAlive(draw.mesh) && resources.isAlive(draw.material);
    };
    const auto isAsPosed = [&](const auto& source) {
        const auto* asset = resources.tryGet(source.first);
        return asset && asset->version() == source.second;
    };
    return figure.built && std::all_of(figure.draws.begin(), figure.draws.end(), isDrawable)
        && std::all_of(figure.skeletons.begin(), figure.skeletons.end(), isAsPosed)
        && std::all_of(figure.clips.begin(), figure.clips.end(), isAsPosed);
}

// The assets that a load of the prefab would have to cook. Its textures are left out, because a load cooks those off the frame, each for the use that it is named for.
AssetNames uncookedOf(const std::string& path) {
    nlohmann::json placed;
    placed["entities"][0]["prefab"] = path;
    AssetNames names = SceneSerializer::assetNames(placed);
    const auto isLeftToLoad = [](const std::pair<AssetType, std::string>& named) {
        return named.first == AssetType::Texture
            || servingRow(AssetFolder::project(), named.first, named.second, {}).has_value();
    };
    names.erase(std::remove_if(names.begin(), names.end(), isLeftToLoad), names.end());
    return names;
}

} // namespace

bool refreshFigure(
    PrefabFigure& figure,
    EditorCook& cook,
    ResourceManager& resources,
    const std::string& path
) {
    if (stands(resources, figure)) return false;
    if (figure.cook && !figure.cook->expired()) return false;
    // Asked once, so what does not cook is left out of the figure.
    AssetNames uncooked = figure.cook ? AssetNames{} : uncookedOf(path);
    if (uncooked.empty()) {
        figure       = prefabFigure(resources, path);
        figure.built = true;
        return true;
    }
    const auto held = std::make_shared<char>();
    figure.cook = held;
    cook.post("cooking what " + path + " names", [held, names = std::move(uncooked)]() -> EditorCook::Completion {
        for (const auto& [type, name] : names) Cook::cookAsset(AssetFolder::project(), type, name, {});
        return {};
    });
    return true;
}

GpuTextureId prefabPicture(
    PreviewCache& previews,
    ResourceManager& resources,
    const std::string& path,
    const PrefabFigure& figure
) {
    // It may draw an asset that is gone.
    if (!stands(resources, figure)) return previews.latest(PreviewCache::prefabKey(path));
    uint64_t stamp = fnv1a64(path);
    for (const PreviewDraw& draw : figure.draws) {
        const MeshAsset* mesh = resources.tryGet(draw.mesh);
        const uint64_t parts[] = {
            mesh ? mesh->uid() : 0,
            mesh ? mesh->version() : 0,
            PreviewCache::materialStamp(resources, draw.material)
        };
        stamp = fnv1a64Bytes(parts, sizeof(parts), stamp);
        stamp = fnv1a64Bytes(&draw.color, sizeof(draw.color), stamp);
        stamp = hashMatrix(draw.model, stamp);
        for (const glm::mat4& bone : draw.bones) stamp = hashMatrix(bone, stamp);
    }
    // Never kept on disk: no library key would tell that the prefab's file changed.
    return previews.thumbnail(resources, PreviewCache::prefabKey(path), stamp, [&] { return figure.draws; }, {});
}

namespace {

constexpr float CLIP_MOMENT = 1.0f / 3.0f;  ///< The moment that a clip's picture shows, as a share of its length.

thread_local PoseBuffer t_pose;

GpuTextureId pictureOfMaterial(PreviewCache& previews, ResourceManager& resources, StorageIndex key) {
    const MaterialHandle material{key};
    const uint64_t picture = PreviewCache::thumbnailKey(AssetType::Material, material.id());
    const uint64_t stamp   = PreviewCache::materialStamp(resources, material);
    const auto sphere = [&]() -> std::vector<PreviewDraw> {
        return {{previewMesh(resources, PreviewShape::Sphere), material}};
    };
    return previews.thumbnail(
        resources,
        picture,
        stamp,
        sphere,
        {{AssetType::Material, &resources.get(material)}},
        SPHERE_FRAMED
    );
}

// The material that a mesh's picture shows: the mesh's own, or the clay where there is none. Null while its own is still to come (PreviewCache::Figure).
MaterialHandle materialToShow(ResourceManager& resources, const std::string& name, bool toDraw) {
    const bool loaded = bool(resources.findByName<MaterialAsset>(name));
    if (!loaded && !toDraw && KeptPictures::keyInLibrary(AssetType::Material, name) != 0) return {};
    const MaterialHandle own = ownMaterial(resources, name);
    if (!own) return neutralPreviewMaterial(resources);
    return PreviewCache::mapsRead(resources, resources.get(own)) ? own : MaterialHandle{};
}

std::vector<PreviewDraw> clipFigure(
    ResourceManager& resources,
    const SkeletonAsset& rig,
    const PoseSample& sample,
    bool toDraw
) {
    std::vector<PreviewDraw> draws = posedFigure(resources, rig, sample, t_pose);
    for (PreviewDraw& draw : draws) {
        draw.material = materialToShow(resources, resources.get(draw.mesh).material, toDraw);
    }
    return draws;
}

GpuTextureId pictureOfMesh(
    PreviewCache& previews,
    ResourceManager& resources,
    StorageIndex key,
    uint64_t version
) {
    const MeshHandle mesh{key};
    const MeshAsset& asset   = resources.get(mesh);
    const uint64_t   picture = PreviewCache::thumbnailKey(AssetType::Mesh, mesh.id());
    // A material that is not loaded is told by its key in the library. The clay never changes, so it is not in the stamp.
    const MaterialHandle own = resources.findByName<MaterialAsset>(asset.material);
    const uint64_t parts[] = {
        version,
        own ? PreviewCache::materialStamp(resources, own) : KeptPictures::keyInLibrary(AssetType::Material, asset.material)
    };
    const uint64_t stamp = fnv1a64Bytes(parts, sizeof(parts));
    const auto figure = [&]() -> std::vector<PreviewDraw> {
        return {{mesh, materialToShow(resources, asset.material, previews.isToBeDrawn(picture))}};
    };
    return previews.thumbnail(resources, picture, stamp, figure, {{AssetType::Mesh, &asset}});
}

GpuTextureId pictureOfTexture(
    PreviewCache& previews,
    ResourceManager& resources,
    StorageIndex key,
    uint64_t version
) {
    const TextureHandle texture{key};
    const uint64_t picture = PreviewCache::thumbnailKey(AssetType::Texture, texture.id());
    return previews.texturePicture(resources, picture, version, texture);
}

GpuTextureId pictureOfSkeleton(
    PreviewCache& previews,
    ResourceManager& resources,
    StorageIndex key,
    uint64_t version
) {
    const uint64_t picture = PreviewCache::thumbnailKey(AssetType::Skeleton, SkeletonHandle{key}.id());
    const SkeletonAsset& rig = resources.get(SkeletonHandle{key});
    const auto bones = [&]() -> std::vector<PreviewDraw> {
        const PreviewDraw figure = boneFigure(resources, rig, t_pose);
        if (!figure.mesh) return {};
        return {figure};
    };
    return previews.thumbnail(resources, picture, version, bones, {{AssetType::Skeleton, &rig}});
}

GpuTextureId pictureOfClip(
    PreviewCache& previews,
    ResourceManager& resources,
    StorageIndex key,
    uint64_t version
) {
    const AnimationClipAsset& clip = resources.get(AnimationClipHandle{key});
    const SkeletonAsset* rig = resources.tryGet(resources.findByName<SkeletonAsset>(clip.skeleton));
    if (!rig) return 0;
    // A change to any mesh, material or texture can change the picture.
    const uint64_t parts[] = {
        version,
        rig->version(),
        resources.revision<MeshAsset, MaterialAsset, TextureAsset>()
    };
    const uint64_t picture = PreviewCache::thumbnailKey(
        AssetType::AnimationClip,
        AnimationClipHandle{key}.id()
    );
    const uint64_t stamp = fnv1a64Bytes(parts, sizeof(parts));
    const auto posed = [&]() -> std::vector<PreviewDraw> {
        if (!clipFitsRig(clip, *rig)) return {};
        const PoseSample moment{&clip, clip.duration * CLIP_MOMENT};
        return clipFigure(resources, *rig, moment, previews.isToBeDrawn(picture));
    };
    return previews.thumbnail(
        resources,
        picture,
        stamp,
        posed,
        {{AssetType::AnimationClip, &clip}, {AssetType::Skeleton, rig}}
    );
}

GpuTextureId pictureOfSound(
    PreviewCache& previews,
    const ResourceManager& resources,
    StorageIndex key,
    uint64_t version
) {
    const uint64_t picture = PreviewCache::thumbnailKey(AssetType::AudioClip, AudioClipHandle{key}.id());
    const AudioClipAsset& clip = resources.get(AudioClipHandle{key});
    const auto loudness = [&clip] { return soundPicture(clip, PreviewCache::THUMB_SIZE); };
    return previews.picture(resources, picture, version, {AssetType::AudioClip, &clip}, loudness);
}

GpuTextureId pictureOfTerrain(
    PreviewCache& previews,
    ResourceManager& resources,
    StorageIndex key,
    uint64_t version
) {
    const TerrainHandle terrain{key};
    const uint64_t picture = PreviewCache::thumbnailKey(AssetType::Terrain, terrain.id());
    // A brush changes the terrain in every frame of a stroke, and a picture is made from all of its ground.
    if (!previews.settled() && previews.latest(picture)) return previews.latest(picture);

    uint64_t stamp = version;
    for (const MaterialHandle layer : resources.get(terrain).layers) {
        const uint64_t look = PreviewCache::materialStamp(resources, layer);
        stamp = fnv1a64Bytes(&look, sizeof(look), stamp);
    }
    // Never kept on disk: the brushes change a terrain in memory (KeptPictures::keyInMemory).
    const auto ground = [&] { return terrainGround(resources, terrain); };
    return previews.thumbnail(resources, picture, stamp, ground, {});
}

} // namespace

GpuTextureId assetPicture(
    PreviewCache& previews,
    ResourceManager& resources,
    AssetType type,
    StorageIndex key,
    uint64_t version
) {
    previews.evictOther(type, key);
    switch (type) {
        case AssetType::Material:      return pictureOfMaterial(previews, resources, key);
        case AssetType::Mesh:          return pictureOfMesh(previews, resources, key, version);
        case AssetType::Texture:       return pictureOfTexture(previews, resources, key, version);
        case AssetType::Skeleton:      return pictureOfSkeleton(previews, resources, key, version);
        case AssetType::AnimationClip: return pictureOfClip(previews, resources, key, version);
        case AssetType::AudioClip:     return pictureOfSound(previews, resources, key, version);
        case AssetType::Terrain:       return pictureOfTerrain(previews, resources, key, version);
        case AssetType::Font:
        case AssetType::Count:         break;
    }
    return 0;
}

bool picturePlays(AssetType type) {
    return type == AssetType::AnimationClip;
}

GpuTextureId playingPicture(
    PreviewCache& previews,
    ResourceManager& resources,
    AssetType type,
    StorageIndex key,
    float seconds
) {
    if (!picturePlays(type)) return 0;
    const AnimationClipAsset& clip = resources.get(AnimationClipHandle{key});
    const SkeletonAsset* rig = resources.tryGet(resources.findByName<SkeletonAsset>(clip.skeleton));
    if (!rig || !clipFitsRig(clip, *rig) || clip.duration <= 0.0f) return 0;

    PreviewRequest req;
    const PoseSample now{&clip, std::fmod(seconds, clip.duration)};
    req.draws = clipFigure(resources, *rig, now, true);
    return previews.playing(resources, std::move(req));
}

} // namespace Vkm::Engine
