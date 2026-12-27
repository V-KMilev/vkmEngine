#define VKM_LOG_CATEGORY "WATER"

#include "system/water/water_system.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include "vkm_log/logger.h"

#include "core/clock.h"
#include "base/math/aabb.h"
#include "base/profiler.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/component/physics/buoyancy.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/landscape/water.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/settings/environment.h"
#include "ecs/settings/physics_settings.h"
#include "ecs/scene.h"
#include "core/frame/water/iced_water.h"
#include "core/frame/water/swell.h"
#include "core/frame/weather/weather_data.h"
#include "net/net_session.h"
#include "vkm_platform/threading/thread_pool.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "core/frame/body_pose.h"

namespace Vkm::Engine {

namespace {

constexpr float MIN_REACH    = 0.01f;  ///< The least that a box reaches below its middle, in meters.
constexpr float EDGE_ON_SQ   = 1e-6f;  ///< A triangle whose unit normal has at most this upward part, squared, stands upright. It covers no cell.
constexpr float ICE_BEARS    = 4.0f;   ///< The share of its depth that what floats is borne up each second as the ice closes, so that it lies on the ice and not in it.
constexpr float ICE_GATHERS  = 0.8f;   ///< The share of IcedWater::CLOSED from which on it is.
constexpr float CALM_DAMPING = 0.5f;   ///< How strongly the water calms a floating body's bobbing and rocking, as a share of critical damping.

// A floating body as the water sees it: the box around its collider.
struct FloatingBox {
    glm::vec3 middle;  ///< In the world.
    glm::vec3 lever;   ///< From the body's origin to its middle.
    glm::mat3 axes;    ///< Its own, in the world.
    glm::vec3 half;    ///< Half its size along each of its axes.
    float     reach;   ///< How far it reaches below its middle.
};

FloatingBox boxOf(Scene& scene, EntityId id, const Transform& transform, const Collider& shape) {
    const BodyPose pose = worldPoseOf(scene, id, transform);
    const Physics::AABB bounds = colliderLocalBounds(scene, id, shape);
    FloatingBox box;
    box.half   = 0.5f * (bounds.max - bounds.min);
    box.middle = pose.position + pose.rotation * (0.5f * (bounds.min + bounds.max));
    box.lever  = box.middle - pose.position;
    box.axes   = glm::mat3_cast(pose.rotation);
    box.reach  = 0.0f;
    for (int i = 0; i < 3; ++i) box.reach += glm::abs(box.axes[i].y) * box.half[i];
    box.reach = glm::max(box.reach, MIN_REACH);
    return box;
}

// The water's surface under a floating body.
struct WaterPlane {
    float     height = 0.0f;                ///< Over the body's middle, in the world.
    glm::vec3 normal = {0.0f, 1.0f, 0.0f};  ///< Unit, up.
};

// Fitted by least squares to where @p waves carry the water resting under the box's middle and its eight corners, the middle weighed as the corners together. So along each of the box's axes the points weigh as by the trapezoid rule, and a wave as long as the box lifts it by its mean, not by a crest at each corner. Every corner counts, so no face is picked and the plane turns smoothly with the box. The waves go on past the water's edge, so a corner over land changes nothing.
WaterPlane planeUnder(const WaveSurface& waves, float share, float rest, const FloatingBox& box) {
    // Weighted sums of the points, about the middle and the rest.
    float total = 0.0f;
    glm::vec3 sum(0.0f);
    float     xx = 0.0f;
    float     xz = 0.0f;
    float     zz = 0.0f;
    float     xy = 0.0f;
    float     zy = 0.0f;
    const auto add = [&](const glm::vec3& off, float weight) {
        const glm::vec3 moved = waves.displacement({box.middle.x + off.x, box.middle.z + off.z}, share);
        const glm::vec3 point(off.x + moved.x, moved.y, off.z + moved.z);
        total += weight;
        sum   += weight * point;
        xx    += weight * point.x * point.x;
        xz    += weight * point.x * point.z;
        zz    += weight * point.z * point.z;
        xy    += weight * point.x * point.y;
        zy    += weight * point.z * point.y;
    };
    constexpr int CORNERS = 8;
    add(glm::vec3(0.0f), static_cast<float>(CORNERS));
    for (int corner = 0; corner < CORNERS; ++corner) {
        const glm::vec3 step(corner & 1 ? 1.0f : -1.0f, corner & 2 ? 1.0f : -1.0f, corner & 4 ? 1.0f : -1.0f);
        add(box.axes * (box.half * step), 1.0f);
    }
    const glm::vec3 mean = sum / total;
    const float sxx = xx / total - mean.x * mean.x;
    const float sxz = xz / total - mean.x * mean.z;
    const float szz = zz / total - mean.z * mean.z;
    const float sxy = xy / total - mean.x * mean.y;
    const float szy = zy / total - mean.z * mean.y;
    const float det = sxx * szz - sxz * sxz;
    // A box seen edge on from above has no spread to find a slope from, and lies level.
    if (!(det > 0.0f)) return {rest + mean.y, glm::vec3(0.0f, 1.0f, 0.0f)};
    const float alongX = (sxy * szz - szy * sxz) / det;
    const float alongZ = (szy * sxx - sxy * sxz) / det;
    const float height = rest + mean.y - alongX * mean.x - alongZ * mean.z;
    return {height, glm::normalize(glm::vec3(-alongX, 1.0f, -alongZ))};
}

// The water under the whole box, and how fast it turns and rises there.
struct WaterUnder {
    WaterPlane plane;
    glm::vec3  turning = glm::vec3(0.0f);  ///< In radians a second.
    float      rise    = 0.0f;             ///< In meters a second.
};

// The water body that @p entity is, among those built.
const WaterBody* bodyOf(const WaterData& waters, EntityId entity) {
    for (const WaterBody& body : waters.bodies()) {
        if (body.entity == entity) return &body;
    }
    return nullptr;
}

// @p then gives the waves of the tick before, and is asked only for a box in waves. Water without waves is the water at the middle, and keeps still. None when the box is above the most that the waves can raise the water under it over the water at its middle.
template <typename Then>
std::optional<WaterUnder> waterUnder(const WaterData& waters, const WaterSample& water, const FloatingBox& box, float dt, Then&& then) {
    const WaterBody* of = bodyOf(waters, water.body);
    WaterCell cell;
    if (!of || !(of->water.waves > 0.0f) || !of->sample(box.middle.x, box.middle.z, cell)) return WaterUnder{{water.surface, water.normal}};
    const float share = of->water.waves;
    const WaveSurface& waves = waters.waves().surface;
    if (box.middle.y - box.reach >= water.surface + 2.0f * share * waves.maxDisplacement().y) return std::nullopt;
    // Waves lie level, over the water's rest at the middle.
    const WaterPlane now    = planeUnder(waves, share, cell.height, box);
    const WaterPlane before = planeUnder(then(), share, cell.height, box);
    return WaterUnder{now, glm::cross(before.normal, now.normal) / dt, (now.height - before.height) / dt};
}

// How the water turns the box, for each unit of righting, to keep up whichever face is nearest up, as it was set down, a wide face more firmly than a narrow one. Each face pulls by the cube of how far it faces @p normal, times its area over the largest face's, so where two pull as hard their pulls cancel, and the turn passes through zero instead of flipping. A box without area has no face to keep.
glm::vec3 leanToward(const glm::vec3& normal, const FloatingBox& box) {
    const glm::vec3& half = box.half;
    const glm::vec3 area(half.y * half.z, half.x * half.z, half.x * half.y);
    const float largest = glm::max(area.x, glm::max(area.y, area.z));
    glm::vec3 lean(0.0f);
    for (int i = 0; i < 3 && largest > 0.0f; ++i) {
        const float facing = glm::dot(box.axes[i], normal);
        lean += (area[i] / largest * facing * facing * facing) * glm::cross(box.axes[i], normal);
    }
    return lean;
}

// One without area counts too.
bool edgeOn(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) {
    const glm::vec3 normal = glm::cross(b - a, c - a);
    return normal.y * normal.y <= EDGE_ON_SQ * glm::dot(normal, normal);
}

float spacingOf(const MeshAsset& mesh, const std::vector<glm::vec3>& places) {
    double across    = 0.0;
    size_t triangles = 0;
    for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
        const glm::vec3& at = places[mesh.indices[t]];
        const glm::vec3& bt = places[mesh.indices[t + 1]];
        const glm::vec3& ct = places[mesh.indices[t + 2]];
        if (edgeOn(at, bt, ct)) continue;
        const glm::vec2 a(at.x, at.z);
        const glm::vec2 b(bt.x, bt.z);
        const glm::vec2 c(ct.x, ct.z);
        const float span    = std::abs((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y));
        const float longest = std::max({glm::distance(a, b), glm::distance(b, c), glm::distance(c, a)});
        across += static_cast<double>(span / longest);
        ++triangles;
    }
    return triangles > 0 ? static_cast<float>(across / static_cast<double>(triangles)) : 0.0f;
}

struct TurnedSurface {
    std::vector<glm::vec3> places;
    std::vector<glm::vec3> runs;
};

TurnedSurface turnedSurface(const MeshAsset& mesh, const glm::mat3& turn) {
    TurnedSurface surface;
    surface.places.resize(mesh.vertices.size());
    surface.runs.resize(mesh.vertices.size());
    for (size_t v = 0; v < mesh.vertices.size(); ++v) {
        surface.places[v] = turn * mesh.vertices[v].position;
        surface.runs[v]   = turn * glm::vec3(mesh.vertices[v].tangent);
    }
    return surface;
}

struct GridBox {
    glm::vec2 corner;
    glm::vec2 extent;
};

GridBox boxOf(const std::vector<glm::vec3>& places) {
    glm::vec2 least(std::numeric_limits<float>::infinity());
    glm::vec2 most(-std::numeric_limits<float>::infinity());
    for (const glm::vec3& place : places) {
        least = glm::min(least, glm::vec2(place.x, place.z));
        most  = glm::max(most, glm::vec2(place.x, place.z));
    }
    return {least, most - least};
}

void sizeGrid(WaterBody& body, const GridBox& box, float cell) {
    body.cell    = cell;
    body.corner  = box.corner;
    body.columns = static_cast<uint32_t>(std::ceil(box.extent.x / cell)) + 1;
    body.rows    = static_cast<uint32_t>(std::ceil(box.extent.y / cell)) + 1;
    body.cells.assign(static_cast<size_t>(body.columns) * body.rows, WaterCell{});
}

int firstCell(float low, float from, float scale) {
    const float at   = (low - from) * scale;
    const int   cell = static_cast<int>(at);
    return at - static_cast<float>(cell) <= 0.5f ? cell : cell + 1;
}

int lastCell(float top, float from, float scale, uint32_t count) {
    const float at    = (top - from) * scale;
    const int   cell  = static_cast<int>(at);
    const int   round = at - static_cast<float>(cell) >= 0.5f ? cell : cell - 1;
    return std::min(round, static_cast<int>(count) - 1);
}

void layTriangle(WaterBody& body, const TurnedSurface& surface, uint32_t ia, uint32_t ib, uint32_t ic) {
    const glm::vec3& a = surface.places[ia];
    const glm::vec3& b = surface.places[ib];
    const glm::vec3& c = surface.places[ic];
    if (edgeOn(a, b, c)) return;
    const float span = (b.x - a.x) * (c.z - a.z) - (c.x - a.x) * (b.z - a.z);

    const float scale = 1.0f / body.cell;
    const int i0 = firstCell(std::min({a.x, b.x, c.x}), body.corner.x, scale);
    const int i1 = lastCell(std::max({a.x, b.x, c.x}), body.corner.x, scale, body.columns);
    const int j0 = firstCell(std::min({a.z, b.z, c.z}), body.corner.y, scale);
    const int j1 = lastCell(std::max({a.z, b.z, c.z}), body.corner.y, scale, body.rows);
    if (i0 > i1 || j0 > j1) return;
    glm::vec3 normal = glm::normalize(glm::cross(b - a, c - a));
    if (normal.y < 0.0f) normal = -normal;

    for (int j = j0; j <= j1; ++j) {
        for (int i = i0; i <= i1; ++i) {
            const float x = body.corner.x + (static_cast<float>(i) + 0.5f) * body.cell;
            const float z = body.corner.y + (static_cast<float>(j) + 0.5f) * body.cell;
            // The weights of the cell's middle in the triangle, seen from above.
            const float wb = ((x - a.x) * (c.z - a.z) - (c.x - a.x) * (z - a.z)) / span;
            const float wc = ((b.x - a.x) * (z - a.z) - (x - a.x) * (b.z - a.z)) / span;
            const float wa = 1.0f - wb - wc;
            if (wa < 0.0f || wb < 0.0f || wc < 0.0f) continue;
            const float  height = wa * a.y + wb * b.y + wc * c.y;
            const size_t at     = static_cast<size_t>(j) * body.columns + static_cast<size_t>(i);
            WaterCell&   cell   = body.cells[at];
            if (cell.wet && cell.height >= height) continue;
            const glm::vec3 run    = wa * surface.runs[ia] + wb * surface.runs[ib] + wc * surface.runs[ic];
            const float     length = glm::length(run);
            cell.wet    = true;
            cell.height = height;
            cell.normal = normal;
            cell.along  = length > 0.0f ? run / length : glm::vec3(0.0f);
        }
    }
}

// A triangle that covers no cell's middle loses its water.
bool wetAtMiddle(const WaterBody& body, const TurnedSurface& surface, uint32_t ia, uint32_t ib, uint32_t ic) {
    const glm::vec3& a = surface.places[ia];
    const glm::vec3& b = surface.places[ib];
    const glm::vec3& c = surface.places[ic];
    if (edgeOn(a, b, c)) return true;
    const glm::vec3 middle = (a + b + c) / 3.0f;
    // Inside the grid's box, because the corner is the minimum of all vertices.
    const auto i = static_cast<uint32_t>(std::max(middle.x - body.corner.x, 0.0f) / body.cell);
    const auto j = static_cast<uint32_t>(std::max(middle.z - body.corner.y, 0.0f) / body.cell);
    return i < body.columns && j < body.rows && body.cells[static_cast<size_t>(j) * body.columns + i].wet;
}

void layOut(WaterBody& body, const MeshAsset& mesh, const glm::mat4& model) {
    const glm::mat3 turn(model);
    body.turn    = turn;
    body.origin  = glm::vec3(model[3]);
    body.cells.clear();
    body.columns = 0;
    body.rows    = 0;
    body.dry     = 0;
    if (mesh.vertices.empty()) return;

    const TurnedSurface surface = turnedSurface(mesh, turn);
    const GridBox box = boxOf(surface.places);
    const float finest = std::max(
        WaterSystem::LEAST_CELL,
        std::sqrt(box.extent.x * box.extent.y / static_cast<float>(WaterSystem::MOST_CELLS))
    );
    // Halved while a triangle covers no cell's middle, so that a narrow inlet of a wide pond keeps its water.
    float cell = std::max(finest, spacingOf(mesh, surface.places));
    while (true) {
        sizeGrid(body, box, cell);
        for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
            layTriangle(body, surface, mesh.indices[t], mesh.indices[t + 1], mesh.indices[t + 2]);
        }
        body.dry = 0;
        for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
            const uint32_t* corners = &mesh.indices[t];
            if (!wetAtMiddle(body, surface, corners[0], corners[1], corners[2])) ++body.dry;
        }
        if (body.dry == 0 || cell <= finest) return;
        cell = std::max(finest, 0.5f * cell);
    }
}

} // namespace

