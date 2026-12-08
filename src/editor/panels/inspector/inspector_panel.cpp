#include "panels/inspector/inspector_panel.h"

#include <any>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include <imgui.h>

#include "undo/component_edit.h"
#include "undo/component_commands.h"
#include "undo/prefab_overrides.h"
#include "core/clock.h"
#include "core/frame_context.h"
#include "io/scene/asset_refs.h"
#include "ecs/component/prefab/prefab_entity.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/scene.h"
#include "actions/prefab_actions.h"
#include "actions/component_actions.h"
#include "ui/editor_context.h"
#include "editor_state.h"
#include "io/scene/prefab.h"
#include "ecs/prefab_instances.h"
#include "net/replication/silence.h"
#include "net/wire/schema.h"
#include "resource/resource_manager.h"
#include "session/play_session.h"
#include "system/audio/audio_system.h"
#include "system/script/behavior_registry.h"
#include "core/frame/visibility.h"
#include "ui/style/editor_style.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/lists.h"
#include "ui/widgets/surfaces.h"
#include "ui/widgets/text_lines.h"
#include "entity_labels.h"

namespace Vkm::Engine {

namespace {

constexpr char ADD[]    = "Add ";     ///< How an undo step's text starts. The card's title follows.
constexpr char EDIT[]   = "Edit ";
constexpr char REMOVE[] = "Remove ";

// It is static, because the history keeps the pointer.
template <typename T, const char* VERB>
const char* stepLabel() {
    static const std::string s_label = VERB + std::string(cardInfo(Tag<T>{}).title);
    return s_label.c_str();
}

template <typename T>
constexpr bool CARD_OWNS_MORE_THAN_ITSELF = std::is_same_v<T, Ragdoll>;  ///< Whether a T also owns other entities, which only its own Clear button removes.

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

void markMovedAxes(const Transform& a, const Transform& b, MixedFields& mixed) {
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

// In play, where the world never settles, the marks are those of the moment when the selection was made.
void noteFrame(MixedMarks& marks, const EditorContext& ec) {
    const CommandStack& history            = ec.state.document.commands;
    const std::vector<EntityId>& selection = ec.state.document.selection.entities();
    const WorldStamp now = WorldStamp::of(ec.world(), history, ec.frame.resources);
    const bool moved     = marks.made != now && settled(history, ec.play.isPlaying());
    if (marks.selection == selection && !moved) return;
    marks.selection = selection;
    marks.made      = now;
    ++marks.generation;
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
    if (remove) EditorActions::removeComponent<T>(card.ec, card.id, info.title, stepLabel<T, REMOVE>());
}

template <typename T>
void drawComponent(CardContext& card, MixedMarks* marks, std::size_t place) {
    if constexpr (!rowless<T>() && !std::is_same_v<T, Name>) drawCardOf<T>(card, marks, place);
}

template <typename T>
void drawChip(CardContext& card, int& chips) {
    if constexpr (rowless<T>()) {
        if (!card.scene().has<T>(card.id)) return;
        const CardInfo info = cardInfo(Tag<T>{});
        if (chips++ == 0) ImGui::Spacing();
        else              ImGui::SameLine();
        const bool remove = componentChip(info.title, info.icon);
        if (info.hint) ImGui::SetItemTooltip("%s", info.hint);
        if (remove) EditorActions::removeComponent<T>(card.ec, card.id, info.title, stepLabel<T, REMOVE>());
    }
}

std::string wireIdentity(const Scene& scene, EntityId id) {
    if (NetSchema::types().empty()) return {};

    std::string carried;
    for (const NetType& type : NetSchema::types()) {
        if (!type.has(scene, id)) continue;
        if (!carried.empty()) carried += ", ";
        carried += type.name;
    }
    if (carried.empty()) return {};

    // The slot is how the network names the entity.
    const NetSilence silence = netSilence(scene, id);
    if (silence != NetSilence::None) {
        const NetSilenceText why = explain(silence);
        return std::string("Off the wire: ") + why.label + ".\n" + why.explanation;
    }
    return "Wire slot " + std::to_string(id.slot()) + " - " + carried;
}

void drawOpening(const Project& project) {
    char opening[160];
    std::snprintf(
        opening,
        sizeof(opening),
        "Opening %s",
        project.name.empty() ? "the project" : project.name.c_str()
    );
    emptyStateHeading(EditorIcon::Mesh, opening, "What you select shows here.", 0);
}

void drawSelectionCount(size_t selected) {
    ImGui::TextDisabled("%zu selected - an edit reaches each that has the component", selected);
    ImGui::SetItemTooltip(
        "The cards are the active entity's; a value the others hold differently shows a dash. Lists, "
        "entity fields, the name, Ragdoll, behaviors and Remove act on it alone."
    );
}

void drawWorld(CardContext& card, bool worldSelected) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("World");
    ImGui::SameLine();
    ImGui::TextDisabled(worldSelected ? " Scene-global settings" : " - nothing selected");
    drawWorldCards(card);
}

void drawMissingAssets(const Scene& scene, EntityId id) {
    // See docs/io/using.md, "Scene files".
    const std::vector<std::pair<const char*, std::string>> missing = SceneAssets::missingNamesOf(scene, id);
    if (missing.empty()) return;
    ImGui::Dummy(ImVec2(0.0f, EditorStyle::px(EditorStyle::GUTTER)));
    cardNote(Note::Danger, "%zu asset reference(s) here did not load:", missing.size());
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    for (const auto& [component, name] : missing) ImGui::TextWrapped("  %s  '%s'", component, name.c_str());
    ImGui::TextWrapped("Kept as written: the save puts them back rather than emptying them.");
    ImGui::PopStyleColor();
}

void drawChips(CardContext& card) {
    int chips = 0;
#define VKM_INSPECTOR_CHIP(Type, Key) drawChip<Type>(card, chips);
    VKM_SCENE_VALUE_COMPONENTS(VKM_INSPECTOR_CHIP)
#undef VKM_INSPECTOR_CHIP
}

void drawCards(CardContext& card, MixedMarks* marks) {
    std::size_t place = 0;
#define VKM_INSPECTOR_CARD(Type, Key) drawComponent<Type>(card, marks, place++);
    VKM_SCENE_VALUE_COMPONENTS(VKM_INSPECTOR_CARD)
#undef VKM_INSPECTOR_CARD
    if (card.scene().has<ScriptComponent>(card.id)) drawBehaviorCards(card);
}

} // namespace

void InspectorPanel::draw(EditorContext& ec) {
    if (ec.opening) {
        drawOpening(ec.frame.project);
        return;
    }
    const Scene& scene = ec.world();
    EditorState& state = ec.state;

    // A sound that was started from a card stops when its entity is no longer the active one.
    const EntityId auditioned = state.document.audition.owner.source;
    if (auditioned && auditioned != state.document.selection.active()) {
        state.document.audition.stop(ec.audioSystem.device());
    }

    const size_t selected = state.document.selection.entities().size();
    const bool comparing  = selected > 1;
    if (comparing) {
        drawSelectionCount(selected);
        noteFrame(m_mixed, ec);
    }

    const EntityId active = state.document.selection.active();
    const EntityId id     = active && scene.isAlive(active) ? active : EntityId{};
    if (id != m_shown) ImGui::SetScrollY(0.0f);
    m_shown = id;
    CardContext card = cardContext(ec, id);
    if (!id) {
        drawWorld(card, state.document.selection.world());
        return;
    }
    drawIdentityHeader(ec, id);
    drawChips(card);
    drawMissingAssets(scene, id);
    drawPrefabSection(ec, id);
    drawCards(card, comparing ? &m_mixed : nullptr);
}

CardContext InspectorPanel::cardContext(EditorContext& ec, EntityId id) {
    const FrameContext& ctx = ec.frame;
    const bool     gameView = ec.input.gameHasViewport() && ctx.visibility;
    const EntityId gameEye  = gameView ? ctx.visibility->cameraEntity : ctx.camera.of(ec.world());
    return CardContext{ec, id, gameEye, m_memory, nullptr};
}

void InspectorPanel::drawIdentityHeader(EditorContext& ec, EntityId id) {
    const Scene& scene = ec.world();

    const float ih = ImGui::GetFrameHeight();
    inlineIcon(entityIconKind(scene, id), ih, ImGui::GetColorU32(EditorStyle::ACCENT));
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
        const std::string wire = wireIdentity(scene, id);
        ImGui::SetTooltip("#%u%s%s", id.slot(), wire.empty() ? "" : "\n", wire.c_str());
    }
    ImGui::SameLine();

