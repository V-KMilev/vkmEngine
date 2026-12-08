#pragma once

namespace Vkm::Engine {

struct EditorContext;

/**
 * @brief The "Unsaved Changes" prompt, shown while a world change waits that would throw away unsaved work (WorldChanges).
 */
class UnsavedChangesDialog {
    public:
        UnsavedChangesDialog() = default;
        ~UnsavedChangesDialog() = default;

        UnsavedChangesDialog(const UnsavedChangesDialog& other) = delete;
        UnsavedChangesDialog& operator=(const UnsavedChangesDialog& other) = delete;

        UnsavedChangesDialog(UnsavedChangesDialog && other) = delete;
        UnsavedChangesDialog& operator=(UnsavedChangesDialog && other) = delete;

    public:
        /**
         * @brief Draw the prompt while WorldChanges waits for an answer, and pass the answer on.
         *
         * @param ec Its state holds the change. Its session holds the copy kept against a crash, which Don't Save deletes.
         */
        void draw(EditorContext& ec);
};

} // namespace Vkm::Engine
