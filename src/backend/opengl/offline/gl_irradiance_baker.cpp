#define VKM_LOG_CATEGORY "BACKEND::GL"

#include "offline/gl_irradiance_baker.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <utility>

#include <glm/glm.hpp>

#include "vkm_log/logger.h"
#include "vkm_opengl/buffer/readback_buffer.h"
#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/texture/texture.h"

#include "gl_profiler.h"

#include "asset/gl_spent_textures.h"
#include "convention/gl_bindings.h"
#include "convention/gl_depth.h"
#include "base/profiler.h"
#include "offline/capture/gl_capture_shadow.h"
#include "offline/capture/gl_scene_capture.h"
#include "offline/gl_bake_frame.h"
#include "offline/gl_fixed_world.h"
#include "offline/gl_shaded_region.h"
#include "storage/light/gl_ibl.h"
#include "ecs/settings/environment.h"
#include "resource/asset/texture_asset.h"
#include "system/render/probe_fill.h"
#include "system/render/probe_walls.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

constexpr int MAX_ATLAS_WIDTH = static_cast<int>(MAX_TEXTURE_EDGE);  ///< Widest the atlas grows before it takes another row of tiles.

// The probes sit at texel centers, so a (worldPos - boxMin) / boxSize lookup interpolates them; the relight places them so too (shaders/opengl/offline/irradiance/relight).
glm::vec3 probePosition(const IrradianceVolumeData& data, uint32_t cell) {
    const glm::uvec3& res = data.resolution;
    const glm::uvec3 at(cell % res.x, (cell / res.x) % res.y, cell / (res.x * res.y));
    return data.center - data.halfExtents + data.halfExtents * 2.0f * (glm::vec3(at) + 0.5f) / glm::vec3(res);
}

Math::AABB boxOf(const IrradianceVolumeData& data) {
    return {data.center - data.halfExtents, data.center + data.halfExtents};
}

uint32_t cellCount(const IrradianceVolumeData& data) {
    return data.resolution.x * data.resolution.y * data.resolution.z;
}

constexpr uint32_t TILE_TEXELS = 6 * GLIrradianceBaker::FACE_SIZE * GLIrradianceBaker::FACE_SIZE;  ///< A probe's, its six faces side by side.
constexpr uint32_t FACE_RAYS   = GLIrradianceBaker::FACE_SIZE * GLIrradianceBaker::SURFEL_RAYS;    ///< Along a face's edge.

constexpr uint32_t SURFEL_BYTES = 4 * sizeof(uint32_t);  ///< A texel of the atlas, GL_RGBA32UI.
constexpr uint32_t SH_BYTES     = 4 * sizeof(uint16_t);  ///< A texel of a grid's coefficient, GL_RGBA16F.

// A probe's verdict, as shaders/opengl/offline/irradiance/relight writes it.
struct Verdict {
    uint32_t trusted;
    uint32_t sights[3];  ///< Along X, Y and Z: where a wall stands ahead and how much it closes, then the same behind (packUnorm4x8).
};

} // namespace

GLIrradianceBaker::GLIrradianceBaker(
    GLSceneCapture& capture,
    GLCaptureShadow& shadow,
    GLIrradianceVolume& volume,
    const GLIBL& ibl
)
    : m_fold("offline/irradiance/fold")
    , m_relight("offline/irradiance/relight")
    , m_fill("offline/irradiance/fill")
    , m_capture(capture)
    , m_shadow(shadow)
    , m_volume(volume)
    , m_ibl(ibl) {}

GLIrradianceBaker::~GLIrradianceBaker() = default;

glm::uvec2 GLIrradianceBaker::atlasSize() const {
    const uint32_t rows = (m_cells + m_tilesPerRow - 1) / m_tilesPerRow;
    return glm::uvec2(m_tilesPerRow * 6 * FACE_SIZE, rows * FACE_SIZE);
}

std::optional<GLIrradianceBaker::Target> GLIrradianceBaker::unmade() const {
    for (const GLIrradianceVolume& scratch : m_scratch) {
        if (!scratch.isSized(m_baking.resolution)) return Target::Grids;
    }
    if (!m_verdicts || m_verdicts->size() != m_cells * sizeof(Verdict)) return Target::Verdicts;

    const glm::uvec2 size = atlasSize();
    if (!m_atlas || m_atlas->width() != size.x || m_atlas->height() != size.y) return Target::Atlas;
    return std::nullopt;
}

