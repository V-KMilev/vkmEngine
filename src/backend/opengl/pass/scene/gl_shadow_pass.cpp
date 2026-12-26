#include "pass/scene/gl_shadow_pass.h"

#include <algorithm>
#include <utility>

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/shader/shader.h"

#include "pass/gl_frame_context.h"
#include "asset/gl_asset_mirror.h"
#include "asset/gl_material.h"
#include "asset/gl_mesh.h"
#include "convention/gl_bindings.h"
#include "convention/gl_depth.h"
#include "base/fnv1a.h"
#include "base/profiler.h"
#include "frame/gl_object_buffer.h"
#include "frame/light/gl_shadow_plan.h"
#include "frame/light/gl_shadow_programs.h"
#include "frame/gl_skin_palette.h"
#include "storage/light/gl_shadow_atlas.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

constexpr uint32_t REUSED = UINT32_MAX;  ///< TileDraws::first of a tile or face that shows its picture from an earlier frame, so is not drawn.

} // namespace

GLShadowPass::GLShadowPass(GLShadowPrograms& programs) : m_programs(programs) {}

GLShadowPass::~GLShadowPass() = default;

void GLShadowPass::execute(GLFrameContext& ctx) {
    // Join the cull that the plan forked.
    {
        PROFILE_SCOPE("Shadow/Join");
        ctx.shadowPlan.finishCull();
    }
    const GLShadowPlan& plan = ctx.shadowPlan;
    if (plan.jobs2D().empty() && plan.jobsCube().empty() && plan.layerJobs().empty()) {
        ctx.shadowAtlas.withoutMovers();
        return;
    }

    m_tilesDrawn = 0;
    if (!uploadCasters(ctx)) {
        PROFILE_PLOT("Shadow/TilesDrawn", static_cast<int64_t>(m_tilesDrawn));
        return;
    }

    Vkm::OpenGL::setDepthFunc(GLDepth::SHADOW_TEST);

    ctx.skinPalette.bind();

    render2D(ctx);
    renderSunLayers(ctx);
    renderCube(ctx);
    PROFILE_PLOT("Shadow/TilesDrawn", static_cast<int64_t>(m_tilesDrawn));
}

bool GLShadowPass::uploadCasters(GLFrameContext& ctx) {
    PROFILE_SCOPE("ShadowCasters/Upload");
    const GLShadowPlan& plan = ctx.shadowPlan;

    // Which tiles and faces draw is asked once, here. The atlas records a tile's contents as it is begun, so every tile not reused is drawn below, casters or none.
    m_list.clear();
    m_draws.clear();
    std::vector<uint32_t>& instances = m_list.instances();
    const auto list = [&](const ShadowCasterBatch& batch) {
        const uint32_t first = static_cast<uint32_t>(instances.size());
        instances.insert(instances.end(), batch.order.begin(), batch.order.end());
        ++m_tilesDrawn;
        return first;
    };
    const auto place = [&](const ShadowCasterBatch& batch, bool reused) {
        if (reused) return TileDraws{REUSED, REUSED};
        return addCasters(ctx, batch, list(batch));
    };

    const std::vector<Shadow2DJob>& jobs2D = plan.jobs2D();
    m_tiles2D.resize(jobs2D.size());
    for (size_t j = 0; j < jobs2D.size(); ++j) {
        const ShadowCasterBatch& batch = plan.batch2D(j);
        m_tiles2D[j] = place(batch, ctx.shadowAtlas.tileShows(jobs2D[j].slot, batch.signature));
    }
    m_moversSigned = signMovers(plan);
    const bool showsMovers = m_moversSigned == 0 || ctx.shadowAtlas.showsMovers(m_moversSigned);
    if (m_moversSigned == 0) ctx.shadowAtlas.withoutMovers();
    m_layerRects.resize(plan.layerJobs().size());
    for (size_t j = 0; j < m_layerRects.size(); ++j) {
        const bool movers = plan.layerJobs()[j].movers;
        m_layerRects[j] = place(plan.layerBatch(j), movers && showsMovers);
    }
    const std::vector<ShadowCubeJob>& jobsCube = plan.jobsCube();
    m_tilesCube.resize(jobsCube.size() * 6);
    for (size_t j = 0; j < jobsCube.size(); ++j) {
        for (uint32_t f = 0; f < 6; ++f) {
            const ShadowCasterBatch& batch = plan.batchCube(j, f);
            m_tilesCube[j * 6 + f] = place(
                batch,
                ctx.shadowAtlas.faceShows(jobsCube[j].slot, f, batch.signature)
            );
        }
    }
    if (m_tilesDrawn == 0) return false;

    // Object indices; every transform went up once for the frame, so nothing else uploads here.
    m_list.upload(ctx.stream);
    ctx.objects.bind();
    return true;
}

