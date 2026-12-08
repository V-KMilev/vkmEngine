#pragma once

#include <filesystem>
#include <string>

#include "ui/file_picker.h"

namespace Vkm::Engine {

struct EditorState;

/**
 * @brief The "New Project" dialog.
 *
 * It asks for a name and for the folder that the project's own folder goes into.
 */
class NewProjectDialog {
    public:
        NewProjectDialog() = default;
        ~NewProjectDialog() = default;

        NewProjectDialog(const NewProjectDialog& other) = delete;
        NewProjectDialog& operator=(const NewProjectDialog& other) = delete;

        NewProjectDialog(NewProjectDialog && other) = delete;
        NewProjectDialog& operator=(NewProjectDialog && other) = delete;

    public:
        /**
         * @brief Open the dialog when a NewProject request was posted, draw it while it is open, and ask for the project to be made.
         *
         * @param state Holds the request, and takes the one that runs `vkm new` (VkmRun).
         */
        void draw(EditorState& state);

    private:
        std::filesystem::path m_source;  ///< The project to copy. Empty to use the template of `vkm new`.
        bool                  m_open              = false;
        char                  m_nameBuffer[128]   = {};
        char                  m_parentBuffer[512] = {};
        FilePicker            m_browser;
};

} // namespace Vkm::Engine
