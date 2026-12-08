#include "ui/create_menu.h"

#include <iterator>
#include <string>

#include <imgui.h>

#include "actions/create_entity.h"
#include "editor_core_context.h"
#include "editor_state.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/lists.h"

namespace Vkm::Engine::CreateMenu {

using EditorActions::CreateGroup;
using EditorActions::EntityKindRow;

namespace {

constexpr const char* SECTIONS[] = {
    "Basics",
    "Lights",
    "Shapes",
    "Physics",
    "Effects",
    "Audio",
    "UI",
    "Landscape"
};
static_assert(std::size(SECTIONS) == static_cast<size_t>(CreateGroup::Count), "a heading per section");

enum class Made { Kind, Prefab, Model };

constexpr const char* PREFAB_TIP = "Place one of the project's prefabs";
constexpr const char* MODEL_TIP  = "Bring in a model file, its meshes, materials and clips";

int section(CreateGroup group) {
    return static_cast<int>(group);
}

void make(EditorCoreContext& ec, const PickerItem& made, EntityId parent) {
    EditorState& state = ec.state;
    switch (static_cast<Made>(made.what)) {
        case Made::Kind:
            for (const EntityKindRow& row : EditorActions::entityKinds()) {
                if (made.key != row.name) continue;
                const EntityId entity = EditorActions::createEntity(ec, row.kind, parent);
                if (entity) state.document.selection.select(entity);
            }
            break;
        case Made::Prefab: state.shell.requests.post(Request::PlacePrefab); return;
        case Made::Model:  state.shell.requests.post(Request::ImportModel); return;
    }
    pushRecent(state.person.recentCreated, made.label, RECENT_CREATED);
}

} // namespace

void gather(SectionedPicker& picker, const EditorState& state, bool child) {
    picker.sections.assign(std::begin(SECTIONS), std::end(SECTIONS));
    const auto add = [&](
        std::string label,
        EditorIcon icon,
        CreateGroup group,
        Made made,
        std::string key,
        const char* tip
    ) {
        const int what = static_cast<int>(made);
        picker.items.push_back({std::move(label), icon, section(group), what, std::move(key), tip});
    };
    for (const EntityKindRow& row : EditorActions::entityKinds()) {
        add(row.name, row.icon, row.group, Made::Kind, row.name, row.tip);
    }
    if (!child) {
        add("Prefab...", EditorIcon::Prefab, CreateGroup::Basics, Made::Prefab, {}, PREFAB_TIP);
        add("Import Model...", EditorIcon::Import, CreateGroup::Basics, Made::Model, {}, MODEL_TIP);
    }
    for (const std::string& label : state.person.recentCreated) {
        for (size_t i = 0; i < picker.items.size(); ++i) {
            if (picker.items[i].label == label) picker.recent.push_back(static_cast<int>(i));
        }
    }
}

void drawPicker(SectionedPicker& picker, EditorCoreContext& ec, EntityId parent) {
    const char* enter = parent ? "creates it under the entity" : "creates it where the view looks";
    const auto offer = [&](SectionedPicker& emptied) {
        gather(emptied, ec.state, static_cast<bool>(parent));
    };
    const PickerItem* picked = sectionedPicker(picker, "Search everything you can create", enter, offer);
    if (picked) make(ec, *picked, parent);
}

void draw(SectionedPicker& picker, EditorCoreContext& ec, EntityId parent) {
    if (!beginSubmenu(parent ? "Create Child" : "Create")) return;
    drawPicker(picker, ec, parent);
    ImGui::EndMenu();
}

} // namespace Vkm::Engine::CreateMenu
