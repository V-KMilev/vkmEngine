#define VKM_LOG_CATEGORY "BACKEND::GL"

#include "offline/gl_lightmap_baker.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>
#include <utility>

#include <glm/gtc/matrix_transform.hpp>

#include "vkm_log/assert.h"
#include "vkm_log/logger.h"
#include "vkm_opengl/buffer/buffer.h"
#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/texture/cube_faces.h"

#include "gl_profiler.h"

#include "asset/gl_asset_mirror.h"
#include "asset/gl_material.h"
#include "asset/gl_mesh.h"
#include "asset/gl_texture_pages.h"
#include "asset/gl_upload_sizes.h"
#include "convention/gl_bindings.h"
#include "convention/gl_depth.h"
#include "base/fnv1a.h"
#include "base/math/aabb.h"
#include "base/math/axes.h"
#include "base/profiler.h"
#include "frame/light/gl_shadow_shape.h"
#include "frame/gl_object_buffer.h"
#include "offline/gl_bake_frame.h"
#include "offline/gl_fixed_world.h"
#include "storage/gl_held_objects.h"
#include "storage/light/gl_lightmaps.h"
#include "ecs/settings/environment.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

const float POINT_FACE_FOV = glm::radians(100.0f);  ///< A point light's faces, each wider than a quarter turn so a filter disk near an edge stays on it.

constexpr float PAD = 6.0f;  ///< The texels a map shows past what it is for: a compare's lift off its surface (2), the sky's filter (2), its gather (1) and the snapped center (1).

// A Fibonacci spiral over the dome, even in solid angle, so each stands for as much of the sky. Their heights sum to half their count.
glm::vec3 skyward(uint32_t i) {
    const float y    = (static_cast<float>(i) + 0.5f) / static_cast<float>(GLLightmapBaker::SKY_DIRECTIONS);
    const float r    = std::sqrt(1.0f - y * y);
    const float turn = glm::pi<float>() * (3.0f - std::sqrt(5.0f)) * static_cast<float>(i);
    return {r * std::cos(turn), y, r * std::sin(turn)};
}

// Not water, which the eye draws with live shadows alone.
bool receives(const RenderView& view, const GLAssetMirror& mirror, uint32_t o) {
    if (o >= view.objects->keys.size() || o >= view.objects->bases.size()) return false;
    const ObjectDraw& draw = view.objects->draws[o];
    if (!draw.fixed) return false;
    const GLMesh* mesh = mirror.getMesh(view.objects->bases[o]);
    if (!mesh || !mesh->lightmapped() || mesh->layout() != VertexLayout::Static) return false;
    const GLMaterial* material = mirror.getMaterial(draw.material);
    return material && material->type() == MaterialType::Opaque && draw.water == 0;
}

Vkm::OpenGL::Sampling nearest() {
    Vkm::OpenGL::Sampling sampling;
    sampling.minFilter = GL_NEAREST;
    sampling.magFilter = GL_NEAREST;
    return sampling;
}

template <typename Units>
uint32_t runEnd(const std::vector<uint32_t>& items, uint32_t from, uint64_t most, uint64_t& taken, const Units& unitsOf) {
    taken = 0;
    uint32_t end = from;
    while (end < items.size()) {
        const uint64_t more = unitsOf(items[end]);
        if (end > from && taken + more > most) break;
        taken += more;
        ++end;
    }
    return end;
}

uint32_t rowsFor(uint64_t rowUnits, uint32_t at, uint32_t end, uint64_t most) {
    const uint64_t bands = std::max<uint64_t>(1, most / (rowUnits * GLLightmapBaker::BAND_ROWS));
    return static_cast<uint32_t>(std::min<uint64_t>(bands * GLLightmapBaker::BAND_ROWS, end - at));
}

// One it does not clear is counted as its widest.
uint32_t texelBytes(GLenum format) {
    switch (format) {
        case GL_RGBA32F:            return 16;
        case GL_RGBA16F:            return 8;
        case GL_DEPTH_COMPONENT32F: return 4;
        case GL_DEPTH_COMPONENT16:  return 2;
        default:
            VKM_ASSERT(false, "A target format the lightmap bake does not make: 0x%x", format);
            return 16;
    }
}

// In meters.
float surfaceLength(const glm::mat4& model, const GLMesh& mesh) {
    // Each axis's share by how far the model stretches the plane across it: a cofactor column.
    const glm::mat3 linear(model);
    const glm::vec3 stretch(
        glm::length(glm::cross(linear[1], linear[2])),
        glm::length(glm::cross(linear[2], linear[0])),
        glm::length(glm::cross(linear[0], linear[1]))
    );
    return std::sqrt(glm::dot(mesh.lightmapArea(), stretch));
}

constexpr uint32_t MOST_INNER = GLLightmaps::PAGE_SIZE - 2u * GLLightmapBaker::GUTTER;  ///< The texels a side a page holds of one receiver.

// At @p detail texels a meter.
uint32_t squareSide(float length, float detail, uint32_t least) {
    const float    asked = std::ceil(length * detail);
    const uint32_t inner = std::max({asked < static_cast<float>(MOST_INNER) ? static_cast<uint32_t>(asked) : MOST_INNER, least, 1u});
    // Whole texels of the last level.
    constexpr uint32_t LAST = 1u << (GLLightmaps::LEVELS - 1);
    return (inner + 2u * GLLightmapBaker::GUTTER + LAST - 1u) & ~(LAST - 1u);
}

// Within its setting's ends whatever a file says.
float sceneDetail(const RenderView& view) {
    const float detail = view.environment->bakedLight.detail;
    return detail > BakedLightSettings::LEAST_DETAIL ? std::min(detail, BakedLightSettings::MOST_DETAIL) : BakedLightSettings::LEAST_DETAIL;
}

uint64_t sourceOf(const GLBakeFrame& frame) {
    const float    detail = sceneDetail(frame.view);
    const uint64_t world  = frame.fixed.digest(GLFixedWorld::Reads::Cuts);
    return fnv1a64Bytes(&detail, sizeof(detail), fnv1a64Bytes(&world, sizeof(world)));
}

uint32_t layersOf(GLLightmapBaker::LightKind kind) {
    using Kind = GLLightmapBaker::LightKind;
    return kind == Kind::Point || kind == Kind::Sky ? GLLightmapBaker::LAYERS : 1u;
}

// The sky's maps are orthographic, their depth even across them: at 16 bits a step of it stays a small share of the map texel a compare is lifted by.
GLenum mapFormat(GLLightmapBaker::LightKind kind) {
    return kind == GLLightmapBaker::LightKind::Sky ? GL_DEPTH_COMPONENT16 : GL_DEPTH_COMPONENT32F;
}

uint32_t mapSide(float texels) {
    uint32_t side = 1;
    while (static_cast<float>(side) < texels && side < GLLightmapBaker::MAP_SIDE) side *= 2;
    return side;
}

bool meet(const LightData& a, const LightData& b) {
    if (a.type == LightType::Directional || b.type == LightType::Directional) return true;
    return glm::distance(a.position, b.position) < a.radius + b.radius;
}

bool meet(const LightData& light, const Math::AABB& box) {
    return glm::distance(glm::clamp(light.position, box.min, box.max), light.position) <= light.radius;
}

