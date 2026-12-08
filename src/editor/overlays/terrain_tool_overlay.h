#pragma once

#include <vector>

#include "ecs/entity.h"
#include "resource/asset/terrain_asset.h"
#include "system/terrain/terrain_brush.h"

namespace Vkm::Engine {

struct EditorContext;
class ViewportNotices;

/// The viewport's terrain brush: its circle on the ground, its notice, and the strokes, each of which is one undo step.
class TerrainToolOverlay {
    public:
        TerrainToolOverlay() = default;
        ~TerrainToolOverlay() = default;

        TerrainToolOverlay(const TerrainToolOverlay& other) = delete;
        TerrainToolOverlay& operator=(const TerrainToolOverlay& other) = delete;

        TerrainToolOverlay(TerrainToolOverlay && other) = delete;
        TerrainToolOverlay& operator=(TerrainToolOverlay && other) = delete;

    public:
        /**
         * @brief Draw the brush, and apply it while the left button is held. Ctrl+click with Flatten takes a height.
         *
         * @param ec Gives the brush, the pointer and the history.
         * @return True when the brush took this frame's click.
         */
        bool update(EditorContext& ec);

        /**
         * @brief Whether a stroke has begun and its undo step is not pushed yet.
         *
         * @return True from the press until the stroke ends.
         */
        bool stroking() const { return static_cast<bool>(m_terrain); }

        /**
         * @brief While a brush is in use, show a notice with its tool, its size and its keys.
         *
         * @param notices This frame's notices. Show the brush's first, so that it stays at the top.
         * @param ec      Gives the brush and the keys.
         */
        void showNotice(ViewportNotices& notices, const EditorContext& ec) const;

    private:
        /// Push the stroke's undo step, if the stroke changed anything, and end the stroke.
        void finish(EditorContext& ec);

    private:
        TerrainHandle           m_terrain;         ///< Of the current stroke. Null between strokes.
        TerrainAsset            m_before;          ///< The terrain when the stroke began.
        std::vector<GridRegion> m_touched;         ///< The regions that the stroke has changed. They are kept apart, so that the undo step holds only the ground along the stroke.
        float                   m_flatten = 0.0f;  ///< The height that Flatten levels to, in the terrain's own space.
        const char*             m_label   = "";
};

} // namespace Vkm::Engine
