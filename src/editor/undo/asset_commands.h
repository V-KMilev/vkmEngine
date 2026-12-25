#pragma once

#include <string>
#include <utility>
#include <vector>

#include "resource/asset/material_asset.h"
#include "resource/asset/terrain_asset.h"

#include "undo/command.h"

namespace Vkm::Engine {

class CommandStack;
class ResourceManager;

/**
 * @brief An edit of a material's parameters.
 *
 * It holds the parameters from before the edit, and takes those from after it when it is undone. The asset keeps its name and its uid.
 */
class MaterialEditCommand : public Command {
    public:
        /**
         * @brief Record an edit of a material that is made already, or right after.
         *
         * @param resources Holds the asset.
         * @param handle    The material.
         * @param before    Its parameters before.
         * @param label     The step keeps the pointer.
         */
        MaterialEditCommand(
            ResourceManager& resources,
            MaterialHandle handle,
            MaterialAsset before,
            const char* label
        )
            : m_resources(&resources)
            , m_handle(handle)
            , m_before(std::move(before))
            , m_label(label)
        {}
        ~MaterialEditCommand() override = default;

        MaterialEditCommand(const MaterialEditCommand& other) = delete;
        MaterialEditCommand& operator=(const MaterialEditCommand& other) = delete;

        MaterialEditCommand(MaterialEditCommand && other) = delete;
        MaterialEditCommand& operator=(MaterialEditCommand && other) = delete;

    public:
        void redo(Scene&, EditorState&) override;
        void undo(Scene&, EditorState&) override;
        const char* label() const override { return m_label; }
        size_t bytes() const override { return sizeof(*this); }
        bool changesAsset(AssetType type, StorageIndex key) const override {
            return type == AssetType::Material && key == m_handle.key;
        }
        bool tryMerge(Command& incoming) override;

    private:
        /**
         * @brief Put @p value into the live asset and commit the change.
         *
         * @param state Gets a toast when the asset is gone.
         * @param value The parameters.
         */
        void step(EditorState& state, const MaterialAsset& value);

    private:
        ResourceManager* m_resources;
        MaterialHandle   m_handle;
        MaterialAsset    m_before;
        MaterialAsset    m_after;  ///< Taken when the step is undone.
        const char*      m_label;
};

/**
 * @brief An edit of a terrain's settings, made with apply().
 *
 * It holds the terrain from before the edit, and takes the one from after it when it is undone.
 */
class TerrainEditCommand : public Command {
    public:
        /**
         * @brief Record an edit of a terrain that is made already, or right after.
         *
         * @param resources Holds the asset.
         * @param handle    The terrain.
         * @param before    The whole terrain before.
         * @param label     The step keeps the pointer.
         */
        TerrainEditCommand(
            ResourceManager& resources,
            TerrainHandle handle,
            TerrainAsset before,
            const char* label
        )
            : m_resources(&resources)
            , m_handle(handle)
            , m_before(std::move(before))
            , m_label(label)
        {}
        ~TerrainEditCommand() override = default;

        TerrainEditCommand(const TerrainEditCommand& other) = delete;
        TerrainEditCommand& operator=(const TerrainEditCommand& other) = delete;

        TerrainEditCommand(TerrainEditCommand && other) = delete;
        TerrainEditCommand& operator=(TerrainEditCommand && other) = delete;

    public:
        void redo(Scene&, EditorState&) override;
        void undo(Scene&, EditorState&) override;
        const char* label() const override { return m_label; }
        size_t bytes() const override;
        bool changesAsset(AssetType type, StorageIndex key) const override {
            return type == AssetType::Terrain && key == m_handle.key;
        }
        bool tryMerge(Command& incoming) override;

        /**
         * @brief Change a terrain, as a step of @p history.
         *
         * In a drag, only the first frame copies the terrain.
         *
         * @param resources Holds the asset.
         * @param history   Takes the step.
         * @param handle    The terrain, which must exist.
         * @param edit      Changes the live asset.
         * @param label     The step keeps the pointer.
         */
        static void apply(
            ResourceManager& resources,
            CommandStack& history,
            TerrainHandle handle,
            const std::function<void(TerrainAsset&)>& edit,
            const char* label
        );

    private:
        /// Whether an edit of @p handle under @p label belongs to this step.
        bool continues(TerrainHandle handle, const char* label) const;