double secondsNow() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::unique_ptr<Vkm::OpenGL::Texture> makeTarget(const char* name, GLenum format, const glm::uvec2& size) {
    return std::make_unique<Vkm::OpenGL::Texture>(
        name,
        Vkm::OpenGL::TextureShape{GL_TEXTURE_2D, format, size.x, size.y},
        nearest()
    );
}

uint64_t casterTriangles(const GLBakeFrame& frame, uint32_t o) {
    const GLMesh* mesh = frame.mirror.getMesh(frame.view.objects->bases[o]);
    return std::max<uint64_t>(1, mesh ? mesh->triangles() : 0);
}

} // namespace

GLLightmapBaker::GLLightmapBaker(GLCasterDepth& casters, GLLightmaps& lightmaps)
    : m_raster("offline/lightmap/raster")
    , m_dilate("offline/lightmap/dilate")
    , m_shadow("offline/lightmap/shadow")
    , m_casters(casters)
    , m_lightmaps(lightmaps) {
    // Depth alone: no color buffer is drawn or read, whatever is attached.
    m_mapTarget.setDrawBuffer(GL_NONE);
    m_mapTarget.setReadBuffer(GL_NONE);
}

GLLightmapBaker::~GLLightmapBaker() {
    releaseScratch();
}

void GLLightmapBaker::releaseScratch() {
    m_position.reset();
    m_normal.reset();
    m_maps.reset();
    m_spentMaps.reset();
    m_skyLeft.reset();
    m_releaseIn = 0;
}

void GLLightmapBaker::invalidate() {
    releaseScratch();
    m_indexed = false;
    m_begun   = true;
    m_places.clear();
    m_channels.clear();
    m_layout  = {};
    m_baking  = false;
    m_partial = false;
    m_baked.reset();
    m_dueChannels = 0;
    m_due         = ArrivalDue::None;
}

void GLLightmapBaker::update(const GLBakeFrame& frame) {
    const RenderView& view = frame.view;
    if (!view.objects) return;
    m_settle.see(sourceOf(frame), view.frameSeconds);
    watchLights(view);
    // What a bake drew with is freed once the frames in flight are done with it, or at once behind the loading screen.
    if (!m_baking && m_releaseIn > 0 && (frame.covered || --m_releaseIn == 0)) releaseScratch();
    if (m_spentMaps && --m_spentIn == 0) m_spentMaps.reset();

    if (!m_baking) judgeLights(view, !frame.covered);
    if (!frame.covered) {
        m_due = ArrivalDue::None;
        const bool whole = fullBakeDue();
        if ((whole || m_dueChannels != 0) && !m_baking && m_releaseIn == 0 && frame.fixed.isUp()) begin(!whole);
    } else if (m_due == ArrivalDue::Asked) {
        // One under way took part of what it shows before the world was whole, so it starts over, this once.
        const bool whole = m_baking || m_baked != m_settle.last();
        if (m_baking) m_lightmaps.dropBake();
        m_baking = false;
        if (whole || m_dueChannels != 0) begin(!whole);
        m_due = m_baking ? ArrivalDue::Taken : ArrivalDue::None;
    }
    if (!m_baking) return;
    // The index follows the cull every frame, whether the frame takes a piece or not.
    follow(*view.objects);
    ++m_frames;
}

std::optional<FrameJob::Piece> GLLightmapBaker::next(const GLBakeFrame& frame) {
    if (!m_baking) return std::nullopt;
    const Part part = nextPart(*frame.view.objects);
    // Planning, looking and making targets are CPU and driver work, which the clock measures.
    const bool gpu = part != Part::Plan && part != Part::Look && meterOf(part) != MAKE_METER;
    return FrameJob::Piece{meterOf(part), leastOf(frame, part), gpu};
}

uint64_t GLLightmapBaker::run(const GLBakeFrame& frame, uint64_t most) {
    PROFILE_SCOPE("Lightmap/Bake");
    PROFILE_GPU_SCOPE("Lightmap/Bake");
    const RenderObjects& scene = *frame.view.objects;
    uint64_t units = 1;
    switch (nextPart(scene)) {
        case Part::Plan:
            plan(frame);
            break;
        case Part::Begin:
            if (m_partial) m_lightmaps.beginPartialBake(std::move(m_channels));
            else m_lightmaps.beginBake(scene, frame.mirror, std::move(m_places), m_layout.pages, std::move(m_channels));
            m_begun = true;
            break;
        case Part::Place:     units = m_lightmaps.placeBaking(scene, frame.mirror, GLHeldObjects::PIECE); break;
        case Part::Scratch:   makeScratch(); break;
        case Part::Open:      openPage(); break;
        case Part::Look:      units = look(scene); break;
        case Part::Maps:      makeMaps(); break;
        case Part::Layer:     units = clearMaps(); break;
        case Part::Casters:   units = drawCasters(frame, most); break;
        case Part::Clear:     units = clearBand(most); break;
        case Part::Receivers: units = drawReceivers(frame, most); break;
        case Part::Spread:    units = spreadBand(most); break;
        case Part::Shade:     units = shadeBand(most); break;
        case Part::Levels:    units = finish(most); break;
    }
    if (m_baking) return units;
    m_due = ArrivalDue::None;
    // A set finished here is what pending() answers from: its lights judged against it, not the last.
    judgeLights(frame.view, !frame.covered);
    // Behind the loading screen a bake's targets are freed with its last piece, while the screen still hides the driver's wait.
    if (frame.covered) releaseScratch();
    return units;
}

GLLightmapBaker::Part GLLightmapBaker::nextPart(const RenderObjects& scene) {
    if (m_planned < PLAN_PARTS) return Part::Plan;
    if (!m_begun) return Part::Begin;
    if (m_lightmaps.placing()) return Part::Place;
    if (!scratchMade()) return Part::Scratch;
    if (m_opened < m_layout.pages) return Part::Open;
    // A drawing's maps, layer after layer, then each run it lights: its receivers and their spread, then its texels.
    while (m_step < m_steps.size()) {
        if (m_layer < layersOf(planned().kind)) {
            if (!m_looked) return Part::Look;
            // With no caster left the maps need nothing more.
            if (!castersLeft(scene)) continue;
            if (!m_mapsCleared) return mapsFit() ? Part::Layer : Part::Maps;
            return Part::Casters;
        }
        const Run& run = this->run();
        // Lit as they were opened.
        if (!m_casts) {
            m_done += run.held.y;
            advance();
            continue;
        }
        if (m_runDrawn != m_steps[m_step].run) {
            if (m_cleared < run.held.y) return Part::Clear;
            if (m_receiverAt < indicesOf(scene, run.receivers, m_receiverIndices).size()) return Part::Receivers;
            if (m_spread < DILATE_PASSES) return Part::Spread;
            m_cleared    = 0;
            m_spread     = 0;
            m_receiverAt = 0;
            m_runDrawn   = m_steps[m_step].run;
            continue;
        }
        return Part::Shade;
    }
    return Part::Levels;
}

void GLLightmapBaker::advance() {
    const uint32_t last = m_steps[m_step++].drawing;
    m_receiverIndices.serial.reset();
    if (m_step == m_steps.size() || m_steps[m_step].drawing == last) return;
    m_layer       = 0;
    m_casts       = false;
    m_looked      = false;
    m_mapsCleared = false;
}

