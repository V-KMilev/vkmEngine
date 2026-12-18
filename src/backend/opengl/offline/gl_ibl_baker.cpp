#define VKM_LOG_CATEGORY "BACKEND::GL"

#include "offline/gl_ibl_baker.h"

#include <utility>

#include "vkm_log/logger.h"
#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/target/frame_buffer.h"
#include "vkm_opengl/texture/texture.h"

#include "convention/gl_bindings.h"
#include "offline/capture/gl_cube_convolver.h"
#include "storage/light/gl_atmosphere.h"
#include "storage/light/gl_ibl.h"
#include "gl_screen_triangle.h"

namespace Vkm::Engine {

namespace {

class BackTarget final : public GLCubeConvolver::Target {
    public:
        explicit BackTarget(GLIBL& ibl) : m_ibl(ibl) {}
        ~BackTarget() override = default;

        BackTarget(const BackTarget& other) = delete;
        BackTarget& operator=(const BackTarget& other) = delete;

        BackTarget(BackTarget && other) = delete;
        BackTarget& operator=(BackTarget && other) = delete;

    public:
        void attachSourceFace(int face) override { m_ibl.attachEnvFace(face); }
        void makeSourceMips() override { m_ibl.generateEnvMips(); }
        void bindSource() override { m_ibl.bindBackEnvCube(GLBindings::BakeTextureSlots::SOURCE); }
        void attachIrradiance(int face) override { m_ibl.attachIrradianceFace(face); }
        void attachPrefilter(int face, int mip) override { m_ibl.attachPrefilterFace(face, mip); }

    private:
        GLIBL& m_ibl;
};

// Making it leaves its framebuffer bound.
class TexelTarget final : public GLCubeConvolver::Target {
    public:
        TexelTarget() { m_fbo.bind(); }
        ~TexelTarget() override = default;

        TexelTarget(const TexelTarget& other) = delete;
        TexelTarget& operator=(const TexelTarget& other) = delete;

        TexelTarget(TexelTarget && other) = delete;
        TexelTarget& operator=(TexelTarget && other) = delete;

    public:
        void attachSourceFace(int face) override { attach(m_source, face); }
        void makeSourceMips() override {}  // One level, whole.
        void bindSource() override { m_source.bindSlot(GLBindings::BakeTextureSlots::SOURCE); }
        void attachIrradiance(int face) override { attach(m_made, face); }
        void attachPrefilter(int face, int mip) override { attach(m_made, face, mip); }

    private:
        void attach(const Vkm::OpenGL::Texture& cube, int face, int mip = 0) {
            const auto level = static_cast<uint32_t>(mip);
            m_fbo.attachLayer(GL_COLOR_ATTACHMENT0, cube, level, static_cast<uint32_t>(face));
            Vkm::OpenGL::setViewport(0, 0, 1, 1);
        }

    private:
        Vkm::OpenGL::Texture     m_source{"ibl_warm_source", {GL_TEXTURE_CUBE_MAP, GL_RGBA16F, 1, 1, 1, 1}};
        Vkm::OpenGL::Texture     m_made{"ibl_warm_made", {GL_TEXTURE_CUBE_MAP, GL_RGBA16F, 1, 1, 1, 1}};
        Vkm::OpenGL::FrameBuffer m_fbo{"ibl_warm.fbo"};
};

// Blending left on would accumulate into the faces. Nothing is restored; GLBackend::render resets state per pass.
void bakeState() {
    Vkm::OpenGL::setDepthTest(false);
    Vkm::OpenGL::setFaceCulling(false);
    Vkm::OpenGL::setBlending(false);
}

} // namespace

GLIBLBaker::GLIBLBaker(GLCubeConvolver& convolver)
    : m_sky("offline/ibl/sky")
    , m_convolver(convolver)
    , m_steps(GLCubeConvolver::slices(GLIBL::PREFILTER_SIZE, GLIBL::PREFILTER_MIPS))
    , m_next(idle()) {}

GLIBLBaker::~GLIBLBaker() = default;

void GLIBLBaker::begin(const SkyParams& sky) {
    m_next      = 0;
    m_fromImage = false;
    m_target    = sky;
    m_image     = {};
}

void GLIBLBaker::begin(const GLTexturePlace& image, std::string name) {
    m_next      = 0;
    m_fromImage = true;
    m_image     = image;
    m_imageName = std::move(name);
}

void GLIBLBaker::paintSky(
    const SkyParams& sky,
    const GLAtmosphere& atmosphere,
    GLCubeConvolver::Target& target
) {
    m_sky.bind();
    GLAtmosphere::setSky(m_sky, sky, sky.sunIlluminance);
    m_sky.setUniform3fv("u_sunDir",        sky.sunDir);
    m_sky.setUniform3fv("u_nightRadiance", sky.nightRadiance);
    m_sky.setUniform3fv("u_moonDir",       sky.moonDir);
    m_sky.setUniform1f("u_moonHalo",       sky.moonHalo);
    atmosphere.bindTransmittance(GLBindings::BakeTextureSlots::TRANSMITTANCE);
    atmosphere.bindMultiScattering(GLBindings::BakeTextureSlots::MULTISCATTERING);
    // Its faces share the convolver's unit cube and 90-degree projection.
    m_sky.setUniformMatrix4fv("u_projection", m_convolver.projection());
    for (int face = 0; face < 6; ++face) {
        m_sky.setUniformMatrix4fv("u_view", m_convolver.faceView(face));
        target.attachSourceFace(face);
        m_convolver.cube().draw();
    }
}

FrameJob::Piece GLIBLBaker::nextPiece() const {
    if (m_next > 0) return GLCubeConvolver::pieceOf(m_steps[static_cast<size_t>(m_next - 1)]);
    constexpr auto FACE = static_cast<uint64_t>(GLIBL::ENV_SIZE);
    return {PAINT_METER, 6 * FACE * FACE, true};
}

bool GLIBLBaker::advance(GLIBL& ibl, const GLAtmosphere& atmosphere) {
    if (!baking()) return false;

    const int step = m_next++;
    ibl.createTargets();
    bakeState();
    ibl.bindCaptureFbo();
    BackTarget target(ibl);
    if (step > 0) {
        m_convolver.run(m_steps[static_cast<size_t>(step - 1)], target);
    } else if (m_fromImage) {
        m_convolver.paint(m_image, target);
        LOG_INFO("IBL baking from '%s'", m_imageName.c_str());
        m_image = {};
    } else {
        paintSky(m_target, atmosphere, target);
    }

    if (baking()) return false;
    ibl.swap();
    return true;
}

void GLIBLBaker::warm(const SkyParams& sky, const GLAtmosphere& atmosphere) {
    TexelTarget target;
    bakeState();
    paintSky(sky, atmosphere, target);
    const Vkm::OpenGL::Texture image("ibl_warm_image", {GL_TEXTURE_2D_ARRAY, GL_RGBA16F, 1, 1, 1, 1});
    m_convolver.paint({&image, 0}, target);
    // The mirror level, which the prefilter's program draws, and the irradiance's faces.
    for (const GLCubeConvolver::Step& step : GLCubeConvolver::slices(1, 1)) m_convolver.run(step, target);
}

} // namespace Vkm::Engine
