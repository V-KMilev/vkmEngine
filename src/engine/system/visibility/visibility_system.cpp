#define VKM_LOG_CATEGORY "VISIBILITY"

#include "system/visibility/visibility_system.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <string>
#include <type_traits>
#include <utility>

#include <glm/gtc/constants.hpp>

#include "vkm_log/logger.h"

#include "core/clock.h"
#include "base/fnv1a.h"
#include "base/profiler.h"
#include "vkm_platform/threading/thread_pool.h"

#include "io/asset/asset_loader.h"
#include "resource/resource_manager.h"
#include "ecs/scene.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/follow_camera.h"
#include "ecs/component/render/mesh.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/component/landscape/water.h"

#include "core/frame_work.h"
#include "core/player_settings.h"
#include "core/host_chrome.h"
#include "core/frame/hidden_set.h"
#include "base/math/aabb.h"
#include "core/frame/water/water_data.h"
#include "core/frame/weather/weather_data.h"
#include "core/frame/pose_buffer.h"
#include "io/project/render_settings.h"
#include "core/frame/terrain_frame.h"
#include "system/visibility/culling.h"
#include "core/frame/host_view.h"
#include "core/frame/arrival/render_readiness.h"
#include "core/frame/arrival/scene_change.h"

namespace Vkm::Engine {

namespace {

constexpr float PLANT_REACH_STEP       = 2.0f;  ///< How far a plant group's distance changes before its levels are picked again, in meters.
constexpr float PLANT_HANDOVER_SECONDS = 0.5f;  ///< How long a plant group's new levels take to fade in over the old, in seconds.

template <typename Part>
uint64_t objectKey(EntityId entity, const Part& part) {
    const uint64_t named = fnv1a64Bytes(&entity, sizeof(entity));
    return fnv1a64Bytes(&part, sizeof(part), named);
}

// The bind-pose box under-sizes a posed character. Exact for a rigid bind transform, else conservative, as maxBoneScale is at least 1.
Math::AABB poseLocalBounds(const MeshAsset& mesh, const PoseSlice* slice) {
    if (!slice || slice->count == 0) return mesh.bounds;
    const glm::vec3 pad(mesh.skinRadius * slice->maxBoneScale);
    return {slice->origins.min - pad, slice->origins.max + pad};
}

// The swell moves water across and up.
Math::AABB roomToSwell(const Math::AABB& box, const glm::vec2& swell) {
    const glm::vec3 reach(swell.x, swell.y, swell.x);
    return {box.min - reach, box.max + reach};
}

float farthestOf(const Math::AABB& box, const glm::vec3& eye) {
    return glm::length(glm::max(glm::abs(eye - box.min), glm::abs(eye - box.max)));
}

VisibilityContext cullContext(const CameraData& eye, float viewportHeight) {
    const float projScaleY  = eye.projection[1][1];
    const float denom       = projScaleY * viewportHeight;
    const float minPixelsSq = Culling::MIN_PIXELS * Culling::MIN_PIXELS;
    // A narrower view magnifies, so a level holds further out. Orthographic keeps the reference.
    const bool perspective = eye.projection[3][3] == 0.0f;
    const bool magnifies   = perspective && projScaleY > 0.0f;

    VisibilityContext context;
    context.frustum               = Math::extractFrustum(eye.viewProjection);
    context.cameraPosition        = eye.position;
    context.view                  = eye.view;
    context.screenSizeThresholdSq = denom > 0.0f ? minPixelsSq / (denom * denom) : 0.0f;
    context.lodDistanceScale      = magnifies ? MeshAsset::REFERENCE_P11 / projScaleY : 1.0f;
    context.perspective           = perspective;
    return context;
}

thread_local std::vector<ObjectLevel> t_levels;  ///< One object's.

// Without those that are still read, and those that are never drawn.
const std::vector<ObjectLevel>& levelsOf(
    const MeshAsset& mesh,
    const glm::mat4& model,
    const ResourceManager& resources
) {
    t_levels.clear();
    if (mesh.levels.empty()) return t_levels;
    const float scale = Culling::largestScale(model);
    for (const MeshHandle& handle : mesh.levels) {
        const MeshAsset* level = resources.tryGet(handle);
        if (level && std::isfinite(level->drawnFrom)) t_levels.push_back({handle, level->drawnFrom * scale});
    }
    return t_levels;
}

struct LevelPick {
    MeshHandle mesh;  ///< ObjectDraw::mesh.
    ObjectFade fade;  ///< Across a hand-over, the next level and how far it has faded in.
};

// Distance is to the bounds center, not the origin, so an object whose pivot sits far from its body does not pop.
LevelPick pickLevel(
    const MeshHandle& full,
    const std::vector<ObjectLevel>& levels,
    const Math::AABB& world,
    const VisibilityContext& context
) {
    if (levels.empty()) return {full, {}};

    const float distance = glm::distance(world.center(), context.cameraPosition) * context.lodDistanceScale;
    MeshHandle  drawn    = full;
    for (const ObjectLevel& level : levels) {
        if (distance <= level.from) break;
        const float band = level.from * Culling::FADE_BAND;
        if (distance < level.from + band) {
            const float share = (distance - level.from) / band;
            return {drawn, {level.mesh, share, share}};
        }
        drawn = level.mesh;
    }
    // Past the last level's start it keeps drawing, to the camera's far plane.
    return {drawn, {}};
}

template <typename At>
bool setLevels(std::vector<ObjectLevel>& levels, size_t count, const At& at) {
    bool same = levels.size() == count;
    for (size_t l = 0; same && l < count; ++l) same = levels[l] == at(l);
    if (same) return false;
    levels.resize(count);
    for (size_t l = 0; l < count; ++l) levels[l] = at(l);
    return true;
}

// Past its finest, as TerrainChunks::levelAt picks them.
bool setLevels(std::vector<ObjectLevel>& levels, const TerrainChunk& chunk) {
    return setLevels(levels, TerrainChunks::LEVELS - 1, [&](size_t l) {
        const auto level = static_cast<uint32_t>(l + 1);
        return ObjectLevel{chunk.levels[level], TerrainChunks::levelFrom(level, chunk.width)};
    });
}

// Past its mesh, as TerrainPlantDraw::meshAt picks them.
bool setLevels(std::vector<ObjectLevel>& levels, const TerrainPlantDraw& plant) {
    size_t count = 0;
    while (count < PLANT_LEVELS && plant.levels[count]) ++count;
    return setLevels(levels, count, [&](size_t l) { return ObjectLevel{plant.levels[l], plant.levelFrom[l]}; });
}

// @p over is what seenSize or seenNearness gives.
ObjectFade eyeFade(const ObjectFade& level, float over) {
    if (over < 1.0f) return {};
    if (over >= Culling::WHOLE) return level;
    const float shown = (over - 1.0f) / Culling::FADE_BAND;
    return {level.next, 1.0f - (1.0f - level.amount) * shown, level.taken * shown};
}

float seenSize(const Math::Frustum& frustum, const Math::AABB& bounds, const VisibilityContext& context) {
    if (!Math::frustumIntersectsAABB(frustum, bounds)) return 0.0f;
    return Culling::sizeOverCull(bounds, context);
}

// Falls with the distance as sizeOverCull does, so a plant fades out as a mesh does.
float seenNearness(const Math::AABB& bounds, float maxDistance, const VisibilityContext& context) {
    if (!Math::frustumIntersectsAABB(context.frustum, bounds)) return 0.0f;
    return maxDistance / glm::distance(bounds.center(), context.cameraPosition);
}

// A world of terrain alone has no Mesh storage.
const SparseSet<Mesh>& meshesOf(const Scene& scene) {
    static const SparseSet<Mesh> s_noMeshes;
    const SparseSet<Mesh>* meshes = scene.storage<Mesh>();
    return meshes ? *meshes : s_noMeshes;
}

void listWaters(std::vector<IcedWater>& out, const SparseSet<Water>* waters, float ice) {
    out.clear();
    if (!waters) return;
    out.reserve(waters->size());
    for (uint32_t w = 0; w < waters->size(); ++w) out.push_back(IcedWater::of(waters->dataAt(w), ice));
}

} // namespace

struct VisibilitySystem::Cull {
    const FrameContext&              frame;
    const SparseSet<Mesh>&           meshes;
    const SparseSet<Transform>&      transforms;
    const SparseSet<WorldTransform>* worldTransforms = nullptr;  ///< Null when no entity ever had one.
    const SparseSet<Water>*          waters          = nullptr;  ///< Null when no entity ever had one.
    const std::vector<IcedWater>*    iced            = nullptr;  ///< RenderObjects::waters: each of `waters` as it lies now.