bool GLLightmapBaker::castersLeft(const RenderObjects& scene) {
    const uint32_t layers = layersOf(planned().kind);
    while (m_layer < layers && m_casterAt >= indicesOf(scene, m_layerCasters[m_layer], m_casterIndices[m_layer]).size()) {
        // Only the casters whose keys resolve are drawn into the maps.
        m_casts    = m_casts || !indicesOf(scene, m_layerCasters[m_layer], m_casterIndices[m_layer]).empty();
        m_casterAt = 0;
        if (++m_layer == layers) m_done += layers;
    }
    return m_layer < layers;
}

uint8_t GLLightmapBaker::meterOf(Part part) const {
    switch (part) {
        case Part::Plan:      return PLAN_METER;
        case Part::Begin:
        case Part::Scratch:
        case Part::Maps:      return MAKE_METER;
        case Part::Place:     return PLACE_METER;
        case Part::Open:      return m_partial ? COPY_METER : OPEN_METER;
        case Part::Look:      return LOOK_METER;
        case Part::Layer:
        case Part::Clear:     return CLEAR_METER;
        case Part::Casters:   return CASTERS_METER;
        case Part::Receivers: return RECEIVERS_METER;
        case Part::Spread:    return SPREAD_METER;
        case Part::Shade:     break;
        case Part::Levels:    return LEVELS_METER;
    }
    const LightKind kind = planned().kind;
    return kind == LightKind::Sun ? SUN_METER : kind == LightKind::Sky ? SKY_METER : LOCAL_METER;
}

uint64_t GLLightmapBaker::leastOf(const GLBakeFrame& frame, Part part) {
    const RenderObjects& scene = *frame.view.objects;
    switch (part) {
        case Part::Place:
            return GLHeldObjects::PIECE;
        case Part::Look:
            return uint64_t(layersOf(planned().kind)) * std::max(1u, scene.fixedCasterCount);
        case Part::Layer:
            return layersOf(planned().kind) * layerBytes();
        case Part::Casters:
            return casterTriangles(frame, indicesOf(scene, m_layerCasters[m_layer], m_casterIndices[m_layer])[m_casterAt]);
        case Part::Clear: {
            const glm::uvec2 held = run().held;
            return std::min(BAND_ROWS, held.y - m_cleared) * scratchRowBytes(held.x);
        }
        case Part::Receivers:
            return squareTexels(frame, indicesOf(scene, run().receivers, m_receiverIndices)[m_receiverAt]);
        case Part::Spread:
        case Part::Shade: {
            const glm::uvec2 held = run().held;
            return static_cast<uint64_t>(std::min(BAND_ROWS, held.y - m_row)) * held.x;
        }
        default:
            return 1;
    }
}

uint64_t GLLightmapBaker::squareTexels(const GLBakeFrame& frame, uint32_t o) const {
    const GLMesh* mesh = frame.mirror.getMesh(frame.view.objects->bases[o]);
    if (!mesh) return 1;
    const float    length = surfaceLength(frame.view.objects->models[o], *mesh);
    const uint64_t side   = squareSide(length, m_layout.detail, mesh->lightmapLeast());
    return side * side;
}

void GLLightmapBaker::warm(const GLBakeFrame& frame, const std::vector<uint32_t>& receivers) {
    // A texel of each of a bake's targets, in its format; no place on a page for the receivers drawn, as none was baked.
    const glm::uvec2 texel(1u);
    const auto position = makeTarget("lightmap_warm_position", GL_RGBA32F, texel);
    const auto normal   = makeTarget("lightmap_warm_normal", GL_RGBA16F, texel);
    const auto layered  = [](const char* name, GLenum format) {
        return Vkm::OpenGL::Texture(name, {GL_TEXTURE_2D_ARRAY, format, 1, 1, 1, 1}, nearest());
    };
    const Vkm::OpenGL::Texture maps    = layered("lightmap_warm_maps", GL_DEPTH_COMPONENT32F);
    const Vkm::OpenGL::Texture pages   = layered("lightmap_warm_pages", GL_RGBA8);
    const Vkm::OpenGL::Texture skyLeft = layered("lightmap_warm_sky_left", GL_R16F);
    const Vkm::OpenGL::Texture sky     = layered("lightmap_warm_sky", GL_R8);
    const std::vector<GLLightmaps::ObjectLightmap> none(frame.view.objects->draws.size());
    const Vkm::OpenGL::Buffer places("lightmap_warm_places", static_cast<uint32_t>(none.size() * sizeof(none[0])), none.data());
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, GLBindings::SSBOBindingPoints::INSTANCE_LIGHTMAP, places.span());

    rasterReceivers(frame, *position, *normal, 0, receivers);
    spread(*position, *normal, texel, 1, 0, 1);
    // Over no texel: the program's first run is the driver's, whatever it bakes.
    m_shadow.setUniform2i("u_held", 0, 0);
    m_shadow.setUniform2i("u_origin", 0, 0);
    shade(*position, *normal, maps, pages, &skyLeft, sky, 1, 1);
}

uint32_t GLLightmapBaker::arrivalLeft() const {
    if (m_due == ArrivalDue::None) return 0;
    const RenderReadiness left = progress();
    return std::max(1u, left.total - left.done);
}

RenderReadiness GLLightmapBaker::progress() const {
    if (m_baking) return {m_done, m_total};
    return pending() ? RenderReadiness{0, 1} : RenderReadiness{};
}

bool GLLightmapBaker::resting() const {
    if (pending()) return false;
    if (!m_lightmaps.any()) return true;
    return std::all_of(m_watched.begin(), m_watched.end(), [](const Watched& light) {
        return light.placed || light.rest.settled();
    });
}

void GLLightmapBaker::index(const RenderObjects& scene) {
    m_indexOf.clear();
    for (const uint32_t o : scene.scene) {
        if (o < scene.keys.size() && scene.draws[o].fixed) m_indexOf[scene.keys[o]] = o;
    }
    m_indexSerial = scene.serial;
    m_indexed     = true;
}

void GLLightmapBaker::follow(const RenderObjects& scene) {
    if (!m_indexed || scene.serial == m_indexSerial) return;
    const bool along = scene.followsOn(m_indexSerial);
    m_indexSerial = scene.serial;
    // The drawn objects name each key once.
    if (!along) {
        for (const uint32_t o : scene.scene) {
            const auto found = m_indexOf.find(scene.keys[o]);
            if (found != m_indexOf.end()) found->second = o;
        }
        return;
    }
    // An object at another index is among the remade. It may name its key at the index it left too, its columns kept there: the index it went to is the one not indexed.
    std::vector<std::pair<uint32_t*, uint32_t>> moved;
    for (const uint32_t o : scene.remade) {
        const auto found = m_indexOf.find(scene.keys[o]);
        if (found != m_indexOf.end() && found->second != o) moved.emplace_back(&found->second, o);
    }
    for (const auto& [index, o] : moved) *index = o;
}

