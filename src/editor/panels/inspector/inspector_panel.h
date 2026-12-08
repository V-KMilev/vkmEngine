#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "ecs/entity.h"

#include "panels/inspector/cards.h"
#include "ui/widgets/lists.h"
#include "world_stamp.h"

namespace Vkm::Engine {

class Scene;
class ResourceManager;
struct EditorState;
struct EditorContext;

#define VKM_INSPECTOR_COUNTED(Type, Key) +1
inline constexpr std::size_t INSPECTOR_CARDS =
    0 VKM_SCENE_VALUE_COMPONENTS(VKM_INSPECTOR_COUNTED);  ///< One for each row of VKM_SCENE_VALUE_COMPONENTS.
#undef VKM_INSPECTOR_COUNTED

/**
 * @brief Remembers which values differ across the selected entities, until the selection or the world changes.
 */
struct MixedMarks {
    /// The marks of one card.
    struct Card {
        uint64_t    generation = 0;
        MixedFields fields{};
    };

    std::vector<EntityId>             selection;       ///< The entities that were compared.
    std::optional<WorldStamp>         made;            ///< The state of the world when they were compared.
    uint64_t                          generation = 1;  ///< Marks of another generation are out of date.
    std::array<Card, INSPECTOR_CARDS> cards;           ///< In the order of VKM_SCENE_VALUE_COMPONENTS.
};

/**
 * @brief Fill @p picker with what Add Component offers for @p id: the project's behaviors, and each component that the entity does not have yet.
 *
 * @param picker Takes the items. Its list must be empty before.
 * @param scene  Holds the entity.
 * @param id     The entity to add to.
 */
void offerAdditions(SectionedPicker& picker, const Scene& scene, EntityId id);

/**
 * @brief The Inspector panel. It shows the cards of the active entity, or the World's when no entity is selected.
 *
 * Every edit can be undone. Inside a prefab instance, an edit is kept as an override (PrefabOverrides).
 */
class InspectorPanel {
    public:
        InspectorPanel() = default;
        ~InspectorPanel() = default;

        InspectorPanel(const InspectorPanel& other) = delete;
        InspectorPanel& operator=(const InspectorPanel& other) = delete;

        InspectorPanel(InspectorPanel && other) = delete;
        InspectorPanel& operator=(InspectorPanel && other) = delete;

    public:
        /**
         * @brief Draw the cards of the active entity, or the World's.
         *
         * @param ec The editor context. The cards edit its world.
         */
        void draw(EditorContext& ec);

    private:
        /// What each card gets in this frame. @p id is empty for the World's cards.
        CardContext cardContext(EditorContext& ec, EntityId id);

        void drawIdentityHeader(EditorContext& ec, EntityId id);
        void drawPrefabSection(EditorContext& ec, EntityId id);

        /// Draw the Add Component popup while it is open.
        void drawAddComponentMenu(EditorContext& ec, EntityId id);

    private:
        CardMemory      m_memory;
        MixedMarks      m_mixed;
        EntityId        m_shown;  ///< The entity whose cards the last frame drew. Empty for the World's.
        SectionedPicker m_add;    ///< For the Add Component popup.
};

} // namespace Vkm::Engine