    const char* add   = "+ Add";
    const float addW  = ImGui::CalcTextSize(add).x + ImGui::GetStyle().FramePadding.x * 2.0f;
    const float nameW = ImGui::GetContentRegionAvail().x - addW - ImGui::GetStyle().ItemSpacing.x;

    // Showing an entity must not change the scene, so a Name is added only when the user asks for it.
    if (const Name* name = scene.tryGet<Name>(id)) {
        const char* key = sceneKey<Name>();
        const bool overridden = !PrefabOverrides::overriddenFields(scene, id, key).empty();
        Name typed = *name;
        ImGui::SetNextItemWidth(nameW);
        if (overridden) ImGui::PushStyleColor(ImGuiCol_Text, EditorStyle::ACCENT);
        // The steps of all key presses merge into one while the field is edited.
        if (ImGui::InputText("##Name", typed.value, sizeof(typed.value))) {
            EditScope<Name> renamed(ec, id, "Rename");
            *renamed = typed;
        }
        if (overridden) ImGui::PopStyleColor();
        if (overridden && ImGui::BeginPopupContextItem("##nameMenu")) {
            const bool revert = ImGui::MenuItem("Revert to Prefab");
            if (revert) PrefabOverrides::revertComponent(ec, id, key);
            ImGui::EndPopup();
        }
    } else {
        const EntityName fallback = entityName(scene, id);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(fallback);
        ImGui::SameLine();
        const char* nameTip = "Add a Name component to rename this entity";
        if (iconButton("addname", EditorIcon::Plus, nameTip, ImGui::GetFrameHeight())) {
            EditorActions::addComponent(ec, id, makeName(fallback.buf), "Name", "Add Name");
        }
    }
    ImGui::SameLine(ImGui::GetContentRegionMax().x - addW);
    if (ImGui::Button(add, ImVec2(addW, 0.0f))) ImGui::OpenPopup("##AddComp");
    ImGui::SetItemTooltip("Add a component or a behavior");
    drawAddComponentMenu(ec, id);
}

