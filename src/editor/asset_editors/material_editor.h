#pragma once

#include "asset_editors/asset_editor.h"
#include "asset_editors/preview_viewport.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/texture_asset.h"
#include "ui/file_picker.h"

namespace Vkm::Engine {

template <typename T>
class Rows;

/**
 * @brief The editor of a material.
 *
 * Every edit shows at once wherever the material is drawn.
 */
class MaterialEditor : public AssetEditor {
    public:
        /**
         * @brief An editor of a material.
         *
         * @param key The material handle's key.
         */
        explicit MaterialEditor(StorageIndex key);
        ~MaterialEditor() override = default;

        MaterialEditor(const MaterialEditor& other) = delete;
        MaterialEditor& operator=(const MaterialEditor& other) = delete;

        MaterialEditor(MaterialEditor && other) = delete;
        MaterialEditor& operator=(MaterialEditor && other) = delete;

    public:
        const Resource* asset(const ResourceManager& resources) const override;
        void            draw(EditorContext& ec) override;

    private:
        /// The material that is edited.
        MaterialHandle material() const { return MaterialHandle{key()}; }

        /**
         * @brief Draw the live preview and the buttons of the preview shapes.
         *
         * @param ec The frame.
         */
        void drawPreview(EditorContext& ec);

        /**
         * @brief Draw all sections of the material's rows.
         *
         * @param ec  The frame.
         * @param mat The material that the controls write to.
         * @return Whether a field changed this frame.
         */
        bool drawParameters(EditorContext& ec, MaterialAsset& mat);

        /// Draw the Surface section.
        void drawSurface(Rows<MaterialAsset>& rows);

        /**
         * @brief Draw the Base section.
         *
         * A value that a map multiplies has the map's slot at the left.
         */
        void drawBase(EditorContext& ec, Rows<MaterialAsset>& rows);

        /**
         * @brief Draw the Packed Maps section.
         *
         * @return Whether a map changed.
         */
        bool drawPackedMaps(EditorContext& ec, MaterialAsset& mat);

        /// Draw the UV section.
        void drawUV(Rows<MaterialAsset>& rows);

        /**
         * @brief Draw a section for each row of FEATURES.
         *
         * @return Whether a map changed or a feature was reset.
         */
        bool drawLobes(EditorContext& ec, Rows<MaterialAsset>& rows);

        /**
         * @brief Draw the slot of @p member, with the rest of the row left for the next item.
         *
         * @return Whether the map changed.
         */
        bool mapAtLeft(EditorContext& ec, MaterialAsset& mat, MaterialMapMember member);

        /**
         * @brief Draw a row that has only a map.
         *
         * @return Whether the map changed.
         */
        bool mapRow(EditorContext& ec, MaterialAsset& mat, MaterialMapMember member);

        /**
         * @brief Draw the slot of one map, which takes a click, a right click and a dropped texture.
         *
         * @param ec     The frame.
         * @param mat    The material that the slot belongs to.
         * @param member The slot.
         * @return Whether the slot changed this frame.
         */
        bool textureSlot(EditorContext& ec, MaterialAsset& mat, MaterialMapMember member);

        /**
         * @brief Open the texture picker for one slot.
         *
         * @param member The slot that the picked texture is bound to.
         * @param usage  How the slot reads a texture, for the picker's hint.
         */
        void openTexturePicker(MaterialMapMember member, TextureUsage usage);

        /**
         * @brief Draw the texture picker while it is open, and bind the picked texture as an undo step.
         *
         * @param ec The frame.
         */
        void serviceTexturePicker(EditorContext& ec);

    private:
        PreviewViewport m_viewport;
        int             m_shape = 0;  ///< Index into SHAPES.

        FilePicker        m_texturePicker;
        MaterialMapMember m_pendingSlot = nullptr;  ///< The slot that the texture picker is open for, or null.
};

} // namespace Vkm::Engine