uint64_t GLShadowPass::signMovers(const GLShadowPlan& plan) {
    uint64_t signature = FNV1A_OFFSET_BASIS;
    bool any = false;
    for (size_t j = 0; j < plan.layerJobs().size(); ++j) {
        const SunLayerJob& job = plan.layerJobs()[j];
        if (job.layer != OPEN_SKY_LAYER) continue;
        const ShadowCasterBatch& batch = plan.layerBatch(j);
        any = any || (job.movers && !batch.order.empty());
        // What lies under them is drawn anew.
        if (!job.movers) ++m_heightsDrawn;
        else signature = fnv1a64Words(&batch.signature, 1, signature);
    }
    return any ? std::max<uint64_t>(fnv1a64Words(&m_heightsDrawn, 1, signature), 1) : 0;
}

GLShadowPass::TileDraws GLShadowPass::addCasters(
    const GLFrameContext& ctx,
    const ShadowCasterBatch& batch,
    uint32_t first
) {
    const GLAssetMirror& mirror = ctx.mirror;
    const PagedArray<ObjectDraw>& draws = ctx.view.objects->draws;

    // With no palette uploaded, no skinned program binds and casters draw stored vertices.
    const bool framePosed = ctx.skinPalette.count() > 0;

    std::vector<Vkm::OpenGL::DrawElementsIndirectCommand>& commands = m_list.commands();
    const uint32_t tileFirst = static_cast<uint32_t>(m_draws.size());
    for (const ShadowRun& run : batch.runs) {
        const ObjectDraw& draw = draws[batch.order[run.first]];
        const GLMesh*     mesh = mirror.getMesh(run.mesh);
        if (!mesh) continue;
        // A posed caster without a skin stream draws its stored vertices, as the static program does.
        const bool posed = framePosed && run.posed && mesh->isSkinned();

        // Every caster of a cut run shares its material (ShadowCasterBatch::runs).
        const GLMaterial* material = mirror.getMaterial(draw.material);
        const GLMaterial* cut      = material && material->cutsItsShadow() ? material : nullptr;

        const ShadowDraw* last = m_draws.size() > tileFirst ? &m_draws.back() : nullptr;
        if (!last || last->posed != posed || last->material != cut
            || last->mesh->page() != mesh->page()) {
            m_draws.push_back({ mesh, cut, posed, static_cast<uint32_t>(commands.size()), 0 });
        }
        commands.push_back(mesh->command(run.count, first + run.first));
        ++m_draws.back().count;
    }
    return { tileFirst, static_cast<uint32_t>(m_draws.size()) };
}

