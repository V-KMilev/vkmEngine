#pragma once

#include "ui/file_picker.h"

namespace Vkm::Engine {

struct EditorState;

/**
 * @brief The "Import Model" picker.
 *
 * Drawn in the root window, so that it stays open when the Create menu closes.
 */
class ModelImportDialog {
    public:
        ModelImportDialog() = default;
        ~ModelImportDialog() = default;

        ModelImportDialog(const ModelImportDialog& other) = delete;
        ModelImportDialog& operator=(const ModelImportDialog& other) = delete;

        ModelImportDialog(ModelImportDialog && other) = delete;
        ModelImportDialog& operator=(ModelImportDialog && other) = delete;

    public:
        /**
         * @brief Open the picker when Request::ImportModel was posted, draw it while it is open, and import the files picked.
         *
         * @param state Holds the request. Its cook does the import.
         */
        void draw(EditorState& state);

    private:
        FilePicker m_picker;
};

} // namespace Vkm::Engine
