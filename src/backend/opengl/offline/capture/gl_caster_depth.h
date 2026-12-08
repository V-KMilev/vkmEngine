#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "frame/draw/gl_instance_batcher.h"

namespace Vkm::Engine {

class GLShadowPrograms;
struct GLBakeFrame;

/**
 * @brief An offline shadow map's casters, drawn into its depth in their bind pose.
 *
 * Drawn with the shadow pass's programs (GLShadowPrograms): the masked one for a material that cuts its shadow, the solid one for the rest. The frame's posed and culled shadows are GLShadowPass's. The backend lends its one to the offline maps, which never draw at once; draw() sets every uniform they read.
 */
class GLCasterDepth {
    public:
        /**
         * @brief Draws the casters with @p programs.
         *
         * @param programs The backend's depth programs, outliving this.
         */
        explicit GLCasterDepth(GLShadowPrograms& programs);
        ~GLCasterDepth();

        GLCasterDepth(const GLCasterDepth& other) = delete;
        GLCasterDepth& operator=(const GLCasterDepth& other) = delete;

        GLCasterDepth(GLCasterDepth && other) = delete;
        GLCasterDepth& operator=(GLCasterDepth && other) = delete;

    public:
        /**
         * @brief Draws @p casters into the bound target's @p side square of depth, over what is there.
         *
         * A map is cleared first (GLDepth::SHADOW_CLEAR), and may be drawn in parts.
         *
         * @param frame   The frame's objects as the GPU has them, their meshes and materials, and the memory their instance list goes up through.
         * @param casters The frame's objects, by index.
         * @param lightVP The map's view-projection, through GLDepth::shadowProjection.
         * @param side    Texels across the target.
         * @param meshes  Which of each caster's meshes is drawn (GLInstanceBatcher::buildGrouped).
         */
        void draw(
            const GLBakeFrame& frame,
            const std::vector<uint32_t>& casters,
            const glm::mat4& lightVP,
            uint32_t side,
            MeshOf meshes
        );

    private:
        GLShadowPrograms& m_programs;  ///< The depth programs, the backend's.
        GLInstanceBatcher m_batcher;   ///< The casters, grouped.
};

} // namespace Vkm::Engine
