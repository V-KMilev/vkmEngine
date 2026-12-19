#define VKM_LOG_CATEGORY "BACKEND::GL"

#include "offline/gl_probe_manager.h"

#include <algorithm>
#include <iterator>
#include <limits>
#include <numeric>

#include <glm/glm.hpp>
#include <glm/gtc/round.hpp>

#include "vkm_opengl/buffer/block.h"
#include "vkm_log/logger.h"
#include "vkm_opengl/buffer/buffer.h"

#include "gl_profiler.h"
#include "convention/gl_bindings.h"
#include "offline/gl_bake_frame.h"
#include "offline/gl_fixed_world.h"
#include "offline/gl_shaded_region.h"
#include "offline/gl_probe_baker.h"
#include "offline/capture/gl_scene_capture.h"
#include "storage/light/gl_irradiance_volume.h"
#include "storage/light/gl_probe_array.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

constexpr GLProbeArray::Shape SMALLEST{1, static_cast<int>(RenderSettings::PROBE_RESOLUTIONS[0])};

float longestHalf(const glm::vec3& box) {
    return glm::max(box.x, glm::max(box.y, box.z));
}

// In its box's longest half-extents.
float apartFrom(const glm::vec3& eye, const ProbeData& probe) {
    const float half = longestHalf(probe.halfExtents);
    return half > 0.0f ? glm::distance(eye, probe.position) / half : std::numeric_limits<float>::max();
}

} // namespace

// The arrays are bound before any probe is, and the first update() with a probe asks for its size.
GLProbeManager::GLProbeManager(GLSceneCapture& capture, GLCubeConvolver& convolver, const GLIBL& ibl)
    : m_baker(capture, convolver)
    , m_array(SMALLEST)
    , m_ibl(ibl) {}

GLProbeManager::~GLProbeManager() = default;

bool GLProbeManager::Placement::operator==(const Placement& other) const {
    constexpr uint32_t FINEST = *std::prev(std::end(RenderSettings::PROBE_RESOLUTIONS));
    return glm::distance(position, other.position) <= longestHalf(box) / static_cast<float>(FINEST)
        && box == other.box;
}

void GLProbeManager::assignLayers(const RenderView& view) {
    const std::vector<ProbeData>& probes = view.lists.probes;
    m_nearest.resize(probes.size());
    std::iota(m_nearest.begin(), m_nearest.end(), 0u);
    // Behind the loading screen the probes the world came with go first, so one added since, which is play's, takes none of their layers.
    const auto cameWith = [&](uint32_t i) {
        return m_due != ArrivalDue::None && std::binary_search(m_arrived.begin(), m_arrived.end(), probes[i].entitySlot);
    };
    std::sort(m_nearest.begin(), m_nearest.end(), [&](uint32_t a, uint32_t b) {
        if (cameWith(a) != cameWith(b)) return cameWith(a);
        const float toA = apartFrom(view.camera.position, probes[a]);
        const float toB = apartFrom(view.camera.position, probes[b]);
        return toA != toB ? toA < toB : probes[a].entitySlot < probes[b].entitySlot;
    });

    // A probe past the room has no layer and shows nothing, like one not baked yet.
    const size_t wanted   = std::min(probes.size(), static_cast<size_t>(GLProbeArray::MAX_PROBES));
    const size_t capacity = static_cast<size_t>(m_array.capacity());
    if (wanted < probes.size() && !m_toldFull) {
        LOG_WARNING(
            "%zu reflection probes in the scene: the %zu nearest the eye for their size are shown",
            probes.size(),
            wanted
        );
    }
    m_toldFull = wanted < probes.size();
    m_waiting  = wanted > capacity ? wanted - capacity : 0;
    m_state.resize(capacity);
    m_seen.assign(capacity, 0);
    m_layerOf.assign(probes.size(), -1);

    // Probes that already hold a layer keep it.
    for (size_t k = 0; k < wanted; ++k) {
        const uint32_t i = m_nearest[k];
        for (size_t layer = 0; layer < capacity; ++layer) {
            if (!m_state[layer].owned || m_state[layer].owner != probes[i].entitySlot) continue;
            m_layerOf[i]  = static_cast<int>(layer);
            m_seen[layer] = 1;
            break;
        }
    }

    // A layer whose probe is gone holds a capture of nothing in the scene.
    for (size_t layer = 0; layer < capacity; ++layer) {
        if (!m_seen[layer]) m_state[layer] = BakeState{};
    }

    // New probes take the free layers, unbaked.
    size_t nextFree = 0;
    for (size_t k = 0; k < wanted; ++k) {
        const uint32_t i = m_nearest[k];
        if (m_layerOf[i] >= 0) continue;
        while (nextFree < capacity && m_state[nextFree].owned) ++nextFree;
        if (nextFree == capacity) break;
        m_state[nextFree].owned = true;
        m_state[nextFree].owner = probes[i].entitySlot;
        m_layerOf[i]            = static_cast<int>(nextFree);
    }
}