namespace {

constexpr const char* ADD_SECTION_LABELS[] = {
    "Behaviors",
    "Render",
    "Physics",
    "Light",
    "Audio",
    "Effect",
    "Animation",
    "UI",
    "Landscape",
    "Net",
    "Scene"
};
static_assert(std::size(ADD_SECTION_LABELS) == static_cast<size_t>(AddSection::Count), "a label per heading");

enum class Addition { Component, Behavior };

} // namespace

void offerAdditions(SectionedPicker& picker, const Scene& scene, EntityId id) {
    picker.sections.assign(std::begin(ADD_SECTION_LABELS), std::end(ADD_SECTION_LABELS));
    const int behaviors = static_cast<int>(AddSection::Behaviors);
    for (const std::string& type : BehaviorRegistry::names()) {
        picker.items.push_back(
            {type, EditorIcon::Script, behaviors, static_cast<int>(Addition::Behavior), type}
        );
    }
    // Name and Terrain have no hint. The button beside the name adds the first, and creating a Terrain entity the second.
    const auto offer = [&](auto tag) {
        using T = typename decltype(tag)::Type;
        const CardInfo info = cardInfo(tag);
        if (info.hint == nullptr || scene.has<T>(id)) return;
        const int section = static_cast<int>(info.section);
        const int what    = static_cast<int>(Addition::Component);
        picker.items.push_back({info.title, info.icon, section, what, info.title, info.hint});
    };
#define VKM_ADD_COMPONENT_ITEM(Type, Key) offer(Tag<Type>{});
    VKM_SCENE_VALUE_COMPONENTS(VKM_ADD_COMPONENT_ITEM)
#undef VKM_ADD_COMPONENT_ITEM
}