const std::vector<uint32_t>& GLLightmapBaker::indicesOf(
    const RenderObjects& scene,
    const std::vector<uint64_t>& keys,
    Indices& kept
) {
    if (kept.serial == m_indexSerial) return kept.of;
    kept.serial = m_indexSerial;
    kept.of.clear();
    for (const uint64_t key : keys) {
        const auto found = m_indexOf.find(key);
        if (found == m_indexOf.end()) continue;
        const uint32_t o = found->second;
        if (o < scene.draws.size() && scene.keys[o] == key) kept.of.push_back(o);
    }
    return kept.of;
}

void GLLightmapBaker::watchLights(const RenderView& view) {
    GLLightmaps::bakedLights(view.lists.lights, m_lights);
    m_watchedBefore.swap(m_watched);
    m_watched.clear();
    // Both by slot.
    auto before = m_watchedBefore.begin();
    for (const uint32_t i : m_lights) {
        const LightData& light = view.lists.lights[i];
        while (before != m_watchedBefore.end() && before->slot < light.entitySlot) ++before;
        const bool known = before != m_watchedBefore.end() && before->slot == light.entitySlot;
        Watched& watched = m_watched.emplace_back(known ? *before : Watched{});
        watched.slot  = light.entitySlot;
        watched.light = i;
        watched.rest.see(GLLightmaps::shapeOf(light), view.frameSeconds);
    }
}

void GLLightmapBaker::judgeLights(const RenderView& view, bool atRest) {
    m_dueChannels = 0;
    // A whole bake owed takes every light.
    if (m_baked == m_settle.last() && m_lightmaps.any()) assignChannels(view, true, atRest);
}

void GLLightmapBaker::assignChannels(const RenderView& view, bool overShown, bool atRest) {
    m_dueChannels = 0;
    for (Watched& watched : m_watched) {
        const int shown = overShown ? m_lightmaps.channelOf(watched.slot, watched.rest.last()) : -1;
        watched.placed = shown >= 0;
        if (watched.placed) watched.channel = shown;
    }
    for (Watched& watched : m_watched) {
        if (watched.placed || (atRest && !watched.rest.settled())) continue;
        watched.channel = freeChannel(view, watched);
        watched.placed  = watched.channel >= 0;
        if (watched.placed) {
            m_dueChannels |= 1u << watched.channel;
            watched.told = false;
        } else if (!watched.told) {
            const glm::vec3& at = view.lists.lights[watched.light].position;
            LOG_WARNING(
                "The baked light of entity %u at (%.1f, %.1f, %.1f) is lit live: lights it meets hold each of the %d channels",
                watched.slot,
                at.x,
                at.y,
                at.z,
                GLLightmaps::CHANNELS
            );
            watched.told = true;
        }
    }
}

int GLLightmapBaker::freeChannel(const RenderView& view, const Watched& light) const {
    uint32_t taken = 0;
    for (const Watched& other : m_watched) {
        if (other.placed && meet(view.lists.lights[light.light], view.lists.lights[other.light])) taken |= 1u << other.channel;
    }
    const auto isFree = [taken](int channel) { return (taken >> channel & 1u) == 0; };
    if (light.channel >= 0 && isFree(light.channel)) return light.channel;
    for (int channel = 0; channel < GLLightmaps::CHANNELS; ++channel) {
        if (isFree(channel)) return channel;
    }
    return -1;
}

void GLLightmapBaker::begin(bool partial) {
    m_bakingSource = m_settle.last();
    m_partial      = partial;
    m_baking       = true;
    // Its units counted once it is planned; until then the one a pending bake counts.
    m_total = 1;
    // A bake's targets are sized for its pages. In play the last one's were freed before this, out of flight.
    releaseScratch();
    // A partial bake's receivers lie where the shown set's do.
    m_planned      = partial ? 2 : 0;
    m_begun        = false;
    m_indexed      = false;
    m_started      = secondsNow();
    m_frames       = 0;
    m_done         = 0;
    m_opened       = 0;
    m_leveled      = 0;
    m_step         = 0;
    m_layer        = 0;
    m_looked       = false;
    m_mapsCleared  = false;
    m_casterAt     = 0;
    m_casts        = false;
    m_runDrawn     = -1;
    m_cleared      = 0;
    m_receiverAt   = 0;
    m_spread       = 0;
    m_row          = 0;
    m_receiverIndices.serial.reset();
}

void GLLightmapBaker::plan(const GLBakeFrame& frame) {
    PROFILE_SCOPE("Lightmap/Plan");
    const RenderView& view = frame.view;
    switch (m_planned++) {
        case 0:
            listSquares(view, frame.mirror);
            if (!m_squares.empty()) return;
            m_lightmaps.beginBake(*view.objects, frame.mirror, {}, 0, {});
            m_lightmaps.finishBake();
            m_baked  = m_bakingSource;
            m_baking = false;
            return;
        case 1: {
            const uint32_t left = layOut();
            // Pages past an array's layers: the next piece lays the receivers out again at half the detail.
            if (left > 0 && m_layout.detail > BakedLightSettings::LEAST_DETAIL) {
                m_layout.detail = std::max(0.5f * m_layout.detail, BakedLightSettings::LEAST_DETAIL);
                sizeSquares();
                --m_planned;
                return;
            }
            constexpr uint32_t MOST = GLTexturePages::MOST_LAYERS;
            const float asked = sceneDetail(view);
            if (m_layout.detail < asked) {
                LOG_WARNING(
                    "Baked light at %g texels a meter, not the %g asked for: more would pass the %u layers of the lightmaps' array",
                    m_layout.detail,
                    asked,
                    MOST
                );
            }
            if (left > 0) LOG_WARNING("%u receiver(s) take no baked light: at %g texels a meter they pass the %u layers of the lightmaps' array", left, m_layout.detail, MOST);
            m_squares = {};
            return;
        }
        case 2:
            index(*view.objects);
            return;
        default:
            planWalk(view, frame.covered);
    }
}

void GLLightmapBaker::listSquares(const RenderView& view, const GLAssetMirror& mirror) {
    const RenderObjects& scene = *view.objects;
    m_layout = {};
    m_squares.clear();
    std::vector<const GLMesh*> crowded;
    for (const uint32_t o : scene.scene) {
        if (!receives(view, mirror, o)) continue;
        const GLMesh* mesh = mirror.getMesh(scene.bases[o]);
        if (mesh->lightmapLeast() > MOST_INNER) {
            if (std::find(crowded.begin(), crowded.end(), mesh) == crowded.end()) crowded.push_back(mesh);
            continue;
        }
        Square& square = m_squares.emplace_back();
        square.key    = scene.keys[o];
        square.model  = scene.models[o];
        square.bounds = scene.bounds[o];
        square.length = surfaceLength(square.model, *mesh);
        square.least  = mesh->lightmapLeast();
    }
    for (const GLMesh* mesh : crowded) {
        LOG_WARNING(
            "'%s' takes no baked light: its lightmap charts need %u texels a side, and a page holds %u",
            mesh->charts().c_str(),
            mesh->lightmapLeast(),
            MOST_INNER
        );
    }
    m_layout.detail = sceneDetail(view);
    sizeSquares();
}

void GLLightmapBaker::sizeSquares() {
    for (Square& square : m_squares) {
        square.side  = squareSide(square.length, m_layout.detail, square.least);
        // No finer than the detail, whatever the least side makes of it.
        square.texel = std::max(1.0f / m_layout.detail, square.length / static_cast<float>(square.side - 2u * GUTTER));
    }
}