int GLProbeManager::bind(const RenderView& view) {
    // Baked probes at their entities' layers, smallest box first (the shader's blend order).
    assignLayers(view);
    m_active.clear();
    for (size_t i = 0; i < view.lists.probes.size(); ++i) {
        const int layer = m_layerOf[i];
        if (layer < 0 || !m_state[static_cast<size_t>(layer)].baked) continue;
        m_active.push_back(static_cast<uint32_t>(i));
    }
    const auto volume = [&](uint32_t i) {
        const glm::vec3 h = view.lists.probes[i].halfExtents;
        return h.x * h.y * h.z;
    };
    std::sort(m_active.begin(), m_active.end(), [&](uint32_t a, uint32_t b) {
        if (volume(a) != volume(b)) return volume(a) < volume(b);
        return view.lists.probes[a].entitySlot < view.lists.probes[b].entitySlot;
    });

    // params.y carries the cube-array layer. The upload is skipped when the block matches last frame's.
    ProbeBlock block{};
    for (size_t p = 0; p < m_active.size(); ++p) {
        const ProbeData& pd = view.lists.probes[m_active[p]];
        block.probes[p].center  = glm::vec4(pd.position, 0.0f);
        block.probes[p].extents = glm::vec4(pd.halfExtents, 0.0f);
        block.probes[p].params  = glm::vec4(
            pd.falloff,
            static_cast<float>(m_layerOf[m_active[p]]),
            0.0f,
            0.0f
        );
    }
    m_block.send(block);
    m_block.bind(GL_UNIFORM_BUFFER, GLBindings::UBOBindingPoints::PROBES);

    m_array.bindIrradiance(GLBindings::ProbeTextureSlots::IRRADIANCE);
    m_array.bindPrefilter(GLBindings::ProbeTextureSlots::PREFILTER);
    m_array.bindSky();
    return static_cast<int>(m_active.size());
}

void GLProbeManager::update(const GLBakeFrame& frame, const GLIrradianceVolume* volume, const CaptureLighting& lighting) {
    const RenderView& view = frame.view;
    m_seconds += view.frameSeconds;
    m_array.endFrame();

    // In play the arrays only grow, so a level streaming its probes in and out does not remake them. Behind the loading screen they keep the shape arrive() asked for.
    if (!frame.covered && !view.lists.probes.empty()) {
        GLProbeArray::Shape shape = shapeFor(view);
        shape.capacity = std::max(shape.capacity, m_array.requested().capacity);
        request(shape);
    }
    assignLayers(view);
    const size_t n = layered(view);
    seeSources(frame, n, lighting);
    m_volume     = volume;
    m_volumeBake = volume ? volume->bakeId() : 0;
    judge(frame.covered);
    endStaleBake(frame, n);
    if (!m_baker.baking()) beginNext(frame, n);
}

void GLProbeManager::judge(bool covered) {
    if (!covered) {
        m_due = ArrivalDue::None;
        for (BakeState& st : m_state) st.owed = st.owned && outdated(st);
        return;
    }
    if (m_due != ArrivalDue::Asked || m_array.nextStep()) return;
    m_due = ArrivalDue::Taken;
    // One under way took its faces before the world was whole, so it starts over, this once.
    m_baker.end();
    for (BakeState& st : m_state) st.owed = st.owned && !isCurrent(st);
}

std::optional<FrameJob::Piece> GLProbeManager::next(const GLBakeFrame&) const {
    // First, so no step replaces more while a texture is still to be freed.
    if (const uint64_t texels = m_array.spentDue()) return FrameJob::Piece{FREE_METER, texels, false};
    if (m_baker.baking()) return m_baker.nextPiece();
    const std::optional<GLProbeArray::Step> step = m_array.nextStep();
    if (!step) return std::nullopt;
    return FrameJob::Piece{step->copies ? COPY_METER : MAKE_METER, step->bytes, true};
}

