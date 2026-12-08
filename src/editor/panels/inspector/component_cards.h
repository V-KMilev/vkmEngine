#pragma once

// What the Inspector does with one component: its card, its chip and its item in Add Component. For the cards_*.cpp alone: each instantiates these for the components of its subject (VKM_COMPONENT_CARD), so a change to one component rebuilds its own cards, not the Inspector.

#include <algorithm>
#include <any>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include <imgui.h>

#include "actions/component_actions.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "editor_state.h"
#include "io/scene/scene_components.h"
#include "panels/inspector/cards.h"
#include "panels/inspector/inspector_panel.h"
#include "ui/widgets/cards.h"
#include "undo/component_edit.h"
#include "undo/prefab_overrides.h"

namespace Vkm::Engine {

namespace CardsDetail {

inline constexpr char ADD[]    = "Add ";     ///< How an undo step's text starts. The card's title follows.
inline constexpr char EDIT[]   = "Edit ";
inline constexpr char REMOVE[] = "Remove ";

// It is static, because the history keeps the pointer.
template <typename T, const char* VERB>
const char* stepLabel() {
    static const std::string s_label = VERB + std::string(cardInfo(Tag<T>{}).title);
    return s_label.c_str();
}

template <typename T>
inline constexpr bool CARD_OWNS_MORE_THAN_ITSELF = std::is_same_v<T, Ragdoll>;  ///< Whether a T also owns other entities, which only its own Clear button removes.

template <typename T>
constexpr bool rowless() {
    if constexpr (Reflect::IS_REFLECTED<T>) {
        return std::tuple_size_v<decltype(Reflect::Traits<T>::fields())> == 0;
    } else {
        return false;
    }
}

template <typename T>
void cardValueItems(CardContext& card) {
    if constexpr (Reflect::IS_REFLECTED<T>) {
        std::any& clipboard = card.state().document.componentClipboard;
        const T*  copied    = std::any_cast<T>(&clipboard);
        std::optional<T> source;
        if (ImGui::MenuItem("Reset")) source = T{};
        if (ImGui::MenuItem("Copy")) clipboard = card.scene().get<T>(card.id);
        if (ImGui::MenuItem("Paste Values", nullptr, false, copied != nullptr)) source = *copied;
        if (source) EditorActions::pasteValues(card.ec, *source, stepLabel<T, EDIT>());
    }
}

inline void markMovedAxes(const Transform& a, const Transform& b, MixedFields& mixed) {
    constexpr std::size_t POSITION = RowsDetail::fieldIndex<Transform, &Transform::position>();
    constexpr std::size_t ROTATION = RowsDetail::fieldIndex<Transform, &Transform::rotation>();
    constexpr std::size_t SCALE    = RowsDetail::fieldIndex<Transform, &Transform::scale>();
    for (int axis = 0; axis < 3; ++axis) {
        const uint8_t bit = static_cast<uint8_t>(1u << axis);
        if (a.position[axis] != b.position[axis]) mixed[POSITION] |= bit;
        if (a.scale[axis] != b.scale[axis])       mixed[SCALE]    |= bit;
    }
    if (a.rotation != b.rotation) mixed[ROTATION] = RowsDetail::ALL_VALUES;
}

template <typename T>
MixedFields mixedFields(const Scene& scene, const std::vector<EntityId>& selection, EntityId active) {
    MixedFields mixed{};
    if constexpr (Reflect::IS_REFLECTED<T> && !CARD_OWNS_MORE_THAN_ITSELF<T>) {
        const T& own = scene.get<T>(active);
        for (const EntityId other : selection) {
            if (other == active || !scene.isAlive(other) || !scene.has<T>(other)) continue;
            if constexpr (std::is_same_v<T, Transform>) markMovedAxes(own, scene.get<T>(other), mixed);
            else RowsDetail::markDiffering(own, scene.get<T>(other), mixed);
        }
    }
    return mixed;
}

template <typename T>
MixedMarks::Card& mixedOf(MixedMarks& marks, std::size_t place, const Scene& scene, EntityId active) {
    MixedMarks::Card& card = marks.cards[place];
    if (card.generation != marks.generation) {
        card.fields     = mixedFields<T>(scene, marks.selection, active);
        card.generation = marks.generation;
    }
    return card;
}

template <typename T>
std::optional<std::string> drawRowsOf(
    CardContext& card,
    MixedMarks::Card* mixed,
    std::vector<std::string> overridden
) {
    EditScope<T>     live(card.ec, card.id, stepLabel<T, EDIT>());
    Toasts& toasts = card.state().shell.toasts;
    const RowSources slots{card.resources(), card.ec.previews, toasts, &card.scene(), card.id};
    Rows<T>          rows(*live, std::move(overridden), &slots, mixed ? &mixed->fields : nullptr);
    drawCard(rows, card);
    // This card alone is compared again while a gesture edits it.
    if (rows.changed() && mixed) mixed->generation = 0;
    if (!rows.changed()) live.discard();
    else if (!CARD_OWNS_MORE_THAN_ITSELF<T>) live.carryToSelection(rows.shared());
    return rows.fieldToRevert();
}

template <typename T>
void removeFromSelection(CardContext& card) {
    const std::vector<EntityId>& selected = card.state().document.selection.entities();
    EditorActions::removeComponent<T>(card.ec, selected, cardInfo(Tag<T>{}).title, stepLabel<T, REMOVE>());
}

template <typename T>
void drawCardOf(CardContext& card, MixedMarks* marks, std::size_t place) {
    const Scene& scene = card.scene();
    if (!scene.has<T>(card.id)) return;

    const CardInfo info = cardInfo(Tag<T>{});
    const bool removable = !CARD_OWNS_MORE_THAN_ITSELF<T> && !std::is_same_v<T, Transform>;
    const bool menu      = !CARD_OWNS_MORE_THAN_ITSELF<T>;
    bool remove = false;
    const bool open = beginComponentCard(info.title, info.icon, true, menu ? "##CardMenu" : nullptr);
    // A reset would leave the owned entities behind, and a paste would make two components share them.
    const char* key = sceneKey<T>();
    const std::vector<std::string> overridden = PrefabOverrides::overriddenFields(scene, card.id, key);
    if (menu && ImGui::BeginPopup("##CardMenu")) {
        cardValueItems<T>(card);
        if (!overridden.empty() && ImGui::MenuItem("Revert to Prefab")) {
            PrefabOverrides::revertComponent(card.ec, card.id, key);
        }
        if (removable) {
            ImGui::Separator();
            if (ImGui::MenuItem("Remove Component")) remove = true;
        }
        ImGui::EndPopup();
    }
    if (open) {
        MixedMarks::Card* mixed = marks ? &mixedOf<T>(*marks, place, scene, card.id) : nullptr;
        const std::optional<std::string> revert = drawRowsOf<T>(card, mixed, overridden);
        if (revert) PrefabOverrides::revert(card.ec, card.id, key, *revert);
    }
    endComponentCard();
    if (card.after) {
        const std::function<void()> after = std::move(card.after);
        card.after = nullptr;
        after();
    }
    if (remove) removeFromSelection<T>(card);
}

} // namespace CardsDetail

template <typename T>
void drawComponent(CardContext& card, MixedMarks* marks, std::size_t place) {
    if constexpr (!CardsDetail::rowless<T>() && !std::is_same_v<T, Name>) {
        CardsDetail::drawCardOf<T>(card, marks, place);
    }
}

template <typename T>
void drawChip(CardContext& card, int& chips) {
    if constexpr (CardsDetail::rowless<T>()) {
        if (!card.scene().has<T>(card.id)) return;
        const CardInfo info = cardInfo(Tag<T>{});
        if (chips++ == 0) ImGui::Spacing();
        else              ImGui::SameLine();
        const bool remove = componentChip(info.title, info.icon);
        if (info.hint) ImGui::SetItemTooltip("%s", info.hint);
        if (remove) CardsDetail::removeFromSelection<T>(card);
    }
}

template <typename T>
void offerComponent(SectionedPicker& picker, const Scene& scene, const std::vector<EntityId>& entities) {
    // Name and Terrain have no hint. The button beside the name adds the first, and creating a Terrain entity the second.
    const CardInfo info = cardInfo(Tag<T>{});
    const auto has = [&](EntityId id) { return scene.has<T>(id); };
    if (info.hint == nullptr || std::all_of(entities.begin(), entities.end(), has)) return;
    const int section = static_cast<int>(info.section);
    const int what    = static_cast<int>(Addition::Component);
    picker.items.push_back({info.title, info.icon, section, what, info.title, info.hint});
}

template <typename T>
void addPickedComponent(EditorContext& ec, const std::vector<EntityId>& entities, const PickerItem& picked) {
    const CardInfo info = cardInfo(Tag<T>{});
    if (picked.key != info.title) return;
    const char* label = CardsDetail::stepLabel<T, CardsDetail::ADD>();
    EditorActions::addComponent<T>(ec, entities, addedValue(Tag<T>{}), info.title, label);
}

// Every template above for one component. A cards_*.cpp writes one for each component of its subject, inside this namespace.
#define VKM_COMPONENT_CARD(Type)                                                                             \
    template void drawComponent<Type>(CardContext&, MixedMarks*, std::size_t);                               \
    template void drawChip<Type>(CardContext&, int&);                                                        \
    template void offerComponent<Type>(SectionedPicker&, const Scene&, const std::vector<EntityId>&);        \
    template void addPickedComponent<Type>(EditorContext&, const std::vector<EntityId>&, const PickerItem&);

} // namespace Vkm::Engine
