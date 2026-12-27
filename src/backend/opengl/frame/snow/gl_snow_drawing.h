#pragma once

namespace Vkm::OpenGL {
    class StreamRing;
}

namespace Vkm::Engine {

class GLAssetMirror;
class GLObjectBuffer;
class GLSkinPalette;
class GLSpentTextures;

/// The backend's parts that the snow is worked out through, lent for the call.
struct SnowDrawing {
    const GLAssetMirror&     mirror;
    Vkm::OpenGL::StreamRing& stream;       ///< GLFrameContext::stream.
    const GLObjectBuffer&    objects;
    const GLSkinPalette&     skinPalette;
    GLSpentTextures&         spent;        ///< GLFrameContext::spent.
};

} // namespace Vkm::Engine
