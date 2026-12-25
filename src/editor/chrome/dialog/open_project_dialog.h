#pragma once

#include "ui/file_picker.h"

namespace Vkm::Engine {

struct EditorState;

/**
 * @brief The "Open Project" dialog.
 *
 * It asks for a project's folder, typed or browsed to.
 */
class OpenProjectDialog {
    public:
        OpenProjectDialog() = default;
        ~OpenProjectDialog() = default;

        OpenProjectDialog(const OpenProjectDialog& other) = delete;
        OpenProjectDialog& operator=(const OpenProjectDialog& other) = delete;

        OpenProjectDialog(OpenProjectDialog && other) = delete;
        OpenProjectDialog& operator=(OpenProjectDialog && other) = delete;

    public:
        /**
         * @brief Open the dialog when Request::OpenProject was posted, draw it while it is open, and ask for the chosen project to be opened.
         *
         * @param state Holds the request, and takes the one that opens the project.
         */
        void draw(EditorState& state);

    private:
        bool       m_open            = false;
        char       m_pathBuffer[512] = {};
        FilePicker m_browser;
};

} // namespace Vkm::Engine
