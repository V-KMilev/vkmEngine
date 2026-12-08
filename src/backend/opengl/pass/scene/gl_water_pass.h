#pragma once

#include "pass/gl_pass.h"

namespace Vkm::Engine {

/**
 * @brief The frame's water work (GLWater::prepare), first in the pass list, so the swell, the ripples and the shore are made before anything draws water.
 */
class GLWaterPass : public GLPass {
    public:
        GLWaterPass()           = default;
        ~GLWaterPass() override = default;

        GLWaterPass(const GLWaterPass& other) = delete;
        GLWaterPass& operator=(const GLWaterPass& other) = delete;

        GLWaterPass(GLWaterPass && other) = delete;
        GLWaterPass& operator=(GLWaterPass && other) = delete;

    public:
        void execute(GLFrameContext& ctx) override;
};

} // namespace Vkm::Engine
