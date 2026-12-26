#include "frame/light/gl_sun_layer_cache.h"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <cstdlib>
#include <utility>

#include <glm/gtc/matrix_transform.hpp>

#include "asset/gl_asset_mirror.h"
#include "base/math/axes.h"
#include "frame/light/gl_caster_look.h"
#include "frame/light/gl_shadow_shape.h"
#include "resource/asset/mesh_asset.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

constexpr uint32_t LAYER_STEPS = 128;  ///< A layer's window moves in steps of its edge over this, and a change draws again the steps it stands in.

constexpr float OPEN_SKY_ROOM = 64.0f;  ///< How far over and under the eye that layer spans at the least, in meters, for what moves there. Its ends move in steps of as much, as a new depth draws it whole.

constexpr float LAYER_DEPTH_MARGIN = 1.0f;  ///< Depth a layer spans past its fixed casters, in meters: a flat floor under a sun straight above has none of its own.

} // namespace

SunLayerRect SunLayerJob::placeOf(const Math::AABB& box) const {
    const Math::AABB seen = Math::transform(lightVP, box);
    const glm::vec2  size(rect.width, rect.height);
    const auto texelAt = [&](const glm::vec2& at) { return glm::uvec2(glm::clamp(at, glm::vec2(0.0f), size)); };
    const glm::uvec2 from = texelAt(glm::floor((0.5f * glm::vec2(seen.min) + 0.5f) * size));
    const glm::uvec2 to   = texelAt(glm::ceil((0.5f * glm::vec2(seen.max) + 0.5f) * size));
    return {rect.x + from.x, rect.y + from.y, to.x - from.x, to.y - from.y};
}

bool SunLayerJob::draws(const Math::AABB& box) const {
    if (stale.empty()) return true;
    const SunLayerRect at = placeOf(box);
    const auto below = [&](const SunLayerRect& place) { return place.y + place.height <= at.y; };
    for (auto place = std::partition_point(stale.begin(), stale.end(), below); place != stale.end(); ++place) {
        if (place->y >= at.y + at.height) return false;
        if (at.x < place->x + place->width && place->x < at.x + at.width) return true;
    }
    return false;
}

float GLSunLayerCache::widening(uint32_t edge) {
    const float margin = static_cast<float>(edge / LAYER_STEPS) + SHADOW_RIM;
    return static_cast<float>(edge) / (static_cast<float>(edge) - 2.0f * margin);
}

void GLSunLayerCache::invalidate() {
    *this = GLSunLayerCache();
}

void GLSunLayerCache::forgetOpenSky() {
    m_layers[OPEN_SKY_LAYER].drawn = false;
}

void GLSunLayerCache::beginFrame() {
    m_jobs.clear();
    m_followed = false;
}

void GLSunLayerCache::fit(
    const SunLayerFit& sun,
    const RenderObjects& objects,
    const GLAssetMirror& mirror,
    ShadowUBOData& data
) {
    constexpr uint32_t N = NUM_CASCADES;
    if (!follow(objects, mirror)) return;
    data.layerCount = static_cast<int>(N);
    // The fixed casters' reach along the sun, from their box's center.
    const float boxReach = glm::dot(glm::abs(sun.dir), m_fixedBox.halfExtent());
    const float boxAlong = glm::dot(sun.dir, m_fixedBox.center());
    for (uint32_t c = 0; c < N; ++c) {
        SunLayer wanted;
        wanted.dir       = sun.dir;
        wanted.texel     = 2.0f * sun.halfWidths[c] / static_cast<float>(sun.edge);
        wanted.nearDepth = boxAlong - boxReach - LAYER_DEPTH_MARGIN;
        wanted.farDepth  = boxAlong + boxReach + LAYER_DEPTH_MARGIN;
        wanted.drawn     = true;
        fitLayer(sun, c, wanted);
        data.layers[c] = entryOf(c, sun.edge);
    }
    m_turn = (m_turn + 1) % N;
}