uint64_t GLProbeManager::run(const GLBakeFrame& frame, uint64_t most) {
    PROFILE_GPU_SCOPE("Render/ProbeBake");
    if (m_array.spentDue() > 0) return m_array.freeSpent();
    // The update() after the last step gives the probes that waited their layers, and begins their bakes.
    if (!m_baker.baking()) return m_array.step(most);
    const uint64_t units = m_baker.nextPiece().least;
    if (!m_baker.advance(frame, m_array, m_ibl, m_volume)) return units;
    recordBake();
    beginNext(frame, layered(frame.view));
    return units;
}

size_t GLProbeManager::layered(const RenderView& view) const {
    // The layers assignLayers() gave this frame, from this same view.
    return std::min(view.lists.probes.size(), m_layerOf.size());
}

GLProbeArray::Shape GLProbeManager::shapeFor(const RenderView& view) {
    // An array holds all its layers whatever is used, so it is sized to the scene, not to the most a scene may hold.
    if (view.lists.probes.empty()) return SMALLEST;
    const auto most = static_cast<size_t>(GLProbeArray::MAX_PROBES);
    const size_t room = std::min<size_t>(glm::ceilPowerOfTwo(view.lists.probes.size()), most);
    return {static_cast<int>(room), static_cast<int>(view.settings->probeResolution)};
}

void GLProbeManager::request(const GLProbeArray::Shape& shape) {
    const GLProbeArray::Shape asked = m_array.requested();
    if (shape == asked) return;
    m_array.request(shape);
    if (shape.resolution == asked.resolution) return;
    for (BakeState& st : m_state) st.baked = false;
    m_baker.end();
}

void GLProbeManager::seeSources(const GLBakeFrame& frame, size_t n, const CaptureLighting& lighting) {
    // What each probe would be made from, every frame: its place, its box and the fixed world in its region. Also the lights that reach its region, so a lamp moving across the world does not refresh every probe.
    for (size_t i = 0; i < n; ++i) {
        if (m_layerOf[i] < 0) continue;
        const ProbeData& pd = frame.view.lists.probes[i];
        BakeState& st = m_state[static_cast<size_t>(m_layerOf[i])];
        // One in place keeps the region it had, which the fixed world has at hand.
        Placement placed{pd.position, pd.halfExtents};
        if (placed == st.seen.last().placed) placed = st.seen.last().placed;
        const uint64_t fixed = frame.fixed.digest(captureRegion(placed.bounds()), GLFixedWorld::Reads::Looks);
        st.seen.see({placed, fixed}, frame.view.frameSeconds);
        // Where it was captured, so one that is carried is not refreshed for what it passes.
        st.light.follow(frame, lighting, (st.baked ? st.bakedFrom.placed : placed).bounds());
    }
}

size_t GLProbeManager::firstDue(const GLBakeFrame& frame, size_t n) const {
    const glm::vec3 sun = shadingSun(frame.view.lists.lights);
    for (const uint32_t i : m_nearest) {
        if (i >= n || m_layerOf[i] < 0 || !m_state[static_cast<size_t>(m_layerOf[i])].owed) continue;
        // Behind the loading screen all that went up is up, and what comes since is play's.
        if (frame.covered) return i;
        const Math::AABB box = m_state[static_cast<size_t>(m_layerOf[i])].seen.last().placed.bounds();
        if (frame.fixed.isUp(captureRegion(box)) && frame.fixed.isShadeUp(box, sun)) return i;
    }
    return n;
}

void GLProbeManager::endStaleBake(const GLBakeFrame& frame, size_t n) {
    // The bake under way goes on while its probe has its layer: one it needed while the volume that lights it stands, a refresh while no probe is owed a bake.
    if (!m_baker.baking()) return;
    const size_t probe = probeOf(m_baker.layer(), n);
    bool goesOn = probe < n && frame.view.lists.probes[probe].entitySlot == m_job.owner;
    if (goesOn && m_job.needed) {
        goesOn = m_job.volumeBake == m_volumeBake;
    } else if (goesOn) {
        goesOn = firstDue(frame, n) == n;
    }
    if (!goesOn) m_baker.end();
}