void WaterSystem::update(FrameContext& ctx) {
    PROFILE_SCOPE("WaterSystem");
    build(ctx);
}

void WaterSystem::fixedUpdate(FrameContext& ctx) {
    PROFILE_SCOPE("WaterSystem::fixed");
    build(ctx);
    const WaterData& waters = ctx.scene.state<WaterData>();
    if (!waters.bodies().empty() && floatBodies(ctx, ctx.clock.fixedStep())) drawNextSwell(ctx);
    m_tickSwell = waters.waves().surface.swell;
}

void WaterSystem::build(FrameContext& ctx) {
    const Scene& scene = ctx.scene;
    WaterData& built = ctx.scene.state<WaterData>();
    const ResourceManager& resources = ctx.resources;
    m_kept.clear();
    bool swelling   = false;
    const float ice = ctx.scene.state<WeatherData>().ground.ice;
    scene.forEach<Water, Mesh, Transform>(
        [&](EntityId id, const Water& water, const Mesh& mesh, const Transform& transform) {
            const MeshAsset* geometry = resources.tryGet(mesh.mesh);
            if (!geometry) return;
            const IcedWater iced = IcedWater::of(water, ice);
            swelling = swelling || iced.moves.waves > 0.0f;
            const glm::mat4 model = resolvedWorldMatrix(scene, id, transform);

            // Nothing that the grid was made from has changed. Only its place may be new.
            const auto is  = [&](const WaterBody& b) { return b.entity == id; };
            const auto was = std::find_if(built.m_bodies.begin(), built.m_bodies.end(), is);
            if (was != built.m_bodies.end() && was->turn == glm::mat3(model)
                && was->meshUid == geometry->uid() && was->meshVersion == geometry->version()) {
                m_kept.push_back(std::move(*was));
                m_kept.back().water  = iced.moves;
                m_kept.back().frozen = iced.frozen;
                m_kept.back().origin = glm::vec3(model[3]);
                return;
            }
            WaterBody body;
            body.entity      = id;
            body.water       = iced.moves;
            body.frozen      = iced.frozen;
            body.meshUid     = geometry->uid();
            body.meshVersion = geometry->version();
            layOut(body, *geometry, model);
            m_kept.push_back(std::move(body));
        }
    );
    built.m_bodies.swap(m_kept);
    for (const WaterBody& body : built.m_bodies) {
        if (body.dry == 0 || !m_dry.report()) continue;
        LOG_WARNING(
            "A water's %u triangles lie on none of its %.2f m cells, "
            "the finest LEAST_CELL and MOST_CELLS leave it: their water is dry",
            body.dry,
            static_cast<double>(body.cell)
        );
    }
    m_dry.endPass();
    if (built.m_bodies.empty()) {
        built.m_waves = WaveFrame{};
        return;
    }
    buildWaves(ctx, swelling);
}

