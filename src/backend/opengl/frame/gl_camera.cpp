#include "frame/gl_camera.h"

#include "vkm_opengl/buffer/block.h"
#include "vkm_opengl/buffer/buffer.h"

#include "convention/gl_bindings.h"
#include "convention/gl_depth.h"
#include "core/frame/camera_data.h"

namespace Vkm::Engine {

GLCamera::GLCamera()  = default;
GLCamera::~GLCamera() = default;

void GLCamera::update(const CameraData& camera, const glm::vec2& viewport) {
    // Inverted in double: the reversed z row is small beside the others.
    CameraUBO data;
    data.view                    = camera.view;
    data.projection              = GLDepth::eyeProjection(camera.projection);
    data.viewProjection          = GLDepth::eyeProjection(camera.viewProjection);
    data.invView                 = camera.invView;
    data.invProjection           = glm::mat4(glm::inverse(glm::dmat4(data.projection)));
    data.invViewProjection       = glm::mat4(glm::inverse(glm::dmat4(data.viewProjection)));
    data.cameraPosition          = glm::vec4(camera.position, 1.0f);
    data.viewport                = viewport;
    data.zNear                   = camera.zNear;
    data.zFar                    = camera.zFar;
    data.viewmodelViewProjection = GLDepth::eyeProjection(camera.viewmodelViewProjection);
    data.viewmodelProjection     = data.viewmodelViewProjection * camera.invView;

    m_block.send(data);
    bind();
}

void GLCamera::bind() const {
    m_block.bind(GL_UNIFORM_BUFFER, GLBindings::UBOBindingPoints::CAMERA);
}

} // namespace Vkm::Engine