uint32_t GLLightmapBaker::layOut() {
    using At = std::vector<Square>::iterator;
    struct Range {
        At    from;
        At    to;
        float texel = 0.0f;
        Math::AABB bounds = Math::AABB::empty();
    };
    const auto rangeOf = [](At from, At to) {
        Range range{from, to, from->texel};
        for (At square = from; square != to; ++square) {
            range.texel = std::min(range.texel, square->texel);
            range.bounds.expand(square->bounds);
        }
        return range;
    };
    // What a map at half its receivers' texel shows.
    const auto fits = [](const Math::AABB& bounds, float texel) {
        return glm::distance(bounds.min, bounds.max) <= (static_cast<float>(MAP_SIDE) - 2.0f * PAD) * 0.5f * texel;
    };
    m_places.clear();
    m_layout.cells.clear();
    m_layout.runs.clear();
    m_layout.pages = 1;
    // Shelves across the pages, a row the height of its first, tallest square.
    uint32_t y    = 0;
    uint32_t row  = 0;
    bool     held = true;
    const auto place = [&](const Range& range) { held = placeCell(range.from, range.to, {range.bounds, range.texel}, y, row); };

    // A receiver no map shows whole is a cell of its own. The rest are halved at their median until each half fits.
    const At wide = std::partition(m_squares.begin(), m_squares.end(), [&](const Square& square) {
        return !fits(square.bounds, square.texel);
    });
    std::sort(m_squares.begin(), wide, [](const Square& a, const Square& b) { return a.key < b.key; });
    for (At square = m_squares.begin(); held && square != wide; ++square) place(rangeOf(square, square + 1));
    std::vector<Range> halves;
    if (wide != m_squares.end()) halves.push_back(rangeOf(wide, m_squares.end()));
    while (held && !halves.empty()) {
        const Range range = halves.back();
        halves.pop_back();
        if (fits(range.bounds, range.texel)) {
            place(range);
            continue;
        }
        Math::AABB centers = Math::AABB::empty();
        for (At square = range.from; square != range.to; ++square) centers.expand(square->bounds.center());
        const glm::vec3 size = centers.max - centers.min;
        const int axis = size.x >= size.y && size.x >= size.z ? 0 : size.y >= size.z ? 1 : 2;
        const At middle = range.from + (range.to - range.from) / 2;
        std::nth_element(range.from, middle, range.to, [axis](const Square& a, const Square& b) {
            const float ca = a.bounds.center()[axis];
            const float cb = b.bounds.center()[axis];
            return ca != cb ? ca < cb : a.key < b.key;
        });
        halves.push_back(rangeOf(middle, range.to));
        halves.push_back(rangeOf(range.from, middle));
    }
    m_receivers = static_cast<uint32_t>(m_places.size());
    return static_cast<uint32_t>(m_squares.size()) - m_receivers;
}

bool GLLightmapBaker::placeCell(std::vector<Square>::iterator from, std::vector<Square>::iterator end, Cell cell, uint32_t& y, uint32_t& row) {
    std::sort(from, end, [](const Square& a, const Square& b) {
        return a.side != b.side ? a.side > b.side : a.key < b.key;
    });
    const uint32_t across = GLLightmaps::PAGE_SIZE;
    const float    to     = 1.0f / static_cast<float>(across);
    cell.firstRun = static_cast<uint32_t>(m_layout.runs.size());
    uint32_t x    = across;
    bool held     = true;
    for (auto square = from; square != end; ++square) {
        const uint32_t side = square->side;
        bool fresh = square == from;
        if (x + side > across) {
            x = 0;
            y += row;
            row = 0;
            if (y + side > across) {
                held = m_layout.pages < GLTexturePages::MOST_LAYERS;
                if (!held) break;
                ++m_layout.pages;
                y     = 0;
                fresh = true;
            }
        }
        if (fresh) {
            Run& begun = m_layout.runs.emplace_back();
            begun.page = m_layout.pages - 1;
            begun.from = y;
        }
        // Inside a gutter the spread fills, so a filter at a square's edge never reads the next one.
        const float inner = static_cast<float>(side - 2u * GUTTER) * to;
        GLLightmaps::Place& placed = m_places[square->key];
        placed.lightmap.scaleOffset = glm::vec4(glm::vec2(inner), glm::vec2(x + GUTTER, y + GUTTER) * to);
        placed.lightmap.page        = glm::ivec4(static_cast<int>(m_layout.pages) - 1, 0, 0, 0);
        placed.model                = square->model;
        x += side;
        row = std::max(row, side);
        Run& run = m_layout.runs.back();
        run.receivers.push_back(square->key);
        run.bounds.expand(square->bounds);
        run.held = glm::max(run.held, glm::uvec2(x, y + side - run.from));
    }
    cell.endRun = static_cast<uint32_t>(m_layout.runs.size());
    if (cell.endRun > cell.firstRun) m_layout.cells.push_back(cell);
    return held;
}

template <typename Reached>
void GLLightmapBaker::addDrawing(const Drawing& drawing, uint32_t first, uint32_t end, const Reached& reached) {
    const size_t before = m_steps.size();
    for (uint32_t run = first; run < end; ++run) {
        if (!reached(m_layout.runs[run])) continue;
        m_steps.push_back({static_cast<uint32_t>(m_drawings.size()), run});
        m_total += m_layout.runs[run].held.y;
    }
    if (m_steps.size() == before) return;
    m_drawings.push_back(drawing);
    m_total += layersOf(m_plan[drawing.light].kind);
}

void GLLightmapBaker::planWalk(const RenderView& view, bool covered) {
    assignChannels(view, m_partial, m_partial && !covered);
    m_plan.clear();
    m_channels.clear();
    const auto due = [this](int channel) { return (m_dueChannels >> channel & 1u) != 0; };
    for (const Watched& watched : m_watched) {
        if (!watched.placed || !due(watched.channel)) continue;
        const LightData& light = view.lists.lights[watched.light];
        const LightKind  kind  = light.type == LightType::Directional ? LightKind::Sun
            : castsThroughCube(light) ? LightKind::Point : LightKind::Spot;
        m_plan.push_back({light, watched.channel, kind});
        m_channels.push_back({watched.slot, watched.channel, watched.rest.last()});
    }
    if (m_partial) {
        // Each went back to where it was baked.
        if (m_plan.empty()) {
            m_baking = false;
            return;
        }
        const size_t baked = m_channels.size();
        for (const GLLightmaps::BakedLight& shown : m_lightmaps.shownChannels()) {
            const bool again = std::any_of(m_channels.begin(), m_channels.begin() + baked, [&](const auto& light) {
                return light.slot == shown.slot;
            });
            if (!due(shown.channel) && !again) m_channels.push_back(shown);
        }
        std::sort(m_channels.begin(), m_channels.end(), [](const auto& a, const auto& b) { return a.slot < b.slot; });
    }

    // A cell's drawings together, as its runs stay drawn between them.
    m_drawings.clear();
    m_steps.clear();
    m_total = 2u * m_layout.pages;
    const auto lights = static_cast<uint32_t>(m_plan.size());
    const auto every  = [](const Run&) { return true; };
    if (!m_partial) m_plan.push_back({{}, -1, LightKind::Sky});
    for (uint32_t c = 0; c < m_layout.cells.size(); ++c) {
        const Cell& cell = m_layout.cells[c];
        for (uint32_t i = 0; i < lights; ++i) {
            if (m_plan[i].kind == LightKind::Sun) addDrawing({i, c, 0}, cell.firstRun, cell.endRun, every);
        }
        for (uint32_t way = 0; !m_partial && way < SKY_DIRECTIONS; way += LAYERS) {
            addDrawing({lights, c, way}, cell.firstRun, cell.endRun, every);
        }
    }
    for (uint32_t i = 0; i < lights; ++i) {
        const Planned& lamp = m_plan[i];
        if (lamp.kind == LightKind::Sun) continue;
        addDrawing({i, 0, 0}, 0, static_cast<uint32_t>(m_layout.runs.size()), [&lamp](const Run& run) {
            return meet(lamp.light, run.bounds);
        });
    }
}

