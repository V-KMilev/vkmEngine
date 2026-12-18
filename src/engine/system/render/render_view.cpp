#define VKM_LOG_CATEGORY "RENDER"

#include "system/render/render_view.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <utility>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include "vkm_log/assert.h"
#include "vkm_log/logger.h"

#include "base/math/aabb.h"
#include "base/math/frustum.h"
#include "base/math/rotation.h"
#include "ecs/scene.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/component/effect/decal.h"
#include "ecs/component/light/irradiance_volume.h"
#include "ecs/component/light/light.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/render/outline.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/light/reflection_probe.h"
#include "ecs/settings/environment.h"
#include "core/frame/water/water_data.h"
#include "core/frame_context.h"
#include "core/frame/hidden_set.h"
#include "core/frame/pose_buffer.h"
#include "core/frame/live_particles.h"
#include "core/frame/visibility.h"
#include "system/render/render_limits.h"

#include "base/profiler.h"

namespace Vkm::Engine {

namespace {

void buildLights(RenderView& view, const Scene& scene, const HiddenSet* hidden) {
    PROFILE_SCOPE("RenderView::buildLights");
    view.lists.lights.clear();
    view.lists.lights.reserve(scene.count<Light>());
    view.lists.keyIndex.reset();

    const EntityId key = findKeyLight(scene);
    scene.forEach<Light, Transform>([&](EntityId id, const Light& light, const Transform& transform) {
        if (isHidden(hidden, id)) return;

        const glm::vec3 position = resolvedWorldPosition(scene, id, transform);
        const glm::quat rotation = resolvedWorldRotation(scene, id, transform);

        LightData data{};
        data.type       = light.type;
        data.entitySlot = id.slot();
        data.color      = light.color;
        data.intensity  = light.intensity;
        data.wave       = flickerWave(light, view.worldSeconds, id.slot());
        data.position   = position;
        data.direction  = Math::computeForward(rotation);

        data.radius         = light.radius;
        data.innerConeAngle = light.innerConeAngle;
        data.outerConeAngle = light.outerConeAngle;

        data.inCaptures     = light.inCaptures;
        data.shadows        = light.shadows;
        data.shadowDistance = light.shadowDistance;
        data.shadowPriority = light.shadowPriority;
        // Held to 45 degrees of radius: the tangent the disc is sized by diverges at 90.
        data.sourceRadius = light.type == LightType::Directional
            ? std::clamp(light.sourceRadius, 0.0f, glm::quarter_pi<float>())
            : std::max(light.sourceRadius, 0.0f);

        if (id == key) view.lists.keyIndex = static_cast<uint32_t>(view.lists.lights.size());
        view.lists.lights.push_back(data);
    });
}

// The kept stay in gathered order, as an order by distance would move the digest of every bake that reads them.
void limitLights(RenderView& view) {
    std::vector<LightData>& lights = view.lists.lights;
    if (lights.size() <= Config::MAX_LIGHTS) return;

    const auto rank = [&](size_t i) {
        if (view.lists.keyIndex == i) return -3.0f;
        if (lights[i].type == LightType::Directional) return -2.0f;
        if (lights[i].shadows == LightShadows::Baked) return -1.0f;
        return std::max(glm::distance(view.camera.position, lights[i].position) - lights[i].radius, 0.0f);
    };
    std::vector<std::pair<float, size_t>> order(lights.size());
    for (size_t i = 0; i < lights.size(); ++i) order[i] = {rank(i), i};
    std::sort(order.begin(), order.end());
    std::vector<size_t> keptAt(Config::MAX_LIGHTS);
    for (size_t k = 0; k < keptAt.size(); ++k) keptAt[k] = order[k].second;
    std::sort(keptAt.begin(), keptAt.end());

    std::vector<LightData> kept;
    kept.reserve(keptAt.size());
    std::optional<uint32_t> key;
    for (const size_t at : keptAt) {
        if (view.lists.keyIndex == at) key = static_cast<uint32_t>(kept.size());
        kept.push_back(lights[at]);
    }
    view.lists.keyIndex = key;

    static std::atomic<bool> s_said{false};
    if (!s_said.exchange(true)) {
        LOG_WARNING(
            "%zu lights in a frame, past the %u it lights: those farthest from the eye are left out, "
            "never the key light, a directional one or one a lightmap bakes",
            lights.size(),
            Config::MAX_LIGHTS
        );
    }
    lights = std::move(kept);
}

void buildProbes(RenderView& view, const Scene& scene) {
    view.lists.probes.clear();

    scene.forEach<ReflectionProbe, Transform>(
        [&](EntityId id, const ReflectionProbe& probe, const Transform& transform) {
            const glm::vec3 position = resolvedWorldPosition(scene, id, transform);
            view.lists.probes.push_back({
                position,
                probe.halfExtents,
                probe.falloff,
                id.slot()
            });
        }
    );
}

void buildDecals(RenderView& view, const Scene& scene, const HiddenSet* hidden) {
    PROFILE_SCOPE("RenderView::buildDecals");
    std::vector<DecalData>& decals = view.lists.decals;
    decals.clear();

    const Math::Frustum seen = Math::extractFrustum(view.camera.viewProjection);
    const Math::AABB    box{glm::vec3(-0.5f), glm::vec3(0.5f)};
    scene.forEach<Decal, Transform>([&](EntityId id, const Decal& decal, const Transform& transform) {
        if (isHidden(hidden, id)) return;

        const glm::mat4 model = resolvedWorldMatrix(scene, id, transform);
        if (!Math::frustumIntersectsAABB(seen, Math::transform(model, box))) return;
        const glm::vec4 tint(decal.color, decal.opacity);
        decals.push_back({model, glm::inverse(model), decal.material, tint, decal.angleFade});
    });
    // Stable, so decals of one material still overlap in the order the scene holds them.
    std::stable_sort(decals.begin(), decals.end(), [](const DecalData& a, const DecalData& b) {
        return a.material.id() < b.material.id();
    });
}

void buildOutlines(RenderView& view, const Scene& scene, const Visibility& visibility) {
    view.lists.outlines.clear();
    const SparseSet<Mesh>* meshes = scene.storage<Mesh>();
    if (!meshes || scene.count<Outline>() == 0) return;

    PROFILE_SCOPE("RenderView::buildOutlines");
    const std::vector<uint32_t>& seen = visibility.objects.visible;
    scene.forEach<Outline>([&](EntityId id, const Outline& outline) {
        if (!outline.enabled || !meshes->contains(id.slot())) return;
        // An object is its Mesh's place in storage past the terrains' objects; the eye's list holds them in that order.
        const uint32_t object = visibility.meshFirst + meshes->indexOf(id.slot());
        if (object >= visibility.entities.size() || visibility.entities[object] != id) return;
        if (!std::binary_search(seen.begin(), seen.end(), object)) return;
        view.lists.outlines.push_back({object, outline.color, outline.width, outline.throughWalls});
    });
}

float lifeOf(const Particle& p) { return p.lifetime > 0.0f ? p.age / p.lifetime : 1.0f; }

void addParticleLight(
    RenderView& view,
    EntityId id,
    const ParticleEmitter& emitter,
    const std::vector<Particle>& live
) {
    const auto alphaOf = [&](const Particle& p) { return std::max(emitter.color.at(lifeOf(p)).a, 0.0f); };
    float shine = 0.0f;
    glm::vec3 middle(0.0f);
    for (const Particle& p : live) {
        shine  += alphaOf(p);
        middle += p.position * alphaOf(p);
    }
    if (shine <= 0.0f) return;
    middle /= shine;
    float spread = 0.0f;
    for (const Particle& p : live) {
        const glm::vec3 off = p.position - middle;
        spread += glm::dot(off, off) * alphaOf(p);
    }

    LightData light{};
    light.type         = LightType::Point;
    light.entitySlot   = id.slot();
    light.color        = emitter.lightColor;
    light.intensity    = emitter.lightIntensity * shine;
    light.position     = middle;
    light.direction    = glm::vec3(0.0f, -1.0f, 0.0f);
    light.radius       = std::max(emitter.lightRadius, 0.01f);
    light.sourceRadius = std::min(std::sqrt(spread / shine), 0.5f * light.radius);
    light.inCaptures   = false;
    view.lists.lights.push_back(light);
}

template <typename Item>
Math::AABB boxOf(const std::vector<Item>& items, size_t first) {
    Math::AABB box = Math::AABB::empty();
    for (size_t i = first; i < items.size(); ++i) box.expand(Item::boundsOf(items[i]));
    return box;
}

struct EmitterLook {
    const ParticleEmitter& emitter;
    float                  texture   = 0.0f;   ///< Its texture, as ParticleData::params.z.
    float                  normalMap = 0.0f;   ///< An alpha billboard's normal map, as ParticleData::uvNext.w.
    float                  extra     = 0.0f;   ///< As ParticleData::trail.w.
    bool                   viewmodel = false;  ///< On the viewmodel layer: drawn through another projection, so never culled by the eye's view.

