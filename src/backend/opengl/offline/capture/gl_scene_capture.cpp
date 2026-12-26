#include "offline/capture/gl_scene_capture.h"

#include <algorithm>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/texture/cube_faces.h"

#include "gl_forward_programs.h"
#include "convention/gl_bindings.h"
#include "frame/draw/gl_lit_draw.h"
#include "convention/gl_depth.h"
#include "storage/light/gl_ibl.h"
#include "storage/light/gl_irradiance_volume.h"
#include "asset/gl_material.h"
#include "gl_screen_triangle.h"
#include "frame/gl_object_buffer.h"
#include "asset/gl_asset_mirror.h"
#include "offline/gl_bake_frame.h"
#include "base/math/frustum.h"
#include "core/frame/camera_data.h"
#include "ecs/component/render/camera.h"
#include "ecs/settings/environment.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

namespace {

constexpr float CAPTURE_NEAR = 0.05f;

} // namespace

GLSceneCapture::GLSceneCapture(
    const GLUnitCube& cube,
    GLForwardPrograms& programs,
    GLCasterDepth& casters,
    Vkm::OpenGL::Shader& sky
)
    : m_programs(programs)
    , m_skybox(sky)
    , m_surfels("offline/irradiance/surfels")
    , m_surfelsLayered("offline/irradiance/surfels", {"LAYERED"})
    , m_cube(cube)
    , m_shadow(casters) {}

GLSceneCapture::~GLSceneCapture() = default;

void GLSceneCapture::begin(
    const GLBakeFrame& frame,
    const GLIBL& ibl,
    float faceSize,
    const Math::AABB& region
) {
    m_mirror = &frame.mirror;
    m_stream = &frame.stream;
    m_ibl    = &ibl;
    m_drawn  = frame.view.objects;
    m_placed = &frame.objects;

    // The whole scene, not the camera's, as a capture looks every way.
    const RenderObjects& objects = *m_drawn;
    m_opaque.clear();
    for (const uint32_t object : objects.scene) {
        const ObjectDraw& draw = objects.draws[object];
        if (!draw.inCaptures()) continue;
        const GLMaterial* material = frame.mirror.getMaterial(draw.material);
        if (material && material->type() != MaterialType::Transparent) m_opaque.push_back(object);
    }

    if (!m_camera) m_camera.emplace();
    if (!m_lights) m_lights.emplace();
    m_shadow.bind(frame, region, *m_lights);

}

void GLSceneCapture::beginLighting(const GLBakeFrame& frame, const Math::AABB& region) {
    if (!m_lights) m_lights.emplace();
    m_shadow.bind(frame, region, *m_lights);
}

void GLSceneCapture::release(GLSpentTextures& spent) {
    m_camera.reset();
    m_lights.reset();
    m_shadow.release(spent);
    m_skyIntensity = frame.view.environment->sky.intensity;
    m_faceSize     = faceSize;
    m_volume       = nullptr;
}

void GLSceneCapture::setAmbientVolume(const GLIrradianceVolume* volume, const IrradianceVolumeData& box) {
    m_volume    = volume;
    m_volumeBox = volume ? volume->placed(box) : box;
    // A fade would let the sky onto a wall on the box's face.
    m_volumeBox.blendDistance = 0.0f;
}

void GLSceneCapture::beginFace(
    Vkm::OpenGL::FrameBuffer& target,
    int face,
    const glm::vec3& position,
    const glm::mat4& proj,
    const AttachFace& attach
) {
    attach(face);
    Vkm::OpenGL::setDepthTest(true);
    Vkm::OpenGL::setDepthWrite(true);
    Vkm::OpenGL::setDepthFunc(GLDepth::EYE_TEST);
    Vkm::OpenGL::setBlending(false);
    target.clearColor(0, {0.0f, 0.0f, 0.0f, 1.0f});
    target.clearDepth(GLDepth::EYE_CLEAR);

    m_camera->update(
        CameraData::from(Vkm::OpenGL::cubeFaceView(face, position), proj, position),
        glm::vec2(m_faceSize)
    );
}

void GLSceneCapture::drawSky(const glm::mat4& projection, float intensity) {
    Vkm::OpenGL::setDepthFunc(GLDepth::EYE_TEST_EQUAL);
    Vkm::OpenGL::setDepthWrite(false);
    Vkm::OpenGL::setFaceCulling(false);
    // Shared with the skybox pass, so every uniform it reads is set here: the env cube, not the frame's sky table.
    m_skybox.bind();
    m_skybox.setUniform1i("u_hasSky", 1);
    m_skybox.setUniform1i("u_skyView", 0);
    m_skybox.setUniform1f("u_iblIntensity", intensity);
    m_skybox.setUniform1i("u_hasSun", 0);
    m_skybox.setUniform1i("u_hasFog", 0);
    // The skybox projects by its own matrix: an orthographic camera's sky takes a perspective one.
    m_skybox.setUniformMatrix4fv("u_skyProjection", projection);
    m_cube.draw();
    Vkm::OpenGL::setDepthFunc(GLDepth::EYE_TEST);
    Vkm::OpenGL::setDepthWrite(true);
}

