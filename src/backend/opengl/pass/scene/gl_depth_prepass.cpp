#include "pass/scene/gl_depth_prepass.h"

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/shader.h"

#include "pass/gl_frame_context.h"
#include "storage/gl_target.h"
#include "asset/gl_asset_mirror.h"
#include "asset/gl_material.h"
#include "convention/gl_depth.h"
#include "frame/gl_object_buffer.h"
#include "frame/gl_skin_palette.h"
#include "frame/snow/gl_snow.h"
#include "frame/water/gl_water.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

GLDepthPrepass::GLDepthPrepass()
    : m_shader("scene/forward/prepass")
    , m_skinnedShader("scene/forward/prepass", {"SKINNED"})
    , m_waterShader("scene/forward/prepass/water") {}

GLDepthPrepass::~GLDepthPrepass() = default;

void GLDepthPrepass::execute(GLFrameContext& ctx) {
    ctx.sceneRender.clearForFrame();
    ctx.sceneRender.bindGBufferPass();
    bindInputs(ctx);
    if (ctx.snow.lies()) ctx.snow.look();

    if (!ctx.occlusion) {
        drawBatch(ctx, ctx.opaqueBatch, nullptr, GLOcclusionCull::Set::Shown);
        drawGrids(ctx);
        drawSnow(ctx);
        return;
    }

    ctx.occlusion->cullSeen();
    drawBatch(ctx, ctx.opaqueBatch, ctx.occlusion, GLOcclusionCull::Set::Seen);
    drawGrids(ctx);
    ctx.occlusion->cullAgainst(ctx.sceneRender, ctx.view.sceneWidth(), ctx.view.sceneHeight());
    drawBatch(ctx, ctx.opaqueBatch, ctx.occlusion, GLOcclusionCull::Set::Revealed);
    drawSnow(ctx);
}

void GLDepthPrepass::layDepth(GLFrameContext& ctx, const GLInstanceBatcher& batch) {
    bindInputs(ctx);
    drawBatch(ctx, batch, nullptr, GLOcclusionCull::Set::Shown);
}

void GLDepthPrepass::bindInputs(GLFrameContext& ctx) {
    Vkm::OpenGL::setDepthFunc(GLDepth::EYE_TEST);
    Vkm::OpenGL::setFaceCulling(true);
    Vkm::OpenGL::setCullFace(GL_BACK);

    ctx.objects.bind();
    ctx.skinPalette.bind();
    // What water's vertices are moved by.
    if (ctx.water.shown()) ctx.water.bind(m_waterShader);
}

void GLDepthPrepass::drawBatch(
    GLFrameContext& ctx,
    const GLInstanceBatcher& batch,
    const GLOcclusionCull* cull,
    GLOcclusionCull::Set set
) {
    // A double-sided material's back faces lay depth too, or the forward pass's GLDepth::EYE_TEST_EQUAL would find nothing to draw them against.
    const auto doubleSided = [&](const InstanceDraw& draw) {
        const GLMaterial* material = ctx.mirror.getMaterial(draw.material);
        return material && material->doubleSided();
    };
    const std::vector<InstanceDraw>& draws = batch.draws();
    for (size_t i = 0; i < draws.size();) {
        const InstanceDraw& draw = draws[i];
        (draw.skinned ? m_skinnedShader : draw.water ? m_waterShader : m_shader).bind();
        const bool sides = doubleSided(draw);
        Vkm::OpenGL::setFaceCulling(!sides);

        // No material is bound, so the next draws that need nothing else bound join this one; the occlusion cull keeps a list for each draw.
        InstanceDraw joined = draw;
        size_t next = i + 1;
        while (!cull && next < draws.size()) {
            const InstanceDraw& after = draws[next];
            const bool alike = after.skinned == draw.skinned && after.water == draw.water
                && after.mirrored == draw.mirrored && after.mesh->page() == draw.mesh->page()
                && doubleSided(after) == sides;
            if (!alike) break;
            joined.count += after.count;
            ++next;
        }
        if (cull) cull->draw(joined, set);
        else batch.draw(joined);
        i = next;
    }
    Vkm::OpenGL::setFaceCulling(true);
}

void GLDepthPrepass::drawGrids(GLFrameContext& ctx) {
    if (ctx.water.grids().empty()) return;
    m_waterShader.bind();
    for (const WaterGrid& grid : ctx.water.grids()) {
        const GLMaterial* material = ctx.mirror.getMaterial(grid.material);
        Vkm::OpenGL::setFaceCulling(!(material && material->doubleSided()));
        ctx.water.drawGrid(grid, m_waterShader);
    }
    Vkm::OpenGL::setFaceCulling(true);
}

void GLDepthPrepass::drawSnow(GLFrameContext& ctx) {
    if (!ctx.snow.lies()) return;
    m_shader.bind();
    ctx.snow.draw(m_shader);
}

} // namespace Vkm::Engine
