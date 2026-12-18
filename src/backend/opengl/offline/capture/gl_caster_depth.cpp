#include "offline/capture/gl_caster_depth.h"

#include "vkm_opengl/core/context.h"

#include "asset/gl_asset_mirror.h"
#include "asset/gl_material.h"
#include "convention/gl_bindings.h"
#include "convention/gl_depth.h"
#include "frame/gl_object_buffer.h"
#include "frame/light/gl_shadow_programs.h"
#include "offline/gl_bake_frame.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

GLCasterDepth::GLCasterDepth(GLShadowPrograms& programs) : m_programs(programs) {}

GLCasterDepth::~GLCasterDepth() = default;

void GLCasterDepth::draw(
    const GLBakeFrame& frame,
    const std::vector<uint32_t>& casters,
    const glm::mat4& lightVP,
    uint32_t side,
    MeshOf meshes
) {
    Vkm::OpenGL::setViewport(0, 0, static_cast<int32_t>(side), static_cast<int32_t>(side));
    Vkm::OpenGL::setDepthTest(true);
    Vkm::OpenGL::setDepthWrite(true);
    Vkm::OpenGL::setDepthFunc(GLDepth::SHADOW_TEST);
    Vkm::OpenGL::setBlending(false);
    Vkm::OpenGL::setFaceCulling(false);
    if (casters.empty()) return;

    // In their stored pose: a bake draws with no palette.
    const bool posed = false;
    const bool cut   = true;

    Vkm::OpenGL::Shader& solid  = m_programs.program(!cut, posed);
    Vkm::OpenGL::Shader& masked = m_programs.program(cut, posed);
    frame.objects.bind();
    masked.bind();
    masked.setUniformMatrix4fv("u_lightVP", lightVP);
    masked.setUniform2f("u_ditherShift", 0.0f, 0.0f);
    solid.bind();
    solid.setUniformMatrix4fv("u_lightVP", lightVP);
    const Vkm::OpenGL::Shader* bound = &solid;
    const GLAssetMirror& mirror = frame.mirror;
    const BatchSource source{*frame.view.objects, mirror, frame.stream, 0};
    const std::vector<InstanceDraw>& draws = m_batcher.buildGrouped(casters, source, meshes);
    for (const InstanceDraw& draw : draws) {
        const GLMaterial* material = mirror.getMaterial(draw.material);
        const bool cuts = material && material->cutsItsShadow();
        Vkm::OpenGL::Shader& program = cuts ? masked : solid;
        if (&program != bound) {
            program.bind();
            bound = &program;
        }
        if (cuts) {
            material->bind(GLBindings::UBOBindingPoints::MATERIAL);
            material->bindTextures(mirror);
        }
        m_batcher.draw(draw);
    }
}

} // namespace Vkm::Engine
