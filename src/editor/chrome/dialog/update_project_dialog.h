#pragma once

#include "requests.h"

namespace Vkm::Engine {

struct EditorState;

/**
 * @brief The dialog that asks whether to update a project made for another engine release (`vkm update`), and opens it once that is done.
 */
class UpdateProjectDialog {
    public:
        UpdateProjectDialog() = default;
        ~UpdateProjectDialog() = default;

        UpdateProjectDialog(const UpdateProjectDialog& other) = delete;
        UpdateProjectDialog& operator=(const UpdateProjectDialog& other) = delete;

        UpdateProjectDialog(UpdateProjectDialog && other) = delete;
        UpdateProjectDialog& operator=(UpdateProjectDialog && other) = delete;

    public:
        /**
         * @brief Open the dialog when a ProjectToUpdate request was posted, draw it while it is open, and ask for `vkm update` to be run (VkmRun).
         *
         * @param state Holds the request, and takes the run.
         */
        void draw(EditorState& state);

    private:
        ProjectToUpdate m_project;
        bool            m_open      = false;
        char            m_title[96] = "###UpdateProject";  ///< Names the release that the project was made for. The part after "###" is the window's id.
};

} // namespace Vkm::Engine
