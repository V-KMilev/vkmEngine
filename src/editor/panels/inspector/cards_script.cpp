#include "panels/inspector/cards.h"

#include <any>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

#include <imgui.h>
#include <nlohmann/json.hpp>

#include "ui/style/editor_tips.h"
#include "undo/component_commands.h"
#include "undo/component_edit.h"
#include "undo/prefab_overrides.h"
#include "actions/component_actions.h"
#include "ecs/scene.h"
#include "actions/prefab_actions.h"
#include "editor_state.h"
#include "io/scene/component_serializer.h"
#include "io/scene/entity_places.h"
#include "io/project/roots.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/font_asset.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/asset_type.h"
#include "resource/resource_manager.h"
#include "system/script/behavior_base.h"
#include "system/script/behavior_field_visitor.h"
#include "base/reflect/field_info.h"
#include "system/script/behavior_registry.h"
#include "system/script/behaviors.h"
#include "asset_labels.h"
#include "ui/asset/asset_combo.h"
#include "ui/asset/asset_drag.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/lists.h"
#include "ui/field_label.h"
#include "ui/value_widgets.h"

namespace Vkm::Engine {

namespace {

// pickAsset for a field whose kind of asset is known only at run time.
bool pickAssetOf(CardContext& card, AssetField asset) {
    return withAssetKind(asset.type, [&](auto kind) {
        using Asset = typename decltype(kind)::Type;
        AssetRef<Asset> ref(Handle<Asset>{asset.key}, asset.missingName.str());
        Toasts& toasts = card.state().shell.toasts;
        if (!pickAsset({"##v"}, card.resources(), card.ec.previews, toasts, ref)) return false;
        asset.key         = ref.key;
        asset.missingName = ref.missingName;
        return true;
    });
}

// The project's files are listed again each time that the combo opens.
bool pickPrefab(CardMemory& memory, std::string& path) {
    const std::string preview = path.empty() ? std::string("(none)") : assetCaption(path);
    const int picked = searchCombo("##v", preview.c_str(), [&] {
        if (ImGui::IsWindowAppearing()) memory.prefabs = EditorActions::listPrefabs();
        std::vector<ComboRow> rows = {{"(none)", path.empty()}};
        for (const std::string& name : memory.prefabs) rows.push_back({name, name == path});
        return rows;
    }, EditorIcon::Prefab);
    if (!path.empty()) itemTip("%s", path.c_str());

    bool dropped = false;
    if (ImGui::BeginDragDropTarget()) {
        const std::optional<std::string> prefab = peekPrefabDrag();
        if (prefab && ImGui::AcceptDragDropPayload(PREFAB_DRAG)) {
            dropped = path != *prefab;
            path    = *prefab;
        }
        ImGui::EndDragDropTarget();
    }
    if (picked < 0) return dropped;
    path = picked == 0 ? std::string() : memory.prefabs[static_cast<size_t>(picked) - 1];
    return true;
}

// What the menu of a row asked for, of one field of the behavior.
struct FieldChoice {
    RowAsk      asked = RowAsk::None;
    std::string field;
};

class BehaviorFieldInspector : public BehaviorFieldVisitor {
    public:
        static constexpr const char* PLACES = "%.3f";  ///< The format of a behavior's numbers.

    public:
        // The fields that a prefab instance overrides, and whether the behavior has a default to go back to.
        BehaviorFieldInspector(CardContext& card, std::vector<std::string> overridden, bool resets)
            : m_card(card)
            , m_overridden(std::move(overridden))
            , m_resets(resets)
        {}
        ~BehaviorFieldInspector() override = default;

        BehaviorFieldInspector(const BehaviorFieldInspector& other) = delete;
        BehaviorFieldInspector& operator=(const BehaviorFieldInspector& other) = delete;

        BehaviorFieldInspector(BehaviorFieldInspector && other) = delete;
        BehaviorFieldInspector& operator=(BehaviorFieldInspector && other) = delete;

    public:
        void field(const FieldInfo& info, float& v) override { edit(info, v, PLACES); }
        void field(const FieldInfo& info, int& v) override { edit(info, v); }
        void field(const FieldInfo& info, bool& v) override { edit(info, v); }
        void field(const FieldInfo& info, glm::vec2& v) override { edit(info, v, PLACES); }
        void field(const FieldInfo& info, glm::vec3& v) override { edit(info, v, PLACES); }
        void field(const FieldInfo& info, glm::vec4& v) override { edit(info, v, PLACES); }
        void field(const FieldInfo& info, std::string& v) override { edit(info, v); }