        /**
         * @brief Put @p value into the live asset and commit the change.
         *
         * A toast says when the asset is gone.
         */
        void step(EditorState& state, const TerrainAsset& value);

    private:
        ResourceManager* m_resources;
        TerrainHandle    m_handle;
        TerrainAsset     m_before;
        TerrainAsset     m_after;  ///< Taken when the step is undone.
        const char*      m_label;
};

/**
 * @brief A brush stroke on a terrain.
 *
 * It holds only the regions of the grid that the stroke touched.
 */
class TerrainStrokeCommand : public Command {
    public:
        /// The heights, the layer weights and the plant densities of one region of the grid, row by row.
        struct Patch {
            std::vector<float>                heights;
            std::vector<uint8_t>              weights;  ///< Four for each vertex.
            std::vector<std::vector<uint8_t>> density;  ///< One array for each plant layer, all zeros for one without a density map.

            /**
             * @brief Copy what @p terrain holds in @p region.
             *
             * @param terrain A terrain whose arrays match its grid.
             * @param region  Inside the terrain's grid.
             * @return The copy.
             */
            static Patch cut(const TerrainAsset& terrain, const GridRegion& region);
        };

        /// One region of the grid, before and after a stroke.
        struct Stroke {
            GridRegion region;
            Patch      before;
            Patch      after;
        };

    public:
        /**
         * @brief Record a stroke that was already made.
         *
         * @param resources Holds the asset.
         * @param handle    The terrain.
         * @param strokes   One for each region.
         * @param label     The step keeps the pointer.
         */
        TerrainStrokeCommand(
            ResourceManager& resources,
            TerrainHandle handle,
            std::vector<Stroke> strokes,
            const char* label
        )
            : m_resources(&resources)
            , m_handle(handle)
            , m_strokes(std::move(strokes))
            , m_label(label)
        {}
        ~TerrainStrokeCommand() override = default;

        TerrainStrokeCommand(const TerrainStrokeCommand& other) = delete;
        TerrainStrokeCommand& operator=(const TerrainStrokeCommand& other) = delete;

        TerrainStrokeCommand(TerrainStrokeCommand && other) = delete;
        TerrainStrokeCommand& operator=(TerrainStrokeCommand && other) = delete;

    public:
        void redo(Scene&, EditorState&) override;
        void undo(Scene&, EditorState&) override;
        const char* label() const override { return m_label; }
        size_t bytes() const override;
        bool changesAsset(AssetType type, StorageIndex key) const override {
            return type == AssetType::Terrain && key == m_handle.key;
        }

    private:
        /**
         * @brief Write the @p patch of each region into the live asset, as one change.
         *
         * A toast says when the terrain is gone or its grid has changed.
         */
        void step(EditorState& state, Patch Stroke::*patch);

    private:
        ResourceManager*    m_resources;
        TerrainHandle       m_handle;
        std::vector<Stroke> m_strokes;
        const char*         m_label;
};

/// Renames a material or a terrain that has no file yet (EditorActions::renameAsset).
template <typename HandleType>
class RenameAssetCommand : public Command {
    public:
        RenameAssetCommand(
            ResourceManager& resources,
            HandleType handle,
            std::string before,
            std::string after,
            const char* label
        )
            : m_resources(&resources)
            , m_handle(handle)
            , m_before(std::move(before))
            , m_after(std::move(after))
            , m_label(label)
        {}
        ~RenameAssetCommand() override = default;

        RenameAssetCommand(const RenameAssetCommand& other) = delete;
        RenameAssetCommand& operator=(const RenameAssetCommand& other) = delete;

        RenameAssetCommand(RenameAssetCommand && other) = delete;
        RenameAssetCommand& operator=(RenameAssetCommand && other) = delete;

    public:
        void redo(Scene&, EditorState&) override;
        void undo(Scene&, EditorState&) override;
        const char* label() const override { return m_label; }
        size_t bytes() const override { return sizeof(*this); }

    private:
        ResourceManager* m_resources;
        HandleType       m_handle;
        std::string      m_before;
        std::string      m_after;
        const char*      m_label;
};

extern template class RenameAssetCommand<MaterialHandle>;
extern template class RenameAssetCommand<TerrainHandle>;

} // namespace Vkm::Engine
