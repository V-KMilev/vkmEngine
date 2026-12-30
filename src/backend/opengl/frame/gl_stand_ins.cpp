#define VKM_LOG_CATEGORY "BACKEND::GL"

#include "frame/gl_stand_ins.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

#include <glm/gtc/matrix_transform.hpp>

#include "vkm_log/logger.h"

#include "base/math/aabb.h"
#include "core/frame/water/ripples.h"
#include "core/frame/water/wave_surface.h"
#include "io/asset/asset_loader.h"
#include "io/asset/engine_assets.h"
#include "io/asset/asset_names.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/texture_asset.h"
#include "system/render/decal_table.h"

namespace Vkm::Engine {

namespace {

// By their index in m_objects.
enum Object : uint32_t {
    STATIC_WHOLE,
    STATIC_PLAIN,
    STATIC_LAYERED,
    CUT_WHOLE,
    CUT_PLAIN,
    CLEAR_WHOLE,
    CLEAR_PLAIN,
    POSED_WHOLE,
    POSED_PLAIN,
    POSED_CUT,
    POSED_CUT_WHOLE,
    POSED_CLEAR_WHOLE,
    POSED_CLEAR_PLAIN,
    POND,       // still water
    SEA,        // under waves and ripples
    SHORE,      // still, at a waterline round what stands in it
    OBJECTS,
};

enum Lists : uint8_t {
    NO_LISTS  = 0,
    DECAL     = 1u << 0u,
    OUTLINES  = 1u << 1u,
    PARTICLES = 1u << 2u,
    WIND      = 1u << 3u,
};

constexpr uint32_t bit(Object object) { return 1u << object; }

struct Item {
    uint32_t objects;                       ///< A bit an Object.
    uint8_t  lists;                         ///< Lists.
    uint8_t  bakes = GLStandIns::NO_BAKES;  ///< GLStandIns::Bakes.
};

constexpr std::array ITEMS{
    Item{bit(STATIC_WHOLE), NO_LISTS},    // the rain, which falls in every slice; baked; the prepass's static; the solid shadow, into a cascade clamped and a spot's tile; the cubes
    Item{bit(STATIC_PLAIN), NO_LISTS},    // bakedPlain
    Item{bit(STATIC_LAYERED), NO_LISTS},  // layered
    Item{bit(CUT_WHOLE), NO_LISTS},       // pbr, alpha to coverage; the masked shadow
    Item{bit(CUT_PLAIN), NO_LISTS},       // plain
    Item{bit(CLEAR_WHOLE) | bit(CLEAR_PLAIN), NO_LISTS},  // pbr and plain blended
    Item{bit(POSED_CLEAR_WHOLE) | bit(POSED_CLEAR_PLAIN), NO_LISTS},  // skinned and plainSkinned blended
    Item{bit(POSED_WHOLE), NO_LISTS},     // skinned; the prepass's skinned; the posed solid shadow
    Item{bit(POSED_PLAIN), NO_LISTS},     // plainSkinned
    Item{bit(POSED_CUT) | bit(POSED_CUT_WHOLE), NO_LISTS},  // the posed masked shadow; skinned and plainSkinned, alpha to coverage
    Item{bit(STATIC_WHOLE) | bit(STATIC_PLAIN) | bit(POSED_WHOLE) | bit(POSED_PLAIN), OUTLINES},  // both outline programs, through walls and not
    Item{bit(CLEAR_WHOLE) | bit(POSED_CLEAR_WHOLE), PARTICLES},  // both prepass programs under glass; billboard and strip, there and over it; at half size, the half depth and the composite
    Item{bit(POND) - 1u, DECAL},          // the decal: its boxes' draw, the binning the cut-out and see-through surfaces ask, and the four programs laying it from the cells
    Item{bit(POND), NO_LISTS},            // water's forward and prepass programs, its fields
    Item{bit(SEA), WIND},                 // the grids, the swell and the ripples
    Item{bit(SHORE) | bit(STATIC_WHOLE) | bit(POSED_WHOLE), NO_LISTS},  // the shore's programs and textures
    Item{bit(STATIC_WHOLE), NO_LISTS, GLStandIns::LIGHTMAPS},  // the receivers' raster, the dilate and the shadow
    Item{bit(STATIC_WHOLE) | bit(STATIC_LAYERED), NO_LISTS, GLStandIns::VOLUME},  // both surfels, the fold, the relight and the fill
    Item{0, NO_LISTS, GLStandIns::PROBE},  // the sky's measure
    Item{0, NO_LISTS, GLStandIns::SKY},    // both paintings, the irradiance and the prefilter
};  ///< Each comment names the programs the item draws first. The bakes' items are last. The lights are in every slice.

// The bakes' items are drawn once: no bake's programs depend on the settings.
constexpr size_t firstBake() {
    size_t first = ITEMS.size();
    while (first > 0 && ITEMS[first - 1].bakes != GLStandIns::NO_BAKES) --first;
    return first;
}

constexpr size_t FIRST_BAKE = firstBake();

// The meters a slice is counted in, one for each kind of item.
constexpr uint8_t PASSES_METER = 0;
constexpr uint8_t WATER_METER  = 1;
constexpr uint8_t BAKES_METER  = 2;

constexpr uint8_t meterOf(const Item& item) {
    if (item.bakes != GLStandIns::NO_BAKES) return BAKES_METER;
    return (item.objects & (bit(POND) | bit(SEA) | bit(SHORE))) != 0 ? WATER_METER : PASSES_METER;
}

constexpr float SIDE = 0.4f;  ///< A cube's edge, meters.

constexpr double A_SLICE = 1.0 / 60.0;  // The seconds that pass from slice to slice, as in a frame of play, so that what appears in one presses the snow. The world's own clock stands still behind the splash.

// The static row and the posed row, both through the water's top for the shore.
glm::vec3 placeOf(uint32_t object) {
    if (object <= CLEAR_PLAIN) return {-1.4f + 0.4f * static_cast<float>(object), 0.15f, 0.0f};
    if (object <= POSED_CLEAR_PLAIN) return {-0.6f + 0.6f * static_cast<float>(object - POSED_WHOLE), 0.15f, -0.8f};
    return {0.0f, 0.0f, 0.0f};
}

glm::vec3 sizeOf(uint32_t object) {
    return object >= POND ? glm::vec3(4.0f, 0.1f, 4.0f) : glm::vec3(SIDE);
}

RenderObjects laidOut(MeshHandle cube, MeshHandle posed, const std::array<MaterialHandle, OBJECTS>& looks) {
    RenderObjects objects;
    objects.models.resize(OBJECTS);
    objects.bounds.resize(OBJECTS);
    objects.draws.resize(OBJECTS);
    objects.skinFirst.resize(OBJECTS);
    objects.keys.resize(OBJECTS);
    objects.bases.resize(OBJECTS);
    objects.levels.resize(OBJECTS);
    objects.fades.resize(OBJECTS);
    for (uint32_t object = 0; object < OBJECTS; ++object) {
        const bool isPosed   = object >= POSED_WHOLE && object <= POSED_CLEAR_PLAIN;
        const glm::vec3 at   = placeOf(object);
        const glm::vec3 size = sizeOf(object);
        ObjectDraw draw;
        draw.mesh                 = isPosed ? posed : cube;
        draw.material             = looks[object];
        draw.skinCount            = isPosed ? 1u : 0u;
        draw.water                = object >= POND ? static_cast<uint16_t>(object - POND + 1) : uint16_t{0};
        objects.models[object]    = glm::scale(glm::translate(glm::mat4(1.0f), at), size);
        objects.bounds[object]    = Math::AABB{at - 0.5f * size, at + 0.5f * size};
        objects.draws[object]     = draw;
        objects.skinFirst[object] = 0;
        objects.keys[object]      = object;
        objects.bases[object]     = draw.mesh;
        objects.fades[object]     = ObjectFade{};
    }
    Water pond;
    pond.ripples = 0.0f;
    Water sea;
    sea.waves = 1.0f;
    Water shore;
    shore.ripples   = 0.0f;
    shore.waterline = 1.0f;
    objects.waters  = {{pond, 0.0f}, {sea, 0.0f}, {shore, 0.0f}};
    return objects;
}

std::vector<LightData> lightsUnder(const glm::vec3& sun) {
    std::vector<LightData> lights;
    LightData light;
    light.color          = glm::vec3(1.0f);
    light.intensity      = 1.0f;
    light.shadows        = LightShadows::Live;
    light.shadowDistance = 10.0f;
    light.direction      = -sun;
    lights.push_back(light);
    light.type           = LightType::Spot;
    light.entitySlot     = 1;
    light.position       = {0.0f, 3.0f, 1.0f};
    light.direction      = glm::normalize(glm::vec3(0.0f, -1.0f, -0.3f));
    light.radius         = 8.0f;
    light.innerConeAngle = 0.5f;
    light.outerConeAngle = 0.7f;
    lights.push_back(light);
    light.type       = LightType::Point;
    light.entitySlot = 2;
    light.position   = {1.5f, 1.2f, 1.0f};
    light.radius     = 5.0f;
    lights.push_back(light);
    return lights;
}

std::vector<OutlineData> outlines() {
    std::vector<OutlineData> drawn;
    for (const Object object : {STATIC_WHOLE, STATIC_PLAIN, POSED_WHOLE, POSED_PLAIN}) {
        OutlineData outline;
        outline.object       = object;
        outline.color        = glm::vec3(1.0f);
        outline.width        = 2.0f;
        outline.throughWalls = object == STATIC_WHOLE || object == POSED_WHOLE;
        drawn.push_back(outline);
    }
    return drawn;
}

// A billboard and a strip of each blend, a meter before the eye.
void layParticles(const CameraData& eye, RenderView::SceneLists& out) {
    const glm::vec3 ahead = eye.position - glm::vec3(eye.invView[2]);
    ParticleData particle{};
    particle.positionSize = glm::vec4(ahead, 0.05f);
    particle.uvRect       = glm::vec4(0.0f, 0.0f, 1.0f, 1.0f);
    for (uint32_t i = 0; i < 2; ++i) {
        StripPoint point{};
        point.positionWidth = glm::vec4(ahead + glm::vec3(0.0f, 0.1f * static_cast<float>(i), 0.0f), 0.05f);
        point.params        = glm::vec4(static_cast<float>(i), 0.0f, 1.0f, 0.0f);
        out.stripPoints.push_back(point);
    }
    const ParticleStrip strip{0, 2, 0.0f};
    for (ParticleLists& blend : out.particles) {
        blend.billboards.assign(1, particle);
        blend.strips.assign(1, strip);
        blend.boxes.assign(1, ParticleData::boundsOf(particle));
    }
}

} // namespace

GLStandIns::GLStandIns(GLAssetPrograms& programs, GLSpentTextures& spent) : m_programs(programs), m_spent(spent) {}
GLStandIns::~GLStandIns() = default;

RenderSettings GLStandIns::shapeOf(const RenderSettings& settings) {
    const RenderSettings defaults;
    RenderSettings shape = settings;
    shape.ssrHalfResolution = defaults.ssrHalfResolution;
    shape.tonemap           = defaults.tonemap;
    shape.exposure          = defaults.exposure;
    shape.exposureMinimum   = defaults.exposureMinimum;
    shape.exposureMaximum   = defaults.exposureMaximum;
    shape.gradingLut        = defaults.gradingLut;
    shape.gradingStrength   = defaults.gradingStrength;
    shape.textureAnisotropy = defaults.textureAnisotropy;
    shape.shadowResolution  = defaults.shadowResolution;
    shape.softShadows       = defaults.softShadows;
    shape.probeResolution   = defaults.probeResolution;
    // Under 1 the upscale runs, at any scale.
    shape.renderScale = settings.renderScale < 1.0f ? RenderSettings::MIN_RENDER_SCALE : 1.0f;
    return shape;
}

size_t GLStandIns::roundItems() const {
    return m_baked ? FIRST_BAKE : ITEMS.size();
}

uint64_t GLStandIns::roundFor(const RenderSettings& settings) const {
    if (!m_drawn) return 0;
    const bool alike = m_rounds > 0 && shapeOf(settings) == shapeOf(m_settings);
    if (!alike) return m_rounds + 1;
    return underWay() ? m_rounds : 0;
}

uint32_t GLStandIns::left(uint64_t round, const RenderSettings& settings) const {
    const uint64_t ended = m_rounds - (underWay() ? 1 : 0);
    if (ended >= round || !due(settings)) return 0;
    const size_t items = (underWay() ? roundItems() - m_next : 0) + (round > m_rounds ? roundItems() : 0);
    return static_cast<uint32_t>(items);
}

std::optional<FrameJob::Piece> GLStandIns::next(const RenderSettings& settings) const {
    if (!due(settings)) return std::nullopt;
    return FrameJob::Piece{meterOf(ITEMS[underWay() ? m_next : 0]), 1, true};
}

size_t GLStandIns::slice(const RenderView& frame, size_t count) {
    if (!underWay()) {
        if (!due(*frame.settings)) return 0;
        ++m_rounds;
        m_next     = 0;
        m_settings = *frame.settings;
    }
    if (!m_world) {
        m_world = std::make_unique<World>(m_programs, m_spent);
        m_whole = make();
    }
    if (!m_whole) m_next = ITEMS.size();

    m_view.worldSeconds += A_SLICE;
    // The frame's own, but for its world.
    m_view.viewportX        = frame.viewportX;
    m_view.viewportY        = frame.viewportY;
    m_view.viewportWidth    = frame.viewportWidth;
    m_view.viewportHeight   = frame.viewportHeight;
    m_view.surfaceWidth     = frame.surfaceWidth;
    m_view.surfaceHeight    = frame.surfaceHeight;
    m_view.frameSeconds     = frame.frameSeconds;
    m_view.settings         = &m_settings;
    m_view.environment      = &m_environment;
    m_view.objects          = &m_objects;
    m_view.hasCamera        = true;
    m_view.weather.now.rain = 0.5f;
    m_view.weather.now.snow = 0.5f;
    m_view.weather.ground   = WeatherGround::under(m_view.weather.now);
    // Half rain leaves the snow no depth.
    m_view.weather.ground.snow = 1.0f;
    m_view.weather.ground.deep = 0.5f;

    const glm::vec3 eye(0.0f, 2.0f, 4.0f);
    const float aspect = static_cast<float>(std::max(m_view.sceneWidth(), 1u))
        / static_cast<float>(std::max(m_view.sceneHeight(), 1u));
    m_view.camera = CameraData::from(
        glm::lookAt(eye, glm::vec3(0.0f, 0.2f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f)),
        glm::perspective(glm::radians(60.0f), aspect, 0.1f, 100.0f),
        eye
    );

    // Items of one kind, as each kind has its own meter.
    const size_t from = m_next;
    const size_t end  = roundItems();
    while (m_next < end && m_next - from < count && meterOf(ITEMS[m_next]) == meterOf(ITEMS[from])) ++m_next;
    lay(from, m_next);
    m_baked = m_baked || m_next == ITEMS.size();
    return m_next - from;
}

void GLStandIns::drawn() {
    if (!underWay()) m_world.reset();
}

RenderReadiness GLStandIns::progress(const RenderSettings& settings) const {
    RenderReadiness readiness;
    readiness.total = static_cast<uint32_t>(roundItems());
    readiness.done  = readiness.total - std::min(left(roundFor(settings), settings), readiness.total);
    return readiness;
}

bool GLStandIns::make() {
    ResourceManager& resources = m_world->resources;
    const Loader loader = Loader::engine(resources).readingNow();
    const MeshHandle cube  = loadAsset<MeshAsset>(AssetName::mesh(EngineStandIns::MODEL, 0), loader);
    const MeshHandle posed = loadAsset<MeshAsset>(AssetName::mesh(EngineStandIns::MODEL, 1), loader);
    std::array<MaterialHandle, EngineStandIns::MATERIALS.size()> looks{};
    for (size_t i = 0; i < looks.size(); ++i) looks[i] = loadAsset<MaterialAsset>(EngineStandIns::MATERIALS[i], loader);
    const bool loaded = cube && posed && std::all_of(looks.begin(), looks.end(), [](const MaterialHandle& h) { return static_cast<bool>(h); });
    if (!loaded) {
        LOG_ERROR("The renderer's stand-ins did not load: a world's first draws of a program it lacks fall in play");
        return false;
    }
    const auto& [plain, plainCut, plainClear, whole, wholeCut, wholeClear] = looks;

    // Even weights of two layers, as a terrain's map holds them.
    constexpr uint32_t WEIGHTS = 4;
    TextureAsset weights;
    weights.params.width  = WEIGHTS;
    weights.params.height = WEIGHTS;
    for (uint32_t i = 0; i < WEIGHTS * WEIGHTS; ++i) weights.pixelData.insert(weights.pixelData.end(), {128, 127, 0, 0});
    MaterialAsset blend;
    blend.layers[0]    = plain;
    blend.layers[1]    = whole;
    blend.layerWeights = resources.add(std::move(weights));
    const MaterialHandle layered = resources.add(std::move(blend));

    m_objects = laidOut(cube, posed, {
        whole, plain, layered, wholeCut, plainCut, wholeClear, plainClear,
        whole, plain, plainCut, wholeCut, wholeClear, plainClear, plain, plain, plain
    });
    for (const ObjectDraw& draw : m_objects.draws) m_world->mirror.ensureDrawn(draw.mesh, draw.material, resources);
    m_palette.assign(1, glm::mat4(1.0f));

    // The waves as at time 0.
    m_wind   = {WaveSurface::at(m_environment.waves, 0.0), Ripples::at(m_environment.waves, 0.0), glm::vec2(0.0f)};
    m_lights = lightsUnder(m_environment.sunDirection());

    const glm::mat4 box = glm::scale(glm::translate(glm::mat4(1.0f), placeOf(STATIC_WHOLE)), glm::vec3(1.5f * SIDE));
    DecalData decal;
    decal.placeAt(box);
    decal.landsOn = surfaceBits(LandsOn::All);
    m_decals.assign(1, decal);
    m_decalMaterials.assign(1, plain);
    // A source of its own, so each reader takes it whole the first time and never again.
    m_decalSet.records   = &m_decals;
    m_decalSet.materials = &m_decalMaterials;
    m_decalSet.laying    = 1;
    m_decalSet.bounds    = Math::transform(box, Math::AABB{glm::vec3(-0.5f), glm::vec3(0.5f)});
    m_decalSet.size      = 1.5f * SIDE;
    m_decalSet.source    = DecalTable::newSource();
    m_outlines           = outlines();
    return true;
}

void GLStandIns::lay(size_t from, size_t to) {
    uint32_t shown = 0;
    uint8_t  lists = NO_LISTS;
    m_bakes = NO_BAKES;
    for (size_t i = from; i < to; ++i) {
        shown |= ITEMS[i].objects;
        lists |= ITEMS[i].lists;
        m_bakes |= ITEMS[i].bakes;
    }

    // The casters first, then the water; all of it is visible. A bake's slice casts nothing, so no capture's sun map is made for it.
    m_objects.visible.clear();
    m_objects.scene.clear();
    for (uint32_t object = 0; object < OBJECTS; ++object) {
        if ((shown & (1u << object)) == 0) continue;
        m_objects.visible.push_back(object);
        if (object < POND) m_objects.scene.push_back(object);
        // A capture pictures what is fixed alone.
        m_objects.draws[object].fixed = m_bakes != NO_BAKES && object < POND;
    }
    m_objects.casterCount = m_bakes == NO_BAKES ? static_cast<uint32_t>(m_objects.scene.size()) : 0u;
    for (const uint32_t object : m_objects.visible) {
        if (object >= POND) m_objects.scene.push_back(object);
    }
    // Each slice is a new world to its readers, read whole.
    m_objects.allChanged = true;
    m_objects.changed.clear();
    ++m_objects.serial;
    ++m_objects.fixedSerial;

    RenderView::SceneLists& out = m_view.lists;
    out.clear();
    if (m_whole) {
        out.lights       = m_lights;
        out.keyIndex     = 0;
        out.skinMatrices = &m_palette;
    }
    if (lists & DECAL) out.decals = m_decalSet;
    if (lists & OUTLINES) out.outlines = m_outlines;
    if (lists & WIND) out.waves = m_wind;
    if (lists & PARTICLES) layParticles(m_view.camera, out);
}

} // namespace Vkm::Engine