void InspectorPanel::drawAddComponentMenu(EditorContext& ec, EntityId id) {
    if (!ImGui::BeginPopup("##AddComp")) return;
    const Scene& scene = ec.world();
    if (Prefab::instanceRootOf(scene, id)) {
        cardNote(
            Note::Warning,
            "Components on an instance belong to the prefab: Apply to Prefab keeps what is added here, saving "
            "the scene does not."
        );
    }
    const auto gather = [&](SectionedPicker& emptied) { offerAdditions(emptied, scene, id); };
    const PickerItem* picked = sectionedPicker(m_add, "Search components and behaviors", "adds it", gather);
    if (picked && picked->what == static_cast<int>(Addition::Behavior)) {
        EditorActions::addBehavior(ec, id, picked->key);
    } else if (picked) {
        const auto add = [&](auto tag) {
            using T = typename decltype(tag)::Type;
            const CardInfo info = cardInfo(tag);
            if (picked->key != info.title) return;
            EditorActions::addComponent(ec, id, addedValue(tag), info.title, stepLabel<T, ADD>());
        };
#define VKM_ADD_PICKED_COMPONENT(Type, Key) add(Tag<Type>{});
        VKM_SCENE_VALUE_COMPONENTS(VKM_ADD_PICKED_COMPONENT)
#undef VKM_ADD_PICKED_COMPONENT
    }
    ImGui::EndPopup();
}

namespace {

// Returns whether Unpack was pressed. The caller unpacks after the card, which still reads the instance.
bool drawInstanceButtons(EditorContext& ec, EntityId root, const PrefabInstance& instance) {
    const bool playing = ec.input.playing;
    ImGui::BeginDisabled(playing);
    if (ImGui::Button("Apply to Prefab")) {
        EditorActions::saveAsPrefab(ec, root);
    }
    ImGui::SetItemTooltip(
        playing ? "Stop the play session first"
                : "Write this instance, overrides and all, over its prefab: every instance takes them"
    );
    ImGui::SameLine();
    ImGui::BeginDisabled(instance.overrides.empty());
    if (ImGui::Button("Revert All")) {
        PrefabOverrides::revertAll(ec, root);
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Drop every override: the instance as its prefab is");
    ImGui::SameLine();
    const bool unpack = ImGui::Button("Unpack");
    ImGui::SetItemTooltip("Keep these entities as they are, no longer an instance of the prefab");
    ImGui::EndDisabled();
    return unpack;
}

void noteOverrides(const Scene& scene, EntityId id, EntityId root, const PrefabInstance& instance) {
    const PrefabEntity* marker = scene.tryGet<PrefabEntity>(id);
    if (id == root && !marker) {
        // Every entity that is built from a prefab has a PrefabEntity, so a root without one means that the prefab file did not open.
        const char* lost = "The prefab file could not be opened, so this instance's entities are empty. "
            "Restore it and load the scene again: the reference, any overrides and where its entities "
            "stood are kept until then.";
        cardNote(Note::Danger, "%s", lost);
    } else if (!marker) {
        cardNote(Note::Warning, "Added to the scene, not the prefab: dropped when the scene loads again.");
    } else {
        const uint32_t uid = marker->uid;
        size_t here = 0;
        for (const PrefabOverride& o : instance.overrides) {
            if (o.uid == uid) ++here;
        }
        if (instance.overrides.empty()) {
            ImGui::TextDisabled("No overrides. Editing a field here makes one.");
        } else {
            ImGui::TextDisabled(
                "%zu override(s) here, %zu in the instance.",
                here,
                instance.overrides.size()
            );
        }
    }
}

} // namespace

void InspectorPanel::drawPrefabSection(EditorContext& ec, EntityId id) {
    const Scene& scene = ec.world();
    EditorState& state = ec.state;

    const EntityId root = Prefab::instanceRootOf(scene, id);
    if (!root) return;

    bool unpack     = false;
    const bool open = beginComponentCard("Prefab Instance", EditorIcon::Prefab, true);
    if (open) {
        const PrefabInstance& instance = scene.get<PrefabInstance>(root);

        drawPropertyLabel("Source");
        ImGui::TextWrapped("%s", instance.source.c_str());
        ImGui::SetItemTooltip("%s", instance.source.c_str());
        unpack = drawInstanceButtons(ec, root, instance);

        if (root != id) {
            drawPropertyLabel("Root");
            if (ImGui::Button(entityName(scene, root))) state.document.selection.select(root);
            ImGui::SetItemTooltip("Select the instance root");
        }
        noteOverrides(scene, id, root, instance);
    }
    endComponentCard();
    if (unpack) EditorActions::unpackPrefab(ec, root);
}

} // namespace Vkm::Engine