uint64_t GLIrradianceBaker::bytesOf(Target target) const {
    uint64_t aProbe = 0;
    switch (target) {
        case Target::Grids:    aProbe = 2 * GLIrradianceVolume::SH_COEFFS * SH_BYTES; break;
        case Target::Verdicts: aProbe = 2 * sizeof(Verdict); break;
        case Target::Atlas:    aProbe = TILE_TEXELS * SURFEL_BYTES; break;
    }
    return aProbe * m_cells;
}

void GLIrradianceBaker::make(Target target) {
    switch (target) {
        case Target::Grids:
            for (GLIrradianceVolume& scratch : m_scratch) scratch.resize(m_baking.resolution);
            return;
        case Target::Verdicts: {
            const auto bytes = static_cast<uint32_t>(m_cells * sizeof(Verdict));
            m_verdicts     = std::make_unique<Vkm::OpenGL::Buffer>("irradiance_verdicts", bytes);
            m_verdictsBack = std::make_unique<Vkm::OpenGL::ReadbackBuffer>("irradiance_verdicts_read", bytes);
            return;
        }
        case Target::Atlas: {
            Vkm::OpenGL::Sampling nearest;
            nearest.minFilter = GL_NEAREST;
            nearest.magFilter = GL_NEAREST;

            const Vkm::OpenGL::TextureShape atlas = {GL_TEXTURE_2D, GL_RGBA32UI, atlasSize().x, atlasSize().y};
            m_atlas = std::make_unique<Vkm::OpenGL::Texture>("irradiance_surfels", atlas, nearest);
            if (m_rays) return;

            const Vkm::OpenGL::TextureShape rays  = {GL_TEXTURE_2D, GL_RGBA32UI, 6 * FACE_RAYS, FACE_RAYS};
            const Vkm::OpenGL::TextureShape depth = {GL_TEXTURE_2D, GLDepth::EYE_FORMAT, 6 * FACE_RAYS, FACE_RAYS};
            m_rays      = std::make_unique<Vkm::OpenGL::Texture>("irradiance_rays", rays, nearest);
            m_raysDepth = std::make_unique<Vkm::OpenGL::Texture>("irradiance_rays_depth", depth);
            m_fbo.attach(GL_COLOR_ATTACHMENT0, *m_rays);
            m_fbo.attach(GL_DEPTH_ATTACHMENT, *m_raysDepth);
            m_fbo.setDrawBuffer(GL_COLOR_ATTACHMENT0);
            return;
        }
    }
}

void GLIrradianceBaker::update(const GLBakeFrame& frame, const CaptureAmbient& ambient) {
    PROFILE_SCOPE("Bakes/Volume");
    m_asked = frame.view.lists.irradianceVolume.has_value();
    if (!m_asked) {
        release();
        return;
    }
    const IrradianceVolumeData& data = *frame.view.lists.irradianceVolume;
    const Math::AABB box    = boxOf(data);
    const Math::AABB region = captureRegion(box);
    const Signature wanted{
        data.center,
        data.halfExtents,
        data.resolution,
        frame.fixed.digest(region, GLFixedWorld::Reads::Looks)
    };
    m_wanted.see(wanted, frame.view.frameSeconds);
    // Where its surfels stand, so a volume that is dragged is not lit again for what it passes.
    m_light.follow(frame, ambient, m_bakedFrom ? boxOf(m_baking) : box);
    if (!m_light.isCurrent()) m_relightDue = true;

    bool bakes = false;
    if (!frame.covered) {
        m_due = ArrivalDue::None;
        bakes = !baking() && needsBake() && frame.fixed.isUp(region) && isShadeUp(frame, box);
    } else if (m_due == ArrivalDue::Asked) {
        // A bake or a relight under way took part of what it shows before the world was whole, so it starts over, this once.
        bakes        = baking() || !(m_bakedFrom == wanted);
        m_relightDue = m_relightDue || m_bake == Bake::Relighting;
        m_bake       = Bake::None;
        m_due        = bakes || needsRelight() ? ArrivalDue::Taken : ArrivalDue::None;
    }
    if (bakes) {
        m_bakedFrom = wanted;
        beginBake(data);
    } else if (m_bake == Bake::None && needsRelight() && relightsIn(frame)) {
        m_bake       = Bake::Relighting;
        m_nextBounce = 0;
        setLight(frame);
    }
}

