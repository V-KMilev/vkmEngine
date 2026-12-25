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

#include "undo/component_commands.h"
#include "undo/component_edit.h"
#include "undo/prefab_overrides.h"
#include "actions/component_actions.h"
#include "ecs/scene.h"
#include "actions/prefab_actions.h"
#include "editor_state.h"
#include "io/scene/component_serializer.h"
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
#include "ecs/prefab_instances.h"
#include "system/script/behavior_base.h"
#include "system/script/behavior_field_visitor.h"
#include "base/reflect/field_info.h"
#include "system/script/behavior_registry.h"
#include "system/script/behaviors.h"
#include "asset_labels.h"
#include "ui/asset/asset_combo.h"
#include "ui/asset/asset_drag.h"
#include "ui/style/editor_style.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/lists.h"
#include "ui/field_label.h"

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
    if (!path.empty()) ImGui::SetItemTooltip("%s", path.c_str());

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

class BehaviorFieldInspector : public BehaviorFieldVisitor {
    public:
        static constexpr const char* PLACES = "%.3f";  ///< The format of a behavior's numbers.

    public:
        explicit BehaviorFieldInspector(CardContext& card) : m_card(card) {}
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

        // Cached, because an angle just typed could jump when it is worked out from the quaternion again.
        void field(const FieldInfo& info, glm::quat& v) override {
            startElement();
            EulerCache<int>& euler = m_card.memory.behaviorEulers[&v];
            euler.sync(0, v);
            const std::string label = fieldLabel(info.name);
            if (drawVec3Control(label.c_str(), info.tip, euler.degrees(), 0.5f)) {
                v         = euler.toQuat();
                m_changed = true;
            }
        }

        void enumField(
            const FieldInfo& info,
            int& index,
            const char* const* names,
            std::size_t count
        ) override {
            startElement();
            const std::string label = fieldLabel(info.name);
            const auto combo = [&] { return enumList("##v", &index, names, static_cast<int>(count)); };
            m_changed |= propRow(label.c_str(), info.tip, combo);
        }

        void assetField(const FieldInfo& info, AssetField asset) override {
            startElement();
            const std::string label = fieldLabel(info.name);
            m_changed |= propRow(label.c_str(), info.tip, [&] { return pickAssetOf(m_card, asset); });
        }

        void prefabField(const FieldInfo& info, std::string& path) override {
            startElement();
            const std::string label = fieldLabel(info.name);
            m_changed |= propRow(label.c_str(), info.tip, [&] { return pickPrefab(m_card.memory, path); });
            std::error_code missing;
            if (!path.empty() && !std::filesystem::exists(Roots::resolveProjectPath(path), missing)) {
                cardNote(Note::Danger, "No prefab there: nothing is built.");
            }
        }

        // An element of a list shows its fields under its number, unfolded.
        bool beginStruct(const FieldInfo& info) override {
            const bool element = startElement();
            if (!element && !beginFold(foldLabel(info).c_str(), true)) return false;
            m_open.push_back({std::nullopt, !element});
            return true;
        }
        void endStruct() override {
            if (m_open.back().folded) endFold();
            m_open.pop_back();
        }

