#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/shader/shader.h"

#include "asset/gl_texture_pages.h"
#include "core/frame_work.h"

namespace Vkm::Engine {

class GLUnitCube;

/**
 * @brief Shared IBL cube convolution: paints an image into an environment cube, then convolves it into diffuse irradiance and a GGX prefilter.
 *
 * paint() paints an equirect image into an environment cube (the scene's HDR sky, the previews' studio). slices() cuts a convolution into steps, and run() takes one into a Target, with depth, culling and blending off; a bake runs one step a piece of its job (pieceOf()). The caller binds the capture FBO first, and supplies the Target. The backend shares one, so the programs compile once.
 */
class GLCubeConvolver {
    public:
        static constexpr int BAND_TEXELS = 128 * 256;  ///< The most texels of a prefilter level's face one step draws; a larger face takes bands.

        // The meters of a convolution's steps (FrameJob::Piece::meter). A bake's own meters follow them.
        static constexpr uint8_t MIRROR_METER     = 0;  ///< The mirror level, in its texels.
        static constexpr uint8_t IRRADIANCE_METER = 1;  ///< Irradiance faces, a face a unit.
        static constexpr uint8_t PREFILTER_METER  = 2;  ///< Prefilter bands, in their texels.
        static constexpr uint8_t METERS           = 3;  ///< How many; a bake's own meters start here.

        /// A piece of a convolution spread over frames: the mirror level, an irradiance face or a band of a prefilter level's face.
        struct Step {
            enum class Kind {
                Mirror,      ///< The prefilter's mirror level, every face.
                Irradiance,  ///< An irradiance face.
                Prefilter    ///< A band of rows of a prefilter level's face, past the mirror level.
            };

            Kind kind  = Kind::Mirror;
            int  face  = 0;
            int  mip   = 0;
            int  size  = 0;  ///< The level's face size in texels.
            int  mips  = 1;  ///< The levels the whole prefilter fills.
            int  part  = 0;  ///< A prefilter step's band.
            int  parts = 1;  ///< Bands in the face.
        };

        /// What a convolution reads and draws into; run() decides when.
        class Target {
            public:
                Target() = default;
                virtual ~Target() = default;

                Target(const Target& other) = delete;
                Target& operator=(const Target& other) = delete;

                Target(Target && other) = delete;
                Target& operator=(Target && other) = delete;

            public:
                /// Attaches the source cube's face @p face as color 0, with its viewport: what paint() draws into.
                virtual void attachSourceFace(int face) = 0;
                /// Makes the source cube's mips.
                virtual void makeSourceMips() = 0;
                /// Binds the source cube at BakeTextureSlots::SOURCE.
                virtual void bindSource() = 0;
                /// Attaches irradiance face @p face as color 0.
                virtual void attachIrradiance(int face) = 0;
                /// Attaches prefilter face @p face of level @p mip as color 0.
                virtual void attachPrefilter(int face, int mip) = 0;
        };

        /**
         * @brief Compiles the convolution programs, drawing each face with @p cube.
         *
         * @param cube The backend's unit cube, outliving this convolver.
         */
        explicit GLCubeConvolver(const GLUnitCube& cube);
        ~GLCubeConvolver();

        GLCubeConvolver(const GLCubeConvolver& other) = delete;
        GLCubeConvolver& operator=(const GLCubeConvolver& other) = delete;

        GLCubeConvolver(GLCubeConvolver && other) = delete;
        GLCubeConvolver& operator=(GLCubeConvolver && other) = delete;

    public:
        /**
         * @brief How many bands a prefilter face of @p size texels is drawn in.
         *
         * @param size The level's face size in texels.
         * @return One, or as many as keep a band within BAND_TEXELS.
         */
        static constexpr int bands(int size) {
            return size * size > BAND_TEXELS ? size * size / BAND_TEXELS : 1;
        }

        /**
         * @brief Cuts the convolution of a prefilter of @p prefilterSize and @p mips into steps.
         *
         * @param prefilterSize The prefilter's mirror-level face size in texels.
         * @param mips          Its levels.
         * @return The mirror level, six irradiance faces and every prefilter band past the mirror, in the order they must run.
         */
        static std::vector<Step> slices(int prefilterSize, int mips);

        /// @p step as a piece of a bake's job: its meter and its units, taken whole, and GPU work.
        static FrameJob::Piece pieceOf(const Step& step);

        /**
         * @brief Paints @p equirect, an equirectangular image of light, into every face of @p target's source cube.
         *
         * Sets depth, culling and blending off. The target's framebuffer is bound.
         *
         * @param equirect The image's page and layer: longitude across, wrapped, latitude up.
         * @param target   Attaches the source cube's faces.
         */
        void paint(const GLTexturePlace& equirect, Target& target);

        /**
         * @brief Takes one step of a convolution into @p target.
         *
         * The mirror step makes the source's mips first, which every step after it reads.
         *
         * @param step   One of slices()'s steps.
         * @param target What the step reads and draws into.
         */
        void run(const Step& step, Target& target);

        /// The unit cube each face is drawn with.
        const GLUnitCube& cube() const { return m_cube; }

        /// The shared 90-degree convolution projection, and each face's view.
        const glm::mat4& projection() const { return m_projection; }
        const glm::mat4& faceView(int face) const { return m_faceViews[face]; }

    private:
        /**
         * @brief Convolves one irradiance face.
         *
         * The caller has bound the env cube at BakeTextureSlots::SOURCE.
         *
         * @param face   Cube face index (0..5).
         * @param target Attaches the destination face.
         */
        void irradianceFace(int face, Target& target);

        /**
         * @brief Prefilters one band of rows of one face and level.
         *
         * The caller has bound the env cube at BakeTextureSlots::SOURCE.
         *
         * @param step   The face, level, size and band.
         * @param target Attaches the destination face and level.
         */
        void prefilterBand(const Step& step, Target& target);

        /**
         * @brief The roughness the prefilter gives level @p mip of @p mips.
         *
         * @param mip  The level.
         * @param mips The levels the prefilter fills.
         * @return 0 at the first level, rising evenly to 1 at the last.
         */
        static float roughnessOf(int mip, int mips);

    private:
        Vkm::OpenGL::Shader m_equirect;
        Vkm::OpenGL::Shader m_irradiance;
        Vkm::OpenGL::Shader m_prefilter;

        const GLUnitCube& m_cube;  ///< The backend's unit cube.

        glm::mat4 m_projection;    ///< convolveProjection(), once.
        glm::mat4 m_faceViews[6];  ///< Origin-eye face views, once.
};

} // namespace Vkm::Engine