void GLSunLayerCache::fitOpenSky(
    const glm::vec3& eye,
    const RenderObjects& objects,
    const GLAssetMirror& mirror,
    ShadowUBOData& data
) {
    const bool moves = objects.casterCount > objects.fixedCasterCount;
    if (!follow(objects, mirror) && !moves) return;
    SunLayerFit above;
    above.dir  = Math::WORLD_DOWN;
    above.eye  = eye;
    above.edge = GLShadowAtlas::OPEN_SKY_RES;
    SunLayer wanted;
    wanted.dir       = above.dir;
    wanted.texel     = GLShadowAtlas::OPEN_SKY_TEXEL;
    wanted.nearDepth = -OPEN_SKY_ROOM * std::ceil(std::max(m_fixedBox.max.y / OPEN_SKY_ROOM, eye.y / OPEN_SKY_ROOM + 1.0f));
    wanted.farDepth  = -OPEN_SKY_ROOM * std::floor(std::min(m_fixedBox.min.y / OPEN_SKY_ROOM, eye.y / OPEN_SKY_ROOM - 1.0f));
    wanted.drawn     = true;
    SunLayer& kept = m_layers[OPEN_SKY_LAYER];
    if (kept.nearDepth != wanted.nearDepth || kept.farDepth != wanted.farDepth) kept.drawn = false;
    fitLayer(above, OPEN_SKY_LAYER, wanted);
    data.sky     = entryOf(OPEN_SKY_LAYER, above.edge);
    data.openSky = 1;
    if (!moves) return;

    const size_t first = m_jobs.size();
    addRect(OPEN_SKY_LAYER, {kept.window, kept.window + glm::ivec2(static_cast<int>(above.edge))}, above.edge);
    for (size_t j = first; j < m_jobs.size(); ++j) m_jobs[j].movers = true;
}

bool GLSunLayerCache::follow(const RenderObjects& objects, const GLAssetMirror& mirror) {
    const bool any = objects.fixedCasterCount > 0;
    if (m_followed) return any;
    if (!any && m_serial) invalidate();
    m_followed = true;
    ++m_follows;
    if (any) followCasters(objects, mirror);
    return any;
}

void GLSunLayerCache::followCasters(const RenderObjects& objects, const GLAssetMirror& mirror) {
    const bool follows = m_serial && (objects.serial == *m_serial || objects.followsOn(*m_serial));
    const bool copies  = mirror.castersRevision() != m_castersRevision;
    const bool windy   = !objects.swaying.empty();
    const bool turned  = std::exchange(m_windy, windy) != windy;
    m_serial          = objects.serial;
    m_castersRevision = mirror.castersRevision();

    m_stale.clear();
    const Math::AABB held = m_fixedBox;
    const auto markStale = [&](const Math::AABB& box) {
        if (box.valid()) m_stale.push_back(box);
    };
    const uint32_t* caster = nullptr;  // the walk's place in the fixed casters' run, which is in object order
    const uint32_t* const last = objects.scene.data() + objects.fixedCasterCount;
    GLCasterLook look;
    // stood: the object is known to stand where it did.
    const auto note = [&](uint32_t object, bool stood) {
        Shown& shown = m_shown[object];
        Shown now;
        while (caster != last && *caster < object) ++caster;
        const bool casts = caster != last && *caster == object && !objects.swaysNow(object);
        Math::AABB shape = Math::AABB::empty();  // around each level, in its own space
        if (casts) {
            // A layer draws the level its texel picks, so every level counts.
            const auto take = [&](const MeshHandle& mesh, float from) {
                look.follow(mesh, objects.draws[object].material, mirror);
                now.drawn = fnv1a64Bytes(&from, sizeof(from), fnv1a64Words(&look.drawn, 1, now.drawn));
                if (look.shape) shape.expand(look.shape->bounds());
            };
            now.drawn = FNV1A_OFFSET_BASIS;
            take(objects.bases[object], 0.0f);
            for (const ObjectLevel& level : objects.levels[object]) take(level.mesh, level.from);
            now.placed = stood ? shown.placed : signMatrix(objects.models[object]);
        }
        if (now.drawn == shown.drawn && now.placed == shown.placed) return;
        if (casts) {
            if (shape.valid()) now.box = Math::transform(objects.models[object], shape);
            m_fixedBox.expand(now.box);
            m_fixedBox.expand(objects.bounds[object]);
        }
        markStale(shown.box);
        markStale(now.box);
        shown = now;
    };

    const size_t count = objects.draws.size();
    // What is gone from the end is in no list.
    for (size_t object = count; object < m_shown.size(); ++object) markStale(m_shown[object].box);
    m_shown.resize(count);
    if (follows) {
        caster = objects.scene.data();
        for (const uint32_t object : objects.remade) note(object, false);
    }
    if (!follows || copies || turned) {
        caster = objects.scene.data();
        for (uint32_t object = 0; object < count; ++object) note(object, follows);
    }
    if (m_fixedBox.min == held.min && m_fixedBox.max == held.max) return;
    for (SunLayer& layer : m_layers) layer.drawn = false;
}