        // As a component's list: each element under its number with a cross that takes it out, then a button that adds one.
        bool beginList(const FieldInfo& info, ListField list) override {
            startElement();
            if (!beginFold(foldLabel(info).c_str(), true)) return false;
            m_open.push_back({list, true});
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

    private:
        // A struct or a list that is open, whose fields or elements are being drawn.
        struct Open {
            std::optional<ListField>   list;                    ///< None for a struct.
            bool                       folded  = false;         ///< Whether it drew a fold, which ends with it.
            std::size_t                next    = 0;             ///< The list's next element.
            std::optional<std::size_t> removed = std::nullopt;  ///< The list's element whose cross was pressed.
        };

        template <typename V>
        void edit(const FieldInfo& info, V& v, const char* format = nullptr) {
            startElement();
            m_changed |= editValue(info, v, format);
        }

        static std::string foldLabel(const FieldInfo& info) { return fieldLabel(info.name) + "###" + info.name; }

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
        CardContext&      m_card;
        std::vector<Open> m_open;
        bool              m_changed = false;
};

// An object would run code that a reload of the game unloads.
struct CopiedBehavior {
    nlohmann::json entry;
};

const CopiedBehavior* copiedBehavior(const EditorState& state) {
    return std::any_cast<CopiedBehavior>(&state.document.componentClipboard);
}

nlohmann::json entryOf(const BehaviorBase& behavior, const ResourceManager& resources) {
    ScriptComponent alone;
    alone.behaviors.push_back(behavior.clone());
    return ComponentSerializer::save(alone, resources)["behaviors"][0];
}

std::unique_ptr<BehaviorBase> behaviorOf(const nlohmann::json& entry, ResourceManager& resources) {
    ScriptComponent alone;
    ComponentSerializer::load(
        nlohmann::json{{"behaviors", nlohmann::json::array({entry})}},
        alone,
        resources
    );
    return alone.behaviors.empty() ? nullptr : std::move(alone.behaviors.front());
}

enum class BehaviorChoice { None, Reset, Paste, Remove };

BehaviorChoice behaviorMenu(
    const BehaviorBase& behavior,
    EditorState& state,
    const ResourceManager& resources
) {
    const CopiedBehavior* copied = copiedBehavior(state);
    const bool resets = BehaviorRegistry::contains(behavior.typeName());
    const bool pastes = copied && copied->entry.value("type", std::string()) == behavior.typeName();
    BehaviorChoice chosen = BehaviorChoice::None;
    if (ImGui::MenuItem("Reset", nullptr, false, resets)) chosen = BehaviorChoice::Reset;
    if (ImGui::MenuItem("Copy")) {
        state.document.componentClipboard = CopiedBehavior{entryOf(behavior, resources)};
    }
    if (ImGui::MenuItem("Paste Values", nullptr, false, pastes)) chosen = BehaviorChoice::Paste;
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

struct CardChoice {
    BehaviorChoice chosen = BehaviorChoice::None;
    size_t         at     = 0;
};

CardChoice drawBehaviors(CardContext& card, ScriptComponent& script, bool& edited) {
    // A ScriptComponent is saved as one value, so a prefab instance cannot override a single field of it.
    const bool instance = static_cast<bool>(Prefab::instanceRootOf(card.scene(), card.id));
    // Carried out after all cards are drawn, because it changes the list that this loop goes through.
    CardChoice choice;
    for (size_t i = 0; i < script.behaviors.size(); ++i) {
        BehaviorBase* behavior = script.behaviors[i].get();
        if (!behavior) continue;
        ImGui::PushID(sameTypeBefore(script, i));
        const bool open = beginComponentCard(behavior->typeName(), EditorIcon::Script, true, "##CardMenu");
        if (ImGui::BeginPopup("##CardMenu")) {
            const BehaviorChoice menu = behaviorMenu(*behavior, card.state(), card.resources());
            if (menu != BehaviorChoice::None) choice = {menu, i};
            ImGui::EndPopup();
        }
        if (open) {
            if (instance) {
                cardNote(
                    Note::Info,
                    "An instance's script values are its prefab's: Apply to Prefab keeps them."
                );
            }
            BehaviorFieldInspector inspector(card);
            behavior->visitFields(inspector);
            edited |= inspector.changed();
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

void applyChoice(CardContext& card, CardChoice choice) {
    const ScriptComponent& script = card.scene().get<ScriptComponent>(card.id);
    switch (choice.chosen) {
        case BehaviorChoice::None:
            break;
        case BehaviorChoice::Reset: {
            const char* type = script.behaviors[choice.at]->typeName();
            std::unique_ptr<BehaviorBase> fresh = BehaviorRegistry::create(type);
            EditorActions::replaceBehavior(card.ec, card.id, choice.at, std::move(fresh), "Reset Behavior");
            break;
        }
        case BehaviorChoice::Paste: {
            const nlohmann::json& entry = copiedBehavior(card.state())->entry;
            std::unique_ptr<BehaviorBase> pasted = behaviorOf(entry, card.resources());
            const char* label = "Paste Behavior Values";
            if (pasted) EditorActions::replaceBehavior(card.ec, card.id, choice.at, std::move(pasted), label);
            break;
        }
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
