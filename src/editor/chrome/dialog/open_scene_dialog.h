#pragma once

#include "ui/file_picker.h"

namespace Vkm::Engine {

struct EditorState;

/**
 * @brief The "Open Scene" picker, which lists every scene under the project's scenes/ folder.
 */
class OpenSceneDialog {
    public:
        OpenSceneDialog() = default;
        ~OpenSceneDialog() = default;

        OpenSceneDialog(const OpenSceneDialog& other) = delete;
        OpenSceneDialog& operator=(const OpenSceneDialog& other) = delete;

        OpenSceneDialog(OpenSceneDialog && other) = delete;
        OpenSceneDialog& operator=(OpenSceneDialog && other) = delete;

    public:
        /**
         * @brief Open the picker when Request::OpenScene was posted, draw it while it is open, and ask WorldChanges to open the picked scene.
         *
         * @param state Holds the request, and takes the one that opens the scene.
         */
        void draw(EditorState& state);

    private:
        FilePicker m_picker;
};

} // namespace Vkm::Engine