bool GLIrradianceBaker::needsBake() const {
    return m_asked && m_wanted.isDue(m_bakedFrom);
}

void GLIrradianceBaker::invalidate() {
    m_bakedFrom.reset();
    m_volume.setUnbaked();
    m_bake       = Bake::None;
    m_nextBounce = 0;
    m_due        = ArrivalDue::None;
}

std::optional<FrameJob::Piece> GLIrradianceBaker::next(const GLBakeFrame& frame) {
    const auto making = [&]() -> std::optional<FrameJob::Piece> {
        const std::optional<Target> target = unmade();
        if (!target) return std::nullopt;
        return FrameJob::Piece{MAKE_METER, bytesOf(*target), true};
    };
    // A gather reads the cube of every lamp that casts, so those go first.
    const auto gathering = [&](uint8_t meter) {
        const std::optional<GLLampCubes::Step> step = m_shadow.nextStep();
        if (step) return FrameJob::Piece{step->makes ? MAKE_METER : CUBE_METER, step->units, true};
        return FrameJob::Piece{meter, m_cells, true};
    };
    switch (m_bake) {
        case Bake::Capturing:
            if (const auto piece = making()) return piece;
            if (m_captured < m_cells) return FrameJob::Piece{CAPTURE_METER, 1, true};
            return gathering(GATHER_METER);
        case Bake::Judging:
            m_verdictsIn = m_verdictsIn || m_verdictsBack->arrived();
            if (!m_verdictsIn) return std::nullopt;
            return FrameJob::Piece{REPAIR_METER, m_cells, true};
        case Bake::Lighting:
            return gathering(GATHER_METER);
        case Bake::Relighting:
            if (!relightsIn(frame)) return std::nullopt;
            if (const auto piece = making()) return piece;
            return gathering(RELIGHT_METER);
        case Bake::None:
            break;
    }
    return std::nullopt;
}

uint64_t GLIrradianceBaker::run(const GLBakeFrame& frame, uint64_t most) {
    if (const std::optional<Target> target = unmade()) {
        PROFILE_GPU_SCOPE("Render/IrradianceTargets");
        make(*target);
        return bytesOf(*target);
    }
    const bool gathers = m_bake == Bake::Capturing ? m_captured == m_cells : m_bake != Bake::Judging;
    if (gathers && m_shadow.nextStep()) {
        PROFILE_GPU_SCOPE("Render/LampCubes");
        return m_shadow.step(frame);
    }
    uint64_t probes = m_cells;
    if (m_bake == Bake::Relighting) {
        PROFILE_GPU_SCOPE("Render/IrradianceRelight");
        gatherNext(frame);
    } else {
        PROFILE_GPU_SCOPE("Render/IrradianceBake");
        if      (m_bake == Bake::Judging)  judge();
        else if (m_bake == Bake::Lighting) gatherNext(frame);
        else if (m_captured < m_cells)     probes = capture(frame, most);
        else                               firstGather(frame);
    }
    return probes;
}

uint32_t GLIrradianceBaker::arrivalLeft() const {
    if (m_due == ArrivalDue::None) return 0;
    const RenderReadiness left = progress();
    return std::max(1u, left.total - left.done);
}

RenderReadiness GLIrradianceBaker::progress() const {
    RenderReadiness progress;
    switch (m_bake) {
        case Bake::None:
        case Bake::Relighting:
            if (m_due == ArrivalDue::Taken) progress.done = static_cast<uint32_t>(m_nextBounce);
            else if (!needsBake())          return progress;
            progress.total = BOUNCES;
            return progress;
        case Bake::Capturing: progress.done = m_captured; break;
        case Bake::Judging:   progress.done = m_cells + 1; break;
        case Bake::Lighting:  progress.done = m_cells + static_cast<uint32_t>(m_nextBounce); break;
    }
    progress.total = m_cells + BOUNCES;
    return progress;
}

bool GLIrradianceBaker::resting() const {
    if (!m_asked) return true;
    return m_bake == Bake::None && !needsRelight() && m_bakedFrom == m_wanted.last()
        && (!m_volume.isReady() || m_light.isResting());
}

