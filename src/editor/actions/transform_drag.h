#pragma once

#include <optional>
#include <vector>

#include "ecs/component/physics/collider.h"
#include "ecs/component/scene/transform.h"
#include "ecs/entity.h"
#include "editor_core_context.h"

namespace Vkm::Engine {

/**
 * @brief A drag of the selected entities' transforms, which makes one undo step when it ends.
 */
class TransformDrag {
    public:
        TransformDrag() = default;
        ~TransformDrag() = default;

        TransformDrag(const TransformDrag& other) = delete;
        TransformDrag& operator=(const TransformDrag& other) = delete;

        TransformDrag(TransformDrag && other) = delete;
        TransformDrag& operator=(TransformDrag && other) = delete;

    public:
        /**
         * @brief Copy the selection in place, for a drag that moves the copies.
         *
         * Call begin() a frame later. The copies and their move are one undo step.
         *
         * @param ec The frame.
         */
        void copySelection(EditorCoreContext& ec);

        /**
         * @brief Begin a drag of the roots of the selection.
         *
         * @param ec     The frame.
         * @param eye    The camera that the frame is rendered through. It is not moved, because the drag is measured in its view.
         * @param scales Whether the drag scales. It then scales the Colliders too, because physics reads no Transform scale.
         */
        void begin(const EditorCoreContext& ec, EntityId eye, bool scales);

        /**
         * @brief Move each root from where it was at the start.
         *
         * @param ec    The frame.
         * @param moved Called with a root and its Transform at the start. Returns its Transform now.
         */
        template <typename Moved>
        void move(EditorCoreContext& ec, Moved&& moved) {
            for (const Dragged& dragged : m_dragged) {
                place(ec, dragged, moved(dragged.id, dragged.start));
            }
        }

        /**
         * @brief End the drag with one undo step.
         *
         * Call it before the history's gesture ends, because the move of a copy merges into the step that made it. A copy that was never moved is taken back.
         *
         * @param ec The frame.
         */
        void finish(EditorCoreContext& ec);

        /**
         * @brief Let the next gesture make a copy.
         *
         * Call this while no drag runs.
         */
        void endGesture() { m_copy = {}; }

        bool isActive() const  { return m_active; }
        bool hasCopied() const { return m_copy.tried; }

    private:
        /// A root that the drag moves, as it was at the start.
        struct Dragged {
            EntityId                id;
            Transform               start;
            std::optional<Collider> collider;  ///< Set when the drag scales and the root has one.
        };

        /// The copy that this gesture made.
        struct Copy {
            bool                  tried = false;  ///< A gesture tries to copy only once.
            bool                  made  = false;  ///< Whether the copy pushed an undo step.
            EntityId              active;         ///< The active one of the originals.
            std::vector<EntityId> originals;      ///< The selection that was copied.
        };

    private:
        /// Set the Transform of @p dragged to @p now, and scale its Collider's parts.
        void place(EditorCoreContext& ec, const Dragged& dragged, const Transform& now) const;

        /// Take back the copy, and select the originals again.
        void retractCopy(EditorCoreContext& ec) const;

    private:
        std::vector<Dragged> m_dragged;
        Copy                 m_copy;
        bool                 m_active = false;
};

} // namespace Vkm::Engine