void GLProbeManager::recordBake() {
    BakeState& baked = m_state[static_cast<size_t>(m_baker.layer())];
    baked.baked      = true;
    baked.bakedFrom  = m_job.from;
    baked.volumeBake = m_job.volumeBake;
    baked.light.setLitBy(m_job.lighting);
    baked.captured   = m_seconds;
    baked.owed       = false;
    if (!m_job.needed) return;
    LOG_INFO(
        "Reflection probe baked: layer %d, %d a face, at (%.1f, %.1f, %.1f)",
        m_baker.layer(),
        m_array.resolution(),
        m_job.from.placed.position.x,
        m_job.from.placed.position.y,
        m_job.from.placed.position.z
    );
}

size_t GLProbeManager::probeOf(int layer, size_t n) const {
    for (size_t i = 0; i < n; ++i) {
        if (m_layerOf[i] == layer) return i;
    }
    return n;
}

size_t GLProbeManager::firstStale(const RenderView& view, size_t n) const {
    size_t first = n;
    double best  = -1.0;
    for (size_t i = 0; i < n; ++i) {
        const int layer = m_layerOf[i];
        if (layer < 0) continue;
        const ProbeData& pd = view.lists.probes[i];
        const BakeState& st = m_state[static_cast<size_t>(layer)];
        const bool inPlace  = st.bakedFrom.placed == Placement{pd.position, pd.halfExtents};
        if (!st.baked || st.light.isCurrent() || !inPlace) continue;
        const double waited = m_seconds - st.captured;
        if (waited < CAPTURE_REST) continue;
        const double score = waited / (1.0 + apartFrom(view.camera.position, pd));
        if (score > best) {
            best  = score;
            first = i;
        }
    }
    return first;
}

bool GLProbeManager::beginNext(const GLBakeFrame& frame, size_t n) {
    // Not into arrays about to be replaced: their steps go between two bakes.
    if (m_array.nextStep()) return false;
    const size_t needed = firstDue(frame, n);
    const size_t probe  = needed == n && !frame.covered ? firstStale(frame.view, n) : needed;
    if (probe == n) return false;

    const ProbeData& pd = frame.view.lists.probes[probe];
    const BakeState& st = m_state[static_cast<size_t>(m_layerOf[probe])];
    m_job.owner      = pd.entitySlot;
    m_job.needed     = probe == needed;
    m_job.from       = st.seen.last();
    m_job.volumeBake = m_volumeBake;
    m_job.lighting   = lightOver(frame, st.light.now(), m_job.from.placed.bounds());
    m_baker.begin(m_array, m_layerOf[probe], pd);
    return true;
}

void GLProbeManager::invalidate() {
    for (BakeState& st : m_state) st.baked = st.owed = false;
    m_baker.end();
    m_due = ArrivalDue::None;
}

void GLProbeManager::arrive(const RenderView& view) {
    request(shapeFor(view));
    m_due = ArrivalDue::Asked;
    m_arrived.clear();
    for (const ProbeData& probe : view.lists.probes) m_arrived.push_back(probe.entitySlot);
    std::sort(m_arrived.begin(), m_arrived.end());
}

uint32_t GLProbeManager::arrivalLeft() const {
    if (m_due != ArrivalDue::Taken) return m_due == ArrivalDue::Asked ? 1 : 0;
    return static_cast<uint32_t>(std::count_if(m_state.begin(), m_state.end(), [](const BakeState& st) { return st.owed; }));
}

RenderReadiness GLProbeManager::progress() const {
    RenderReadiness progress;
    progress.total = static_cast<uint32_t>(m_waiting);
    for (const BakeState& st : m_state) {
        if (!st.owned) continue;
        ++progress.total;
        if (!st.owed) ++progress.done;
    }
    return progress;
}

bool GLProbeManager::resting() const {
    if (m_baker.baking() || m_array.nextStep() || m_waiting > 0) return false;
    for (const BakeState& st : m_state) {
        if (st.owned && (!isCurrent(st) || !st.light.isResting())) return false;
    }
    return true;
}

bool GLProbeManager::isCurrent(const BakeState& st) const {
    return st.baked && st.volumeBake == m_volumeBake
        && st.seen.last() == st.bakedFrom && st.light.isCurrent();
}

bool GLProbeManager::outdated(const BakeState& st) const {
    const bool changed = st.seen.last() != st.bakedFrom;
    return !st.baked || st.volumeBake != m_volumeBake || (changed && st.seen.settled());
}

} // namespace Vkm::Engine