void WaterSystem::buildWaves(FrameContext& ctx, bool swelling) {
    const WaveSettings& waves = ctx.scene.environment().waves;
    const double seconds = worldTime(ctx.net, ctx.clock);
    if (swelling && m_shaped != waves.shape) {
        m_swell  = Swell::of(waves.shape);
        m_shaped = waves.shape;
    }
    WaveFrame& frame = ctx.scene.state<WaterData>().m_waves;
    frame.surface = WaveSurface::at(swelling ? m_swell : nullptr, waves, seconds);
    // Used only if it is for this moment and from the same settings.
    const SwellMoment* moment = frame.surface.swell.get();
    const bool drawn = moment && m_nextSwell && m_nextSwell->cycle() == moment->cycle()
        && &m_nextSwell->swell() == m_swell.get();
    if (drawn) frame.surface.swell = m_nextSwell;
    frame.ripples = Ripples::at(waves, seconds);

    // The detail maps move downwind, as fast as a wave whose length is one repeat of the map. The offset is wrapped as a double, so that it stays smooth.
    const double heading = glm::radians(static_cast<double>(waves.shape.windDirection));
    const double scale   = static_cast<double>(WaveSettings::DETAIL_SCALE);
    const double speed   = std::sqrt(WaveSpectrum::GRAVITY * scale / glm::two_pi<double>());
    const double moved   = speed * seconds / scale;
    const auto wrap = [](double repeats) { return static_cast<float>(repeats - std::floor(repeats)); };
    frame.detailDrift = glm::vec2(wrap(std::sin(heading) * moved), wrap(std::cos(heading) * moved));
}