glm::ivec2 GLSunLayerCache::SunLayer::windowAt(const glm::vec3& eye, uint32_t edge, uint32_t step) const {
    const glm::mat4  toLight = glm::lookAt(glm::vec3(0.0f), dir, Math::stableUp(dir));
    const glm::vec3  place   = glm::vec3(toLight * glm::vec4(eye, 1.0f));
    const glm::dvec2 grid    = glm::dvec2(place.x, place.y) / static_cast<double>(texel);
    const glm::dvec2 steps   = glm::floor(grid / static_cast<double>(step));
    return glm::ivec2(steps) * static_cast<int>(step) - glm::ivec2(static_cast<int>(edge / 2));
}

void GLSunLayerCache::fitLayer(const SunLayerFit& sun, uint32_t cascade, const SunLayer& wanted) {
    const uint32_t edge = sun.edge;
    const uint32_t step = edge / LAYER_STEPS;
    const int span = static_cast<int>(edge);

    SunLayer& layer = m_layers[cascade];
    if (std::exchange(layer.fits, m_follows) + 1 != m_follows) layer.drawn = false;
    // Against the layer's own grid, which may lag the sun: it is read as what it shows.
    const glm::ivec2 window = layer.drawn ? layer.windowAt(sun.eye, edge, step) : glm::ivec2(0);
    const glm::ivec2 moved  = window - layer.window;
    const bool left   = !layer.drawn || std::abs(moved.x) >= span || std::abs(moved.y) >= span;
    const bool turned = layer.dir != wanted.dir || layer.texel != wanted.texel;

    // Drawn whole now: a layer the eye left, or whose sun turned so far that a shadow across its depth moved a window's step. A smaller turn waits its turn, one layer a frame.
    const float shifted = glm::length(glm::cross(layer.dir, wanted.dir)) * (layer.farDepth - layer.nearDepth);
    const bool  jumped  = turned && shifted > layer.texel * static_cast<float>(step);
    if (left || jumped || (turned && cascade == m_turn)) {
        layer        = wanted;
        layer.fits   = m_follows;
        layer.window = layer.windowAt(sun.eye, edge, step);
        addRect(cascade, {layer.window, layer.window + glm::ivec2(span)}, edge);
        return;
    }

    const glm::ivec2 before = std::exchange(layer.window, window);
    const glm::ivec2 end    = window + glm::ivec2(span);
    // The columns the move uncovered, whole; then the rows, less the corner those drew.
    if (moved.x > 0) addRect(cascade, {{before.x + span, window.y}, end}, edge);
    if (moved.x < 0) addRect(cascade, {window, {before.x, end.y}}, edge);
    const int fromX = std::max(window.x, before.x);
    const int toX   = std::min(window.x, before.x) + span;
    if (moved.y > 0) addRect(cascade, {{fromX, before.y + span}, {toX, end.y}}, edge);
    if (moved.y < 0) addRect(cascade, {{fromX, window.y}, {toX, before.y}}, edge);
    addStale(cascade, edge);
}

void GLSunLayerCache::addStale(uint32_t cascade, uint32_t edge) {
    if (m_stale.empty()) return;
    const SunLayer& layer   = m_layers[cascade];
    const glm::ivec2 window = layer.window;
    const glm::ivec2 end    = window + glm::ivec2(static_cast<int>(edge));

    // The steps of the window a change stands in. Past the window nothing is stale: a move that uncovers it draws it then.
    constexpr int STEPS = static_cast<int>(LAYER_STEPS);
    const int by = static_cast<int>(edge / LAYER_STEPS);
    std::bitset<LAYER_STEPS * LAYER_STEPS> cells;
    const glm::mat4 toLight = glm::lookAt(glm::vec3(0.0f), layer.dir, Math::stableUp(layer.dir));
    const glm::vec2 foot(window);
    const glm::vec2 head(end);
    for (const Math::AABB& box : m_stale) {
        const Math::AABB seen = Math::transform(toLight, box);
        const glm::vec2  from = glm::clamp(glm::floor(glm::vec2(seen.min) / layer.texel), foot, head);
        const glm::vec2  to   = glm::clamp(glm::ceil(glm::vec2(seen.max) / layer.texel), foot, head);
        const glm::ivec2 low  = (glm::ivec2(from) - window) / by;
        const glm::ivec2 high = (glm::ivec2(to) - window + by - 1) / by;
        for (int y = low.y; y < high.y; ++y) {
            for (int x = low.x; x < high.x; ++x) cells.set(y * STEPS + x);
        }
    }
    if (cells.none()) return;
    // Once they cover the window, drawing it whole draws no more.
    if (cells.all()) {
        addRect(cascade, {window, end}, edge);
        return;
    }
    std::vector<GridRect> runs;  // each row's runs of stale steps, from the foot up
    for (int y = 0; y < STEPS; ++y) {
        for (int x = 0; x < STEPS; ++x) {
            if (!cells.test(y * STEPS + x)) continue;
            const int first = x;
            while (x + 1 < STEPS && cells.test(y * STEPS + x + 1)) ++x;
            runs.push_back({window + glm::ivec2(first, y) * by, window + glm::ivec2(x + 1, y + 1) * by});
        }
    }
    addRect(cascade, {window, end}, edge, runs);
}

