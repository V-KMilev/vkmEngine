#pragma once

#include "asset_editors/asset_editor.h"
#include "asset_editors/preview_viewport.h"
#include "resource/asset/material_asset.h"

namespace Vkm::Engine {

/**
 * @brief The editor of a mesh, drawn in its model's material or in one that the user picks.
 */
class MeshEditor : public AssetEditor {
    public:
        /**
         * @brief An editor of a mesh.
         *
         * @param key The mesh handle's key.
         */
        explicit MeshEditor(StorageIndex key);
        ~MeshEditor() override = default;

        MeshEditor(const MeshEditor& other) = delete;
        MeshEditor& operator=(const MeshEditor& other) = delete;

        MeshEditor(MeshEditor && other) = delete;
        MeshEditor& operator=(MeshEditor && other) = delete;

    public:
        const Resource* asset(const ResourceManager& resources) const override;
        void            draw(EditorContext& ec) override;

    private:
        /// Draw the mesh's facts, the material picker and the Place in Scene button.
        void drawDetails(EditorContext& ec);

    private:
        PreviewViewport         m_viewport;
        AssetRef<MaterialAsset> m_look;            ///< The material of the preview. An empty one stands for a plain clay.
        bool                    m_opened = false;  ///< Whether m_look was set to the mesh's own material.
};

} // namespace Vkm::Engine