    float sizeOf(const Particle& p) const { return p.size * emitter.sizeOverLife.at(lifeOf(p)); }

    glm::vec4 colorOf(const Particle& p) const {
        const glm::vec4 c = emitter.color.at(lifeOf(p));
        return glm::vec4(glm::vec3(c) * std::max(emitter.intensity, 0.0f), c.a);
    }
};

float textureSlot(std::vector<TextureHandle>& textures, const TextureHandle& texture) {
    if (!texture) return 0.0f;
    const auto  found = std::find(textures.begin(), textures.end(), texture);
    const float place = static_cast<float>(found - textures.begin()) + 1.0f;
    if (found == textures.end()) textures.push_back(texture);
    return place;
}

EmitterLook lookOf(std::vector<TextureHandle>& textures, const ParticleEmitter& emitter, bool viewmodel) {
    const bool alpha = emitter.blend == ParticleBlend::Alpha;
    const float distortion = emitter.blend == ParticleBlend::Distortion ? emitter.distortion : 0.0f;
    EmitterLook look{emitter};
    look.texture   = textureSlot(textures, emitter.texture);
    look.normalMap = alpha ? textureSlot(textures, emitter.normalMap) : 0.0f;
    look.extra     = alpha ? emitter.emission : distortion;
    look.viewmodel = viewmodel;
    return look;
}

// A point on the one before it has no direction to widen across, and is left out.
void addTrail(
    std::vector<StripPoint>& points,
    std::vector<ParticleStrip>& strips,
    const EmitterLook& look,
    const Particle& p,
    const glm::vec3* trail
) {
    ParticleStrip strip;
    strip.first   = static_cast<uint32_t>(points.size());
    strip.texture = look.texture;
    const glm::vec4 style(look.emitter.softness, look.extra, look.viewmodel ? 1.0f : 0.0f, 0.0f);
    const auto add = [&](const glm::vec3& at, float width, const glm::vec4& color, float along) {
        const bool onLast = points.size() > strip.first
            && glm::length(glm::vec3(points.back().positionWidth) - at) < 1e-5f;
        if (!onLast) points.push_back(
            {glm::vec4(at, width), color, glm::vec4(along, 0.0f, 0.0f, 0.0f), style}
        );
    };

    const float     width = look.sizeOf(p);
    const glm::vec4 color = look.colorOf(p);
    const float     count = static_cast<float>(p.trailCount);
    add(p.position, width, color, 0.0f);
    for (uint32_t k = 0; k < p.trailCount; ++k) {
        const float along = (static_cast<float>(k) + 1.0f) / count;
        const float left  = 1.0f - along;
        add(trail[k], width * left, {glm::vec3(color), color.a * left}, along);
    }

    strip.count = static_cast<uint32_t>(points.size()) - strip.first;
    if (strip.count < 2) {
        points.resize(strip.first);
        return;
    }
    const float last = static_cast<float>(strip.first + strip.count - 1);
    for (uint32_t i = strip.first; i < points.size(); ++i) {
        points[i].params.y = static_cast<float>(strip.first);
        points[i].params.z = last;
    }
    strips.push_back(strip);
}

void addTrails(
    RenderView& view,
    const EmitterLook& look,
    const LiveParticles::Pool& pool,
    const Math::Frustum& seen
) {
    const std::vector<Particle>& live = pool.particles;
    // A pool not yet stepped since it turned to trails holds none.
    if (pool.trails.size() != live.size() * LiveParticles::TRAIL_POINTS) return;

    std::vector<StripPoint>& points = view.lists.stripPoints;
    std::vector<ParticleStrip>& strips = view.lists.particlesOf(look.emitter.blend).strips;
    const size_t firstPoint = points.size();
    const size_t firstStrip = strips.size();
    for (size_t i = 0; i < live.size(); ++i) addTrail(points, strips, look, live[i], pool.trailOf(i));
    if (!look.viewmodel && !Math::frustumIntersectsAABB(seen, boxOf(points, firstPoint))) {
        points.resize(firstPoint);
        strips.resize(firstStrip);
    }
}

void addBillboards(
    RenderView& view,
    const EmitterLook& look,
    const LiveParticles::Pool& pool,
    const Math::Frustum& seen
) {
    const ParticleEmitter& emitter = look.emitter;
    std::vector<ParticleData>& out = view.lists.particlesOf(emitter.blend).billboards;
    const uint32_t columns = sheetSide(emitter.sheetColumns);
    const uint32_t rows    = sheetSide(emitter.sheetRows);
    const glm::vec2 frameSize(1.0f / static_cast<float>(columns), 1.0f / static_cast<float>(rows));
    const bool stretched = emitter.render == ParticleRender::Stretched;
    const float layer    = look.viewmodel ? 1.0f : 0.0f;

    // The sheet's top row first; an image loads bottom row first (decoded_image.cpp).
    const auto cornerOf = [&](uint32_t frame) {
        return glm::vec2(
            static_cast<float>(frame % columns) * frameSize.x,
            1.0f - static_cast<float>(frame / columns + 1) * frameSize.y
        );
    };
    const size_t first = out.size();
    for (const Particle& p : pool.particles) {
        const SheetFrame sheet = sheetFrameAt(emitter, p.age, p.lifetime, p.frame);
        // A streak lies along its trail, turned by nothing.
        const float angle = stretched ? 0.0f : p.angle + p.spin * p.age;
        const glm::vec3 streak = stretched ? -p.velocity * std::max(emitter.stretch, 0.0f) : glm::vec3();
        out.push_back({
            glm::vec4(p.position, look.sizeOf(p)),
            look.colorOf(p),
            glm::vec4(emitter.softness, angle, look.texture, layer),
            glm::vec4(cornerOf(sheet.frame), frameSize),
            glm::vec4(streak, look.extra),
            glm::vec4(cornerOf(sheet.next), sheet.blend, look.normalMap),
        });
    }
    if (!look.viewmodel && !Math::frustumIntersectsAABB(seen, boxOf(out, first))) out.resize(first);
}

void buildParticles(RenderView& view, const Scene& scene, const LiveParticles* particles, bool throughAnEye) {
    PROFILE_SCOPE("RenderView::buildParticles");
    for (ParticleLists& blend : view.lists.particles) {
        blend.billboards.clear();
        blend.strips.clear();
    }
    view.lists.stripPoints.clear();
    view.lists.particleTextures.clear();

    const Math::Frustum seen = Math::extractFrustum(view.camera.viewProjection);
    scene.forEach<ParticleEmitter>([&](EntityId id, const ParticleEmitter& emitter) {
        const LiveParticles::Pool* pool = particles ? particles->poolOf(id) : nullptr;
        if (!pool) return;
        // It lights what is round it whoever draws the particles: a muzzle flash lights the wall.
        if (emitter.lightIntensity > 0.0f) addParticleLight(view, id, emitter, pool->particles);
        if (pool->particles.empty() || (throughAnEye && emitter.seenBy == SeenBy::AllButEye)) return;

        const bool viewmodel   = throughAnEye && emitter.seenBy == SeenBy::Viewmodel;
        const EmitterLook look = lookOf(view.lists.particleTextures, emitter, viewmodel);
        if (emitter.render == ParticleRender::Trail) addTrails(view, look, *pool, seen);
        else                                         addBillboards(view, look, *pool, seen);
    });
}

void buildIrradianceVolume(RenderView& view, const Scene& scene) {
    view.lists.irradianceVolume.reset();

    const EntityId id = findIrradianceVolume(scene);
    if (!id) return;

    const IrradianceVolume& volume = scene.get<IrradianceVolume>(id);
    const Transform& transform     = scene.get<Transform>(id);

    // Clamped: the backend sizes the volume's textures from these.
    const glm::uvec3 res = IrradianceVolume::clampedResolution(volume);
    view.lists.irradianceVolume = IrradianceVolumeData{
        resolvedWorldPosition(scene, id, transform),
        volume.halfExtents,
        res.x,
        res.y,
        res.z,
        volume.intensity,
        volume.blendDistance
    };
}

} // namespace

void RenderView::SceneLists::clear() {
    // Every member named, so one added stops compiling here until it is emptied too.
    auto& [
        sceneLights,
        key,
        sceneProbes,
        sceneDecals,
        sceneOutlines,
        sceneParticles,
        points,
        textures,
        volume,
        sceneWaves,
        palette
    ] = *this;
    sceneLights.clear();
    key.reset();
    sceneProbes.clear();
    sceneDecals.clear();
    sceneOutlines.clear();
    for (ParticleLists& blend : sceneParticles) {
        blend.billboards.clear();
        blend.strips.clear();
    }
    points.clear();
    textures.clear();
    volume.reset();
    sceneWaves = {};
    palette    = nullptr;
}

void RenderView::build(const Scene& scene, const FrameProducts& products) {
    PROFILE_SCOPE("RenderView::build");
    VKM_ASSERT(products.visibility, "RenderView::build runs after the cull has published its Visibility");
    const Visibility& visibility = *products.visibility;

    // Before the no-camera early-out: a world replaced while unrendered must still reach downstream caches.
    environment = &scene.environment();
    worldEpoch  = scene.epoch();

    // These draw without a camera too.
    ui      = products.ui;
    cover   = products.cover;
    splash  = products.splash;
    loading = products.loading;

    // The cull publishes empty lists without a camera, so this is never stale.
    objects = &visibility.objects;

    if (!visibility.hasCamera) {
        // The camera keeps its last value: passes read it, and a zeroed one is singular.
        hasCamera = false;
        lists.clear();
        return;
    }

    hasCamera = true;
    camera    = visibility.camera;
    buildLights(*this, scene, products.hidden);
    buildProbes(*this, scene);
    buildDecals(*this, scene, products.hidden);
    buildOutlines(*this, scene, visibility);
    buildParticles(*this, scene, products.particles, static_cast<bool>(visibility.cameraEntity));
    limitLights(*this);
    buildIrradianceVolume(*this, scene);
    const WaterData* water = scene.findState<WaterData>();
    lists.waves = water ? water->waves() : WaveFrame{};

    // A buffer holding no slices posed nothing, so it is passed on as null.
    const PoseBuffer* poses = products.poses;
    lists.skinMatrices = (poses && !poses->slices().empty()) ? &poses->palette() : nullptr;
}

} // namespace Vkm::Engine
