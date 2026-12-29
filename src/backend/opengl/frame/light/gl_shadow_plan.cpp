#define VKM_LOG_CATEGORY "BACKEND::GL"

#include "frame/light/gl_shadow_plan.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/round.hpp>

#include "vkm_log/assert.h"
#include "vkm_log/logger.h"
#include "vkm_opengl/buffer/block.h"
#include "vkm_opengl/buffer/buffer.h"
#include "vkm_opengl/texture/cube_faces.h"

#include "asset/gl_asset_mirror.h"
#include "convention/gl_bindings.h"
#include "frame/light/gl_caster_look.h"
#include "storage/light/gl_shadow_atlas.h"
#include "frame/light/gl_shadow_block.h"
#include "frame/light/gl_shadow_shape.h"
#include "base/math/axes.h"
#include "ecs/component/light/light.h"
#include "system/render/render_view.h"
#include "system/render/data/light_data.h"
#include "base/profiler.h"
#include "vkm_platform/threading/thread_pool.h"
#include "base/fnv1a.h"
#include "base/math/frustum.h"

namespace Vkm::Engine {

GLShadowPlan::GLShadowPlan() = default;

GLShadowPlan::~GLShadowPlan() = default;

namespace {

constexpr float CASCADE_NEAR = 1.0f;  ///< Meters from the eye the logarithmic cascade split is anchored at, instead of the near plane, so a longer shadowDistance thins the far cascades, not the near.

constexpr float SPOT_TEXELS_PER_PIXEL = 1.27324f;  ///< Shadow texels per screen pixel of a spot's cone.

constexpr float SPOT_SHRINK_BELOW = 0.4f;  ///< A spot's tile halves only once its cone needs under this share of it.

constexpr float MIN_CASTER_TEXELS = 10.0f;  ///< A caster whose box spans fewer texels of a tile or face is not drawn into it.

// The params.w of a tile under the sun: 1, the three-texel filter; 0, one compare.
float filterOf(bool softShadows, const LightData& light) {
    return softShadows && light.sourceRadius > 0.0f ? 1.0f : 0.0f;
}

} // namespace

void GLShadowPlan::invalidate() {
    // A cull still in flight writes the batches.
    finishCull();
    m_sunLayers.invalidate();
    m_batches2D.clear();
    m_batchesCube.clear();
}

void GLShadowPlan::build(const RenderView& view, const GLAssetMirror& mirror, uint32_t tileRes, bool sunShines) {
    // A cull still in flight, from a frame that threw between the plan and the pass, writes the batches.
    finishCull();
    reset(view, tileRes);
    m_sunShines = sunShines;
    orderLights(view);
    fitLights(view, mirror);
    if (view.weather.meetsGround()) m_sunLayers.fitOpenSky(m_eye, *view.objects, mirror, m_data);
    // The atlas lets go of it (GLShadowAtlas::releaseOpenSky).
    if (!seesOpenSky()) m_sunLayers.forgetOpenSky();
    cullCasters(view, mirror);
}

void GLShadowPlan::reset(const RenderView& view, uint32_t tileRes) {
    m_jobs2D.clear();
    m_jobsCube.clear();
    m_sunLayers.beginFrame();
    m_data            = ShadowUBOData{};
    m_sunLight        = -1;
    m_viewmodelShaded = false;
    for (int& s : m_lightSlot) s = -1;
    m_lightCount = std::min<uint32_t>(static_cast<uint32_t>(view.lists.lights.size()), Config::MAX_LIGHTS);
    m_refused    = 0;

    // Never under the smallest tile. A new size empties the layers.
    const uint32_t res = std::max(tileRes, SHADOW_ATLAS_MIN_TILE_RES);
    if (res != m_tileRes) m_sunLayers.invalidate();
    m_tileRes = res;
    m_tileSizes.clear();
    m_spotTilesNext.clear();

    m_eye          = view.camera.position;
    m_orthographic = view.camera.projection[3][3] != 0.0f;
    m_focalPixels  = view.camera.projection[1][1] * 0.5f * static_cast<float>(view.sceneHeight());
    m_soft         = view.settings->softShadows;
}

void GLShadowPlan::orderLights(const RenderView& view) {
    const std::vector<LightData>& lights = view.lists.lights;
    m_shadowOrder.clear();
    const Math::Frustum seen = Math::extractFrustum(view.camera.viewProjection);
    for (uint32_t i = 0; i < m_lightCount; ++i) {
        const LightData& light = lights[i];
        if (light.shadows == LightShadows::None) continue;
        if (light.type == LightType::Spot || light.type == LightType::Point) {
            if (light.radius <= 0.0f) continue;
            const glm::vec3 extent(light.radius);
            if (!Math::frustumIntersectsAABB(seen, {light.position - extent, light.position + extent})) {
                continue;
            }
        }
        m_shadowOrder.push_back(i);
    }
    // The suns, then the spots, then what casts through a cube.
    const auto kindOf = [&](uint32_t i) {
        if (lights[i].type == LightType::Directional) return 0;
        return castsThroughCube(lights[i]) ? 2 : 1;
    };
    // A sun's priority and position say nothing: the lowest slot casts, as findKeyLight keys the sky.
    const auto priority = [&](uint32_t i) { return kindOf(i) == 0 ? 0 : lights[i].shadowPriority; };
    const auto distanceSq = [&](uint32_t i) {
        if (kindOf(i) == 0) return 0.0f;
        const glm::vec3 d = lights[i].position - view.camera.position;
        return glm::dot(d, d);
    };
    // Ties go by entity slot: the list's order is a SparseSet's packing, which moves when another light is destroyed.
    const auto bySlot = [&](uint32_t a, uint32_t b) { return lights[a].entitySlot < lights[b].entitySlot; };
    std::sort(m_shadowOrder.begin(), m_shadowOrder.end(), [&](uint32_t a, uint32_t b) {
        if (kindOf(a) != kindOf(b)) return kindOf(a) < kindOf(b);
        if (priority(a) != priority(b)) return priority(a) > priority(b);
        if (distanceSq(a) != distanceSq(b)) return distanceSq(a) < distanceSq(b);
        return bySlot(a, b);
    });

    // Those that get a tile or a cube take it by entity slot, so each keeps its own as the camera moves.
    std::array<uint32_t, 3> count{};
    for (const uint32_t i : m_shadowOrder) ++count[static_cast<size_t>(kindOf(i))];
    const auto [suns, spots, cubes] = count;
    const uint32_t spotTiles = MAX_SHADOW_CASTERS_2D - (suns > 0 ? NUM_CASCADES : 0u);
    const auto firstSpot = m_shadowOrder.begin() + suns;
    const auto firstCube = firstSpot + spots;
    std::sort(firstSpot, firstSpot + std::min(spots, spotTiles), bySlot);
    std::sort(firstCube, firstCube + std::min(cubes, MAX_SHADOW_CASTERS_CUBE), bySlot);
}

void GLShadowPlan::fitLights(const RenderView& view, const GLAssetMirror& mirror) {
    uint32_t next2D   = 0;
    uint32_t nextCube = 0;
    for (const uint32_t i : m_shadowOrder) {
        const LightData& light = view.lists.lights[i];
        // A spot too wide for one map casts through a cube as a point light does.
        if (light.type == LightType::Directional) fitSun(view, mirror, light, i, next2D);
        else if (castsThroughCube(light))         fitPoint(light, i, nextCube);
        else if (light.type == LightType::Spot)   fitSpot(light, i, next2D);
    }
    if (m_viewmodelShaded) {
        fitViewmodel(view.lists.lights[static_cast<size_t>(m_sunLight)], *view.objects, next2D);
    }
    std::swap(m_spotTiles, m_spotTilesNext);

    // The sun that casts here is the one a capture shadows (GLCaptureShadow).
    [[maybe_unused]] const LightData* captured = lowestSlotDirectionalCaster(view.lists.lights);
    VKM_ASSERT(
        m_sunLight < 0 || &view.lists.lights[static_cast<size_t>(m_sunLight)] == captured,
        "The cascaded sun is not lowestSlotDirectionalCaster"
    );

    // Once a run, so a light through a wall reads as the budget, not a fault of the scene.
    if (m_refused > 0 && !std::exchange(m_budgetLogged, true)) {
        LOG_WARNING(
            "%u shadow-casting light(s) found no free atlas tile (%u 2D, of which %u are "
            "the sun's cascades, and %u cube); they cast no live shadow and shine through "
            "walls where none is baked",
            m_refused,
            MAX_SHADOW_CASTERS_2D,
            NUM_CASCADES,
            MAX_SHADOW_CASTERS_CUBE
        );
    }
}

void GLShadowPlan::cullInto(ShadowCasterBatch& batch, CullScratch& scratch, const CullJob& job) const {
    collectSurvivors(batch, scratch, job);
    signSurvivors(batch, scratch, job);
    groupSurvivors(batch, scratch, job);
    batch.culledFor  = job.viewProjection;
    batch.culledEdge = job.edge;
    batch.culledAt   = m_changes;
}

void GLShadowPlan::collectSurvivors(
    ShadowCasterBatch& batch,
    CullScratch& scratch,
    const CullJob& job
) const {
    const RenderObjects& objects = *m_cullView->objects;

    Math::Frustum frustum = Math::extractFrustum(job.viewProjection);
    if (job.underSun) {
        // A zero plane rejects nothing: the near one, index 4.
        frustum.normals[4]    = glm::vec3(0.0f);
        frustum.absNormals[4] = glm::vec3(0.0f);
        frustum.d[4]          = 0.0f;
    }

    // A box spans diagonal * texels / w of the tile's texels: texels per world unit at w = 1, from the matrix's y row; w from its last row, 1 under the sun.
    const glm::mat4 rows   = glm::transpose(job.viewProjection);
    const float     texels = 0.5f * static_cast<float>(job.edge) * glm::length(glm::vec3(rows[1]));
    const auto tooSmall = [&](const Math::AABB& box) {
        const float w = glm::dot(rows[3], glm::vec4(0.5f * (box.min + box.max), 1.0f));
        return w > 0.0f && glm::length(box.max - box.min) * texels < MIN_CASTER_TEXELS * w;
    };

    // A kept layer has nothing that the wind bends now, and the open sky's nothing that rain and snow pass.
    const auto leftOut = [&](uint32_t object) {
        if (!job.layer) return false;
        const bool openSky = job.layer->layer == OPEN_SKY_LAYER;
        return openSky ? !objects.draws[object].stopsWeather() : objects.swaysNow(object);
    };

    // The fixed ones first, as the scene lists them.
    scratch.survivors.clear();
    if (job.movingOnly) scratch.survivors = batch.fixedSurvivors;
    const auto test = [&](uint32_t object) {
        const Math::AABB& box = objects.bounds[object];
        if (!Math::frustumIntersectsAABB(frustum, box)) return;
        if (!job.everySize && tooSmall(box)) return;
        if (job.layer && !job.layer->draws(box)) return;
        if (leftOut(object)) return;
        scratch.survivors.push_back(object);
    };
    std::for_each(job.first, job.end, test);
    if (job.swaying) std::for_each(objects.swaying.begin(), objects.swaying.end(), test);
    if (job.movingOnly || job.layer) return;
    batch.culledFixedSerial = objects.fixedSerial;
    batch.fixedPlaces       = FNV1A_OFFSET_BASIS;
    batch.fixedSurvivors.clear();
    for (const uint32_t object : scratch.survivors) {
        if (!objects.draws[object].fixed) break;
        batch.fixedPlaces = signMatrix(objects.models[object], batch.fixedPlaces);
        batch.fixedSurvivors.push_back(object);
    }
}

void GLShadowPlan::signSurvivors(
    ShadowCasterBatch& batch,
    CullScratch& scratch,
    const CullJob& job
) const {
    const RenderObjects& objects = *m_cullView->objects;

    uint64_t signature = signMatrix(job.viewProjection, batch.fixedPlaces);
    bool sign = !job.layer || job.layer->movers;
    GLCasterLook look;
    scratch.grouped.clear();
    for (const uint32_t object : scratch.survivors) {
        const ObjectDraw& draw = objects.draws[object];
        const MeshHandle& mesh = meshFor(job, object);
        look.follow(mesh, draw.material, *m_cullMirror);
        Kind kind = Kind::Static;
        if (look.shape && look.shape->isSkinned()) kind = draw.skinCount > 0 ? Kind::Posed : Kind::Skinned;
        scratch.grouped.push_back({groupOf(kind, look.cut ? draw.material.id() : 0, mesh.id()), object});

        sign = sign && kind != Kind::Posed && !objects.swaysNow(object);
        if (!sign) continue;
        signature = fnv1a64Words(&look.drawn, 1, signature);
        // Where the fixed ones stand was hashed as they were collected.
        if (draw.fixed) continue;
        signature = signMatrix(objects.models[object], signature);
    }
    // A hash that happens to land on zero moves off it.
    batch.signature = sign ? std::max<uint64_t>(signature, 1) : 0;
}

const MeshHandle& GLShadowPlan::meshFor(const CullJob& job, uint32_t object) const {
    const RenderObjects& objects = *m_cullView->objects;
    return job.layer ? objects.meshAt(object, job.layer->levelsAt) : objects.draws[object].mesh;
}

void GLShadowPlan::groupSurvivors(ShadowCasterBatch& batch, CullScratch& scratch, const CullJob& job) const {
    std::vector<Grouped>& casters = scratch.grouped;
    uint64_t apart = 0;  // the bits any two groups differ in
    for (const Grouped& caster : casters) apart |= caster.group ^ casters.front().group;
    scratch.sorted.resize(casters.size());
    for (uint32_t shift = 0; shift < 64; shift += 8) {
        if ((apart >> shift & 0xFFu) == 0) continue;
        std::array<uint32_t, 256> places{};
        for (const Grouped& caster : casters) ++places[caster.group >> shift & 0xFFu];
        uint32_t running = 0;
        for (uint32_t& place : places) running += std::exchange(place, running);
        for (const Grouped& caster : casters) scratch.sorted[places[caster.group >> shift & 0xFFu]++] = caster;
        casters.swap(scratch.sorted);
    }

    batch.order.clear();
    batch.runs.clear();
    const Grouped* last = nullptr;
    for (const Grouped& caster : casters) {
        if (!last || caster.group != last->group) {
            const auto first = static_cast<uint32_t>(batch.order.size());
            batch.runs.push_back({first, 0, kindOf(caster.group) == Kind::Posed, meshFor(job, caster.object)});
        }
        ++batch.runs.back().count;
        batch.order.push_back(caster.object);
        last = &caster;
    }
}

void GLShadowPlan::cullCasters(const RenderView& view, const GLAssetMirror& mirror) {
    PROFILE_SCOPE("Shadow/Cull");
    const RenderObjects& objects = *view.objects;

    m_batches2D.resize(m_jobs2D.size());
    m_batchesCube.resize(m_jobsCube.size() * 6);
    m_layerBatches.resize(m_sunLayers.jobs().size());

    const bool moves = objects.casterCount > objects.fixedCasterCount || !objects.swaying.empty();
    m_data.moverCount = moves ? m_data.csmCount : 0;

    noteChanges(objects, mirror);
    markRecull(objects);
    listCubeCandidates(objects);

    // The tasks read both until finishCull().
    m_cullView   = &view;
    m_cullMirror = &mirror;
    runCull();
}

void GLShadowPlan::noteChanges(const RenderObjects& objects, const GLAssetMirror& mirror) {
    // A caster gone from the end is in no list: the count alone tells.
    const size_t casters = objects.casterCount + objects.viewmodelCasters.size();
    const bool unchanged = objects.followsOn(m_serial) && objects.changed.empty() && casters == m_casterCount
        && objects.windy == m_windy;
    const bool sameFrame = objects.serial == m_serial;
    if (!(sameFrame || unchanged) || mirror.castersRevision() != m_castersRevision) ++m_changes;
    m_serial          = objects.serial;
    m_casterCount     = casters;
    m_windy           = objects.windy;
    m_castersRevision = mirror.castersRevision();
}

void GLShadowPlan::markRecull(const RenderObjects& objects) {
    const size_t jobs2D    = m_jobs2D.size();
    const size_t cubeFaces = m_jobsCube.size() * 6;
    // Culled against the same matrix, for a tile or face of the same size.
    const auto culledAs = [&](const ShadowCasterBatch& batch, const glm::mat4& matrix, size_t task) {
        return batch.culledFor == matrix && batch.culledEdge == edgeOf(task);
    };
    // A still scene culls nothing.
    const auto reuses = [&](const ShadowCasterBatch& batch, const glm::mat4& matrix, size_t task) {
        return batch.culledAt == m_changes && culledAs(batch, matrix, task);
    };
    m_recull.assign(jobs2D + cubeFaces + m_layerBatches.size(), 1);
    for (size_t j = 0; j < jobs2D; ++j) m_recull[j] = !reuses(m_batches2D[j], m_jobs2D[j].lightVP, j);
    // A tile culled as now, with no fixed object changed since, tests only what moves.
    m_movingOnly.resize(jobs2D);
    for (size_t j = 0; j < jobs2D; ++j) {
        const ShadowCasterBatch& batch = m_batches2D[j];
        m_movingOnly[j] = culledAs(batch, m_jobs2D[j].lightVP, j)
            && batch.culledFixedSerial == objects.fixedSerial;
    }
    for (size_t face = 0; face < cubeFaces; ++face) {
        const glm::mat4& matrix = m_jobsCube[face / 6].faceVP[face % 6];
        m_recull[jobs2D + face] = !reuses(m_batchesCube[face], matrix, jobs2D + face);
    }
}

void GLShadowPlan::listCubeCandidates(const RenderObjects& objects) {
    // Serial: each light's sphere narrows the scene once for its six face culls.
    PROFILE_SCOPE("Shadow/Cull/Sphere");
    m_cubeCandidates.resize(m_jobsCube.size());
    for (size_t j = 0; j < m_jobsCube.size(); ++j) {
        const auto first = m_recull.begin() + static_cast<std::ptrdiff_t>(m_jobs2D.size() + j * 6);
        if (std::none_of(first, first + 6, [](uint8_t recull) { return recull != 0; })) continue;
        const ShadowCubeJob& job = m_jobsCube[j];
        std::vector<uint32_t>& candidates = m_cubeCandidates[j];

        candidates.clear();
        for (uint32_t i = 0; i < objects.casterCount; ++i) {
            const uint32_t object = objects.scene[i];
            if (objects.bounds[object].distanceTo(job.pos) > job.range) continue;
            candidates.push_back(object);
        }
    }
}

void GLShadowPlan::runCull() {
    // A task per tile and face, writing disjoint batches, so nothing synchronizes.
    PROFILE_SCOPE("Shadow/Cull/Fork");
    const size_t taskCount = m_recull.size();
    m_scratch.resize(taskCount);

    // One queue entry lending one task: nothing is allocated per tile or face.
    Platform::addBatch(m_cullBatch, taskCount);
}

void GLShadowPlan::cullTask(size_t task) {
    if (!m_recull[task]) return;
    PROFILE_SCOPE("Shadow/Cull/Task");
    const RenderObjects& objects = *m_cullView->objects;
    const uint32_t* casters    = objects.scene.data();
    const uint32_t* movers     = casters + objects.fixedCasterCount;
    const uint32_t* castersEnd = casters + objects.casterCount;
    const size_t jobs2D    = m_jobs2D.size();
    const size_t cubeFaces = m_jobsCube.size() * 6;

    CullJob cull;
    if (task < jobs2D) {
        const Shadow2DJob& job = m_jobs2D[task];
        cull.movingOnly     = !job.underSun() && m_movingOnly[task];
        cull.first          = job.underSun() || cull.movingOnly ? movers : casters;
        cull.end            = castersEnd;
        if (job.casters == TileCasters::Viewmodel) {
            cull.first     = objects.viewmodelCasters.data();
            cull.end       = cull.first + objects.viewmodelCasters.size();
            cull.everySize = true;
        }
        cull.swaying        = job.casters == TileCasters::Movers;
        cull.viewProjection = job.lightVP;
        cull.edge           = edgeOf(task);
        cull.underSun       = job.underSun();
        cullInto(m_batches2D[task], m_scratch[task], cull);
        return;
    }
    if (task >= jobs2D + cubeFaces) {
        const size_t rect = task - jobs2D - cubeFaces;
        const SunLayerJob& job = m_sunLayers.jobs()[rect];
        cull.first          = job.movers ? movers : casters;
        cull.end            = job.movers ? castersEnd : movers;
        cull.viewProjection = job.lightVP;
        cull.edge           = job.rect.height;
        cull.underSun       = true;
        cull.layer          = &job;
        cullInto(m_layerBatches[rect], m_scratch[task], cull);
        return;
    }
    // The flat cube-batch index, six per job, as batchCube(job, face) reads it.
    const size_t cubeBatch = task - jobs2D;
    const std::vector<uint32_t>& candidates = m_cubeCandidates[cubeBatch / 6];
    cull.first          = candidates.data();
    cull.end            = candidates.data() + candidates.size();
    cull.viewProjection = m_jobsCube[cubeBatch / 6].faceVP[cubeBatch % 6];
    cull.edge           = edgeOf(task);
    cullInto(m_batchesCube[cubeBatch], m_scratch[task], cull);
}

uint32_t GLShadowPlan::edgeOf(size_t task) const {
    return task < m_jobs2D.size() ? m_tileSizes[m_jobs2D[task].slot] : SHADOW_CUBE_RES;
}

void GLShadowPlan::finishCull() {
    Platform::waitForBatch(m_cullBatch);
}

void GLShadowPlan::fitSun(
    const RenderView& view,
    const GLAssetMirror& mirror,
    const LightData& light,
    uint32_t lightIndex,
    uint32_t& next2D
) {
    static_assert(NUM_CASCADES <= 4, "The cascade splits are one vec4");
    constexpr uint32_t N = NUM_CASCADES;
    // One set of cascades, for the first sun; a second is not counted as refused.
    if (m_sunLight >= 0) return;
    if (next2D + N > MAX_SHADOW_CASTERS_2D) {
        ++m_refused;
        return;
    }
    m_sunLight = static_cast<int>(lightIndex);

    m_data.csmBase  = static_cast<int>(next2D);
    m_data.csmCount = static_cast<int>(N);

    // How far from the eye each cascade reaches, logarithmic from CASCADE_NEAR. From the eye, so a turn moves nothing.
    const float nearest = std::max(view.camera.zNear, 0.01f);
    const float sunFar  = std::max(nearest + 1.0f, std::min(view.camera.zFar, light.shadowDistance));
    const float anchor  = std::clamp(CASCADE_NEAR, nearest, sunFar);

    SunLayerFit sun;
    sun.dir  = glm::normalize(light.direction);
    sun.eye  = m_eye;
    sun.edge = GLShadowAtlas::sunLayerResolution(m_tileRes);
    const float widened = GLSunLayerCache::widening(sun.edge);
    for (uint32_t c = 0; c < N; ++c) {
        const float share = static_cast<float>(c + 1) / static_cast<float>(N);
        const float reach = c + 1 == N ? sunFar : anchor * std::pow(sunFar / anchor, share);
        m_data.cascadeSplits[static_cast<int>(c)] = reach;
        sun.halfWidths[c] = reach * widened;
        fitMovers(light, sun.halfWidths[c], next2D);
    }
    m_sunLayers.fit(sun, *view.objects, mirror, m_data);
    m_lightSlot[lightIndex] = m_data.csmBase;  // any >= 0 flags "this light has a shadow"
    m_viewmodelShaded       = m_sunShines && !view.objects->viewmodelCasters.empty();
}

void GLShadowPlan::fitMovers(const LightData& light, float halfWidth, uint32_t& next2D) {
    const uint32_t  slot  = next2D++;
    const float     texel = 2.0f * halfWidth / static_cast<float>(m_tileRes);
    const glm::vec3 dir   = glm::normalize(light.direction);

    // Snapped to its texels, so what stands still under a moving eye keeps its edges.
    const glm::mat4 toLight = glm::lookAt(glm::vec3(0.0f), dir, Math::stableUp(dir));
    const glm::vec3 eye     = glm::vec3(toLight * glm::vec4(m_eye, 1.0f));
    const glm::vec2 center  = glm::floor(glm::vec2(eye) / texel) * texel;

    // Pulled back to catch what stands sunward of the eye; nearer than that flattens onto the plane.
    const float along = -eye.z;
    const float depth = 3.0f * halfWidth;
    const float zNear = along - 2.0f * halfWidth;

    const glm::mat4 lightVP = glm::ortho(
        center.x - halfWidth,
        center.x + halfWidth,
        center.y - halfWidth,
        center.y + halfWidth,
        zNear,
        zNear + depth
    ) * toLight;

    m_tileSizes.push_back(m_tileRes);
    const float filter = filterOf(m_soft, light);
    m_data.s2d[slot] = Shadow2DGPU::orthographic(lightVP, texel, 2.0f * halfWidth, depth, filter);

    const glm::vec2 half = glm::vec2(0.5f * static_cast<float>(m_tileRes));
    const glm::vec2 grid = glm::round(center / texel) - half;
    if (m_sunShines) m_jobs2D.push_back({lightVP, slot, TileCasters::Movers, grid});
}

void GLShadowPlan::fitViewmodel(const LightData& light, const RenderObjects& objects, uint32_t slot) {
    // From the eye, near which they are held: a far world costs the fit no precision.
    const glm::vec3 dir = glm::normalize(light.direction);
    const glm::mat4 toLight = glm::lookAt(m_eye, m_eye + dir, Math::stableUp(dir));
    Math::AABB box = Math::AABB::empty();
    for (const uint32_t object : objects.viewmodels) {
        box.expand(Math::transform(toLight, objects.bounds[object]));
    }
    const glm::vec3 span = box.max - box.min;
    const float across   = std::max(span.x, span.y);
    if (across <= 0.0f) return;

    const uint32_t size = viewmodelTileSize();
    const float texel   = across / (static_cast<float>(size) - 2.0f * SHADOW_RIM);
    const float width   = texel * static_cast<float>(size);
    // Its own width past them at both ends, far more than a lookup slides or leans, so a caster flattened onto the near plane still shades them.
    const float half  = 0.5f * width;
    const float depth = span.z + 2.0f * width;
    const glm::vec3 nearest = {glm::vec2(box.center()), box.max.z + width};
    const glm::mat4 lightVP = glm::ortho(-half, half, -half, half, 0.0f, depth)
        * glm::translate(glm::mat4(1.0f), -nearest) * toLight;

    m_tileSizes.push_back(size);
    m_data.s2d[slot]     = Shadow2DGPU::orthographic(lightVP, texel, width, depth, filterOf(m_soft, light));
    m_data.viewmodelSlot = static_cast<int>(slot);
    m_jobs2D.push_back({lightVP, slot, TileCasters::Viewmodel});
}

void GLShadowPlan::fitSpot(const LightData& light, uint32_t lightIndex, uint32_t& next2D) {
    if (next2D >= MAX_SHADOW_CASTERS_2D) {
        ++m_refused;
        return;
    }
    const uint32_t slot = next2D++;

    const glm::vec3 dir = glm::normalize(light.direction);
    const glm::vec3 up  = Math::stableUp(dir);

    const float range = shadowRange(light);
    const float fov   = spotMapFov(light);

    const glm::mat4 lView   = glm::lookAt(light.position, light.position + dir, up);
    const glm::mat4 lProj   = glm::perspective(fov, 1.0f, SHADOW_NEAR, range);
    const glm::mat4 lightVP = lProj * lView;

    // texel: the world texel at the range, for the normal-offset bias; the shader takes it to the receiver's own distance.
    const float tanHalfFov = std::tan(fov * 0.5f);
    const bool shares = m_viewmodelShaded && next2D == MAX_SHADOW_CASTERS_2D;
    const uint32_t size = spotTileSize(light, range, shares ? viewmodelTileSize() : m_tileRes);
    const float texel = 2.0f * range * tanHalfFov / static_cast<float>(size);
    m_tileSizes.push_back(size);
    m_spotTilesNext.push_back({light.entitySlot, size});

    Shadow2DGPU& e = m_data.s2d[slot];
    e.lightVP = lightVP;
    e.params  = glm::vec4(Light::SHADOW_BIAS, texel, range, 0.0f);
    e.shape   = glm::vec4(Light::SHADOW_NORMAL_BIAS, SHADOW_NEAR, tanHalfFov, 0.0f);
    m_jobs2D.push_back({lightVP, slot, TileCasters::Scene});

    m_lightSlot[lightIndex] = static_cast<int>(slot);
}

uint32_t GLShadowPlan::spotTileSize(const LightData& light, float range, uint32_t largest) const {
    // The cone's bounding sphere: around its middle when narrow, around its cap's center when wide.
    const glm::vec3 dir  = glm::normalize(light.direction);
    const float     cosA = std::cos(light.outerConeAngle);
    const float     sinA = std::sin(light.outerConeAngle);
    float           radius;
    glm::vec3       center;
    if (cosA > glm::one_over_root_two<float>()) {
        radius = range / (2.0f * cosA);
        center = light.position + dir * radius;
    } else {
        radius = range * sinA;
        center = light.position + dir * (range * cosA);
    }

    // The pixels its diameter covers; all of the largest tile for an eye inside it.
    const float distance = glm::length(center - m_eye);
    float pixels = std::numeric_limits<float>::max();
    if (m_orthographic) {
        pixels = 2.0f * radius * m_focalPixels;
    } else if (distance > radius) {
        pixels = 2.0f * radius / std::sqrt(distance * distance - radius * radius) * m_focalPixels;
    }
    const float    texels = pixels * SPOT_TEXELS_PER_PIXEL;
    const float    wanted = std::min(texels, static_cast<float>(largest));
    const uint32_t texel  = static_cast<uint32_t>(std::ceil(std::fmax(wanted, 1.0f)));
    const uint32_t size   = std::clamp(glm::ceilPowerOfTwo(texel), SHADOW_ATLAS_MIN_TILE_RES, largest);

    const auto last = std::find_if(m_spotTiles.begin(), m_spotTiles.end(), [&](const SpotTile& tile) {
        return tile.entitySlot == light.entitySlot;
    });
    if (last != m_spotTiles.end() && size < last->size && last->size <= largest
        && texels > SPOT_SHRINK_BELOW * static_cast<float>(last->size)) {
        return last->size;
    }
    return size;
}

void GLShadowPlan::placeTiles(const GLShadowAtlas& atlas) {
    for (const Shadow2DJob& job : m_jobs2D) m_data.s2d[job.slot].atlas = atlas.tileUV(job.slot);
}

void GLShadowPlan::fitPoint(const LightData& light, uint32_t lightIndex, uint32_t& nextCube) {
    if (nextCube >= MAX_SHADOW_CASTERS_CUBE) {
        ++m_refused;
        return;
    }
    const uint32_t slot = nextCube++;

    const float range    = shadowRange(light);
    const glm::mat4 proj = glm::perspective(glm::radians(90.0f), 1.0f, SHADOW_NEAR, range);

    ShadowCubeJob job;
    job.pos   = light.position;
    job.range = range;
    job.slot  = slot;
    for (int f = 0; f < 6; ++f) {
        job.faceVP[f] = proj * Vkm::OpenGL::cubeFaceView(f, light.position);
    }
    m_jobsCube.push_back(job);

    m_lightSlot[lightIndex] = static_cast<int>(slot);
}

void GLShadowPlan::uploadAndBind() {
    m_block.send(m_data);
    m_block.bind(GL_UNIFORM_BUFFER, GLBindings::UBOBindingPoints::SHADOW);
}

} // namespace Vkm::Engine