void GLSceneCapture::captureFace(
    Vkm::OpenGL::FrameBuffer& target,
    int face,
    const glm::vec3& position,
    const AttachFace& attach
) {
    const glm::mat4 proj = glm::perspective(glm::radians(90.0f), 1.0f, CAPTURE_NEAR, Camera::MAX_FAR);
    beginFace(target, face, position, proj, attach);

    // The global sky, so directions that miss geometry carry sky radiance, not black.
    const GLIBL& ibl = *m_ibl;
    if (ibl.isReady()) {
        ibl.bindEnvCube(GLBindings::IBLTextureSlots::ENV_CUBE);
        drawSky(proj, m_skyIntensity);
    }

    // No probes, so a probe's bake does not read itself; no clusters, AO, fog or air, which are the eye's.
    LitInputs lit;
    lit.ambient.ibl          = ibl.isReady();
    lit.ambient.iblIntensity = m_skyIntensity;
    if (lit.ambient.ibl) {
        ibl.bindIrradiance(GLBindings::IBLTextureSlots::IRRADIANCE);
        ibl.bindPrefilter(GLBindings::IBLTextureSlots::PREFILTER);
    }
    ibl.bindBrdf(GLBindings::IBLTextureSlots::BRDF_LUT);
    lit.ambient.volume    = m_volume;
    lit.ambient.volumeBox = m_volumeBox;

    Vkm::OpenGL::setFaceCulling(true);
    Vkm::OpenGL::setCullFace(GL_BACK);
    m_placed->bind();
    const GLInstanceBatcher& seen = faceBatch(proj * Vkm::OpenGL::cubeFaceView(face, position));
    drawLit({m_programs, *m_mirror}, seen, lit, LitRuns{});
}

void GLSceneCapture::captureSurfels(const glm::vec3& position, const AttachFace& attach) {
    const glm::mat4 proj = glm::perspective(glm::radians(90.0f), 1.0f, CAPTURE_NEAR, Camera::MAX_FAR);

    Vkm::OpenGL::setDepthTest(true);
    Vkm::OpenGL::setDepthWrite(true);
    Vkm::OpenGL::setDepthFunc(GLDepth::EYE_TEST);
    Vkm::OpenGL::setBlending(false);
    // Off whatever the material: a back face is how a probe learns it is inside a solid.
    Vkm::OpenGL::setFaceCulling(false);
    m_placed->bind();

    for (int face = 0; face < 6; ++face) {
        attach(face);
        const glm::mat4 view = Vkm::OpenGL::cubeFaceView(face, position);
        m_camera->update(CameraData::from(view, proj, position), glm::vec2(m_faceSize));

        const GLMaterial* boundMaterial = nullptr;
        const Vkm::OpenGL::Shader* boundProgram = &m_surfels;
        m_surfels.bind();
        for (const InstanceDraw& draw : faceBatch(proj * view).draws()) {
            const GLMaterial*    material = m_mirror->getMaterial(draw.material);
            Vkm::OpenGL::Shader& program  = material && material->layered() ? m_surfelsLayered : m_surfels;
            if (&program != boundProgram) {
                program.bind();
                boundProgram  = &program;
                boundMaterial = nullptr;
            }
            if (material && material != boundMaterial) {
                material->bind(GLBindings::UBOBindingPoints::MATERIAL);
                material->bindTextures(*m_mirror);
                program.setUniform1i("u_doubleSided", material->doubleSided() ? 1 : 0);
                boundMaterial = material;
            }
            m_faceBatcher.draw(draw);
        }
    }
    Vkm::OpenGL::setFaceCulling(true);
}

const GLInstanceBatcher& GLSceneCapture::faceBatch(const glm::mat4& viewProjection) {
    const Math::Frustum seen = Math::extractFrustum(viewProjection);
    m_faceOpaque.clear();
    for (const uint32_t object : m_opaque) {
        if (Math::frustumIntersectsAABB(seen, m_drawn->bounds[object])) m_faceOpaque.push_back(object);
    }
    m_faceBatcher.buildGrouped(m_faceOpaque, {*m_drawn, *m_mirror, *m_stream, 0}, MeshOf::Base);
    return m_faceBatcher;
}

} // namespace Vkm::Engine
