#include "offline/capture/gl_cube_convolver.h"

#include <glm/gtc/matrix_transform.hpp>

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/texture/cube_faces.h"

#include "gl_screen_triangle.h"
#include "convention/gl_bindings.h"

namespace Vkm::Engine {

namespace {

glm::mat4 convolveProjection() {
    return glm::perspective(glm::radians(90.0f), 1.0f, 0.1f, 10.0f);
}

} // namespace

GLCubeConvolver::GLCubeConvolver(const GLUnitCube& cube)
    : m_equirect("offline/ibl/equirect")
    , m_irradiance("offline/ibl/irradiance")
    , m_prefilter("offline/ibl/prefilter")
    , m_cube(cube)
    , m_projection(convolveProjection())
{
    // Views from the origin, as the convolution integrates over directions alone.
    for (int face = 0; face < 6; ++face) m_faceViews[face] = Vkm::OpenGL::cubeFaceView(face, glm::vec3(0.0f));
}

GLCubeConvolver::~GLCubeConvolver() = default;

void GLCubeConvolver::paint(const GLTexturePlace& equirect, Target& target) {
    // Blending left on would accumulate into the faces.
    Vkm::OpenGL::setDepthTest(false);
    Vkm::OpenGL::setFaceCulling(false);
    Vkm::OpenGL::setBlending(false);
    equirect.bind(GLBindings::BakeTextureSlots::SOURCE);
    m_equirect.bind();
    m_equirect.setUniform1i("u_equirectLayer", static_cast<int>(equirect.layer));
    m_equirect.setUniformMatrix4fv("u_projection", m_projection);
    for (int face = 0; face < 6; ++face) {
        m_equirect.setUniformMatrix4fv("u_view", m_faceViews[face]);
        target.attachSourceFace(face);
        m_cube.draw();
    }
}

void GLCubeConvolver::irradianceFace(int face, Target& target) {
    m_irradiance.bind();
    m_irradiance.setUniformMatrix4fv("u_projection", m_projection);
    m_irradiance.setUniformMatrix4fv("u_view", m_faceViews[face]);
    target.attachIrradiance(face);
    m_cube.draw();
}

void GLCubeConvolver::prefilterBand(const Step& step, Target& target) {
    m_prefilter.bind();
    m_prefilter.setUniformMatrix4fv("u_projection", m_projection);
    m_prefilter.setUniformMatrix4fv("u_view", m_faceViews[step.face]);
    m_prefilter.setUniform1f("u_roughness", roughnessOf(step.mip, step.mips));
    target.attachPrefilter(step.face, step.mip);

    const int size  = step.size;
    const int first = size * step.part / step.parts;
    Vkm::OpenGL::setScissorTest(true);
    Vkm::OpenGL::setScissor(0, first, size, size * (step.part + 1) / step.parts - first);
    m_cube.draw();
    Vkm::OpenGL::setScissorTest(false);
}

std::vector<GLCubeConvolver::Step> GLCubeConvolver::slices(int prefilterSize, int mips) {
    using Kind = Step::Kind;
    std::vector<Step> steps;
    steps.push_back({Kind::Mirror, 0, 0, prefilterSize, mips, 0, 1});
    for (int face = 0; face < 6; ++face) steps.push_back({Kind::Irradiance, face, 0, 0, mips, 0, 1});
    for (int face = 0; face < 6; ++face) {
        for (int mip = 1; mip < mips; ++mip) {
            const int size  = prefilterSize >> mip;
            const int parts = bands(size);
            for (int part = 0; part < parts; ++part) {
                steps.push_back({Kind::Prefilter, face, mip, size, mips, part, parts});
            }
        }
    }
    return steps;
}

FrameJob::Piece GLCubeConvolver::pieceOf(const Step& step) {
    const auto size = static_cast<uint64_t>(step.size);
    switch (step.kind) {
        case Step::Kind::Mirror:
            return {MIRROR_METER, 6 * size * size, true};
        case Step::Kind::Irradiance:
            return {IRRADIANCE_METER, 1, true};
        case Step::Kind::Prefilter:
            break;
    }
    const int first = step.size * step.part / step.parts;
    const int rows  = step.size * (step.part + 1) / step.parts - first;
    return {PREFILTER_METER, size * static_cast<uint64_t>(rows), true};
}

void GLCubeConvolver::run(const Step& step, Target& target) {
    // Blending left on would accumulate into the faces.
    Vkm::OpenGL::setDepthTest(false);
    Vkm::OpenGL::setFaceCulling(false);
    Vkm::OpenGL::setBlending(false);
    if (step.kind == Step::Kind::Mirror) target.makeSourceMips();
    target.bindSource();
    switch (step.kind) {
        case Step::Kind::Mirror:
            // Every face of it, whole, as one band: a mirror is one read a texel.
            for (int face = 0; face < 6; ++face) {
                Step whole = step;
                whole.face = face;
                prefilterBand(whole, target);
            }
            break;
        case Step::Kind::Irradiance:
            irradianceFace(step.face, target);
            break;
        case Step::Kind::Prefilter:
            prefilterBand(step, target);
            break;
    }
}

float GLCubeConvolver::roughnessOf(int mip, int mips) {
    return mips > 1 ? static_cast<float>(mip) / static_cast<float>(mips - 1) : 0.0f;
}

} // namespace Vkm::Engine
