#pragma once

namespace Vkm::Engine {

struct EditorContext;

/**
 * @brief The "Save Scene As" dialog.
 *
 * It asks for the name of the scene's file in the project's scenes/ folder.
 */
class SaveSceneAsDialog {
    public:
        SaveSceneAsDialog() = default;
        ~SaveSceneAsDialog() = default;

        SaveSceneAsDialog(const SaveSceneAsDialog& other) = delete;
        SaveSceneAsDialog& operator=(const SaveSceneAsDialog& other) = delete;

        SaveSceneAsDialog(SaveSceneAsDialog && other) = delete;
        SaveSceneAsDialog& operator=(SaveSceneAsDialog && other) = delete;

    public:
        /**
         * @brief Open the dialog when Request::SaveSceneAs was posted, draw it while it is open, and save the scene under the name given.
         *
         * @param ec Its session does the save, and its state takes the toasts.
         */
        void draw(EditorContext& ec);

    private:
        static constexpr const char* DEFAULT_STEM = "scene";  ///< The name that the first Save As offers, without its extension.

    private:
        bool m_open      = false;
        char m_name[256] = {};  ///< The name given last is offered again.
};

} // namespace Vkm::Engine
