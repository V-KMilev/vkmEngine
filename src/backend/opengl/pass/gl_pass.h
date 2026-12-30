#pragma once

#include <cstdint>

#include "frame/draw/gl_lit_draw.h"

namespace Vkm::OpenGL {
    class Shader;
}

namespace Vkm::Engine {

struct GLFrameContext;

/**
 * @brief One step of the OpenGL backend's frame, in a fixed list.
 *
 * A pass reads what it needs from GLFrameContext.
 */
class GLPass {
    public:
        GLPass() = default;
        virtual ~GLPass() = default;

        GLPass(const GLPass& other) = delete;
        GLPass& operator=(const GLPass& other) = delete;

        GLPass(GLPass && other) = delete;
        GLPass& operator=(GLPass && other) = delete;

    public:
        virtual void execute(GLFrameContext& ctx) = 0;
};

/**
 * @brief Bind the default framebuffer with the view's window-space viewport rect.
 *
 * @param ctx Whose view supplies the rect.
 */
void bindBackbufferViewport(GLFrameContext& ctx);

/// Bind this frame's froxel fog and the sky's air in front of the view, for the programs that are then told of them.
FogInputs bindFog(GLFrameContext& ctx);

/**
 * @brief Give @p shader this frame's GTAO, or tell it there is none (u_hasAO).
 *
 * @param ctx    For the AO target.
 * @param shader The program that draws.
 */
void bindAO(GLFrameContext& ctx, Vkm::OpenGL::Shader& shader);

/// Bind the sky's irradiance cube, for the programs that are then told of it and of the baked volume; the probes are bound already.
AmbientInputs bindAmbient(GLFrameContext& ctx);

/// Keep the draws that follow from writing the roughness beside the reflection weight, until the next pass's state.
void protectReflectRoughness();

} // namespace Vkm::Engine
