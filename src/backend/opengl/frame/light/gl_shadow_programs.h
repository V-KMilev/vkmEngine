#pragma once

#include "vkm_opengl/shader/shader.h"

namespace Vkm::Engine {

/**
 * @brief The programs that draw casters into a shadow map's depth: solid or cut by alpha, each stored or posed.
 *
 * Whoever binds one sets u_lightVP, and for a cut one u_ditherShift, before drawing.
 */
class GLShadowPrograms {
    public:
        GLShadowPrograms();
        ~GLShadowPrograms();

        GLShadowPrograms(const GLShadowPrograms& other) = delete;
        GLShadowPrograms& operator=(const GLShadowPrograms& other) = delete;

        GLShadowPrograms(GLShadowPrograms && other) = delete;
        GLShadowPrograms& operator=(GLShadowPrograms && other) = delete;

    public:
        /**
         * @brief The program a caster draws its depth with.
         *
         * @param cut   Whether its material cuts its shadow by its alpha (GLMaterial::cutsItsShadow).
         * @param posed Whether the frame's palette poses it.
         * @return Lives as long as this.
         */
        Vkm::OpenGL::Shader& program(bool cut, bool posed);

    private:
        Vkm::OpenGL::Shader m_programs[4];  ///< Indexed cut * 2 + posed.
};

} // namespace Vkm::Engine