    VisibilityContext context{};
    Math::Frustum     viewmodelFrustum{};  ///< The viewmodel's own projection, as a held weapon sits nearer than the world's near plane.
    glm::vec2         swell{0.0f};         ///< How far waves move water, across and up. A water surface's box grows by its share of it.
    EntityId          figure{};            ///< The character that the eye is too near to (FollowCamera::tooNear), whose meshes it does not see; none otherwise.

    ObjectSources     sources{};
    ObjectMemberships memberships{};

    bool     comparable = false;  ///< Last frame's columns compare index by index: the scene and asset epochs hold.
    bool     cacheValid = false;  ///< Fixed meshes' caches hold: every source as it was, and no host authoring, as an author moves fixed meshes.
    bool     recheck    = false;  ///< A storage a cached mesh reads changed, so each checks its entity again.
    bool     fixedGone  = false;  ///< A fixed object of last frame's is gone, past the end of this frame's objects.
    uint32_t lastCount  = 0;      ///< The meshes that last frame's columns cover. 0 when they do not compare, or the meshes begin at another index.
    uint32_t checkPhase = 0;      ///< Which residue mod FIXED_CHECK_STRIDE is checked.
    uint32_t meshFirst  = 0;      ///< The index the meshes begin at: past the plants' slots and the chunks, and, while the columns compare, past the most they took, so a terrain shrinking moves no mesh.

    const TerrainFrame* terrains() const { return frame.terrain; }

    uint32_t meshCount() const { return static_cast<uint32_t>(meshes.size()); }
    uint32_t chunkCount() const { return terrains() ? static_cast<uint32_t>(terrains()->chunks.size()) : 0u; }
    uint32_t plantCount() const { return terrains() ? static_cast<uint32_t>(terrains()->plants.size()) : 0u; }
    uint32_t total() const { return meshFirst + meshCount(); }

    size_t reserveCount() const { return total() + (terrains() ? terrains()->plants.capacity() - plantCount() : 0u); }

    // The plants' slots first, which a mesh coming or going does not move, then the chunks, then the meshes.
    uint32_t chunkFirst() const { return plantCount(); }
    uint32_t terrainEnd() const { return plantCount() + chunkCount(); }

