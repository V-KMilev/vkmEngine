#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/target/frame_buffer.h"

#include "frame/draw/gl_instance_batcher.h"
#include "frame/draw/gl_occlusion_cull.h"

namespace Vkm::OpenGL {
    class Texture;
    class StreamRing;
}

namespace Vkm::Engine {

class GLScreenTriangle;
class GLUnitCube;
class GLCamera;
struct RenderView;
class GLAssetMirror;
class GLTarget;
class GLShadowAtlas;
class GLShadowPlan;
class GLIBL;
class GLLightmaps;
class GLAtmosphere;
class GLClusterGrid;
class GLDecalBins;
class GLDecalLayers;
class GLFogVolume;
class GLIrradianceVolume;
class GLSkinPalette;
class GLObjectBuffer;
class GLSpentTextures;
class GLWater;
struct SkyParams;

/**
 * @brief Everything a GLPass needs for one frame, built by the backend each frame.
 *
 * Besides it, a pass reads only what its constructor was lent.
 */
struct GLFrameContext {
    /// What a frame draws of a world (GLBackend::drawWorld()).
    enum class Draw : uint8_t {
        Eye,       ///< The frame's world, as the eye sees it, every pass.
        Warming,   ///< A warming slice behind the loading screen (GLWarming): all but the chrome's passes. The exposure takes nothing from it.
        StandIns,  ///< A slice of the stand-ins (GLStandIns): all but the chrome's passes, the particles at both sizes. The exposure forgets what it took from it.
    };

    const RenderView&         view;         ///< This frame's scene snapshot.
    const GLAssetMirror&      mirror;
    Vkm::OpenGL::StreamRing&  stream;       ///< The frame's streaming memory.
    GLSpentTextures&          spent;        ///< Where a pass puts the textures it lets go of.
    Vkm::OpenGL::FrameBuffer& window;       ///< The window's framebuffer, which the frame's last passes draw into.
    GLScreenTriangle&         screenTri;    ///< One draw covering the target with no vertex buffer; its empty array serves any attribute-less draw.
    const GLUnitCube&         unitCube;     ///< The [-0.5, 0.5] unit cube, made from gl_VertexID.
    const GLCamera&           camera;       ///< The frame's camera block, bound by the backend; a pass binding another eye's binds it back.
    GLTarget&                 sceneHDR;     ///< Single-sample resolved scene.
    GLTarget&                 sceneRender;  ///< Where geometry draws: the multisample target, or sceneHDR when MSAA is off.
    GLShadowAtlas&            shadowAtlas;  ///< Every live shadow map: the 2D tiles, the sun's layers and the cubes.
    GLShadowPlan&             shadowPlan;   ///< This frame's shadow plan; its cull runs until the shadow pass joins it.
    const GLIBL&              ibl;
    GLAtmosphere&             atmosphere;   ///< The procedural sky's tables (see GLAtmospherePass).
    GLClusterGrid&            clusters;     ///< The Forward+ grid: which lights and probes reach each cluster.
    GLIrradianceVolume&       irradiance;
    GLSkinPalette&            skinPalette;
    const GLObjectBuffer&     objects;
    GLWater&                  water;
    const GLLightmaps&        lightmaps;    ///< The fixed meshes' lightmaps: its pages are bound by the pass that reads them.

    const std::vector<uint32_t>& alphaMask;  ///< The camera's objects by draw bucket, as indices into RenderView::objects; the opaque bucket is opaqueBatch.
    const std::vector<uint32_t>& transparent;

    const GLInstanceBatcher& opaqueBatch;  ///< The opaque bucket, batched once for every pass that draws it. A pass that batches its own keeps its own batcher.

    // The fields below are filled by the backend before the pass loop runs.

    Draw draw = Draw::Eye;

    bool continues = false;  ///< The last frame drew this world as the eye saw it, so a pass may reuse what it worked out then (GLRateCap).

    const std::vector<uint32_t>* listed = nullptr;  ///< The objects the frame draws, as indices into RenderView::objects: the camera's, or a slice of the scene's.

    GLOcclusionCull* occlusion = nullptr;  ///< The GPU occlusion cull of opaqueBatch, or null when it is off. Draw the batch through drawOpaque().

    GLTarget* scene   = nullptr;  ///< The lit scene's color as the passes so far left it: sceneHDR, until the reflection pass puts its own in its place.
    GLTarget* scratch = nullptr;  ///< A color target free between its uses, sized by each user.

    int probeCount = 0;  ///< Reflection probes the backend bound this frame.

    glm::vec3 sunDir{0.0f, 1.0f, 0.0f};  ///< Toward the sun, from the Environment's sun angles, with or without a directional light.

    float exposure = 0.0f;  ///< The stops the frame is exposed by (GLExposurePass::stops): a pass that scales by the exposure reads this, never RenderSettings::exposure.

    const SkyParams* sky = nullptr;  ///< The procedural sky this frame shows, lit by its sun. Null under an HDR sky or none, which have no atmosphere.

    // Pass products: null until the pass that makes them has run this frame.

    const GLTarget* ao = nullptr;  ///< GTAO factor + octahedral bent normal, from the GTAO pass's target.

    const Vkm::OpenGL::Texture* bloom = nullptr;  ///< The bloom pass's chain, its mip 0 holding the light past the threshold.

    const GLFogVolume* fog = nullptr;  ///< The fog pass's froxel volumes, read through bindFog.

    const GLDecalLayers* decalLayers = nullptr;  ///< What the decal pass laid on the prepass's surfaces, which the opaque bucket reads; null for a frame with no decals.
    const GLDecalBins*   decals      = nullptr;  ///< The decal pass's binned decals, which the alpha-masked and transparent buckets lay; null for a frame without decals or without those buckets.

    const GLAtmosphere* skyView = nullptr;  ///< The atmosphere whose sky-view table the atmosphere pass computed: the skybox draws the procedural sky from it rather than from the env cube.

    const GLAtmosphere* aerialPerspective = nullptr;  ///< The atmosphere whose aerial-perspective volume the atmosphere pass computed, read through bindFog.

    const GLTarget* upscaleSource = nullptr;  ///< The composite's frame at the scene's size, display-encoded and not dithered, for GLUpscalePass; null when the composite wrote the window.

    /// Which of an object's meshes the buckets draw: Level for a warming slice, whose objects the cull did not all write.
    MeshOf meshes() const { return draw == Draw::Warming ? MeshOf::Level : MeshOf::Eye; }
};

/**
 * @brief Submit one of @p ctx's opaqueBatch draws: from @p set of the cull while one runs, else whole.
 *
 * @param ctx  The frame.
 * @param draw One of opaqueBatch's draws.
 * @param set  Which of the cull's lists; the forward pass's by default.
 */
inline void drawOpaque(
    const GLFrameContext& ctx,
    const InstanceDraw& draw,
    GLOcclusionCull::Set set = GLOcclusionCull::Set::Shown
) {
    if (ctx.occlusion) {
        ctx.occlusion->draw(draw, set);
    } else {
        ctx.opaqueBatch.draw(draw);
    }
}

} // namespace Vkm::Engine