void GLShadowPass::render2D(GLFrameContext& ctx) {
    const std::vector<Shadow2DJob>& jobs = ctx.shadowPlan.jobs2D();
    if (jobs.empty()) return;

    // What the sun lights nearer than its near plane is flattened onto it rather than clipped (Shadow2DJob::underSun); it is off again before the cubes.
    ctx.shadowAtlas.begin2D();
    for (size_t j = 0; j < jobs.size(); ++j) {
        if (m_tiles2D[j].first == REUSED) continue;
        const Shadow2DJob& job = jobs[j];
        const ShadowCasterBatch& batch = ctx.shadowPlan.batch2D(j);
        Vkm::OpenGL::setDepthClamp(job.underSun());
        ctx.shadowAtlas.beginTile(job.slot, batch.signature);
        // gl_FragCoord counts from the atlas's corner, the grid from the tile's.
        beginTile(job.lightVP, job.ditherOrigin - ctx.shadowAtlas.tileCorner(job.slot));
        drawTile(ctx.mirror, m_tiles2D[j]);
    }
    Vkm::OpenGL::setDepthClamp(false);
}

void GLShadowPass::renderSunLayers(GLFrameContext& ctx) {
    const std::vector<SunLayerJob>& jobs = ctx.shadowPlan.layerJobs();
    if (jobs.empty()) return;
    Vkm::OpenGL::setDepthClamp(true);
    bool overCopy = false;  // whether the copy for the movers is drawn into: their jobs come last
    for (size_t j = 0; j < jobs.size(); ++j) {
        if (m_layerRects[j].first == REUSED) continue;
        if (jobs[j].movers) {
            Vkm::OpenGL::setScissorTest(false);
            if (!std::exchange(overCopy, true)) ctx.shadowAtlas.beginMovers(m_moversSigned);
            ctx.shadowAtlas.drawMoversIn(jobs[j].rect);
        } else {
            ctx.shadowAtlas.beginSunLayer(jobs[j].layer, jobs[j].rect, jobs[j].stale);
        }
        // A texel of the layer is a place in the light's grid, so gl_FragCoord keys the dither as it is.
        beginTile(jobs[j].lightVP, glm::vec2(0.0f));
        drawTile(ctx.mirror, m_layerRects[j]);
    }
    Vkm::OpenGL::setScissorTest(false);
    Vkm::OpenGL::setDepthClamp(false);
}

void GLShadowPass::renderCube(GLFrameContext& ctx) {
    const std::vector<ShadowCubeJob>& jobs = ctx.shadowPlan.jobsCube();

    for (size_t j = 0; j < jobs.size(); ++j) {
        const ShadowCubeJob& job = jobs[j];
        for (uint32_t f = 0; f < 6; ++f) {
            const TileDraws& tile = m_tilesCube[j * 6 + f];
            if (tile.first == REUSED) continue;
            ctx.shadowAtlas.beginCubeFace(job.slot, f, ctx.shadowPlan.batchCube(j, f).signature);
            beginTile(job.faceVP[f], glm::vec2(0.0f));
            drawTile(ctx.mirror, tile);
        }
    }
}

void GLShadowPass::beginTile(const glm::mat4& lightVP, const glm::vec2& ditherShift) {
    m_lightVP     = GLDepth::shadowProjection(lightVP);
    m_ditherShift = ditherShift;
}

void GLShadowPass::drawTile(const GLAssetMirror& mirror, const TileDraws& tile) {
    PROFILE_SCOPE("ShadowCasters/Draw");
    const GLMaterial* boundMaterial = nullptr;
    for (uint32_t d = tile.first; d < tile.end; ++d) {
        const ShadowDraw& draw = m_draws[d];
        useProgram(draw);
        if (draw.material && draw.material != boundMaterial) {
            draw.material->bind(GLBindings::UBOBindingPoints::MATERIAL);
            draw.material->bindTextures(mirror);
            boundMaterial = draw.material;
        }
        m_list.draw(*draw.mesh, draw.first, draw.count);
    }
}

void GLShadowPass::useProgram(const ShadowDraw& draw) const {
    const bool cut = draw.material != nullptr;
    Vkm::OpenGL::Shader& program = m_programs.program(cut, draw.posed);
    program.bind();
    program.setUniformMatrix4fv("u_lightVP", m_lightVP);
    if (cut) program.setUniform2fv("u_ditherShift", m_ditherShift);
}

} // namespace Vkm::Engine