    bool hides(uint32_t slot) const {
        return frame.hidden && !frame.hidden->empty() && frame.hidden->contains(frame.scene.liveAt(slot));
    }
};

struct VisibilitySystem::ObjectColumns {
    glm::mat4  model{1.0f};
    Math::AABB bounds;
    ObjectDraw draw;
    uint32_t   skinFirst  = 0;
    EntityId   entity{};
    MeshHandle base;                        ///< The mesh it was given, whatever level it draws (RenderObjects::bases).
    uint64_t   key        = 0;              ///< Names it whatever its index (objectKey).
    Listing    listing    = Listing::None;
    MeshFacts  facts;
    bool       posedWater = false;          ///< Water drawn as its material (Warning::WaterAsMaterial).
};

VisibilitySystem::VisibilitySystem() {
    m_lane.add({*this, &VisibilitySystem::nextColumnPage, &VisibilitySystem::makeColumnPages}, 0, "VisibilitySystem/Columns");
}

void VisibilitySystem::update(FrameContext& ctx) {
    PROFILE_SCOPE("VisibilitySystem");
    // Emptied first, so a frame that ends early publishes no lists and says allChanged.
    RenderObjects& objects = m_result.objects;
    objects.visible.clear();
    objects.scene.clear();
    objects.swaying.clear();
    objects.viewmodels.clear();
    objects.viewmodelCasters.clear();
    objects.changed.clear();
    objects.remade.clear();
    objects.fixedCasterCount = 0;
    objects.casterCount      = 0;
    objects.allChanged       = true;
    m_result.hasCamera       = false;
    m_result.cameraEntity    = {};

    // A frame that reads no world keeps the columns the last read frame wrote, for the next to compare with.
    const uint64_t last = std::exchange(m_world, ctx.scene.epoch());
    if (!isRead(ctx, last)) {
        reserveColumns(ctx);
        ctx.visibility = &m_result;
        return;
    }

    // Cameras in auto-aspect mode (aspect <= 0) track the viewport.
    const HostChrome::ViewportRect viewport = ctx.chrome.viewportIn(ctx.window.get());
    const float width  = static_cast<float>(viewport.width);
    const float height = static_cast<float>(viewport.height);
    if (!resolveCamera(ctx, height > 0.0f ? width / height : 16.0f / 9.0f)) {
        // Logged once per gap, not before the world first runs, as a behavior's onStart may make the camera, and not while it is on its way in.
        const bool notRunYet = (ctx.clock.tick() == 0 && ctx.clock.isSimulationStill())
            || ctx.sceneChange.covered();
        if (!ctx.hostView && !m_noCameraLogged && !notRunYet) {
            LOG_WARNING("No active camera found for visibility");
            m_noCameraLogged = true;
        }
        publishNone(ctx);
        return;
    }
    m_noCameraLogged = false;
    if (!ctx.scene.storage<Transform>()) {
        publishNone(ctx);
        return;
    }

    const Cull cull = readFrame(ctx, height);
    sizeRecords(cull);
    {
        PROFILE_SCOPE("Visibility/Cull");
        Platform::parallelFor(cull.meshCount(), [&](size_t i) { cullMesh(cull, static_cast<uint32_t>(i)); });
    }
    listChunks(cull);
    listPlants(cull);
    const bool warned = gatherLists(cull.total());
    closeFrame(cull, warned);
    ctx.visibility = &m_result;
}

bool VisibilitySystem::isRead(const FrameContext& ctx, uint64_t last) {
    if (!ctx.sceneChange.covered()) return true;
    return ctx.readiness.readsWorld && ctx.scene.epoch() == last && !ctx.sceneChange.replacing();
}

void VisibilitySystem::publishCamera(
    const Camera& camera,
    const CameraView& seen,
    float viewportAspect,
    std::optional<float> playerFov,
    EntityId entity
) {
    CameraData& data = m_result.camera;
    data                         = CameraData::from(seen.view, seen.projection, seen.position);
    data.viewmodelViewProjection = Camera::computeViewmodelProjection(camera, viewportAspect, playerFov) * data.view;

    m_result.cameraEntity = entity;
    m_result.hasCamera    = true;
}

bool VisibilitySystem::resolveCamera(const FrameContext& ctx, float viewportAspect) {
    const Scene& scene   = ctx.scene;
    const HostView* host = ctx.hostView;
    // The host's own view is not the player's.
    if (host && !host->through) {
        const CameraView seen = viewThrough(host->camera, host->position, host->rotation, viewportAspect, std::nullopt);
        publishCamera(host->camera, seen, viewportAspect, std::nullopt, {});
        return true;
    }

    // No fallback without an active camera: the frame draws nothing rather than inheriting a host's last view.
    const EntityId entity = host ? host->through : ctx.camera.of(scene);
    const std::optional<float> playerFov = ctx.player.settings().fieldOfView;
    const std::optional<CameraView> seen = viewThrough(scene, entity, viewportAspect, playerFov);
    if (!seen) return false;
    publishCamera(scene.get<Camera>(entity), *seen, viewportAspect, playerFov, entity);
    return true;
}

void VisibilitySystem::publishNone(FrameContext& ctx) {
    // The columns stay: only the lists name them.
    m_sources.reset();
    ctx.visibility = &m_result;
}

VisibilitySystem::Cull VisibilitySystem::readFrame(FrameContext& ctx, float viewportHeight) {
    Scene& scene = ctx.scene;
    Cull cull{ctx, meshesOf(scene), *scene.storage<Transform>()};
    cull.worldTransforms = scene.storage<WorldTransform>();
    cull.waters          = scene.storage<Water>();

    const WeatherData& weather = scene.state<WeatherData>();
    m_result.objects.windy = weather.wind.blows();
    listWaters(m_result.objects.waters, cull.waters, weather.ground.ice);
    cull.iced = &m_result.objects.waters;

    const CameraData& eye = m_result.camera;
    cull.context          = cullContext(eye, viewportHeight);
    cull.viewmodelFrustum = Math::extractFrustum(eye.viewmodelViewProjection);
    cull.swell            = scene.state<WaterData>().waves().surface.maxDisplacement();
    const FollowCamera* follow = scene.tryGet<FollowCamera>(m_result.cameraEntity);
    if (follow && follow->tooNear) cull.figure = follow->carrier;

    // The materials are no source, or one that a game colors anew in each frame would let nothing rest: a sway changed in play waits until its object is worked out again.
    const ResourceManager& resources = ctx.resources;
    cull.sources = {
        scene.epoch(),
        resources.revisionWithoutAdds<MeshAsset>(),
        static_cast<bool>(m_result.cameraEntity)
    };
    cull.memberships = {
        cull.transforms.structure(),
        cull.worldTransforms ? cull.worldTransforms->structure() : 0,
        cull.waters ? cull.waters->structure() : 0
    };

    const bool   authoring  = ctx.chrome.authoring;
    const auto   lastMeshes = static_cast<uint32_t>(std::min<size_t>(m_stamps.size(), cull.meshCount()));

    cull.comparable = m_sources && cull.sources.sceneEpoch == m_sources->sceneEpoch;
    cull.cacheValid = cull.comparable && cull.sources == *m_sources && !authoring;
    cull.recheck    = cull.memberships != m_memberships;
    // A terrain shrinking leaves the indices it took empty rather than move every mesh into them.
    cull.meshFirst  = cull.comparable ? std::max(m_meshFirst, cull.terrainEnd()) : cull.terrainEnd();
    cull.lastCount  = cull.comparable && cull.meshFirst == m_meshFirst ? lastMeshes : 0;
    cull.checkPhase = m_checkPhase;

    cull.fixedGone = false;
    for (uint32_t i = cull.total(); cull.comparable && i < m_lastTotal; ++i) {
        cull.fixedGone = cull.fixedGone || (
            m_objects[i].listing != Listing::None && m_result.objects.draws[i].fixed
        );
    }
    return cull;
}

template <typename Fn>
void VisibilitySystem::forEachColumn(Fn&& fn) {
    RenderObjects& objects = m_result.objects;
    fn(m_objects);
    fn(objects.models);
    fn(objects.bounds);
    fn(objects.draws);
    fn(objects.skinFirst);
    fn(objects.keys);
    fn(objects.bases);
    fn(objects.levels);
    fn(objects.fades);
    fn(m_result.entities);
}

void VisibilitySystem::reserveColumns(FrameContext& ctx) {
    const SparseSet<Transform>* transforms = ctx.scene.storage<Transform>();
    if (!transforms) return;
    // As readFrame does where the columns do not compare.
    Cull cull{ctx, meshesOf(ctx.scene), *transforms};
    cull.meshFirst = cull.terrainEnd();
    m_ahead        = cull.reserveCount();
    ctx.work.run(m_lane);
    m_ahead = 0;
}

std::optional<FrameJob::Piece> VisibilitySystem::nextColumnPage() {
    bool wanted = false;
    forEachColumn([&](auto& column) { wanted = wanted || column.capacity() < m_ahead; });
    if (!wanted) return std::nullopt;
    return FrameJob::Piece{};
}

uint64_t VisibilitySystem::makeColumnPages(uint64_t most) {
    uint64_t made = 0;
    forEachColumn([&](auto& column) {
        for (; made < most && column.capacity() < m_ahead; ++made) column.reserve(column.capacity() + 1);
    });
    return made;
}

void VisibilitySystem::sizeRecords(const Cull& cull) {
    // A steady scene allocates nothing. Growing writes nothing (PagedArray::extend), as an index is written before a list names it.
    const uint32_t total = cull.total();
    const size_t   ahead = cull.reserveCount();
    forEachColumn([&](auto& column) {
        column.reserve(ahead);
        column.extend(total);
        // Trimmed only under half use, so one mesh going and coming back frees nothing.
        if (column.capacity() > 2 * ahead) column.trim(ahead);
    });
    m_stamps.resize(cull.meshCount());
    m_cached.resize(cull.meshCount());
}

void VisibilitySystem::cullMesh(const Cull& cull, uint32_t i) {
    const uint32_t o     = cull.meshFirst + i;
    const uint64_t stamp = cull.meshes.stampAt(i);
    const bool sameMesh  = i < cull.lastCount && m_stamps[i] == stamp;
    // Another mesh asset is another object and is worked out whole; a level of detail is not. A mesh hidden since is worked out too, which leaves it out.
    const bool cached = sameMesh && cull.cacheValid && m_cached[i] && !cull.hides(cull.meshes.keyAt(i))
        && (!cull.recheck || stillHasComponents(cull, i, *m_cached[i]))
        && cull.meshes.dataAt(i).mesh == m_result.objects.bases[o];
    if (!cached) {
        // Cached or listing nothing last frame, it changes the fixed world now only by a promise it broke. A mover made fixed broke none.
        const bool promised = sameMesh && cull.cacheValid && (m_cached[i] || m_objects[o].listing == Listing::None);
        m_stamps[i] = stamp;
        cullWorkedOut(cull, i);
        ObjectState& state = m_objects[o];
        if (promised && state.change == Change::Fixed) state.warning = Warning::ShownFixed;
        return;
    }

    RenderObjects&   objects = m_result.objects;
    const MeshFacts& facts   = *m_cached[i];
    ObjectState      state{m_objects[o].listing};
    if (i % FIXED_CHECK_STRIDE == cull.checkPhase && !cacheIsCurrent(cull, i)) {
        state.warning = Warning::MovedFixed;
    }

    const Math::AABB& world = objects.bounds[o];
    ObjectFade fade;
    if (!objects.levels[o].empty()) {
        const LevelPick level = pickLevel(objects.bases[o], objects.levels[o], world, cull.context);
        fade = level.fade;
        if (level.mesh != objects.draws[o].mesh) {
            objects.draws[o].mesh = level.mesh;
            state.change          = Change::Remade;
        }
    }
    const float seen = facts.notTheEye ? 0.0f : seenSize(cull.context.frustum, world, cull.context);
    state.visible    = seen >= 1.0f;
    objects.fades[o] = eyeFade(fade, seen);
    m_objects[o]     = state;
}

bool VisibilitySystem::cacheIsCurrent(const Cull& cull, uint32_t i) const {
    const uint32_t o = cull.meshFirst + i;
    std::optional<ObjectColumns> now = workOut(cull, i);
    const MeshFacts& facts = *m_cached[i];
    if (!now || !now->draw.fixed || now->listing != m_objects[o].listing || !(now->facts == facts)) return false;
    // The level drawn is picked anew each frame.
    now->draw.mesh = m_result.objects.draws[o].mesh;
    return changeOf(cull, *now, o, false) == Change::None;
}

void VisibilitySystem::cullWorkedOut(const Cull& cull, uint32_t i) {
    RenderObjects& objects = m_result.objects;
    const uint32_t o = cull.meshFirst + i;
    std::optional<ObjectColumns> now = workOut(cull, i);
    if (!now) {
        clearObject(cull, o);
        m_cached[i].reset();
        return;
    }

    const ResourceManager& resources = cull.frame.resources;
    const MeshAsset& asset = resources.get(now->base);
    const std::vector<ObjectLevel>& levels = levelsOf(asset, now->model, resources);
    const LevelPick level = pickLevel(now->base, levels, now->bounds, cull.context);
    now->draw.mesh = level.mesh;
    // Only a fixed object keeps its levels: a mover passes them by, and one that was fixed gives its up.
    const bool fixedHere = now->draw.fixed || objects.draws[o].fixed;
    const size_t kept    = now->draw.fixed ? levels.size() : 0;
    const bool   otherLevels = fixedHere && setLevels(objects.levels[o], kept, [&](size_t l) { return levels[l]; });
    const Change change = changeOf(cull, *now, o, otherLevels);
    writeColumns(o, *now);
    m_cached[i] = now->draw.fixed && !cull.frame.chrome.authoring ? std::optional(now->facts) : std::nullopt;

    const Math::Frustum& frustum = now->draw.viewmodel ? cull.viewmodelFrustum : cull.context.frustum;
    const float seen = now->facts.notTheEye ? 0.0f : seenSize(frustum, now->bounds, cull.context);
    ObjectState state{now->listing, change};
    if (now->posedWater) state.warning = Warning::WaterAsMaterial;
    // A cook charts what a scene or prefab holds fixed; a mesh made fixed by code has none in a game.
    if (now->draw.fixed && !now->facts.water && !cooks() && asset.lightmapUVs.empty()
        && resources.get(now->draw.material).type == MaterialType::Opaque) {
        state.warning = Warning::Uncharted;
    }
    state.visible    = seen >= 1.0f;
    objects.fades[o] = eyeFade(level.fade, seen);
    m_objects[o]     = state;
}

std::optional<VisibilitySystem::ObjectColumns> VisibilitySystem::workOut(const Cull& cull, uint32_t i) {
    const uint32_t slot = cull.meshes.keyAt(i);
    const Mesh&    mesh = cull.meshes.dataAt(i);
    if (cull.hides(slot)) return {};
    if (!mesh.mesh || !mesh.material) return {};
    if (!cull.transforms.contains(slot)) return {};

    const MeshAsset& asset = cull.frame.resources.get(mesh.mesh);
    if (!asset.bounds.valid()) return {};

    ObjectColumns out;
    out.facts.hasWorld = cull.worldTransforms && cull.worldTransforms->contains(slot);
    out.model          = out.facts.hasWorld
        ? cull.worldTransforms->get(slot).model
        : Transform::computeModelMatrix(cull.transforms.get(slot));

    const bool skinned = !asset.skin.empty();
    const PoseBuffer* poses = cull.frame.poses;
    const EntityId entity = cull.frame.scene.liveAt(slot);
    const PoseSlice* slice = (poses && skinned) ? poses->sliceOf(entity) : nullptr;
    out.bounds = Math::transform(out.model, poseLocalBounds(asset, slice));
    // Only an unskinned mesh draws as water. Its waves carry it past its box by its share of the swell.
    const bool  isWater = cull.waters && cull.waters->contains(slot);
    const bool  water   = isWater && !skinned && cull.waters->indexOf(slot) < ObjectDraw::MAX_WATERS;
    const float share   = water ? std::max((*cull.iced)[cull.waters->indexOf(slot)].moves.waves, 0.0f) : 0.0f;
    // By its own waves, also while ice holds them still: the weather changes nothing of the fixed world.
    const bool waves = water && cull.waters->get(slot).waves > 0.0f;
    out.posedWater  = isWater && !water;
    out.facts.water = water;
    if (waves) out.bounds = roomToSwell(out.bounds, share * cull.swell);

    const bool throughAnEye = cull.sources.throughAnEye;
    const bool viewmodel    = throughAnEye && mesh.seenBy == SeenBy::Viewmodel;
    const bool sways        = !skinned && !isWater && !viewmodel;
    const float sway = sways ? cull.frame.resources.get(mesh.material).sway : 0.0f;
    out.bounds = Wind::roomToSway(out.bounds, out.model, sway);
    // A fixed object is cached between frames. Water with waves is not fixed, as a picture held of it would freeze them.
    const bool fixed = !mesh.movable && !skinned && !waves && !viewmodel;
    const auto named = water ? static_cast<uint16_t>(cull.waters->indexOf(slot) + 1u) : uint16_t{0};
    out.draw      = ObjectDraw{mesh.mesh, mesh.material, slice ? slice->count : 0u, named, sway, viewmodel, fixed, mesh.color};
    out.skinFirst = slice ? slice->first : 0u;
    out.entity    = entity;
    out.base      = mesh.mesh;
    out.key       = objectKey(entity, out.base);

    // A fixed mesh keeps its columns, and none is part of a character.
    const bool ofFigure = cull.figure && !fixed && mesh.seenBy == SeenBy::All
        && (entity == cull.figure || HierarchyOperations::isAncestorOf(cull.frame.scene, cull.figure, entity));
    out.facts.notTheEye = ofFigure || (throughAnEye && mesh.seenBy == SeenBy::AllButEye);

    const bool eyeOnly  = throughAnEye && mesh.seenBy == SeenBy::EyeOnly;
    const bool casts    = mesh.castShadows && !waves;
    const Listing mover = out.facts.notTheEye ? Listing::EyeBody : Listing::Caster;
    if (viewmodel)              out.listing = casts ? Listing::ViewmodelCaster : Listing::Viewmodel;
    else if (!eyeOnly && casts) out.listing = fixed ? fixedCaster(sway) : mover;
    else if (!eyeOnly)          out.listing = Listing::Drawn;
    return out;
}

VisibilitySystem::Listing VisibilitySystem::fixedCaster(float sway) {
    return sway > 0.0f ? Listing::SwayingCaster : Listing::FixedCaster;
}

bool VisibilitySystem::stillHasComponents(const Cull& cull, uint32_t i, const MeshFacts& cached) {
    const uint32_t slot  = cull.meshes.keyAt(i);
    const bool     world = cull.worldTransforms && cull.worldTransforms->contains(slot);
    // Water's place in its storage may have moved with another's.
    const bool water = (cull.waters && cull.waters->contains(slot)) || cached.water;
    return cull.transforms.contains(slot) && world == cached.hasWorld && !water;
}

VisibilitySystem::Change VisibilitySystem::changeOf(
    const Cull& cull,
    const ObjectColumns& now,
    uint32_t i,
    bool otherLevels
) const {
    // Without columns to compare, RenderObjects::allChanged says that everything may differ.
    if (!cull.comparable) return Change::None;
    const RenderObjects& objects = m_result.objects;
    const Listing listed = i < m_lastTotal ? m_objects[i].listing : Listing::None;

    ObjectDraw drawn = objects.draws[i];
    const bool otherLevel = drawn.mesh != now.draw.mesh;
    const bool otherColor = drawn.color != now.draw.color;
    drawn.mesh  = now.draw.mesh;
    drawn.color = now.draw.color;
    const bool remade = now.listing != listed || now.draw != drawn || now.key != objects.keys[i]
        || now.base != objects.bases[i];
    const bool moved = otherColor || now.model != objects.models[i] || now.skinFirst != objects.skinFirst[i]
        || now.bounds.min != objects.bounds[i].min || now.bounds.max != objects.bounds[i].max;

    // An index that listed nothing holds the columns of an object gone before, whose fixed flag no longer counts.
    const bool wasFixed = listed != Listing::None && objects.draws[i].fixed;
    if ((remade || moved) && (wasFixed || now.draw.fixed)) return Change::Fixed;
    if (remade || otherLevel || otherLevels) return Change::Remade;
    return moved ? Change::Moved : Change::None;
}

void VisibilitySystem::writeColumns(uint32_t i, const ObjectColumns& now) {
    RenderObjects& objects = m_result.objects;
    objects.models[i]    = now.model;
    objects.bounds[i]    = now.bounds;
    objects.draws[i]     = now.draw;
    objects.skinFirst[i] = now.skinFirst;
    objects.keys[i]      = now.key;
    objects.bases[i]     = now.base;
    m_result.entities[i] = now.entity;
}

void VisibilitySystem::listChunks(const Cull& cull) {
    const VisibilityContext& context = cull.context;
    for (uint32_t c = 0; c < cull.chunkCount(); ++c) {
        const TerrainChunk& chunk = cull.terrains()->chunks[c];
        const float distance = chunk.bounds.distanceTo(context.cameraPosition) * context.lodDistanceScale;

        ObjectColumns now;
        now.model         = chunk.model;
        now.bounds        = chunk.bounds;
        now.draw.mesh     = chunk.levels[TerrainChunks::levelAt(distance, chunk.width)];
        now.draw.material = chunk.material;
        now.draw.fixed    = true;
        now.entity        = chunk.entity;
        now.base          = chunk.levels[0];
        now.key           = objectKey(chunk.entity, now.base);
        now.listing       = chunk.castShadows ? Listing::FixedCaster : Listing::Drawn;

        const uint32_t o = cull.chunkFirst() + c;
        const bool otherLevels = setLevels(m_result.objects.levels[o], chunk);
        const float seen = Math::frustumIntersectsAABB(context.frustum, chunk.bounds) ? Culling::WHOLE : 0.0f;
        writeTerrainObject(cull, o, now, seen, otherLevels);
    }
    // The indices the terrains took before, up to the meshes, list nothing now.
    const uint32_t gapEnd = std::min(m_terrainEnd, cull.meshFirst);
    for (uint32_t o = cull.terrainEnd(); o < gapEnd; ++o) clearObject(cull, o);
}

void VisibilitySystem::listPlants(const Cull& cull) {
    const TerrainFrame* terrains = cull.terrains();
    const size_t groups = terrains ? terrains->plantGroups.size() : 0;
    // Slots new to the plants, or all where the columns do not compare, belong to no run until one is written.
    if (!cull.comparable) m_plantRecords.clear();
    for (uint32_t p = cull.comparable ? m_plantCount : 0; p < cull.plantCount(); ++p) clearObject(cull, p);
    m_plantCount = cull.plantCount();
    if (groups == 0 && m_plantRecords.empty()) return;

    // Each group touches only its own run and record, and runs do not overlap, so the groups run in parallel.
    PROFILE_SCOPE("Visibility/Plants");
    const size_t records = m_plantRecords.size();
    Platform::parallelFor(records, [&](size_t g) { unlistMoved(cull, g); });
    m_plantRecords.resize(groups);
    Platform::parallelFor(groups, [&](size_t g) {
        const TerrainPlantGroup& group = terrains->plantGroups[g];
        PlantRecord& record = m_plantRecords[g];
        if (group.count == 0) {
            record.listed = group.revision;
        } else if (record.listed != group.revision || record.count == 0) {
            writePlants(cull, g);
        } else {
            seePlants(cull, g);
        }
    });
}

void VisibilitySystem::unlistMoved(const Cull& cull, size_t g) {
    PlantRecord& record = m_plantRecords[g];
    if (record.count == 0) return;
    const TerrainFrame* terrains = cull.terrains();
    const bool here = terrains && g < terrains->plantGroups.size();
    const TerrainPlantGroup* group = here ? &terrains->plantGroups[g] : nullptr;
    if (group && group->revision == record.listed) return;

    // What its run still holds is written again over itself, and compared with what it was.
    const bool kept = group && group->count > 0 && terrains->placements[group->placement].shown;
    const uint32_t keepFirst = kept ? group->first : 0;
    const uint32_t keepEnd   = kept ? group->first + group->count : 0;
    const uint32_t end       = std::min(record.first + record.count, cull.plantCount());
    for (uint32_t p = record.first; p < end; ++p) {
        if (p < keepFirst || p >= keepEnd) clearObject(cull, p);
    }
    record.count = 0;
}

void VisibilitySystem::writePlants(const Cull& cull, size_t g) {
    const TerrainFrame& terrains = *cull.terrains();
    const TerrainPlantGroup& group = terrains.plantGroups[g];
    const TerrainPlacement& placement = terrains.placements[group.placement];
    const VisibilityContext& context = cull.context;
    PlantRecord& record = m_plantRecords[g];
    record.listed = group.revision;
    record.placed = placement.revision;
    record.first  = group.first;
    record.count  = placement.shown ? group.count : 0;
    if (record.count == 0) return;
    record.bounds = Math::transform(placement.model, group.bounds);
    record.quiet  = false;

    const float distance = record.bounds.distanceTo(context.cameraPosition) * context.lodDistanceScale;
    record.levels = {distance, distance, 1.0f};
    // Keyed by its index in the plants, which holds while its group does.
    for (uint32_t p = group.first; p < group.first + group.count; ++p) {
        const TerrainPlantDraw& plant = terrains.plants[p];

        ObjectColumns now;
        now.model         = placement.model * plant.model;
        now.bounds        = Math::transform(placement.model, plant.bounds);
        now.draw.mesh     = plant.meshAt(distance);
        now.draw.material = plant.material;
        now.draw.sway     = plant.sway;
        now.draw.fixed    = true;
        now.entity        = placement.entity;
        now.base          = plant.mesh;
        now.key           = objectKey(placement.entity, p);
        now.listing       = plant.castShadows && placement.castShadows ? fixedCaster(plant.sway) : Listing::Drawn;

        const bool otherLevels = setLevels(m_result.objects.levels[p], plant);
        const float seen = seenNearness(now.bounds, plant.maxDistance, context);
        writeTerrainObject(cull, p, now, seen, otherLevels);
    }
}

void VisibilitySystem::seePlants(const Cull& cull, size_t g) {
    const TerrainFrame& terrains = *cull.terrains();
    const VisibilityContext& context = cull.context;
    const TerrainPlantGroup& group = terrains.plantGroups[g];
    const TerrainPlacement& placement = terrains.placements[group.placement];
    PlantRecord& record = m_plantRecords[g];
    // Its placement changed: the terrain moved, hid or casts otherwise.
    const bool placed = record.placed != placement.revision;
    if (placed) {
        record.placed = placement.revision;
        if (!placement.shown) {
            for (uint32_t p = record.first; p < record.first + record.count; ++p) clearObject(cull, p);
            record.count = 0;
            return;
        }
        record.bounds = Math::transform(placement.model, group.bounds);
    }
    const float distance = record.bounds.distanceTo(context.cameraPosition);
    const bool inView    = distance <= group.maxDistance
        && Math::frustumIntersectsAABB(context.frustum, record.bounds);
    // One distance picks every plant's level, so a walk remakes fixed objects as seldom as terrain chunks do.
    const float scaled = distance * context.lodDistanceScale;
    const bool redraws = advancePlantLevels(record.levels, scaled, cull.frame.clock.deltaTime());

    // Out of view and unchanged: the plants stay as the last frame left them.
    if (!inView && !redraws && !placed && record.quiet) return;
    // Wholly in view and nearer than any plant begins to fade: all drawn whole, none tested.
    const float farthest = farthestOf(record.bounds, context.cameraPosition);
    const bool  allWhole = inView && farthest * Culling::WHOLE <= group.leastMaxDistance
        && Math::frustumContainsAABB(context.frustum, record.bounds);
    RenderObjects& objects = m_result.objects;
    // A key is its entity and its slot, so only another entity renames the plants.
    const bool renamed = placed && !(m_result.entities[group.first] == placement.entity);
    bool changed = false;
    for (uint32_t p = group.first; p < group.first + group.count; ++p) {
        const TerrainPlantDraw& plant = terrains.plants[p];
        if (placed) {
            objects.models[p] = placement.model * plant.model;
            objects.bounds[p] = Math::transform(placement.model, plant.bounds);
        }
        if (renamed) {
            objects.keys[p]      = objectKey(placement.entity, p);
            m_result.entities[p] = placement.entity;
        }
        ObjectState state{plant.castShadows && placement.castShadows ? fixedCaster(plant.sway) : Listing::Drawn};
        float seen = 0.0f;
        if (allWhole) seen = Culling::WHOLE;
        else if (inView) seen = seenNearness(objects.bounds[p], plant.maxDistance, context);
        state.visible = seen >= 1.0f;
        // A plant drawn whole last frame and this one has no fade to write.
        const bool fading = objects.fades[p].amount > 0.0f || (state.visible && seen < Culling::WHOLE);
        if (redraws || fading) state.change = drawPlantLevel(p, plant, record.levels, seen);
        // Placed again changes what the fixed objects draw.
        if (placed) state.change = Change::Fixed;
        changed      = changed || state.change != Change::None;
        m_objects[p] = state;
    }
    record.quiet = !inView && !changed;
}

bool VisibilitySystem::advancePlantLevels(PlantLevels& levels, float distance, float seconds) {
    // One hand-over at a time: a group picks again once the last has ended. A frame with no time passed, as when stepping through frames, takes the new levels whole.
    if (levels.shown < 1.0f) {
        const float handedOn = seconds > 0.0f ? seconds / PLANT_HANDOVER_SECONDS : 1.0f;
        levels.shown = std::min(levels.shown + handedOn, 1.0f);
        return true;
    }
    if (std::abs(distance - levels.distance) <= PLANT_REACH_STEP) return false;
    levels = {distance, levels.distance, seconds > 0.0f ? 0.0f : 1.0f};
    return true;
}

VisibilitySystem::Change VisibilitySystem::drawPlantLevel(
    uint32_t i,
    const TerrainPlantDraw& plant,
    const PlantLevels& levels,
    float seen
) {
    RenderObjects& objects = m_result.objects;
    const MeshHandle& next = plant.meshAt(levels.distance);
    if (levels.shown < 1.0f && plant.meshAt(levels.fromDistance) != next) {
        objects.fades[i] = eyeFade({next, levels.shown, levels.shown}, seen);
        return Change::None;
    }
    const Change change = objects.draws[i].mesh != next ? Change::Remade : Change::None;
    objects.draws[i].mesh = next;
    objects.fades[i]      = eyeFade({}, seen);
    return change;
}

void VisibilitySystem::writeTerrainObject(
    const Cull& cull,
    uint32_t i,
    const ObjectColumns& now,
    float seen,
    bool otherLevels
) {
    ObjectState state{now.listing, changeOf(cull, now, i, otherLevels)};
    state.visible = seen >= 1.0f;
    writeColumns(i, now);
    m_result.objects.fades[i] = eyeFade({}, seen);
    m_objects[i]              = state;
}

void VisibilitySystem::clearObject(const Cull& cull, uint32_t i) {
    // Its going is a change if it was listed last frame. Its columns stay.
    ObjectState state;
    const bool listed = i < m_lastTotal && m_objects[i].listing != Listing::None;
    if (cull.comparable && listed) {
        state.change = m_result.objects.draws[i].fixed ? Change::Fixed : Change::Remade;
    }
    m_objects[i] = state;
}

bool VisibilitySystem::gatherLists(uint32_t total) {
    PROFILE_SCOPE("Visibility/Gather");
    RenderObjects& objects = m_result.objects;
    m_movers.clear();
    m_shadowless.clear();
    bool warned = false;
    // Objects listing nothing, unseen and unchanged, as most free plant slots are, are skipped four at a time by their bytes.
    constexpr ObjectState quiet[4]{};
    static_assert(
        sizeof(quiet) == 16 && std::is_trivially_copyable_v<ObjectState>,
        "a state's bytes are its four fields'"
    );
    for (uint32_t at = 0; at < total;) {
        size_t count = 0;
        const ObjectState* run = m_objects.run(at, count);
        count = std::min<size_t>(count, total - at);
        for (size_t four = 0; four < count; four += 4) {
            const size_t end = std::min(four + 4, count);
            if (end == four + 4 && std::memcmp(run + four, quiet, sizeof(quiet)) == 0) continue;
            for (size_t k = four; k < end; ++k) {
                const ObjectState state = run[k];
                if (std::memcmp(&state, quiet, sizeof(state)) == 0) continue;
                const auto i = static_cast<uint32_t>(at + k);
                if (state.visible) objects.visible.push_back(i);
                const bool sways = state.listing == Listing::SwayingCaster;
                if (sways || state.listing == Listing::FixedCaster) objects.scene.push_back(i);
                if (sways && objects.windy) objects.swaying.push_back(i);
                if (state.listing == Listing::Caster || state.listing == Listing::EyeBody) m_movers.push_back(i);
                if (state.listing == Listing::Drawn) m_shadowless.push_back(i);
                const bool held = state.listing == Listing::Viewmodel || state.listing == Listing::ViewmodelCaster;
                if (held && state.visible) objects.viewmodels.push_back(i);
                if (state.listing == Listing::ViewmodelCaster) objects.viewmodelCasters.push_back(i);
                if (state.change != Change::None) objects.changed.push_back(i);
                if (state.change > Change::Moved) objects.remade.push_back(i);
                warned = warned || state.warning != Warning::None;
            }
        }
        at += static_cast<uint32_t>(count);
    }
    objects.fixedCasterCount = static_cast<uint32_t>(objects.scene.size());
    objects.scene.insert(objects.scene.end(), m_movers.begin(), m_movers.end());
    objects.casterCount = static_cast<uint32_t>(objects.scene.size());
    objects.scene.insert(objects.scene.end(), m_shadowless.begin(), m_shadowless.end());

    if (objects.viewmodels.empty()) {
        objects.viewmodelCasters.clear();
        return warned;
    }
    const auto shadesThem = [&](uint32_t i) { return m_objects[i].listing == Listing::Caster; };
    std::copy_if(m_movers.begin(), m_movers.end(), std::back_inserter(objects.viewmodelCasters), shadesThem);
    objects.viewmodelCasters.insert(objects.viewmodelCasters.end(), objects.swaying.begin(), objects.swaying.end());
    return warned;
}

void VisibilitySystem::closeFrame(const Cull& cull, bool warned) {
    RenderObjects& objects = m_result.objects;
    const auto fixedChanged = [&](uint32_t i) { return m_objects[i].change == Change::Fixed; };
    objects.allChanged = !cull.comparable;
    ++objects.serial;
    if (objects.allChanged || cull.fixedGone || std::any_of(
        objects.changed.begin(),
        objects.changed.end(),
        fixedChanged
    )) {
        ++objects.fixedSerial;
    }
    // A change lasts one frame, also for a slot nothing writes again.
    for (const uint32_t i : objects.changed) m_objects[i].change = Change::None;

    // The first object that calls for a warning, or none.
    const auto first = [&](Warning warning) -> std::optional<uint32_t> {
        for (uint32_t o = cull.meshFirst; warned && o < cull.total(); ++o) {
            if (m_objects[o].warning == warning) return o;
        }
        return {};
    };
    if (!m_posedWaterLogged && first(Warning::WaterAsMaterial)) {
        const uint32_t most = ObjectDraw::MAX_WATERS;
        LOG_WARNING("Water on a skinned mesh, or past the %u-th, draws as its material", most);
        m_posedWaterLogged = true;
    }
    for (uint32_t o = cull.meshFirst; warned && o < cull.total(); ++o) {
        const MeshHandle& mesh = objects.bases[o];
        if (m_objects[o].warning != Warning::Uncharted) continue;
        if (std::find(m_uncharted.begin(), m_uncharted.end(), mesh) != m_uncharted.end()) continue;
        m_uncharted.push_back(mesh);
        const std::string name = cull.frame.resources.nameOf(AssetType::Mesh, mesh.key);
        LOG_WARNING("'%s' is lit live: it has no lightmap coordinates, which vkm run makes for each mesh that a scene or a prefab holds fixed", name.c_str());
    }
    const std::optional<uint32_t> moved = first(Warning::MovedFixed);
    const std::optional<uint32_t> broke = moved ? moved : first(Warning::ShownFixed);
    // Logged once a world.
    if (broke && m_fixedMovedEpoch != cull.sources.sceneEpoch) {
        LOG_WARNING(
            "%s has Movable off on its Mesh, but was moved, changed, hidden or shown while the world ran. "
            "Each time, the level's baked light is made again; turn Movable on",
            described(cull.frame.scene, m_result.entities[*broke]).c_str()
        );
        m_fixedMovedEpoch = cull.sources.sceneEpoch;
    }
    if (moved) {
        // The next frame works every object out again.
        m_sources.reset();
    } else {
        m_sources     = cull.sources;
        m_memberships = cull.memberships;
    }
    m_lastTotal        = cull.total();
    m_meshFirst        = cull.meshFirst;
    m_terrainEnd       = cull.terrainEnd();
    m_result.meshFirst = cull.meshFirst;
    m_checkPhase       = (m_checkPhase + 1) % FIXED_CHECK_STRIDE;
}

} // namespace Vkm::Engine