        void field(const FieldInfo& info, EntityId& v) override {
            row(info, [&] { return pickEntity(m_card.scene(), m_card.id, v); });
        }

        // Cached, because an angle just typed could jump when it is worked out from the quaternion again.
        void field(const FieldInfo& info, glm::quat& v) override {
            row(info, [&] {
                EulerCache<int>& euler = m_card.memory.behaviorEulers[&v];
                euler.sync(0, v);
                if (!vec3Fields(euler.degrees(), {"##v", 0.0f, 0.0f, 0.5f, "%.2f"})) return false;
                v = euler.toQuat();
                return true;
            });
        }

        void enumField(
            const FieldInfo& info,
            int& index,
            const char* const* names,
            std::size_t count
        ) override {
            row(info, [&] { return enumList("##v", &index, names, static_cast<int>(count)); });
        }

        void assetField(const FieldInfo& info, AssetField asset) override {
            row(info, [&] { return pickAssetOf(m_card, asset); });
        }

        void prefabField(const FieldInfo& info, std::string& path) override {
            row(info, [&] { return pickPrefab(m_card.memory, path); });
            std::error_code missing;
            if (!path.empty() && !std::filesystem::exists(Roots::resolveProjectPath(path), missing)) {
                cardNote(Note::Danger, "No prefab there: nothing is built.");
            }
        }

        // An element of a list shows its fields under its number, unfolded.
        bool beginStruct(const FieldInfo& info) override {
            const bool element = startElement();
            if (!element && !beginHeading(info)) return false;
            m_open.push_back({info.name, std::nullopt, !element});
            return true;
        }
        void endStruct() override {
            if (m_open.back().folded) endFold();
            m_open.pop_back();
        }

        // As a component's list: each element under its number with a cross that takes it out, then a button that adds one.
        bool beginList(const FieldInfo& info, ListField list) override {
            startElement();
            if (!beginHeading(info)) return false;
            m_open.push_back({info.name, list, true});
            return true;
        }
        void endList() override {
            const Open& open = m_open.back();
            if (open.next > 0) ImGui::PopID();
            if (open.removed) {
                open.list->erase(*open.removed);
                m_changed = true;
            }
            if (ImGui::Button("+  Add", ImVec2(-1.0f, 0.0f))) {
                open.list->resize(open.list->size() + 1);
                m_changed = true;
            }
            endFold();
            m_open.pop_back();
        }

        bool changed() const { return m_changed; }

        const FieldChoice& choice() const { return m_choice; }

    private:
        // A struct or a list that is open, whose fields or elements are being drawn.
        struct Open {
            const char*                field;                   ///< Its own name.
            std::optional<ListField>   list;                    ///< None for a struct.
            bool                       folded  = false;         ///< Whether it drew a fold, which ends with it.
            std::size_t                next    = 0;             ///< The list's next element.
            std::optional<std::size_t> removed = std::nullopt;  ///< The list's element whose cross was pressed.
        };

        template <typename V>
        void edit(const FieldInfo& info, V& v, const char* format = nullptr) {
            row(info, [&] { return editWidget(info, v, RowLook{format}, nullptr); });
        }

        // As a row of a component's card. One inside a struct or a list shows the mark of that field, which an instance overrides as a whole.
        template <typename Widget>
        void row(const FieldInfo& info, Widget&& widget) {
            startElement();
            const char* field = outermost(info);
            const bool overridden = isAmong(field, m_overridden);
            const std::string label = fieldLabel(info.name);
            const RowAsk asked = rowLabel(label.c_str(), info.tip, overridden, false, m_resets && m_open.empty());
            if (asked != RowAsk::None) m_choice = {asked, field};
            ImGui::PushID(info.name);
            m_changed |= static_cast<bool>(widget());
            rowTooltip(info.tip, false);
            ImGui::PopID();
        }

        // The fold of a struct or a list, with the mark and the menu of a row, because an empty list has no rows.
        bool beginHeading(const FieldInfo& info) {
            const char* field = outermost(info);
            const bool overridden = isAmong(field, m_overridden);
            const std::string id = fieldLabel(info.name) + "###" + info.name;
            const bool open = beginFold(id.c_str(), true, overridden);
            const RowAsk asked = rowMenu(info.name, overridden, false);
            if (asked != RowAsk::None) m_choice = {asked, field};
            return open;
        }

        // The field of the behavior itself that this one is in, or this one.
        const char* outermost(const FieldInfo& info) const { return m_open.empty() ? info.name : m_open.front().field; }

