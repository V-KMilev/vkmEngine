#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/shader/shader.h"
#include "vkm_opengl/target/frame_buffer.h"

#include "base/math/aabb.h"
#include "frame/gl_camera.h"
#include "frame/light/gl_lights.h"
#include "frame/draw/gl_instance_batcher.h"
#include "offline/capture/gl_capture_shadow.h"
#include "system/render/data/irradiance_volume_data.h"

namespace Vkm::OpenGL {
    class StreamRing;
}

namespace Vkm::Engine {

class GLForwardPrograms;
class GLIBL;
class GLIrradianceVolume;
class GLUnitCube;
class GLObjectBuffer;
class GLAssetMirror;
class GLSpentTextures;
struct GLBakeFrame;
struct RenderObjects;

/**
 * @brief Offline capture of the opaque scene and the sky into the six faces of a cube.
 *
 * Forward PBR lit by direct lights, the global IBL and, where one is lent (setAmbientVolume), an irradiance volume. Probes, clusters and screen-space inputs are off, which also keeps a capture from reading itself. The shadowed sun casts through GLCaptureShadow's map.
 *
 * begin() prepares what every face shares, captureFace() draws one face, and captureSurfels() what an irradiance probe sees as surfaces; the caller owns the FBO and the state around the loop. It binds its own camera, lights and shadow blocks and the 2D shadow slot, so capture at the end of a frame.
 */
class GLSceneCapture {
    public:
        /// Points the draws at a face of the destination: attaches it, or sets its viewport.
        using AttachFace = std::function<void(int face)>;

        /**
         * @brief Compiles the capture programs, drawing the sky with @p cube.
         *
         * @param cube     The backend's unit cube, outliving this capture.
         * @param programs The backend's forward programs, outliving this capture.
         * @param casters  The backend's caster drawing, outliving this capture, for the sun's map.
         * @param sky      The backend's sky program (shaders/opengl/scene/skybox), outliving this capture; the skybox pass draws with it too.
         */
        GLSceneCapture(
            const GLUnitCube& cube,
            GLForwardPrograms& programs,
            GLCasterDepth& casters,
            Vkm::OpenGL::Shader& sky
        );
        ~GLSceneCapture();

        GLSceneCapture(const GLSceneCapture& other) = delete;
        GLSceneCapture& operator=(const GLSceneCapture& other) = delete;

        GLSceneCapture(GLSceneCapture && other) = delete;
        GLSceneCapture& operator=(GLSceneCapture && other) = delete;

    public:
        /**
         * @brief Prepares the scene the captures after it draw.
         *
         * Their surfaces take their ambient from the sky until setAmbientVolume().
         *
         * @param frame    The frame: its objects and lights, and what the captures draw through.
         * @param ibl      Global IBL: the ambient term while capturing, and the background.
         * @param faceSize Face resolution, every face camera's viewport.
         * @param region   World box the captures describe (a probe's influence box, an irradiance volume), which the sun's shadow covers; outside is unshadowed.
         */
        void begin(const GLBakeFrame& frame, const GLIBL& ibl, float faceSize, const Math::AABB& region);

        /**
         * @brief Prepares the lights and the sun's map fitted to @p region, and none of what a capture draws, for a pass that lights what was captured before.
         *
         * @param frame  The frame: its lights and casters, and what the casters draw through.
         * @param region World box the sun's shadow covers.
         */
        void beginLighting(const GLBakeFrame& frame, const Math::AABB& region);

        /**
         * @brief Lights the captured surfaces inside @p box from @p volume rather than the sky.
         *
         * Their diffuse ambient is the volume's wherever it covers them, with no fade at the box's faces, and the volume dims their sky reflection as the frame does (Lazarov). Holds until the next begin().
         *
         * @param volume A grid other than the one being written, outliving the captures; null for the sky alone.
         * @param box    The volume as the frame asks for it; @p volume lies where it was baked.
         */
        void setAmbientVolume(const GLIrradianceVolume* volume, const IrradianceVolumeData& box);

        /// Keeps no map of the sun's, as for a replaced world.
        void forgetShadow() { m_shadow.forget(); }

        /// Lets go of its blocks and of the sun's maps, into @p spent, as no capture is under way or owed; the next begin() makes them again.
        void release(GLSpentTextures& spent);