void WaterSystem::drawNextSwell(const FrameContext& ctx) {
    if (!ctx.scene.state<WaterData>().m_waves.surface.swell) return;
    // Inside a tick the clock shows that tick's time.
    const double next = worldTime(ctx.net, ctx.clock) + static_cast<double>(ctx.clock.fixedStep());
    m_nextSwell = std::make_shared<const SwellMoment>(m_swell, WaveSurface::cycleOf(next));
    Platform::addTask([swell = m_nextSwell] {
        PROFILE_SCOPE("Water/SwellDraw");
        swell->grid(0);
    });
}

WaveSurface WaterSystem::wavesBefore(const FrameContext& ctx, float dt) const {
    const WaveSurface& now = ctx.scene.state<WaterData>().waves().surface;
    const double then = now.time - static_cast<double>(dt);
    WaveSurface before = WaveSurface::at(nullptr, ctx.scene.environment().waves, then);
    if (!now.swell) return before;
    // Drawn again only when the last tick was not that moment. It comes out the same either way, so a replay sees the same water.
    const float cycle = WaveSurface::cycleOf(then);
    const bool  ours  = m_tickSwell && &m_tickSwell->swell() == m_swell.get();
    const bool  kept  = ours && m_tickSwell->cycle() == cycle;
    before.swell = kept ? m_tickSwell : std::make_shared<const SwellMoment>(m_swell, cycle);
    return before;
}