        // Called first for each field: when it is the next element of an open list, draws its number and its cross, and says so.
        bool startElement() {
            if (m_open.empty() || !m_open.back().list) return false;
            Open& open = m_open.back();
            // The elements' rows have the same ids, so each element is a scope of its own.
            if (open.next > 0) ImGui::PopID();
            ImGui::PushID(static_cast<int>(open.next));
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%zu", open.next + 1);
            if (removeButton("remove", "Remove it from the list")) open.removed = open.next;
            ++open.next;
            return true;
        }

    private:
        CardContext&             m_card;
        std::vector<std::string> m_overridden;
        bool                     m_resets;
        std::vector<Open>        m_open;
        FieldChoice              m_choice;
        bool                     m_changed = false;
};

// An object would run code that a reload of the game unloads.
struct CopiedBehavior {
    nlohmann::json entry;
    EntityPlaces   entities;  ///< Those that the entry names.
};

const CopiedBehavior* copiedBehavior(const EditorState& state) {
    return std::any_cast<CopiedBehavior>(&state.document.componentClipboard);
}

CopiedBehavior copyOf(const BehaviorBase& behavior, const ResourceManager& resources) {
    ScriptComponent alone;
    alone.behaviors.push_back(behavior.clone());
    CopiedBehavior copied;
    const EntityNamer name(copied.entities);
    copied.entry = ComponentSerializer::save(alone, {resources, name})["behaviors"][0];
    return copied;
}

std::unique_ptr<BehaviorBase> behaviorOf(CopiedBehavior copied, ResourceManager& resources) {
    ScriptComponent alone;
    const EntityResolver entityAt(copied.entities);
    ComponentSerializer::load(
        nlohmann::json{{"behaviors", nlohmann::json::array({std::move(copied.entry)})}},
        alone,
        {resources, entityAt}
    );
    return alone.behaviors.empty() ? nullptr : std::move(alone.behaviors.front());
}

// The behavior with one field at its default, or with all of them there when no field is named. Null when its type is not registered.
std::unique_ptr<BehaviorBase> resetOf(
    const BehaviorBase& behavior,
    const std::string& field,
    ResourceManager& resources
) {
    std::unique_ptr<BehaviorBase> fresh = BehaviorRegistry::create(behavior.typeName());
    if (!fresh || field.empty()) return fresh;
    CopiedBehavior reset = copyOf(behavior, resources);
    reset.entry["properties"][field] = copyOf(*fresh, resources).entry["properties"][field];
    return behaviorOf(std::move(reset), resources);
}

enum class BehaviorChoice { None, Reset, Paste, Revert, Remove };

BehaviorChoice behaviorMenu(
    const BehaviorBase& behavior,
    bool overridden,
    EditorState& state,
    const ResourceManager& resources
) {
    const CopiedBehavior* copied = copiedBehavior(state);
    const bool resets = BehaviorRegistry::contains(behavior.typeName());
    const bool pastes = copied && copied->entry.value("type", std::string()) == behavior.typeName();
    BehaviorChoice chosen = BehaviorChoice::None;
    if (ImGui::MenuItem("Reset", nullptr, false, resets)) chosen = BehaviorChoice::Reset;
    if (ImGui::MenuItem("Copy")) {
        state.document.componentClipboard = copyOf(behavior, resources);
    }
    if (ImGui::MenuItem("Paste Values", nullptr, false, pastes)) chosen = BehaviorChoice::Paste;
    if (overridden && ImGui::MenuItem("Revert to Prefab")) chosen = BehaviorChoice::Revert;
    ImGui::Separator();
    if (ImGui::MenuItem("Remove Behavior")) chosen = BehaviorChoice::Remove;
    return chosen;
}

// With the type's name, it is the id of the card.
int sameTypeBefore(const ScriptComponent& script, size_t index) {
    const char* type = script.behaviors[index]->typeName();
    int count = 0;
    for (size_t i = 0; i < index; ++i) {
        if (script.behaviors[i] && std::strcmp(script.behaviors[i]->typeName(), type) == 0) ++count;
    }
    return count;
}

std::string prefixOf(const ScriptComponent& script, size_t index) {
    const size_t before = static_cast<size_t>(sameTypeBefore(script, index));
    return ComponentSerializer::behaviorPrefix(script.behaviors[index]->typeName(), before);
}

// The fields of one behavior that the instance overrides, by their own names.
std::vector<std::string> overriddenIn(const CardContext& card, const std::string& prefix) {
    std::vector<std::string> own;
    const char* key = sceneKey<ScriptComponent>();
    for (const std::string& field : PrefabOverrides::overriddenFields(card.scene(), card.id, key)) {
        if (field.compare(0, prefix.size(), prefix) == 0) own.push_back(field.substr(prefix.size()));
    }
    return own;
}

struct CardChoice {
    BehaviorChoice chosen = BehaviorChoice::None;
    size_t         at     = 0;
    std::string    field;  ///< The one that a Reset or a Revert is for, or empty for all.
};

CardChoice drawBehaviors(CardContext& card, ScriptComponent& script, bool& edited) {
    // Carried out after all cards are drawn, because it changes the list that this loop goes through.
    CardChoice choice;
    for (size_t i = 0; i < script.behaviors.size(); ++i) {
        BehaviorBase* behavior = script.behaviors[i].get();
        if (!behavior) continue;
        ImGui::PushID(sameTypeBefore(script, i));
        const std::vector<std::string> own = overriddenIn(card, prefixOf(script, i));
        const bool open = beginComponentCard(behavior->typeName(), EditorIcon::Script, true, "##CardMenu");
        if (ImGui::BeginPopup("##CardMenu")) {
            const BehaviorChoice menu = behaviorMenu(*behavior, !own.empty(), card.state(), card.resources());
            if (menu != BehaviorChoice::None) choice = {menu, i, {}};
            ImGui::EndPopup();
        }
        if (open) {
            BehaviorFieldInspector inspector(card, own, BehaviorRegistry::contains(behavior->typeName()));
            behavior->visitFields(inspector);
            edited |= inspector.changed();
            const FieldChoice& row = inspector.choice();
            if (row.asked == RowAsk::Reset)  choice = {BehaviorChoice::Reset, i, row.field};
            if (row.asked == RowAsk::Revert) choice = {BehaviorChoice::Revert, i, row.field};
        }
        endComponentCard();
        ImGui::PopID();
    }
    return choice;
}

int drawUnknownBehaviors(const ScriptComponent& script) {
    int removed = -1;
    // Keeps these ids apart from those of the known behaviors, which start at 0 too.
    ImGui::PushID("unknown");
    for (size_t i = 0; i < script.unknown.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        const bool open = beginComponentCard(
            script.unknown[i].type.c_str(),
            EditorIcon::Script,
            true,
            "##CardMenu"
        );
        if (ImGui::BeginPopup("##CardMenu")) {
            if (ImGui::MenuItem("Remove Behavior")) removed = static_cast<int>(i);
            ImGui::EndPopup();
        }
        if (open) {
            cardNote(Note::Warning, "No such behavior is registered: its values are kept; it does not run.");
        }
        endComponentCard();
        ImGui::PopID();
    }
    ImGui::PopID();
    return removed;
}

void revertToPrefab(CardContext& card, const std::string& prefix, const std::string& field) {
    const char* key = sceneKey<ScriptComponent>();
    if (field.empty()) PrefabOverrides::revertComponent(card.ec, card.id, key, prefix);
    else               PrefabOverrides::revert(card.ec, card.id, key, prefix + field);
}

void applyChoice(CardContext& card, const CardChoice& choice) {
    const ScriptComponent& script = card.scene().get<ScriptComponent>(card.id);
    const auto replace = [&](std::unique_ptr<BehaviorBase> with, const char* label) {
        if (with) EditorActions::replaceBehavior(card.ec, card.id, choice.at, std::move(with), label);
    };
    switch (choice.chosen) {
        case BehaviorChoice::None:
            break;
        case BehaviorChoice::Reset:
            replace(resetOf(*script.behaviors[choice.at], choice.field, card.resources()), "Reset Behavior");
            break;
        case BehaviorChoice::Paste:
            replace(behaviorOf(*copiedBehavior(card.state()), card.resources()), "Paste Behavior Values");
            break;
        case BehaviorChoice::Revert:
            revertToPrefab(card, prefixOf(script, choice.at), choice.field);
            break;
        case BehaviorChoice::Remove:
            EditorActions::replaceBehavior(card.ec, card.id, choice.at, nullptr, "Remove Behavior");
            break;
    }
}

} // namespace

void drawBehaviorCards(CardContext& card) {
    CardChoice choice;
    int unknown = -1;
    {
        EditScope<ScriptComponent> script(card.ec, card.id, "Edit Behavior");
        bool edited = false;
        choice  = drawBehaviors(card, *script, edited);
        unknown = drawUnknownBehaviors(*script);
        if (!edited) script.discard();
    }
    if (unknown >= 0) EditorActions::removeMissingBehavior(card.ec, card.id, static_cast<size_t>(unknown));
    else applyChoice(card, choice);
}

} // namespace Vkm::Engine