void GLIrradianceBaker::release() {
    m_bake = Bake::None;
    m_verdicts.reset();
    m_verdictsBack.reset();
    m_atlas.reset();
    m_rays.reset();
    m_raysDepth.reset();
    for (GLIrradianceVolume& scratch : m_scratch) scratch.release();
    m_volume.release();
    m_bakedFrom.reset();
    m_nextBounce = 0;
    m_relightDue = false;
    m_due        = ArrivalDue::None;
}

void GLIrradianceBaker::beginBake(const IrradianceVolumeData& data) {
    m_nextBounce  = 0;
    m_bake        = Bake::Capturing;
    m_baking      = data;
    m_cells       = cellCount(data);
    m_captured    = 0;
    m_tilesPerRow = std::min<uint32_t>(m_cells, MAX_ATLAS_WIDTH / (6 * FACE_SIZE));
}

void GLIrradianceBaker::setLight(const GLBakeFrame& frame) {
    const Math::AABB box = boxOf(m_baking);
    m_light.setLitBy(lightOver(frame, m_light.now().ambient, box));
    m_shadow.setLights(frame, box);
    m_relightDue = false;
}

uint64_t GLIrradianceBaker::capture(const GLBakeFrame& frame, uint64_t most) {
    m_capture.begin(frame, m_ibl, static_cast<float>(FACE_RAYS));
    m_fbo.bind();
    Vkm::OpenGL::setDepthWrite(true);
    const auto end = static_cast<uint32_t>(std::min<uint64_t>(m_cells, m_captured + most));
    const uint32_t first = m_captured;
    while (m_captured < end) captureProbe(m_captured++);
    Vkm::OpenGL::memoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
    if (m_captured == m_cells) setLight(frame);
    return m_captured - first;
}

void GLIrradianceBaker::firstGather(const GLBakeFrame& frame) {
    const IrradianceVolumeData& data = m_baking;
    m_shadow.bind(frame);
    listLights(frame, data);
    gather(frame, 0, data);
    Vkm::OpenGL::memoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
    m_verdictsBack->capture(*m_verdicts);
    m_verdictsIn = false;
    m_bake       = Bake::Judging;
}

void GLIrradianceBaker::captureProbe(uint32_t cell) {
    // Zero is the sky.
    m_fbo.clearColorUnsigned(0, glm::uvec4(0));
    m_fbo.clearDepth(GLDepth::EYE_CLEAR);
    const GLSceneCapture::AttachFace beside = [](int face) {
        Vkm::OpenGL::setViewport(static_cast<uint32_t>(face) * FACE_RAYS, 0, FACE_RAYS, FACE_RAYS);
    };
    m_capture.captureSurfels(probePosition(m_baking, cell), beside);

    const glm::uvec2 tile = glm::uvec2(cell % m_tilesPerRow * 6, cell / m_tilesPerRow) * uint32_t{FACE_SIZE};
    m_fold.setUniform1i("u_raysAcross", SURFEL_RAYS);
    m_fold.setUniform2iv("u_tile", glm::ivec2(tile));
    m_rays->bindSlot(GLBindings::IrradianceRelightSlots::SURFELS);
    m_atlas->bindImage(0, GL_WRITE_ONLY);
    const uint32_t groups = GLBindings::ComputeGroups::covering(FACE_SIZE, GLBindings::ComputeGroups::FOLD);
    m_fold.dispatch(6 * groups, groups);
}

void GLIrradianceBaker::warm(const GLBakeFrame& frame) {
    IrradianceVolumeData one;
    one.center      = frame.view.camera.position;
    one.halfExtents = glm::vec3(1.0f);
    one.resolution  = glm::uvec3(1);
    beginBake(one);
    while (const std::optional<Target> target = unmade()) make(*target);
    capture(frame, m_cells);
    while (m_shadow.nextStep()) m_shadow.step(frame);
    m_shadow.bind(frame);
    listLights(frame, one);
    gather(frame, 0, one);
    fill(m_scratch[0], 0, m_verdicts->span());
    // Its sun's key is the stand-ins' region and casts nothing.
    m_shadow.forget();
    release();
}

