#include "panels/inspector/inspector_panel.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include <imgui.h>

#include "undo/component_edit.h"
#include "undo/component_commands.h"
#include "undo/prefab_overrides.h"
#include "core/frame_context.h"
#include "io/scene/asset_refs.h"
#include "ecs/component/prefab/prefab_entity.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/script/script_component.h"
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

// In play, where the world never settles, the marks are those of the moment when the selection was made.
void noteFrame(MixedMarks& marks, const EditorContext& ec) {
    const CommandStack& history = ec.state.document.commands;
    const std::vector<EntityId>& selection = ec.state.document.selection.entities();
    const WorldStamp now = WorldStamp::of(ec.world(), history, ec.frame.resources);
    const bool moved = marks.made != now && settled(history, ec.play.isPlaying());
    if (marks.selection == selection && !moved) return;
    marks.selection = selection;
    marks.made      = now;
    ++marks.generation;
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
        "entity fields, the name, Ragdoll and a behavior's card act on it alone."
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

    const char* add   = "+  Add";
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
            EditorActions::addComponent(ec, {id}, makeName(fallback.buf), "Name", "Add Name");
        }
    }
    ImGui::SameLine(ImGui::GetContentRegionMax().x - addW);
    if (ImGui::Button(add, ImVec2(addW, 0.0f))) ImGui::OpenPopup("##AddComp");
    ImGui::SetItemTooltip("Add a component or a behavior to what is selected");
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

} // namespace

void offerAdditions(SectionedPicker& picker, const Scene& scene, const std::vector<EntityId>& entities) {
    picker.sections.assign(std::begin(ADD_SECTION_LABELS), std::end(ADD_SECTION_LABELS));
    const int behaviors = static_cast<int>(AddSection::Behaviors);
    for (const std::string& type : BehaviorRegistry::names()) {
        picker.items.push_back(
            {type, EditorIcon::Script, behaviors, static_cast<int>(Addition::Behavior), type}
        );
    }
#define VKM_ADD_COMPONENT_ITEM(Type, Key) offerComponent<Type>(picker, scene, entities);
    VKM_SCENE_VALUE_COMPONENTS(VKM_ADD_COMPONENT_ITEM)
#undef VKM_ADD_COMPONENT_ITEM
}

void InspectorPanel::drawAddComponentMenu(EditorContext& ec, EntityId id) {
    if (!ImGui::BeginPopup("##AddComp")) return;
    const Scene& scene = ec.world();
    if (Prefab::isPrefabOwned(scene, id)) {
        cardNote(
            Note::Warning,
            "Components on an instance belong to the prefab: Apply to Prefab keeps what is added here, saving "
            "the scene does not."
        );
    }
    const std::vector<EntityId>& selected = ec.state.document.selection.entities();
    const auto gather = [&](SectionedPicker& emptied) { offerAdditions(emptied, scene, selected); };
    const PickerItem* picked = sectionedPicker(m_add, "Search components and behaviors", "adds it", gather);
    if (picked && picked->what == static_cast<int>(Addition::Behavior)) {
        EditorActions::addBehavior(ec, selected, picked->key);
    } else if (picked) {
#define VKM_ADD_PICKED_COMPONENT(Type, Key) addPickedComponent<Type>(ec, selected, *picked);
        VKM_SCENE_VALUE_COMPONENTS(VKM_ADD_PICKED_COMPONENT)
#undef VKM_ADD_PICKED_COMPONENT
    }
    ImGui::EndPopup();
}

namespace {

enum class InstanceChoice { None, Apply, Unpack };

// The caller acts after the card, which still reads an instance that either choice can move in memory.
InstanceChoice drawInstanceButtons(EditorContext& ec, EntityId root, const PrefabInstance& instance) {
    const bool playing    = ec.input.playing;
    const bool unbuilt    = Prefab::isUnbuiltInstance(ec.world(), root);
    InstanceChoice chosen = InstanceChoice::None;
    ImGui::BeginDisabled(playing);
    ImGui::BeginDisabled(unbuilt);
    if (ImGui::Button("Apply to Prefab")) chosen = InstanceChoice::Apply;
    ImGui::EndDisabled();
    const char* applyTip = "Write this instance over its prefab, overrides, additions and all: every instance takes them";
    if (unbuilt) applyTip = "The prefab could not be opened, so there is nothing to write over it";
    if (playing) applyTip = "Stop the play session first";
    ImGui::SetItemTooltip("%s", applyTip);
    ImGui::SameLine();
    ImGui::BeginDisabled(instance.overrides.empty());
    if (ImGui::Button("Revert All")) {
        PrefabOverrides::revertAll(ec, root);
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Drop every override. What was added to the instance stays");
    ImGui::SameLine();
    if (ImGui::Button("Unpack")) chosen = InstanceChoice::Unpack;
    ImGui::SetItemTooltip("Keep these entities as they are, no longer an instance of the prefab");
    ImGui::EndDisabled();
    return chosen;
}

void noteOverrides(const Scene& scene, EntityId id, EntityId root) {
    const PrefabInstance& instance = scene.get<PrefabInstance>(root);
    const PrefabEntity* marker     = scene.tryGet<PrefabEntity>(id);
    if (Prefab::isUnbuiltInstance(scene, id)) {
        const char* lost = "The prefab file could not be opened, so this instance's entities are empty. "
            "Restore it and load the scene again: the reference, any overrides and where its entities "
            "stood are kept until then.";
        cardNote(Note::Danger, "%s", lost);
    } else if (!marker) {
        cardNote(Note::Info, "Added to this instance alone. Apply to Prefab gives it to every one.");
    } else {
        const size_t added = Prefab::instanceEntities(scene, root).added.size();
        const uint32_t uid = marker->uid;
        size_t here = 0;
        for (const PrefabOverride& o : instance.overrides) {
            if (o.uid == uid) ++here;
        }
        if (instance.overrides.empty() && added == 0) {
            ImGui::TextDisabled("No overrides. Editing a field here makes one.");
        } else {
            ImGui::TextDisabled(
                "%zu override(s) here, %zu in the instance, %zu added.",
                here,
                instance.overrides.size(),
                added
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

    InstanceChoice chosen = InstanceChoice::None;
    if (beginComponentCard("Prefab Instance", EditorIcon::Prefab, true)) {
        const PrefabInstance& instance = scene.get<PrefabInstance>(root);

        drawPropertyLabel("Source");
        ImGui::TextWrapped("%s", instance.source.c_str());
        ImGui::SetItemTooltip("%s", instance.source.c_str());
        chosen = drawInstanceButtons(ec, root, instance);

        if (root != id) {
            drawPropertyLabel("Root");
            if (ImGui::Button(entityName(scene, root))) state.document.selection.select(root);
            ImGui::SetItemTooltip("Select the instance root");
        }
        noteOverrides(scene, id, root);
    }
    endComponentCard();
    if (chosen == InstanceChoice::Apply)  EditorActions::applyToPrefab(ec, root);
    if (chosen == InstanceChoice::Unpack) EditorActions::unpackPrefab(ec, root);
}

} // namespace Vkm::Engine