uint64_t GLLightmapBaker::look(const RenderObjects& scene) {
    const Planned& planned = this->planned();
    const LightData& light = planned.light;
    const Cell& cell       = m_layout.cells[drawing().cell];
    const uint32_t layers  = layersOf(planned.kind);
    for (m_layer = 0; m_layer < layers; ++m_layer) {
        m_layerCasters[m_layer].clear();
        m_casterIndices[m_layer].serial.reset();
        if (planned.kind == LightKind::Sky) {
            lookOver(-skyward(drawing().first + m_layer), 0.0f, cell, scene);
        } else if (planned.kind == LightKind::Sun) {
            lookOver(glm::normalize(light.direction), std::tan(light.sourceRadius), cell, scene);
        } else {
            lookFrom(light, scene);
        }
    }
    m_layer  = 0;
    m_looked = true;
    return uint64_t(layers) * std::max(1u, scene.fixedCasterCount);
}

void GLLightmapBaker::lookOver(const glm::vec3& travels, float source, const Cell& cell, const RenderObjects& scene) {
    const glm::mat4  lightView = glm::lookAt(glm::vec3(0.0f), travels, Math::stableUp(travels));
    const Math::AABB seen      = Math::transform(lightView, cell.bounds);
    const glm::vec2  center(seen.center());
    // The cell's sphere, so its maps are alike whichever way the light travels.
    const float around = glm::length(cell.bounds.halfExtent());
    float spread = 0.0f;
    float top    = seen.max.z;
    for (uint32_t i = 0; i < scene.fixedCasterCount; ++i) {
        const uint32_t   o = scene.scene[i];
        const Math::AABB c = Math::transform(lightView, scene.bounds[o]);
        const float   rise = c.max.z - seen.min.z;
        if (rise <= 0.0f) continue;
        const glm::vec2 off(around + rise * source + PAD * cell.texel);
        if (glm::any(glm::greaterThan(glm::vec2(c.min), center + off))) continue;
        if (glm::any(glm::lessThan(glm::vec2(c.max), center - off))) continue;
        m_layerCasters[m_layer].push_back(scene.keys[o]);
        spread = std::max(spread, rise * source);
        top    = std::max(top, c.max.z);
    }
    // Over a depth of the cell's own, its steps stay as fine whatever stands above it.
    if (source == 0.0f) top = seen.max.z;

    const float across = 2.0f * (around + spread);
    const float finest = 0.5f * cell.texel;
    m_view.side  = mapSide(across / finest + 2.0f * PAD);
    m_view.texel = std::max(finest, across / (static_cast<float>(m_view.side) - 2.0f * PAD));
    m_view.reach = std::max(1.0f, spread / m_view.texel);
    // On whole texels, so a receiver bakes the same whatever its cell holds besides.
    const glm::vec2 at   = glm::floor(center / m_view.texel) * m_view.texel;
    const float     half = 0.5f * static_cast<float>(m_view.side) * m_view.texel;
    const float     pad  = PAD * m_view.texel;
    const glm::mat4 projection = glm::ortho(at.x - half, at.x + half, at.y - half, at.y + half, -top - pad, pad - seen.min.z);
    m_view.depth = top - seen.min.z + 2.0f * pad;
    m_view.viewProj[m_layer] = GLDepth::shadowProjection(projection * lightView);
}

void GLLightmapBaker::lookFrom(const LightData& light, const RenderObjects& scene) {
    if (m_layer > 0) m_layerCasters[m_layer] = m_layerCasters[0];
    for (uint32_t i = 0; m_layer == 0 && i < scene.fixedCasterCount; ++i) {
        const uint32_t o = scene.scene[i];
        if (meet(light, scene.bounds[o])) m_layerCasters[0].push_back(scene.keys[o]);
    }
    const bool  cube   = castsThroughCube(light);
    const float fov    = cube ? POINT_FACE_FOV : spotMapFov(light);
    const float across = 2.0f * std::tan(0.5f * fov);
    // The share of the map past each edge of what it lights.
    const float rim    = 0.5f - (cube ? 1.0f : std::tan(light.outerConeAngle)) / across;
    const float range  = std::max(light.radius, 2.0f * SHADOW_NEAR);
    // Half a receiver's texel where the light ends, and a rim that a filter fits on.
    const float texels = std::max(across * range * 2.0f * m_layout.detail, (PAD + 1.0f) / rim);
    m_view.side  = mapSide(texels);
    m_view.texel = across / static_cast<float>(m_view.side);
    m_view.reach = std::max(1.0f, rim * static_cast<float>(m_view.side) - PAD);
    m_view.depth = range;

    const glm::mat4 projection = glm::perspective(fov, 1.0f, SHADOW_NEAR, range);
    const glm::vec3 way        = cube ? glm::vec3(0.0f) : glm::normalize(light.direction);
    const glm::mat4 lightView  = cube ? Vkm::OpenGL::cubeFaceView(m_layer, light.position)
        : glm::lookAt(light.position, light.position + way, Math::stableUp(way));
    m_view.viewProj[m_layer] = GLDepth::shadowProjection(projection * lightView);
}

void GLLightmapBaker::openPage() {
    // A page and its sky start lit: where no light is baked a texel casts nothing, and one the sky is not baked for sees all of it. A partial bake's are cleared too before they take the shown ones, as the driver would make a layer only copied into drawable on the CPU later. The page last, which the lights baked again are cleared in.
    m_pageTarget.setDrawBuffer(GL_COLOR_ATTACHMENT0);
    for (const Vkm::OpenGL::Texture* layers : {&m_lightmaps.bakingSky(), &m_lightmaps.bakingPages()}) {
        m_pageTarget.attachLayer(GL_COLOR_ATTACHMENT0, *layers, 0, m_opened);
        m_pageTarget.clearColor(0, glm::vec4(1.0f));
    }
    // A partial bake's then takes the shown ones, the channels baked again as lit as a new set's.
    if (m_partial) {
        m_lightmaps.bakingPages().copyFrom(m_lightmaps.shownPages(), 0, m_opened, m_opened, 1);
        m_lightmaps.bakingSky().copyFrom(m_lightmaps.shownSky(), 0, m_opened, m_opened, 1);
        std::array<bool, GLLightmaps::CHANNELS> lit{};
        for (const Planned& light : m_plan) lit[static_cast<size_t>(light.channel)] = true;
        Vkm::OpenGL::setColorMask(lit[0], lit[1], lit[2], lit[3]);
        m_pageTarget.clearColor(0, glm::vec4(1.0f));
        Vkm::OpenGL::setColorMask(true, true, true, true);
    }
    if (!m_partial) {
        m_pageTarget.attachLayer(GL_COLOR_ATTACHMENT0, *m_skyLeft, 0, m_opened);
        m_pageTarget.clearColor(0, glm::vec4(1.0f));
    }
    ++m_opened;
    ++m_done;
}

