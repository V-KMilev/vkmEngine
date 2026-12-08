#include "pass/scene/gl_forward_pass.h"

#include <algorithm>

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/shader.h"

#include "pass/gl_frame_context.h"
#include "storage/gl_decal_bins.h"
#include "storage/gl_decal_layers.h"
#include "storage/gl_target.h"
#include "storage/light/gl_atmosphere.h"
#include "storage/light/gl_cluster_grid.h"
#include "storage/light/gl_fog_volume.h"
#include "storage/light/gl_irradiance_volume.h"
#include "storage/light/gl_lightmaps.h"
#include "storage/light/gl_shadow_atlas.h"
#include "asset/gl_asset_mirror.h"
#include "convention/gl_bindings.h"
#include "asset/gl_material.h"
#include "storage/light/gl_ibl.h"
#include "frame/gl_object_buffer.h"
#include "frame/gl_skin_palette.h"
#include "frame/water/gl_water.h"
#include "core/render_mode.h"
#include "ecs/settings/environment.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

// GTAO is bound, but the inputs say none: GTAO saw only the opaque bucket.
LitInputs frameInputs(GLFrameContext& ctx) {
    const RenderView& view = ctx.view;
    LitInputs lit;

    // The sky's cubes, once baked; the BRDF table is integrated at start, so it is there with or without a sky.
    lit.ibl = ctx.ibl.isReady();
    if (lit.ibl) {
        ctx.ibl.bindIrradiance(GLBindings::IBLTextureSlots::IRRADIANCE);
        ctx.ibl.bindPrefilter(GLBindings::IBLTextureSlots::PREFILTER);
    }
    ctx.ibl.bindBrdf(GLBindings::IBLTextureSlots::BRDF_LUT);
    lit.iblIntensity = view.environment->sky.intensity;
    if (ctx.irradiance.isReady() && view.lists.irradianceVolume) {
        lit.volume    = &ctx.irradiance;
        lit.volumeBox = ctx.irradiance.placed(*view.lists.irradianceVolume);
    }

    // Every bucket fogs itself at its own depth, so the opaque scene the refraction copies and the transparents blend over is fogged already.
    if (ctx.fog) {
        ctx.fog->bindIntegratedSlot(GLBindings::PostTextureSlots::FOG_VOLUME);
        lit.fog = ctx.fog->depth();
    }
    if (ctx.aerialPerspective) {
        ctx.aerialPerspective->bindAerialPerspective(GLBindings::PostTextureSlots::AERIAL_PERSPECTIVE);
        lit.air = ctx.aerialPerspective->aerialDepth();
    }
    if (ctx.ao) ctx.ao->bindTexture(GLTarget::Attachment::Color, GLBindings::PostTextureSlots::AO);
    // The opaque bucket reads what the decal boxes laid; the others lay the decals of their cells.
    if (ctx.decalLayers) ctx.decalLayers->bindImages();
    if (ctx.decals) {
        ctx.decals->bind();
        ctx.mirror.decalMaps().bind(ctx.mirror.neutralMaps());
    }

    lit.clusters  = true;
    lit.lightmaps = ctx.lightmaps.any();
    lit.mode      = view.display.mode;
    return lit;
}

BatchSource batchSource(const GLFrameContext& ctx) {
    return {*ctx.view.objects, ctx.mirror, ctx.stream, ctx.skinPalette.count()};
}

LitDrawing litDrawing(GLFrameContext& ctx, GLForwardPrograms& programs) {
    return {programs, ctx.mirror};
}

} // namespace

GLForwardPass::GLForwardPass(GLForwardPrograms& programs)
    : m_programs(programs) {}

GLForwardPass::~GLForwardPass() = default;

void GLForwardPass::execute(GLFrameContext& ctx) {
    // The backend binds the camera and the lights. While `ssr` is on, every bucket writes the reflection inputs; the transparent one only dims them.
    ctx.sceneRender.bindForwardPass();
    Vkm::OpenGL::setFaceCulling(true);
    Vkm::OpenGL::setCullFace(GL_BACK);
    Vkm::OpenGL::setDepthWrite(false);

    // ShadowBlock carries matrices and slots; only the depth textures bind here.
    ctx.shadowAtlas.bind2D(GLBindings::ShadowTextureSlots::ATLAS_2D);
    ctx.shadowAtlas.bindCubes(GLBindings::ShadowTextureSlots::CUBE);

    ctx.clusters.bind();
    ctx.objects.bind();
    ctx.lightmaps.bindPages();
    // With no palette no run is skinned, so the skinned programs are never bound.
    ctx.skinPalette.bind();

    const LitInputs lit = frameInputs(ctx);
    drawOpaque(ctx, lit);
    if (!ctx.alphaMask.empty()) drawCutouts(ctx, lit);
    if (ctx.view.display.mode == RenderMode::Wireframe) drawWireframe(ctx, lit);
    if (!ctx.transparent.empty()) drawTransparent(ctx, lit);
}

