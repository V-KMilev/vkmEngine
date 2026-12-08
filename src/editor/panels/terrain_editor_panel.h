#pragma once

#include <functional>
#include <vector>

#include "ecs/entity.h"
#include "resource/asset/terrain_asset.h"

namespace Vkm::Engine {

struct EditorContext;
struct EditorState;
class Scene;

/**
 * @brief The Terrain panel.
 *
 * It chooses the terrain to edit, a tool and the brush, and edits the paint layers, the plant layers and the grid.
 *
 * The edits change the terrain's asset, with one undo step for each gesture.
 */
class TerrainEditorPanel {
    public:
        TerrainEditorPanel() = default;
        ~TerrainEditorPanel() = default;

        TerrainEditorPanel(const TerrainEditorPanel& other) = delete;
        TerrainEditorPanel& operator=(const TerrainEditorPanel& other) = delete;

        TerrainEditorPanel(TerrainEditorPanel && other) = delete;
        TerrainEditorPanel& operator=(TerrainEditorPanel && other) = delete;

    public:
        /**
         * @brief Draw the content of the panel into the current window.
         *
         * @param ec The editor context. Document::terrainTarget is the terrain to edit.
         */
        void draw(EditorContext& ec);

    private:
        /**
         * @brief The changes made to the terrain this frame.
         *
         * They are applied together after the panel is drawn.
         */
        using Edits = std::vector<std::function<void(TerrainAsset&)>>;

        /**
         * @brief Draw what the panel shows when the scene has no terrain.
         *
         * @param ec The button adds a terrain to its scene, as an undo step, and selects it.
         */
        void drawEmptyState(EditorContext& ec);

        /**
         * @brief Draw the list that chooses one of the scene's terrains, with a Select button.
         *
         * @param ec The choice is written to Document::terrainTarget.
         * @param terrain The asset of the chosen terrain. Null when its entity names none.
         */
        void drawTargetRow(EditorContext& ec, const TerrainAsset* terrain);

        /**
         * @brief Draw a tile for each tool.
         *
         * A click on the current one turns it off.
         *
         * @param ec Holds the brush, whose tool is set.
         */
        void drawTools(EditorContext& ec);

        /**
         * @brief Draw the settings of the brush and a picture of its profile.
         *
         * @param ec      Holds the brush to edit.
         * @param terrain What it edits.
         */
        void drawBrush(EditorContext& ec, const TerrainAsset& terrain);

        /**
         * @brief Draw a tile for each paint layer, and the settings of the layer that is picked.
         *
         * @param ec Holds the brush, whose layer is set.
         * @param terrain The terrain that is edited.
         * @param[out] edits The changes made are added to it.
         */
        void drawLayers(EditorContext& ec, const TerrainAsset& terrain, Edits& edits);

        /**
         * @brief Draw a tile for each plant layer, a tile that adds one, and the settings of the layer that is picked.
         *
         * @param ec Holds the brush, whose plant layer is set.
         * @param terrain The terrain that is edited.
         * @param[out] edits The changes made are added to it.
         */
        void drawPlants(EditorContext& ec, const TerrainAsset& terrain, Edits& edits);

        /**
         * @brief Draw the tiles of drawPlants.
         *
         * A click on one picks that layer and the Plants tool.
         */
        void drawPlantTiles(EditorContext& ec, const TerrainAsset& terrain, Edits& edits);

        /// Draw the settings of the picked plant layer, and a button that removes it.
        void drawPickedPlant(EditorContext& ec, const TerrainAsset& terrain, Edits& edits);

        /**
         * @brief Draw the parts of @p plant, each a mesh and a material.
         *
         * @return Whether something changed.
         */
        bool drawPlantParts(EditorContext& ec, TerrainFoliage& plant);

        /**
         * @brief Draw the size of the terrain and the resolution of its grid.
         *
         * A new grid is sampled from the old one.
         *
         * @param terrain The terrain that is edited.
         * @param[out] edits The changes made are added to it.
         */
        void drawGrid(const TerrainAsset& terrain, Edits& edits);
};

} // namespace Vkm::Engine