void GLIrradianceBaker::judge() {
    const IrradianceVolumeData& data = m_baking;
    if (readVerdicts(data) == m_cells) {
        LOG_WARNING(
            "Irradiance volume at (%.1f, %.1f, %.1f): every one of its %u probes is inside "
            "geometry. Not baked - move or shrink the volume.",
            data.center.x,
            data.center.y,
            data.center.z,
            m_cells
        );
        m_volume.setUnbaked();
        m_bake = Bake::None;
        m_due  = ArrivalDue::None;
        return;
    }
    repair(m_scratch[0]);
    m_nextBounce = 1;
    m_bake       = Bake::Lighting;
}

void GLIrradianceBaker::gatherNext(const GLBakeFrame& frame) {
    const IrradianceVolumeData& data = m_baking;
    m_shadow.bind(frame);
    listLights(frame, data);
    gather(frame, m_nextBounce, data);
    repair(m_scratch[m_nextBounce % 2]);
    if (++m_nextBounce < BOUNCES) return;

    m_nextBounce = 0;
    m_due        = ArrivalDue::None;
    m_volume.swapGrid(m_scratch[(BOUNCES - 1) % 2]);
    if (std::exchange(m_bake, Bake::None) != Bake::Lighting) return;
    m_volume.setBaked(data);
    LOG_INFO(
        "Irradiance volume baked: %ux%ux%u probes at (%.1f, %.1f, %.1f), %d bounces; %u were inside "
        "geometry and are filled from their neighbors",
        data.resolution.x,
        data.resolution.y,
        data.resolution.z,
        data.center.x,
        data.center.y,
        data.center.z,
        BOUNCES,
        m_refused
    );
}

void GLIrradianceBaker::repair(GLIrradianceVolume& grid) {
    if (m_refused > 0) fill(grid, m_refused, m_repair->span());
    // The next gather samples it, and the frame after the trade.
    Vkm::OpenGL::memoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT | GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
}

void GLIrradianceBaker::fill(GLIrradianceVolume& grid, uint32_t targets, const Vkm::OpenGL::BufferSpan& fills) {
    m_fill.setUniform1i("u_targetCount", static_cast<int>(targets));
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, GLBindings::SSBOBindingPoints::IRRADIANCE_FILL, fills);
    for (int i = 0; i < GLIrradianceVolume::SH_COEFFS; ++i) {
        grid.bindImage(i, static_cast<uint32_t>(i), GL_READ_WRITE);
    }
    m_fill.dispatch(std::max(GLBindings::ComputeGroups::covering(targets, GLBindings::ComputeGroups::FILL), 1u));
}

void GLIrradianceBaker::gather(const GLBakeFrame& frame, int bounce, const IrradianceVolumeData& data) {
    GLIrradianceVolume& target = m_scratch[bounce % 2];
    const GLIrradianceVolume* previous = bounce > 0 ? &m_scratch[(bounce - 1) % 2] : nullptr;
    const bool hasIBL = m_ibl.isReady();

    m_relight.setUniform1i("u_faceSize", FACE_SIZE);
    m_relight.setUniform1i("u_tilesPerRow", static_cast<int>(m_tilesPerRow));
    m_relight.setUniform1i("u_hasIBL", hasIBL ? 1 : 0);
    m_relight.setUniform1f("u_iblIntensity", frame.view.environment->sky.intensity);
    static const char* const FACE_TO_WORLD[6] = {
        "u_faceToWorld[0]",
        "u_faceToWorld[1]",
        "u_faceToWorld[2]",
        "u_faceToWorld[3]",
        "u_faceToWorld[4]",
        "u_faceToWorld[5]",
    };
    for (int face = 0; face < 6; ++face) {
        const glm::mat3 toWorld = glm::transpose(glm::mat3(GLSceneCapture::surfelView(face, glm::vec3(0.0f))));
        m_relight.setUniformMatrix3fv(FACE_TO_WORLD[face], toWorld);
    }

    // With no fade, which would let the sky onto a wall at the box's face. The first gather places the box by the other grid, and reads none.
    IrradianceVolumeData lit = data;
    lit.blendDistance = 0.0f;
    (previous ? *previous : m_scratch[1]).bindForShading(m_relight, lit);
    if (!previous) m_relight.setUniform1i("u_hasIrradianceVolume", 0);
    if (hasIBL) {
        m_ibl.bindIrradiance(GLBindings::IBLTextureSlots::IRRADIANCE);
        m_ibl.bindEnvCube(GLBindings::IBLTextureSlots::ENV_CUBE);
    }
    m_atlas->bindSlot(GLBindings::IrradianceRelightSlots::SURFELS);
    for (int i = 0; i < GLIrradianceVolume::SH_COEFFS; ++i) {
        target.bindImage(i, static_cast<uint32_t>(i), GL_WRITE_ONLY);
    }
    Vkm::OpenGL::bindRange(
        GL_SHADER_STORAGE_BUFFER,
        GLBindings::SSBOBindingPoints::IRRADIANCE_VERDICT,
        m_verdicts->span()
    );
    m_relight.dispatch(cellCount(data));
    Vkm::OpenGL::memoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_UPDATE_BARRIER_BIT);
}