void GLForwardPass::drawOpaque(GLFrameContext& ctx, LitInputs lit) {
    // Batched once per frame (see GLFrameContext::opaqueBatch); what the occlusion cull showed, while one runs.
    lit.ao          = ctx.ao != nullptr;
    lit.decalLayers = ctx.decalLayers != nullptr;
    LitRuns runs;
    runs.water = &ctx.water;
    runs.baked = true;
    runs.grids = true;
    runs.shown = ctx.occlusion;
    drawLit(litDrawing(ctx, m_programs), ctx.opaqueBatch, lit, runs);
}

void GLForwardPass::drawCutouts(GLFrameContext& ctx, LitInputs lit) {
    // Alpha to coverage turns the shader's sharpened cutout alpha into anti-aliased edges under MSAA; at 1 sample it is a hard cutout.
    Vkm::OpenGL::setDepthWrite(true);
    lit.alphaToCoverage = ctx.sceneRender.samples() > 1;
    lit.decalCells      = ctx.decals;
    Vkm::OpenGL::setAlphaToCoverage(lit.alphaToCoverage);
    m_batcher.buildGrouped(ctx.alphaMask, batchSource(ctx), ctx.meshes());
    LitRuns runs;
    runs.water = &ctx.water;
    drawLit(litDrawing(ctx, m_programs), m_batcher, lit, runs);
    Vkm::OpenGL::setAlphaToCoverage(false);
}

void GLForwardPass::drawTransparent(GLFrameContext& ctx, LitInputs lit) {
    const RenderView& view = ctx.view;
    sortTransparent(ctx);

    // Copy the opaque + sky scene for transmissive surfaces to refract, when one is drawn; blitColorFrom resolves the multisample color into the single-sample scratch.
    const auto refracts = [&](uint32_t object) {
        const GLMaterial* material = ctx.mirror.getMaterial(view.objects->draws[object].material);
        return material && material->refracts();
    };
    lit.sceneColor = std::any_of(ctx.transparent.begin(), ctx.transparent.end(), refracts);
    if (lit.sceneColor) {
        ctx.scratch->resize(view.sceneWidth(), view.sceneHeight());
        ctx.scratch->blitColorFrom(ctx.sceneRender, ctx.scratch->pixels());
        ctx.sceneRender.bindForwardPass();
        ctx.scratch->bindTexture(GLTarget::Attachment::Color, GLBindings::PostTextureSlots::SCENE_COLOR);
    }

    // Blended, depth-tested against the opaque scene but not written, so transparent surfaces never occlude each other in the depth buffer.
    Vkm::OpenGL::setBlending(true);
    Vkm::OpenGL::setBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    Vkm::OpenGL::setDepthWrite(false);

    // A transparent surface does not reflect through the reflection pass; it dims what the surface behind it reflects, by its own opacity.
    setReflectRoughnessWritable(false);

    m_batcher.buildSequential(m_transparentSorted, batchSource(ctx), ctx.meshes());
    lit.decalCells = ctx.decals;
    LitRuns runs;
    runs.water   = &ctx.water;
    runs.blended = true;
    drawLit(litDrawing(ctx, m_programs), m_batcher, lit, runs);
}

void GLForwardPass::sortTransparent(const GLFrameContext& ctx) {
    const RenderView& view = ctx.view;
    const PagedArray<glm::mat4>& models = view.objects->models;
    m_transparent.clear();
    m_transparent.reserve(ctx.transparent.size());
    for (const uint32_t object : ctx.transparent) {
        const glm::vec3 toCam = view.camera.position - glm::vec3(models[object][3]);
        m_transparent.emplace_back(glm::dot(toCam, toCam), object);
    }
    std::sort(
        m_transparent.begin(),
        m_transparent.end(),
        [](const auto& a, const auto& b) { return a.first > b.first; }
    );

    m_transparentSorted.clear();
    m_transparentSorted.reserve(m_transparent.size());
    for (const auto& entry : m_transparent) m_transparentSorted.push_back(entry.second);
}

void GLForwardPass::drawWireframe(GLFrameContext& ctx, LitInputs lit) {
    Vkm::OpenGL::setDepthWrite(false);
    Vkm::OpenGL::setBlending(true);
    Vkm::OpenGL::setBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    Vkm::OpenGL::setPolygonMode(GL_LINE);
    // Toward the eye, which the reversed depth puts at the greater (gl_depth.h).
    Vkm::OpenGL::setPolygonOffset(GL_LINE, true, 1.0f, 1.0f);

    lit.wire = true;
    LitRuns runs;
    runs.water = &ctx.water;

    LitRuns baked = runs;
    baked.baked = true;
    baked.grids = true;
    baked.shown = ctx.occlusion;
    drawLit(litDrawing(ctx, m_programs), ctx.opaqueBatch, lit, baked);
    // Still the alpha-masked batch: the transparent one is built after this.
    if (!ctx.alphaMask.empty()) drawLit(litDrawing(ctx, m_programs), m_batcher, lit, runs);

    Vkm::OpenGL::setPolygonOffset(GL_LINE, false);
    Vkm::OpenGL::setPolygonMode(GL_FILL);
    Vkm::OpenGL::setBlending(false);
}

} // namespace Vkm::Engine
