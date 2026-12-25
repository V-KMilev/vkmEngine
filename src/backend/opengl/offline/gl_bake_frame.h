#pragma once

#include <cstdint>

namespace Vkm::OpenGL {
    class StreamRing;
}

namespace Vkm::Engine {

class GLAssetMirror;
class GLFixedWorld;
class GLObjectBuffer;
class GLSpentTextures;
struct RenderView;

/**
 * @brief The frame a bake takes its pieces in, after the frame's own draw (GLBackend::render): what it draws through and with, the fixed world, and whether the loading screen hides it.
 *
 * Built once a frame and lent to every bake and capture, which keep none of it past the frame.
 */
struct GLBakeFrame {
    const RenderView&        view;     ///< The frame: its objects, lights, probes and volume.
    const GLAssetMirror&     mirror;   ///< The meshes and materials the bakes draw.
    const GLObjectBuffer&    objects;  ///< The view's objects as the GPU has them.
    Vkm::OpenGL::StreamRing& stream;   ///< The frame's streaming memory, for the bakes' instance and light lists.
    const GLFixedWorld&      fixed;    ///< The fixed world as the frame has it.
    GLSpentTextures&         spent;    ///< Where a bake puts the textures it lets go of.
    bool                     covered;  ///< The loading screen hides the world. A bake then does only what it owes that world (ArrivalDue).
};

/// What a bake owes a world that came up behind the loading screen (ArrivalStages::Stage::Captures).
enum class ArrivalDue : uint8_t {
    None,   ///< Nothing: no world came, or its due is done.
    Asked,  ///< Whatever it lacks as the world stands; the next update() finds out what.
    Taken,  ///< What update() found then, not done yet.
};

} // namespace Vkm::Engine