uint64_t GLLightmapBaker::finish(uint64_t most) {
    const uint32_t first = m_leveled;
    const auto     end   = static_cast<uint32_t>(std::min<uint64_t>(m_layout.pages, first + most));
    for (; m_leveled < end; ++m_leveled) m_lightmaps.makeLevels(m_leveled);
    m_done += end - first;
    if (m_leveled < m_layout.pages) return end - first;
    m_lightmaps.finishBake();
    m_releaseIn = RETIRE_FRAMES;
    m_baking    = false;
    const double ms = (secondsNow() - m_started) * 1000.0;
    if (m_partial) {
        LOG_INFO("Lightmaps baked again for %zu light(s), over %u page(s), in %.0f ms over %u frame(s)", m_plan.size(), m_layout.pages, ms, m_frames);
        return end - first;
    }
    m_baked = m_bakingSource;
    LOG_INFO(
        "Lightmaps baked: %u receiver(s) on %u page(s) at %g texels a meter, the sky and %zu light(s), in %.0f ms over "
        "%u frame(s)",
        m_receivers,
        m_layout.pages,
        m_layout.detail,
        m_plan.size() - 1,
        ms,
        m_frames
    );
    return end - first;
}

bool GLLightmapBaker::scratchMade() const {
    return m_position && m_normal && (m_partial || m_skyLeft);
}

void GLLightmapBaker::makeScratch() {
    // As large as the most any run holds.
    glm::uvec2 most(0u);
    for (const Run& run : m_layout.runs) most = glm::max(most, run.held);
    if (!m_position) {
        m_position = makeTarget("lightmap_bake_position", GL_RGBA32F, most);
        return;
    }
    if (!m_normal) {
        m_normal = makeTarget("lightmap_bake_normal", GL_RGBA16F, most);
        return;
    }
    const Vkm::OpenGL::TextureShape shape = {GL_TEXTURE_2D_ARRAY, GL_R16F, GLLightmaps::PAGE_SIZE, GLLightmaps::PAGE_SIZE, m_layout.pages, 1};
    m_skyLeft = std::make_unique<Vkm::OpenGL::Texture>("lightmap_bake_sky", shape);
}

uint64_t GLLightmapBaker::layerBytes() const {
    return static_cast<uint64_t>(m_maps->width()) * m_maps->height() * texelBytes(m_maps->shape().format);
}

uint64_t GLLightmapBaker::scratchRowBytes(uint32_t width) const {
    return static_cast<uint64_t>(width) * (texelBytes(m_position->shape().format) + texelBytes(m_normal->shape().format));
}

uint64_t GLLightmapBaker::clearMaps() {
    const uint32_t layers = layersOf(planned().kind);
    m_mapTarget.bind();
    for (uint32_t layer = 0; layer < layers; ++layer) {
        m_mapTarget.attachLayer(GL_DEPTH_ATTACHMENT, *m_maps, 0, layer);
        m_mapTarget.clearDepth(GLDepth::SHADOW_CLEAR);
    }
    m_mapsCleared = true;
    return layers * layerBytes();
}

uint64_t GLLightmapBaker::drawCasters(const GLBakeFrame& frame, uint64_t most) {
    const RenderObjects& scene = *frame.view.objects;
    const auto trianglesOf     = [&](uint32_t caster) { return casterTriangles(frame, caster); };
    uint64_t taken = 0;
    // The sky's depth starts at the cell's top, where what stands above it is drawn.
    Vkm::OpenGL::setDepthClamp(planned().kind == LightKind::Sky);
    while (castersLeft(scene)) {
        const std::vector<uint32_t>& casters = indicesOf(scene, m_layerCasters[m_layer], m_casterIndices[m_layer]);
        if (taken > 0 && taken + trianglesOf(casters[m_casterAt]) > most) break;
        uint64_t triangles = 0;
        const uint32_t end = runEnd(casters, m_casterAt, most - std::min(most, taken), triangles, trianglesOf);
        m_chunk.assign(casters.begin() + m_casterAt, casters.begin() + end);
        m_mapTarget.bind();
        m_mapTarget.attachLayer(GL_DEPTH_ATTACHMENT, *m_maps, 0, m_layer);
        m_casters.draw(frame, m_chunk, m_view.viewProj[m_layer], m_view.side, MeshOf::Base);
        m_casterAt = end;
        taken += triangles;
    }
    Vkm::OpenGL::setDepthClamp(false);
    return taken;
}

uint64_t GLLightmapBaker::clearBand(uint64_t most) {
    const glm::uvec2 held  = run().held;
    const uint64_t   bytes = scratchRowBytes(held.x);
    const uint32_t   rows  = rowsFor(bytes, m_cleared, held.y, most);
    bindScratch(*m_position, *m_normal);
    Vkm::OpenGL::setScissorTest(true);
    Vkm::OpenGL::setScissor(0, static_cast<int32_t>(m_cleared), held.x, rows);
    m_pageTarget.clearColor(0, glm::vec4(0.0f));
    m_pageTarget.clearColor(1, glm::vec4(0.0f));
    Vkm::OpenGL::setScissorTest(false);
    m_cleared += rows;
    return rows * bytes;
}

uint64_t GLLightmapBaker::drawReceivers(const GLBakeFrame& frame, uint64_t most) {
    const std::vector<uint32_t>& receivers = indicesOf(*frame.view.objects, run().receivers, m_receiverIndices);
    uint64_t texels = 0;
    const uint32_t end = runEnd(receivers, m_receiverAt, most, texels, [&](uint32_t receiver) {
        return squareTexels(frame, receiver);
    });
    m_chunk.assign(receivers.begin() + m_receiverAt, receivers.begin() + end);
    m_lightmaps.bindBakingObjects(*frame.view.objects, m_chunk);
    rasterReceivers(frame, *m_position, *m_normal, run().from, m_chunk);
    m_receiverAt = end;
    return texels;
}

uint64_t GLLightmapBaker::spreadBand(uint64_t most) {
    const glm::uvec2 held = run().held;
    uint64_t taken = 0;
    // Pass after pass while whole bands fit.
    do {
        const uint32_t rows = rowsFor(held.x, m_row, held.y, most - std::min(most, taken));
        spread(*m_position, *m_normal, held, m_spread + 1, m_row, rows);
        m_row += rows;
        taken += static_cast<uint64_t>(rows) * held.x;
        if (m_row == held.y) {
            m_row = 0;
            ++m_spread;
        }
    } while (m_spread < DILATE_PASSES && taken + static_cast<uint64_t>(std::min(BAND_ROWS, held.y - m_row)) * held.x <= most);
    return taken;
}

