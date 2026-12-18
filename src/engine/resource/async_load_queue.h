#pragma once

#include <cstdint>
#include <mutex>
#include <vector>

#include "resource/asset/mesh_asset.h"
#include "resource/asset/texture_asset.h"

namespace Vkm::Engine {

/**
 * @brief A mesh or texture that a worker has decoded, on its way to the asset it was requested for.
 *
 * @tparam Asset MeshAsset or TextureAsset.
 */
template<typename Asset>
struct LoadCompletion {
    Handle<Asset> handle;
    uint64_t      assetUid = 0;  ///< Of the asset it was requested for (Resource::uid). The handle may name another asset by the time the decode is done.
    Asset         decoded;       ///< Empty when the decode failed.
};

using MeshLoadCompletion    = LoadCompletion<MeshAsset>;
using TextureLoadCompletion = LoadCompletion<TextureAsset>;

/// Whether a decode gave anything to draw.
inline bool hasContent(const MeshAsset& mesh) { return !mesh.vertices.empty(); }

/// hasContent() for a texture.
inline bool hasContent(const TextureAsset& texture) { return !texture.pixelData.empty(); }

/**
 * @brief A thread-safe queue of decoded assets that wait for the main thread to take them. There is one for the whole process.
 */
class AsyncLoadQueue {
    public:
        ~AsyncLoadQueue() = default;

        AsyncLoadQueue(const AsyncLoadQueue& other) = delete;
        AsyncLoadQueue& operator=(const AsyncLoadQueue& other) = delete;

        AsyncLoadQueue(AsyncLoadQueue && other) = delete;
        AsyncLoadQueue& operator=(AsyncLoadQueue && other) = delete;

    public:
        static AsyncLoadQueue& get();

        void pushTexture(TextureLoadCompletion completion);
        void pushMesh(MeshLoadCompletion completion);

        /**
         * @brief Take every waiting texture out. Only the main thread calls it.
         *
         * @return What was pushed since the last call, oldest first.
         */
        std::vector<TextureLoadCompletion> drainTextures();
        std::vector<MeshLoadCompletion>    drainMeshes();

    private:
        AsyncLoadQueue() = default;

    private:
        std::mutex                         m_mutex;
        std::vector<TextureLoadCompletion> m_textures;
        std::vector<MeshLoadCompletion>    m_meshes;
};

} // namespace Vkm::Engine