        /**
         * @brief Draws face @p face of a cube centered on @p position.
         *
         * begin() must have run in the same frame, as the frame between rebinds the camera, lights and shadow blocks.
         *
         * @param target   The framebuffer @p attach attaches the face to, bound.
         * @param face     Cube face index (0..5).
         * @param position World-space center the face looks out from.
         * @param farPlane Capture far plane; geometry beyond it misses the cube.
         * @param attach   Attaches the destination face and its viewport.
         */
        void captureFace(
            Vkm::OpenGL::FrameBuffer& target,
            int face,
            const glm::vec3& position,
            float farPlane,
            const AttachFace& attach
        );

        /**
         * @brief Draws what the six faces around @p position see as surfels, to be lit later.
         *
         * The nearest surface through each texel, packed as shaders/opengl/offline/irradiance/surfel.glsl says, into the RGBA32UI target the caller attached. Culling is off, so a probe inside a solid sees a back face. No sky and no clear: the caller clears the atlas once to zero, which reads as sky.
         *
         * @param position World-space center the six faces look out from.
         * @param farPlane Capture far plane; geometry beyond it misses the cube.
         * @param attach   Sets the face's viewport, once per face.
         */
        void captureSurfels(const glm::vec3& position, float farPlane, const AttachFace& attach);

        /**
         * @brief Draws the baked environment behind whatever the bound camera frames.
         *
         * At the far plane, with depth writes and culling off, and no sun disc, which would blow out a capture. Leaves depth as the geometry after it wants: GLDepth::EYE_TEST, writes on.
         *
         * @param ibl        The baked environment, found ready by the caller.
         * @param projection The bound camera's projection, which the sky draws by.
         * @param intensity  What the environment's radiance is scaled by.
         */
        void drawSky(const GLIBL& ibl, const glm::mat4& projection, float intensity = 1.0f);

    private:
        /**
         * @brief Attaches face @p face, clears it and puts the camera on it.
         *
         * @param target   The framebuffer @p attach attaches the face to, bound.
         * @param face     Cube face index (0..5).
         * @param position World-space center the face looks out from.
         * @param proj     The 90-degree projection shared by all six.
         * @param attach   Attaches the destination face and its viewport.
         */
        void beginFace(
            Vkm::OpenGL::FrameBuffer& target,
            int face,
            const glm::vec3& position,
            const glm::mat4& proj,
            const AttachFace& attach
        );

        /**
         * @brief The batch of what one face sees: begin()'s opaque objects in its frustum.
         *
         * Each in its bind pose and at the level of detail it was given (MeshOf::Base), as a capture outlives the eye's picks.
         *
         * @param viewProjection The face's projection times its view.
         * @return The face's batch, until the next call.
         */
        const GLInstanceBatcher& faceBatch(const glm::mat4& viewProjection);

    private:
        GLForwardPrograms&   m_programs;        ///< Capture geometry, borrowed.
        Vkm::OpenGL::Shader& m_skybox;          ///< Capture background, borrowed.
        Vkm::OpenGL::Shader  m_surfels;         ///< Capture what a probe sees, as surfels.
        Vkm::OpenGL::Shader  m_surfelsLayered;  ///< The same, for a layered material.

        const GLUnitCube& m_cube;  ///< Unit cube the skybox draws; the backend's.

        std::optional<GLCamera> m_camera;  ///< Per-face camera UBO, from begin() until release().
        std::optional<GLLights> m_lights;  ///< The frame's lights, the sun alone shadowed; from begin() or beginLighting() until release().
        GLInstanceBatcher m_faceBatcher;  ///< One cube face's draws: what its frustum holds.
        GLCaptureShadow   m_shadow;       ///< The sun's map over what is captured.

        std::vector<uint32_t> m_opaque;      ///< begin()'s opaque scene-wide objects.
        std::vector<uint32_t> m_faceOpaque;  ///< Those a probe face sees.

        const GLAssetMirror*     m_mirror   = nullptr;  ///< begin()'s scene, drawn by the captures after it.
        Vkm::OpenGL::StreamRing* m_stream   = nullptr;  ///< begin()'s streaming memory, which the captures after it draw through.
        const RenderObjects*     m_drawn    = nullptr;  ///< begin()'s objects, which m_opaque indexes.
        const GLObjectBuffer*    m_placed   = nullptr;  ///< Those objects as the GPU has them, which the captures after begin() draw.
        const GLIBL*             m_ibl      = nullptr;
        float                    m_faceSize = 0.0f;     ///< begin()'s face resolution: every face camera's viewport.

        const GLIrradianceVolume* m_volume = nullptr;  ///< The captured surfaces' ambient; null for the sky.
        IrradianceVolumeData      m_volumeBox{};       ///< Where m_volume lies, as the captures read it.
};

} // namespace Vkm::Engine
