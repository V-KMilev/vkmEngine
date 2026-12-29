#include "offline/gl_probe_baker.h"

#include <glm/glm.hpp>

#include "vkm_opengl/buffer/buffer.h"
#include "vkm_opengl/core/context.h"
#include "vkm_opengl/texture/cube_faces.h"
#include "vkm_opengl/texture/texture.h"

#include "convention/gl_bindings.h"
#include "convention/gl_depth.h"
#include "offline/capture/gl_capture_shadow.h"
#include "offline/capture/gl_scene_capture.h"
#include "offline/gl_bake_frame.h"
#include "storage/light/gl_probe_array.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

class LayerTarget final : public GLCubeConvolver::Target {
    public:
        LayerTarget(GLProbeArray& arr, int layer)
            : m_arr(arr)
            , m_layer(layer) {}
        ~LayerTarget() override = default;

        LayerTarget(const LayerTarget& other) = delete;
        LayerTarget& operator=(const LayerTarget& other) = delete;

        LayerTarget(LayerTarget && other) = delete;
        LayerTarget& operator=(LayerTarget && other) = delete;

    public:
        void attachSourceFace(int face) override { m_arr.attachEnvFace(face); }
        void makeSourceMips() override { m_arr.generateEnvMips(); }
        void bindSource() override { m_arr.bindEnvCube(GLBindings::BakeTextureSlots::SOURCE); }
        void attachIrradiance(int face) override { m_arr.attachIrradianceFace(m_layer, face); }
        void attachPrefilter(int face, int mip) override {
            m_arr.attachPrefilterFace(m_layer, face, mip);
        }

    private:
        GLProbeArray& m_arr;
        int           m_layer;
};

} // namespace

GLProbeBaker::GLProbeBaker(GLSceneCapture& capture, GLCaptureShadow& shadow, GLCubeConvolver& convolver)
    : m_capture(capture)
    , m_shadow(shadow)
    , m_convolver(convolver)
    , m_sky("offline/probe_sky") {}

GLProbeBaker::~GLProbeBaker() = default;

void GLProbeBaker::begin(
    const GLBakeFrame& frame,
    const GLProbeArray& arr,
    int layer,
    const ProbeData& probe
) {
    // Cut once a resolution: a sun that never stops starts a bake after every one.
    if (m_steps.empty() || m_steps.front().size != arr.prefilterSize()) {
        m_steps = GLCubeConvolver::slices(arr.prefilterSize(), GLProbeArray::PREFILTER_MIPS);
    }
    m_next  = 0;
    m_layer = layer;
    m_probe = probe;
    // Over the influence box, which the reflection is parallax-corrected to.
    m_shadow.setLights(frame, {probe.position - probe.halfExtents, probe.position + probe.halfExtents});
}

std::optional<GLLampCubes::Step> GLProbeBaker::nextCube() const {
    return m_next < CAPTURE_STEPS ? m_shadow.nextStep() : std::nullopt;
}

bool GLProbeBaker::advance(
    const GLBakeFrame& frame,
    GLProbeArray& arr,
    const GLIBL& globalIBL,
    const GLIrradianceVolume* volume
) {
    if (!baking()) return false;
    if (nextCube()) {
        m_shadow.step(frame);
        return false;
    }

    // A face of the capture a step, then the convolution's, into the staging layer.
    const int step = m_next++;
    if (step < CAPTURE_STEPS) {
        // Before the capture's framebuffer is bound, as it may draw the sun's map through one of its own.
        m_shadow.bind(frame);
        m_capture.begin(frame, globalIBL, static_cast<float>(arr.resolution()));
        m_capture.setAmbientVolume(
            volume,
            frame.view.lists.irradianceVolume.value_or(IrradianceVolumeData{})
        );
        Vkm::OpenGL::FrameBuffer& capture = arr.captureFbo();
        capture.bind();
        const GLSceneCapture::AttachFace attach = [&](int face) { arr.attachEnvFace(face); };
        m_capture.captureFace(capture, step, m_probe.position, attach);
        // Before the next face draws over the depth: what of the sky this one shows.
        arr.bindDepth(GLBindings::BakeTextureSlots::SOURCE);
        arr.bindSkyToMeasure();
        if (step > 0) Vkm::OpenGL::memoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
        measureSky(step, arr.stagingLayer());
    } else {
        arr.captureFbo().bind();
        LayerTarget target(arr, arr.stagingLayer());
        m_convolver.run(m_steps[static_cast<size_t>(step - CAPTURE_STEPS)], target);
    }
    if (baking()) return false;

    arr.copyLayer(arr.stagingLayer(), m_layer);
    return true;
}

FrameJob::Piece GLProbeBaker::nextPiece() const {
    const std::optional<GLLampCubes::Step> cube = nextCube();
    if (cube) return {cube->makes ? MAKE_METER : CUBE_METER, cube->units, true};
    if (m_next < CAPTURE_STEPS) return {FACE_METER, 1, true};
    return GLCubeConvolver::pieceOf(m_steps[static_cast<size_t>(m_next - CAPTURE_STEPS)]);
}

void GLProbeBaker::warm() {
    Vkm::OpenGL::Sampling nearest;
    nearest.minFilter = GL_NEAREST;
    nearest.magFilter = GL_NEAREST;
    const Vkm::OpenGL::Texture depth("probe_warm_depth", {GL_TEXTURE_2D, GLDepth::EYE_FORMAT, 1, 1}, nearest);
    const Vkm::OpenGL::Buffer  sums("probe_warm_sky", static_cast<uint32_t>(sizeof(glm::vec4)));
    depth.bindSlot(GLBindings::BakeTextureSlots::SOURCE);
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, GLBindings::SSBOBindingPoints::PROBE_SKY, sums.span());
    measureSky(0, 0);
}

void GLProbeBaker::measureSky(int face, int layer) {
    const glm::mat4 toFace = Vkm::OpenGL::cubeFaceView(face, glm::vec3(0.0f));
    m_sky.setUniformMatrix3fv("u_toWorld", glm::transpose(glm::mat3(toFace)));
    m_sky.setUniform1i("u_layer", layer);
    m_sky.setUniform1i("u_face", face);
    m_sky.dispatch(1, 1);
}

} // namespace Vkm::Engine