namespace {

constexpr auto DIRECTIONAL_HEAD = static_cast<size_t>(GLIrradianceBaker::RELIGHT_DIRECTIONAL_HEAD);
constexpr auto OUTSIDE_HEAD     = static_cast<size_t>(GLIrradianceBaker::RELIGHT_OUTSIDE_HEAD);

size_t cellHead(uint32_t cell) {
    return static_cast<size_t>(GLIrradianceBaker::RELIGHT_CELL_HEADS) + 2 * static_cast<size_t>(cell);
}

} // namespace

void GLIrradianceBaker::listLights(const GLBakeFrame& frame, const IrradianceVolumeData& data) {
    sortLights(m_shadow.lights(), data);
    packLights(cellCount(data));
    const auto bytes = static_cast<uint32_t>(m_lightWords.size() * sizeof(uint32_t));
    const Vkm::OpenGL::BufferSpan lists = frame.stream.write(m_lightWords.data(), bytes);
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, GLBindings::SSBOBindingPoints::RELIGHT_LIGHTS, lists);
}

void GLIrradianceBaker::sortLights(const std::vector<LightData>& lights, const IrradianceVolumeData& data) {
    const glm::vec3 boxMin = data.center - data.halfExtents;
    const glm::vec3 boxMax = data.center + data.halfExtents;

    // Every (cell, light) a light's sphere meets, which packLights() sorts by cell.
    m_directional.clear();
    m_outside.clear();
    m_cellLights.clear();
    const size_t count = std::min<size_t>(lights.size(), Config::MAX_LIGHTS);
    for (size_t i = 0; i < count; ++i) {
        const LightData& light = lights[i];
        const auto index = static_cast<uint32_t>(i);
        if (light.type == LightType::Directional) {
            m_directional.push_back(index);
            continue;
        }
        const glm::vec3 lo = light.position - glm::vec3(light.radius);
        const glm::vec3 hi = light.position + glm::vec3(light.radius);
        if (glm::any(glm::lessThan(lo, boxMin)) || glm::any(glm::greaterThan(hi, boxMax))) {
            m_outside.push_back(index);
        }
        if (glm::any(glm::lessThan(hi, boxMin)) || glm::any(glm::greaterThan(lo, boxMax))) continue;
        addCellLights(light, index, data);
    }
}

void GLIrradianceBaker::addCellLights(
    const LightData& light,
    uint32_t index,
    const IrradianceVolumeData& data
) {
    const glm::ivec3 grid(data.resolution);
    const glm::vec3  boxMin  = data.center - data.halfExtents;
    const glm::vec3  cellLen = data.halfExtents * 2.0f / glm::vec3(grid);

    // The cells its reach's box touches, then those its sphere does.
    const auto cellOf = [&](const glm::vec3& at) {
        return glm::clamp(glm::ivec3(glm::floor((at - boxMin) / cellLen)), glm::ivec3(0), grid - 1);
    };
    const glm::ivec3 first = cellOf(light.position - glm::vec3(light.radius));
    const glm::ivec3 last  = cellOf(light.position + glm::vec3(light.radius));
    for (int z = first.z; z <= last.z; ++z) {
        for (int y = first.y; y <= last.y; ++y) {
            for (int x = first.x; x <= last.x; ++x) {
                const glm::vec3 cellMin = boxMin + cellLen * glm::vec3(x, y, z);
                const Math::AABB cell{cellMin, cellMin + cellLen};
                if (cell.distanceTo(light.position) > light.radius) continue;
                m_cellLights.push_back({static_cast<uint32_t>(x + grid.x * (y + grid.y * z)), index});
            }
        }
    }
}

