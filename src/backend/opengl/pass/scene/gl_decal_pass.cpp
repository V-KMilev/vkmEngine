#include "pass/scene/gl_decal_pass.h"

#include <cstdint>

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"

#include "pass/gl_frame_context.h"
#include "asset/gl_asset_mirror.h"
#include "asset/gl_layer_maps.h"
#include "convention/gl_bindings.h"
#include "gl_screen_triangle.h"
#include "storage/gl_target.h"
#include "system/render/render_limits.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

constexpr uint32_t LEAST_GROUP_COUNT = 65535;  ///< The work groups along x GL 4.5 promises a dispatch.

static_assert(
    Config::MAX_DECALS <= LEAST_GROUP_COUNT && 2 * Config::MAX_DECALS > LEAST_GROUP_COUNT,
    "Config::MAX_DECALS is the largest power of two of the work groups a dispatch is promised, as a decal takes one"
);

using Attachment = GLTarget::Attachment;

} // namespace

GLDecalPass::GLDecalPass()
    : m_boxes("scene/decal")
    , m_compute("scene/decal/bins") {}

GLDecalPass::~GLDecalPass() = default;

void GLDecalPass::execute(GLFrameContext& ctx) {
    const RenderView& view = ctx.view;
    // Held while the scene has decals, in sight or not. A frame with no camera lists none, which says nothing of the scene.
    if (view.hasCamera && view.lists.decals.empty()) {
        m_layers.release(ctx.spent);
        m_bins.release(ctx.stream);
    }
    if (!GLDecalBins::shown(view) || !m_bins.update(view, ctx.mirror, ctx.stream)) return;

    // The caller binds the camera.
    m_bins.bind();
    ctx.mirror.decalMaps().bind(ctx.mirror.neutralMaps());
    layOnSurfaces(ctx);
    if (!ctx.alphaMask.empty() || !ctx.transparent.empty()) binCells(ctx);
}

void GLDecalPass::layOnSurfaces(GLFrameContext& ctx) {
    m_layers.resize(ctx.view.sceneWidth(), ctx.view.sceneHeight());
    m_layers.bindForLaying();
    ctx.sceneHDR.bindTexture(Attachment::Depth,   GLBindings::DecalTextureSlots::DEPTH);
    ctx.sceneHDR.bindTexture(Attachment::GBuffer, GLBindings::PostTextureSlots::SCENE_GBUFFER);

    // Back faces alone, so that a box the eye stands in still covers what it holds; the fragment tests the surface, not the box's depth.
    Vkm::OpenGL::setDepthTest(false);
    Vkm::OpenGL::setFaceCulling(true);
    Vkm::OpenGL::setCullFace(GL_FRONT);
    // Over what the older decals laid: each layer premultiplied, its coverage in alpha.
    Vkm::OpenGL::setBlending(true);
    Vkm::OpenGL::setBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    m_boxes.bind();
    ctx.unitCube.drawInstances(m_bins.count());
    ctx.decalLayers = &m_layers;
}

void GLDecalPass::binCells(GLFrameContext& ctx) {
    // One work group a decal.
    m_bins.clearCells(ctx.view, ctx.stream);
    m_bins.bind();
    m_bins.bindGrid(m_compute);
    m_compute.setUniform1i("u_decalCount", static_cast<int>(m_bins.count()));
    m_compute.dispatch(m_bins.count());

    Vkm::OpenGL::memoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
    ctx.decals = &m_bins;
}

} // namespace Vkm::Engine
