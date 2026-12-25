#pragma once

#include <string>
#include <unordered_map>

#include "preview/asset_pictures.h"
#include "system/render/editor_render_hooks.h"
#include "ui/file_picker.h"

namespace Vkm::Engine {

struct EditorContext;

/**
 * @brief The "Place Prefab" picker.
 *
 * Drawn in the root window, so that it stays open when the Create menu closes.
 */
class PlacePrefabDialog {
    public:
        PlacePrefabDialog() = default;
        ~PlacePrefabDialog() = default;

        PlacePrefabDialog(const PlacePrefabDialog& other) = delete;
        PlacePrefabDialog& operator=(const PlacePrefabDialog& other) = delete;

        PlacePrefabDialog(PlacePrefabDialog && other) = delete;
        PlacePrefabDialog& operator=(PlacePrefabDialog && other) = delete;

    public:
        /**
         * @brief Open the picker when Request::PlacePrefab was posted, draw it while it is open, and place the prefab picked.
         *
         * When the project has none, a toast says how to make one.
         *
         * @param ec The frame's context. The placement is one undo step, and the instance becomes the selection.
         */
        void draw(EditorContext& ec);

    private:
        /**
         * @brief The picture of a prefab, for its tile in the picker.
         *
         * @param ec   Holds the previews and the assets that the picture is drawn with.
         * @param path The prefab's file, relative to the project's root.
         * @return The picture, or 0 while there is none yet.
         */
        GpuTextureId picture(EditorContext& ec, const std::string& path);

    private:
        FilePicker m_picker;

        std::unordered_map<std::string, PrefabFigure> m_figures;  ///< For each prefab file, its meshes where the prefab places them. Cleared each time the picker opens.
};

} // namespace Vkm::Engine