void GLIrradianceBaker::packLights(uint32_t cells) {
    // The heads, up to where a cell past the last would begin, then the lists.
    m_lightWords.assign(cellHead(cells), 0u);
    const auto append = [this](const std::vector<uint32_t>& list, size_t head) {
        m_lightWords[head]     = static_cast<uint32_t>(list.size());
        m_lightWords[head + 1] = static_cast<uint32_t>(m_lightWords.size());
        m_lightWords.insert(m_lightWords.end(), list.begin(), list.end());
    };
    append(m_directional, DIRECTIONAL_HEAD);
    append(m_outside, OUTSIDE_HEAD);

    // A cell's count, then where its list begins, then the lists in light order.
    for (const auto& [cell, light] : m_cellLights) ++m_lightWords[cellHead(cell)];
    auto next = static_cast<uint32_t>(m_lightWords.size());
    for (uint32_t cell = 0; cell < cells; ++cell) {
        m_lightWords[cellHead(cell) + 1] = next;
        next += m_lightWords[cellHead(cell)];
    }
    m_lightWords.resize(next);
    m_cellFill.assign(cells, 0u);
    for (const auto& [cell, light] : m_cellLights) {
        const uint32_t n = m_lightWords[cellHead(cell)];
        uint32_t& k = m_cellFill[cell];
        if (k < n) m_lightWords[m_lightWords[cellHead(cell) + 1] + k++] = light;
    }
}

uint32_t GLIrradianceBaker::readVerdicts(const IrradianceVolumeData& data) {
    const uint32_t cells = cellCount(data);
    const auto* verdicts = static_cast<const Verdict*>(m_verdictsBack->data());
    std::vector<bool> trusted(cells);
    std::vector<ProbeSight> sights(cells);
    uint32_t refused = 0;
    for (uint32_t i = 0; i < cells; ++i) {
        trusted[i] = verdicts[i].trusted != 0;
        if (!trusted[i]) {
            ++refused;
            continue;
        }
        for (int axis = 0; axis < 3; ++axis) {
            const glm::vec4 sight = glm::unpackUnorm4x8(verdicts[i].sights[axis]);
            sights[i].ahead[axis]        = sight.x;
            sights[i].closesAhead[axis]  = sight.y;
            sights[i].behind[axis]       = sight.z;
            sights[i].closesBehind[axis] = sight.w;
        }
    }
    m_refused = 0;
    if (refused == cells) return refused;

    const std::vector<ProbeWalls> walls = probeWalls(sights, data.resolution);
    const std::vector<ProbeFill>  fills = probeFillWeights(trusted, walls, data.resolution);
    if (refused > 0) recordRepair(fills);
    const std::vector<glm::uvec4> packed = wallsByCell(walls, fills, data.resolution);
    const auto shared = std::make_shared<const Vkm::OpenGL::Buffer>(
        "irradiance_walls",
        static_cast<uint32_t>(packed.size() * sizeof(glm::uvec4)),
        packed.data()
    );
    for (GLIrradianceVolume& scratch : m_scratch) scratch.setWalls(shared);
    return refused;
}

void GLIrradianceBaker::recordRepair(const std::vector<ProbeFill>& fills) {
    // A target per refused probe, three words, then its sources, two words each.
    std::vector<uint32_t> words(3 * fills.size());
    for (size_t t = 0; t < fills.size(); ++t) {
        words[3 * t]     = fills[t].cell;
        words[3 * t + 1] = static_cast<uint32_t>(words.size());
        words[3 * t + 2] = static_cast<uint32_t>(fills[t].sources.size());
        for (const auto& [source, weight] : fills[t].sources) {
            uint32_t bits = 0;
            std::memcpy(&bits, &weight, sizeof(bits));
            words.push_back(source);
            words.push_back(bits);
        }
    }
    m_repair = std::make_unique<Vkm::OpenGL::Buffer>(
        "irradiance_repair",
        static_cast<uint32_t>(words.size() * sizeof(uint32_t)),
        words.data()
    );
    m_refused = static_cast<uint32_t>(fills.size());
}

} // namespace Vkm::Engine