bool WaterSystem::floatBodies(FrameContext& ctx, float dt) {
    Scene& scene = ctx.scene;
    const float gravity = glm::length(scene.physics().gravity);
    const WaterData& waters = scene.state<WaterData>();
    // Made for the first body that floats in waves.
    std::optional<WaveSurface> before;
    const auto wavesBeforeOnce = [&]() -> const WaveSurface& {
        if (!before) before = wavesBefore(ctx, dt);
        return *before;
    };
    bool asked = false;
    scene.forEach<Buoyancy, Rigidbody, Transform, Collider>(
        [&](
            EntityId id,
            const Buoyancy& buoyant,
            Rigidbody& body,
            const Transform& transform,
            const Collider& shape
        ) {
            if (body.motion != Physics::Motion::Dynamic || !ctx.net.simulates(scene, id)) return;
            // The physics lets a body under a parent scaled to nearly nothing wait, so the lift would only pile up in its speed.
            if (HierarchyOperations::isFlattened(scene, HierarchyOperations::parentOf(scene, id))) return;
            const FloatingBox box   = boxOf(scene, id, transform, shape);
            const WaterSample water = waters.at(box.middle);
            asked = true;
            if (!water.found) return;
            const std::optional<WaterUnder> below = waterUnder(waters, water, box, dt, wavesBeforeOnce);
            if (!below) return;
            const glm::vec3& normal = below->plane.normal;
            const float under = glm::clamp((below->plane.height - (box.middle.y - box.reach)) / (2.0f * box.reach), 0.0f, 1.0f);
            if (under <= 0.0f) return;

            // The water pushes the body up like a spring of gravity * buoyancy / (2 * reach) for each meter under water. The push acts at the middle, so it never tips the body over.
            const glm::vec3 turn = leanToward(normal, box) * (buoyant.righting * under);
            const float keep     = std::exp(-buoyant.drag * under * dt);
            // Full once the body is as deep as it rests, with 1 / buoyancy of it under water.
            const float bob   = std::sqrt(gravity * buoyant.buoyancy / (2.0f * box.reach));
            const float wet   = glm::min(under * buoyant.buoyancy, 1.0f);
            const float still = std::exp(-2.0f * CALM_DAMPING * bob * wet * dt);
            // The turn is a spring of righting * under for each radian the body leans, and calms its rocking as the lift calms its bobbing.
            const float steady = std::exp(-2.0f * CALM_DAMPING * std::sqrt(buoyant.righting * under) * dt);

            // Each is calmed toward what the water under the body does, not toward standing still, so a body rides a swell without falling behind it. linearVelocity is that of the body's origin.
            const glm::vec3 middle  = body.linearVelocity + glm::cross(body.angularVelocity, box.lever);
            const glm::vec3 carried = water.flow + glm::vec3(0.0f, below->rise, 0.0f);
            glm::vec3 moving = carried + (middle - carried) * keep;
            moving.y = carried.y + (moving.y - carried.y) * still;
            moving.y += gravity * buoyant.buoyancy * under * dt;
            // A speed and not a push, which would throw what is light. What sinks stays below.
            const float closes = buoyant.buoyancy > 1.0f ? glm::smoothstep(ICE_GATHERS, 1.0f, water.frozen / IcedWater::CLOSED) : 0.0f;
            if (closes > 0.0f) moving.y = glm::max(moving.y, carried.y + gravity * dt + ICE_BEARS * closes * 2.0f * box.reach * under);
            // A spin about the water's normal is no rocking.
            const glm::vec3 spun = (body.angularVelocity + turn * dt - below->turning) * keep;
            const glm::vec3 spin = normal * glm::dot(spun, normal);
            body.angularVelocity = below->turning + spin + (spun - spin) * steady;
            body.linearVelocity  = moving - glm::cross(body.angularVelocity, box.lever);
            Rigidbody::wake(body);
        }
    );
    return asked;
}

} // namespace Vkm::Engine