Shadow2DGPU GLSunLayerCache::entryOf(uint32_t cascade, uint32_t edge) const {
    const SunLayer& layer = m_layers[cascade];
    // Read wrapped, so any whole number of edges off is the same texel; the nearest keeps coordinates small. A texel i spans [i, i + 1), as in addRect().
    const double width = static_cast<double>(edge) * static_cast<double>(layer.texel);
    const glm::dvec2 corner = glm::floor(glm::dvec2(layer.window) / static_cast<double>(edge)) * width;
    const float depth = layer.farDepth - layer.nearDepth;
    const glm::dmat4 toGrid = glm::dmat4(glm::lookAt(glm::vec3(0.0f), layer.dir, Math::stableUp(layer.dir)));
    const glm::dmat4 toTile = glm::ortho<double>(
        corner.x,
        corner.x + width,
        corner.y,
        corner.y + width,
        static_cast<double>(layer.nearDepth),
        static_cast<double>(layer.farDepth)
    );

    const glm::mat4 lightVP(toTile * toGrid);
    Shadow2DGPU entry = Shadow2DGPU::orthographic(
        lightVP,
        layer.texel,
        static_cast<float>(width),
        depth,
        0.0f
    );
    entry.atlas = GLShadowAtlas::sunLayerUV(cascade);
    return entry;
}

void GLSunLayerCache::addRect(
    uint32_t cascade,
    const GridRect& rect,
    uint32_t edge,
    const std::vector<GridRect>& stale
) {
    const SunLayer& layer = m_layers[cascade];
    const int span = static_cast<int>(edge);
    const glm::dmat4 grid = glm::dmat4(glm::lookAt(glm::vec3(0.0f), layer.dir, Math::stableUp(layer.dir)));
    const double size = static_cast<double>(layer.texel);
    // Where the layer wraps: floored, as a grid coordinate runs below zero.
    const auto wrapAt = [&](int at) {
        return (at >= 0 ? at / span : (at - span + 1) / span) * span;
    };
    for (int y = rect.from.y; y < rect.to.y;) {
        const int yEnd = std::min(rect.to.y, wrapAt(y) + span);
        for (int x = rect.from.x; x < rect.to.x;) {
            const int xEnd = std::min(rect.to.x, wrapAt(x) + span);
            const glm::dmat4 over = glm::ortho<double>(
                x * size,
                xEnd * size,
                y * size,
                yEnd * size,
                static_cast<double>(layer.nearDepth),
                static_cast<double>(layer.farDepth)
            );
            const SunLayerRect place{
                static_cast<uint32_t>(x - wrapAt(x)),
                static_cast<uint32_t>(y - wrapAt(y)),
                static_cast<uint32_t>(xEnd - x),
                static_cast<uint32_t>(yEnd - y)
            };
            SunLayerJob job{glm::mat4(over * grid), place, cascade, MeshAsset::distanceSpanning(layer.texel), false, {}};
            for (const GridRect& run : stale) {
                const glm::ivec2 from = glm::max(run.from, glm::ivec2(x, y));
                const glm::ivec2 to   = glm::min(run.to, glm::ivec2(xEnd, yEnd));
                if (glm::any(glm::lessThanEqual(to, from))) continue;
                job.stale.push_back({
                    static_cast<uint32_t>(from.x - wrapAt(x)),
                    static_cast<uint32_t>(from.y - wrapAt(y)),
                    static_cast<uint32_t>(to.x - from.x),
                    static_cast<uint32_t>(to.y - from.y)
                });
            }
            if (stale.empty() || !job.stale.empty()) m_jobs.push_back(std::move(job));
            x = xEnd;
        }
        y = yEnd;
    }
}

} // namespace Vkm::Engine
