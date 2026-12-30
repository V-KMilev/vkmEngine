#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "vkm_opengl/shader/compute_shader.h"

#include "core/frame_job.h"

#include "offline/capture/gl_cube_convolver.h"
#include "offline/capture/gl_lamp_cubes.h"
#include "system/render/data/probe_data.h"

namespace Vkm::Engine {

class GLCaptureShadow;
class GLIBL;
class GLIrradianceVolume;
class GLProbeArray;
class GLSceneCapture;
struct GLBakeFrame;

/**
 * @brief Bakes a reflection probe from the live scene, a step a piece of the probes' job (GLProbeManager).
 *
 * Captures the opaque scene and the sky into the six env-cube faces (GLSceneCapture). Each face's depth also measures the share of the sky the probe's center sees (shaders/opengl/offline/probe_sky). GLCubeConvolver then makes the irradiance and prefiltered cubes. Steps go into the arrays' staging layer, copied into the probe's after the last, so no frame samples half a bake.
 *
 * advance() binds its own camera, lights and shadow blocks, so the lane runs it after the frame's draw.
 */
class GLProbeBaker {
    public:
        static constexpr int     CAPTURE_STEPS = 6;                        ///< A bake's steps before the convolution's: one a cube face.
        static constexpr uint8_t FACE_METER    = GLCubeConvolver::METERS;  ///< The meter of a face's step, a face a unit. Its sky measure goes with it, as the next face draws over the depth it reads.
        static constexpr uint8_t CUBE_METER    = FACE_METER + 1;           ///< The cube of a lamp that casts drawn (GLLampCubes), a cube a piece.
        static constexpr uint8_t MAKE_METER    = CUBE_METER + 1;           ///< Bytes of a target made, whole.

    public:
        /**
         * @brief Binds the shared capture and convolution rig this baker draws with.
         *
         * @param capture   Scene capture; the backend's, and outlives this baker.
         * @param shadow    The lights of its captures and what casts for them, which no other baker takes; the backend's, and outlives this baker.
         * @param convolver Cube convolver; the backend's, and outlives this baker.
         */
        GLProbeBaker(GLSceneCapture& capture, GLCaptureShadow& shadow, GLCubeConvolver& convolver);
        ~GLProbeBaker();

        GLProbeBaker(const GLProbeBaker& other) = delete;
        GLProbeBaker& operator=(const GLProbeBaker& other) = delete;

        GLProbeBaker(GLProbeBaker && other) = delete;
        GLProbeBaker& operator=(GLProbeBaker && other) = delete;

    public:
        /**
         * @brief Starts baking @p probe into @p layer of @p arr, ending any bake under way.
         *
         * Every face is captured from where @p probe stands now and under the lights of @p frame, however they move before the bake ends.
         *
         * @param frame The frame: its lights and their casters.
         * @param arr   The shared arrays, at the resolution the bake is cut for.
         * @param layer The probe's layer, which the finished bake replaces.
         * @param probe Where it stands and what box it covers.
         */
        void begin(const GLBakeFrame& frame, const GLProbeArray& arr, int layer, const ProbeData& probe);

        /**
         * @brief Takes the next step of the bake under way.
         *
         * @param frame     The frame: the scene, and what the capture draws through.
         * @param arr       The shared arrays.
         * @param globalIBL The environment, the capture's backdrop and ambient.
         * @param volume    The baked irradiance volume, at the view's box, lighting the captured surfaces it covers; null for none.
         * @return Whether that was the last step, and the probe's layer now shows the bake.
         */
        bool advance(
            const GLBakeFrame& frame,
            GLProbeArray& arr,
            const GLIBL& globalIBL,
            const GLIrradianceVolume* volume
        );

        /// The next step as a piece of the probes' job: its meter and its units, taken whole.
        FrameJob::Piece nextPiece() const;

        /// Runs the sky measure once on a face of one texel, so a bake's first face does not pay for the program's first use (GLStandIns).
        void warm();

        /// Whether a bake has steps left.
        bool baking() const { return m_next < idle(); }

        /// The layer the bake under way replaces.
        int layer() const { return m_layer; }

        /// Drops the bake under way, if any.
        void end() { m_next = idle(); }

    private:
        /**
         * @brief Measures the sky face @p face shows, from the depth at BakeTextureSlots::SOURCE into @p layer's sums at SSBOBindingPoints::PROBE_SKY.
         *
         * @param face  Cube face index (0..5); the first starts the layer's sums over.
         * @param layer The sums' layer.
         */
        void measureSky(int face, int layer);

        /// m_next past the last step: the faces', then m_steps.
        int idle() const { return CAPTURE_STEPS + static_cast<int>(m_steps.size()); }

        /// The first piece the faces wait for, the cubes of the lamps that light them; none once each is drawn, or past the faces.
        std::optional<GLLampCubes::Step> nextCube() const;

    private:
        GLSceneCapture&  m_capture;    ///< Scene -> the six env-cube faces.
        GLCaptureShadow& m_shadow;     ///< What the faces are lit by.
        GLCubeConvolver& m_convolver;  ///< Env cube -> irradiance + prefilter.

        Vkm::OpenGL::ComputeShader m_sky;  ///< A face's depth -> the sky it shows, into the layer's sums.

        std::vector<GLCubeConvolver::Step> m_steps;                  ///< The convolution, after the CAPTURE_STEPS.
        int                                m_next  = CAPTURE_STEPS;  ///< The next step, the faces first; idle() when none runs.
        int                                m_layer = -1;             ///< The layer the bake replaces.
        ProbeData                          m_probe;                  ///< The probe as it stood when the bake began.
};

} // namespace Vkm::Engine