uint64_t GLLightmapBaker::shadeBand(uint64_t most) {
    const glm::uvec2 held = run().held;
    const uint32_t   rows = rowsFor(held.x, m_row, held.y, most);
    passUniforms();
    m_shadow.setUniform2i("u_origin", 0, static_cast<int>(m_row));
    shade(*m_position, *m_normal, *m_maps, m_lightmaps.bakingPages(), m_skyLeft.get(), m_lightmaps.bakingSky(), held.x, rows);
    m_done += rows;
    m_row  += rows;
    if (m_row == held.y) {
        m_row = 0;
        advance();
    }
    return static_cast<uint64_t>(rows) * held.x;
}

void GLLightmapBaker::passUniforms() {
    const Planned& planned = this->planned();
    const LightData& light = planned.light;
    const Run& run         = this->run();
    const bool lamp        = planned.kind == LightKind::Spot || planned.kind == LightKind::Point;
    const glm::vec3 way    = planned.kind == LightKind::Sky ? glm::vec3(0.0f) : glm::normalize(light.direction);
    m_shadow.setUniform1i("u_page", static_cast<int>(run.page));
    m_shadow.setUniform1i("u_row", static_cast<int>(run.from));
    m_shadow.setUniform2i("u_held", static_cast<int>(run.held.x), static_cast<int>(run.held.y));
    m_shadow.setUniform1i("u_channel", planned.channel);
    m_shadow.setUniform3f("u_lightPos", light.position.x, light.position.y, light.position.z);
    m_shadow.setUniform3f("u_lightDir", way.x, way.y, way.z);
    m_shadow.setUniform1f("u_source", lamp ? light.sourceRadius : std::tan(light.sourceRadius));
    m_shadow.setUniform1f("u_near", SHADOW_NEAR);
    m_shadow.setUniform1f("u_far", m_view.depth);
    m_shadow.setUniform1f("u_texel", m_view.texel);
    m_shadow.setUniform1f("u_reach", m_view.reach);
    m_shadow.setUniform1i("u_kind", static_cast<int>(planned.kind));
    for (uint32_t layer = 0; layer < layersOf(planned.kind); ++layer) {
        const std::string name = "u_viewProj[" + std::to_string(layer) + "]";
        m_shadow.setUniformMatrix4fv(name.c_str(), m_view.viewProj[layer]);
    }
    if (planned.kind != LightKind::Sky) return;
    for (uint32_t layer = 0; layer < LAYERS; ++layer) {
        const glm::vec3   up   = skyward(drawing().first + layer);
        const std::string name = "u_skyward[" + std::to_string(layer) + "]";
        m_shadow.setUniform3f(name.c_str(), up.x, up.y, up.z);
    }
    // The heights sum to half the directions: a texel facing up, hidden everywhere, sees none.
    m_shadow.setUniform1f("u_skyShare", 2.0f / static_cast<float>(SKY_DIRECTIONS));
}

void GLLightmapBaker::shade(
    const Vkm::OpenGL::Texture& position,
    const Vkm::OpenGL::Texture& normal,
    const Vkm::OpenGL::Texture& maps,
    const Vkm::OpenGL::Texture& pages,
    const Vkm::OpenGL::Texture* skyLeft,
    const Vkm::OpenGL::Texture& sky,
    uint32_t width,
    uint32_t rows
) {
    position.bindSlot(GLBindings::LightmapBakeSlots::POSITION);
    normal.bindSlot(GLBindings::LightmapBakeSlots::NORMAL);
    maps.bindSlot(GLBindings::LightmapBakeSlots::DEPTH);
    pages.bindImage(0, GL_READ_WRITE);
    if (skyLeft) skyLeft->bindImage(1, GL_READ_WRITE);
    sky.bindImage(2, GL_WRITE_ONLY);
    namespace Groups = GLBindings::ComputeGroups;
    m_shadow.dispatch(Groups::covering(width, Groups::IMAGE), Groups::covering(rows, Groups::IMAGE));
    Vkm::OpenGL::memoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
}

void GLLightmapBaker::bindScratch(const Vkm::OpenGL::Texture& position, const Vkm::OpenGL::Texture& normal) {
    const GLenum buffers[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    m_pageTarget.bind();
    m_pageTarget.attach(GL_COLOR_ATTACHMENT0, position);
    m_pageTarget.attach(GL_COLOR_ATTACHMENT1, normal);
    m_pageTarget.setDrawBuffers(buffers, 2);
}

void GLLightmapBaker::rasterReceivers(
    const GLBakeFrame& frame,
    const Vkm::OpenGL::Texture& position,
    const Vkm::OpenGL::Texture& normal,
    uint32_t from,
    const std::vector<uint32_t>& receivers
) {
    bindScratch(position, normal);
    Vkm::OpenGL::setViewport(0, -static_cast<int32_t>(from), GLLightmaps::PAGE_SIZE, GLLightmaps::PAGE_SIZE);
    Vkm::OpenGL::setDepthTest(false);
    Vkm::OpenGL::setDepthWrite(false);
    Vkm::OpenGL::setBlending(false);
    Vkm::OpenGL::setFaceCulling(false);

    frame.objects.bind();
    m_raster.bind();
    // The meshes they were given, as their places on the pages were sized from.
    const BatchSource source{*frame.view.objects, frame.mirror, frame.stream, 0};
    const auto& drawn = m_batcher.buildGrouped(receivers, source, MeshOf::Base);
    for (const InstanceDraw& draw : drawn) m_batcher.draw(draw);
}

void GLLightmapBaker::spread(
    const Vkm::OpenGL::Texture& position,
    const Vkm::OpenGL::Texture& normal,
    const glm::uvec2& held,
    int pass,
    uint32_t from,
    uint32_t rows
) {
    position.bindImage(0, GL_READ_WRITE);
    normal.bindImage(1, GL_READ_WRITE);
    m_dilate.setUniform2i("u_held", static_cast<int>(held.x), static_cast<int>(held.y));
    m_dilate.setUniform2i("u_origin", 0, static_cast<int>(from));
    m_dilate.setUniform1i("u_pass", pass);
    namespace Groups = GLBindings::ComputeGroups;
    m_dilate.dispatch(Groups::covering(held.x, Groups::IMAGE), Groups::covering(rows, Groups::IMAGE));
    Vkm::OpenGL::memoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
}

bool GLLightmapBaker::mapsFit() const {
    const LightKind kind = planned().kind;
    return m_maps && m_maps->width() == m_view.side && m_maps->layers() == layersOf(kind)
        && m_maps->shape().format == mapFormat(kind);
}

void GLLightmapBaker::makeMaps() {
    const LightKind kind = planned().kind;
    const Vkm::OpenGL::TextureShape shape = {GL_TEXTURE_2D_ARRAY, mapFormat(kind), m_view.side, m_view.side, layersOf(kind), 1};
    // Still in the frames in flight: freed once they are done.
    m_spentMaps = std::move(m_maps);
    m_spentIn   = RETIRE_FRAMES;
    m_maps      = std::make_unique<Vkm::OpenGL::Texture>("lightmap_bake_maps", shape, nearest());
}

} // namespace Vkm::Engine
