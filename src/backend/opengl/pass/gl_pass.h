#pragma once

#include <cstdint>

namespace Vkm::OpenGL {
    class Shader;
    class ShaderBase;
}

namespace Vkm::Engine {

struct GLFrameContext;

/**
 * @brief One step of the OpenGL backend's frame, in a fixed list. A pass reads what it needs from GLFrameContext.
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

/**
 * @brief Give @p shader, which includes shaders/opengl/include/fog.glsl, this frame's froxel fog and the sky's air in front of the view.
 *
 * @param ctx    For the volumes.
 * @param shader The program that draws.
 * @param air    False for the sky, which holds its own: the froxel fog alone.
 */
void bindFog(GLFrameContext& ctx, Vkm::OpenGL::Shader& shader, bool air = true);

/**
 * @brief Give @p shader this frame's GTAO, or tell it there is none (u_hasAO).
 *
 * @param ctx     For the AO target.
 * @param shader  The program that draws.
 * @param sampled False tells the shader there is none even so: a draw GTAO did not see.
 */
void bindAO(GLFrameContext& ctx, Vkm::OpenGL::Shader& shader, bool sampled = true);

/**
 * @brief Give @p shader, which includes shaders/opengl/include/ambient.glsl, the sky's irradiance cube, the reflection probes and the baked irradiance volume.
 *
 * @param ctx    For the baked environment, the probes and the volume.
 * @param shader The program that draws or dispatches.
 * @param probes False leaves the probes out.
 */
void bindAmbient(GLFrameContext& ctx, Vkm::OpenGL::ShaderBase& shader, bool probes = true);

/**
 * @brief Let draws write the roughness beside the reflection weight, or not.
 *
 * @param writable False to protect the roughness, true to put it back.
 */
void setReflectRoughnessWritable(bool writable);

} // namespace Vkm::Engine
