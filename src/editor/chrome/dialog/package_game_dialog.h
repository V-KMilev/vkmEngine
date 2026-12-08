#pragma once

namespace Vkm::Engine {

struct EditorState;
struct Project;

/**
 * @brief The "Package Game" dialog, which runs `vkm package`.
 *
 * A package holds only what is saved, and the dialog warns while there are unsaved changes.
 */
class PackageGameDialog {
    public:
        PackageGameDialog() = default;
        ~PackageGameDialog() = default;

        PackageGameDialog(const PackageGameDialog& other) = delete;
        PackageGameDialog& operator=(const PackageGameDialog& other) = delete;

        PackageGameDialog(PackageGameDialog && other) = delete;
        PackageGameDialog& operator=(PackageGameDialog && other) = delete;

    public:
        /**
         * @brief Open the dialog when Request::PackageGame was posted, draw it while it is open, and post the run that its Package button asks for (VkmRun).
         *
         * @param state  Holds the request and the project as it was saved, and takes the run.
         * @param edited The project as it is edited now.
         */
        void draw(EditorState& state, const Project& edited);

    private:
        bool m_open    = false;
        bool m_server  = false;  ///< The `--server` option.
        bool m_archive = false;  ///< The `--archive` option.
};

} // namespace Vkm::Engine
