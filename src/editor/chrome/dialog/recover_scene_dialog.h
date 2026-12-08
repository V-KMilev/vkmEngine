#pragma once

namespace Vkm::Engine {

struct EditorContext;

/**
 * @brief The prompt that offers a scene of which a crash left a copy (ProjectView::recoveryOffer).
 *
 * Cancel keeps the copy, and it is offered again later.
 */
class RecoverSceneDialog {
    public:
        RecoverSceneDialog() = default;
        ~RecoverSceneDialog() = default;

        RecoverSceneDialog(const RecoverSceneDialog& other) = delete;
        RecoverSceneDialog& operator=(const RecoverSceneDialog& other) = delete;

        RecoverSceneDialog(RecoverSceneDialog && other) = delete;
        RecoverSceneDialog& operator=(RecoverSceneDialog && other) = delete;

    public:
        /**
         * @brief Draw the prompt while there is an offer, and act on the answer.
         *
         * @param ec The frame.
         */
        void draw(EditorContext& ec);
};

} // namespace Vkm::Engine
