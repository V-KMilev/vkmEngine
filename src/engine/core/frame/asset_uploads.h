#pragma once

#include <cstdint>

#include "resource/handle.h"

namespace Vkm::Engine {

struct MeshAsset;
struct TextureAsset;

/**
 * @brief Whether the renderer holds its own copy of an asset, uploaded at a version.
 *
 * RenderBackend answers it. It is declared here, below the systems, so a system asks it without seeing the renderer (docs/core/architecture.md, "The layer order").
 */
class AssetUploads {
    public:
        AssetUploads() = default;
        virtual ~AssetUploads() = default;

        AssetUploads(const AssetUploads& other) = delete;
        AssetUploads& operator=(const AssetUploads& other) = delete;

        AssetUploads(AssetUploads && other) = delete;
        AssetUploads& operator=(AssetUploads && other) = delete;

    public:
        /**
         * @brief Whether the renderer has its own copy of a texture's pixels, at this version.
         *
         * @param texture The texture asked about.
         * @param version Its asset's current Resource::version.
         * @return True only when the renderer's copy is of that version.
         */
        virtual bool isUploaded(const Handle<TextureAsset>& texture, uint64_t version) const = 0;

        /**
         * @brief Whether the renderer has its own copy of every piece of a mesh, at this version.
         *
         * @param mesh    The mesh asked about.
         * @param version Its asset's current Resource::version.
         * @return True only when the renderer's copy is of that version, not an older one it still draws.
         */
        virtual bool isUploaded(const Handle<MeshAsset>& mesh, uint64_t version) const = 0;
};

} // namespace Vkm::Engine
