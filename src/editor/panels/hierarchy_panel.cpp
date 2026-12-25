#include "panels/hierarchy_panel.h"

#include <algorithm>
#include <cfloat>
#include <cstddef>
#include <cstdio>
#include <utility>
#include <vector>

#include <imgui.h>

#include "session/play_session.h"
#include "undo/component_edit.h"
#include "core/frame_context.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/name.h"
#include "ecs/scene.h"
#include "ecs/hierarchy_operations.h"
#include "ui/editor_context.h"
#include "editor_state.h"
#include "ui/command_item.h"
#include "ui/editor_keys.h"
#include "io/scene/prefab.h"
#include "ecs/prefab_instances.h"
#include "resource/resource_manager.h"
#include "ui/style/editor_icons.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/lists.h"
#include "ui/widgets/surfaces.h"
#include "ui/widgets/text_lines.h"
#include "entity_labels.h"
#include "ui/style/editor_style.h"
#include "actions/edit_actions.h"
#include "ui/create_menu.h"
#include "ui/number_text.h"
#include "actions/component_actions.h"
#include "ui/asset/asset_drag.h"
#include "overlays/asset_drop.h"

namespace Vkm::Engine {

namespace {

constexpr const char* ENTITY_DRAG = "VKM_ENTITY";  ///< The payload is the row's EntityId.
constexpr const char* ROW_MENU    = "##RowMenu";

// A selected row takes the whole selection with it.
std::vector<EntityId> movedWith(const Scene& scene, const EditorState& state, EntityId row) {
    if (!state.document.selection.contains(row)) return {row};
    return EditorActions::selectedRoots(scene, state);
}

} // namespace

void HierarchyPanel::draw(EditorContext& ec) {
    drawToolbar(ec);
    if (ec.opening) {
        rowPlates();
        return;
    }
    revealSelection(ec.world(), ec.state.document);

    // ImGui's own navigation is off, because handleKeys has the arrow keys.
    const ImVec2 treeSize(0.0f, -ImGui::GetFrameHeightWithSpacing());
    if (ImGui::BeginChild(
        "##Tree",
        treeSize,
        ImGuiChildFlags_None,
        ImGuiWindowFlags_NoNavInputs
    )) drawTree(ec);
    ImGui::EndChild();

    ImGui::Separator();
    ImGui::TextDisabled("%s entities", groupedNumber(ec.world().entityCount()).buf);
}

void HierarchyPanel::drawToolbar(EditorContext& ec) {
    const float button = ImGui::GetFrameHeight();
    ImGui::BeginDisabled(ec.opening);
    searchField("##Filter", m_filter, sizeof(m_filter), -(button + ImGui::GetStyle().ItemSpacing.x));
    ImGui::SameLine();
    if (iconButton("create", EditorIcon::Plus, "Create Entity", button)) ImGui::OpenPopup("##CreatePopup");
    ImGui::EndDisabled();
    if (ImGui::BeginPopup("##CreatePopup")) {
        CreateMenu::drawPicker(m_create, ec);
        ImGui::EndPopup();
    }
    ImGui::Spacing();
}

void HierarchyPanel::drawTree(EditorContext& ec) {
    const Scene& scene  = ec.world();
    EditorState& state  = ec.state;
    const bool searched = m_filter[0] != '\0';
    if (searched) {
        m_filtered.clear();
        scene.forEachEntity([&](EntityId id) {
            if (matchesFilter(entityName(scene, id).buf, m_filter)) m_filtered.push_back(id);
        });
    } else {
        buildVisibleRows(scene, state.document);
    }

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0.0f));
    if (!searched) {
        if (listRow({"##world", EditorIcon::SpaceWorld, "World", state.document.selection.world()}).clicked) {
            state.document.selection.selectWorld();
        }
        ImGui::Separator();
    }
    if ((searched ? m_filtered.size() : m_visible.size()) == 0) drawNoRows(ec, searched);
    drawRows(ec, searched);
    ImGui::PopStyleVar();

    handleKeys(scene, state);
    if (ImGui::BeginPopup(ROW_MENU)) {
        drawEntityContextMenu(ec, m_menuEntity);
        ImGui::EndPopup();
    }
    if (ImGui::IsWindowHovered() && ImGui::IsMouseClicked(
        ImGuiMouseButton_Left
    ) && !ImGui::IsAnyItemHovered()) {
        state.document.selection.clear();
    }
    drawRootDrop(ec);

    const ImGuiPopupFlags under = ImGuiPopupFlags_NoOpenOverItems | ImGuiPopupFlags_MouseButtonRight;
    if (ImGui::BeginPopupContextWindow("##HierarchyCtx", under)) {
        CreateMenu::drawPicker(m_create, ec);
        ImGui::EndPopup();
    }
}

void HierarchyPanel::drawNoRows(EditorContext& ec, bool searched) {
    if (searched) {
        ImGui::Spacing();
        ImGui::TextDisabled("No entity matches the search.");
        return;
    }
    emptyStateHeading(EditorIcon::Entity, "The scene is empty", "Entities are what a scene is made of.", 1);
    if (emptyStateAction("Create Entity")) ImGui::OpenPopup("##CreateEmptyState");
    // ImGui makes a popup's id from the window, so the "##CreatePopup" of the toolbar would not be found here.
    if (ImGui::BeginPopup("##CreateEmptyState")) {
        CreateMenu::drawPicker(m_create, ec);
        ImGui::EndPopup();
    }
}

void HierarchyPanel::drawRows(EditorContext& ec, bool searched) {
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(searched ? m_filtered.size() : m_visible.size()));
    // The row to scroll to is drawn even when it is off the screen, because it does the scrolling itself.
    if (m_scrollTo) {
        const std::vector<EntityId>& rows = rowEntities();
        const auto at = std::find(rows.begin(), rows.end(), m_scrollTo);
        if (at != rows.end()) clipper.IncludeItemByIndex(static_cast<int>(at - rows.begin()));
        else                  m_scrollTo = {};
    }
    while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
            if (searched) {
                drawEntityNode(ec, m_filtered[static_cast<size_t>(i)], 0, true);
            } else {
                const Row& row = m_visible[static_cast<size_t>(i)];
                drawEntityNode(ec, row.entity, row.depth);
            }
        }
    }
}

void HierarchyPanel::drawRootDrop(EditorContext& ec) {
    const ImVec2 rest = ImGui::GetContentRegionAvail();
    ImGui::Dummy(ImVec2(std::max(rest.x, 1.0f), std::max(rest.y, ImGui::GetFrameHeight())));
    if (!ImGui::BeginDragDropTarget()) return;
    if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload(ENTITY_DRAG)) {
        const EntityId row = *static_cast<const EntityId*>(pl->Data);
        EditorActions::reparent(ec, movedWith(ec.world(), ec.state, row), {}, "Unparent");
    }
    EditorActions::acceptAssetCreate(ec);
    ImGui::EndDragDropTarget();
}

void HierarchyPanel::buildVisibleRows(const Scene& scene, const Document& document) {
    m_visible.clear();

    m_roots.clear();
    m_roots.reserve(scene.entityCount());
    // An entity without a Transform, such as a UI element, has a row too.
    scene.forEachEntity([&](EntityId id) {
        const Hierarchy* node = scene.tryGet<Hierarchy>(id);
        if (!node || !node->parent()) m_roots.push_back(id);
    });

    // Not recursive, because a scene file can nest entities to any depth.
    m_stack.clear();
    for (size_t i = m_roots.size(); i-- > 0;) m_stack.push_back({m_roots[i], 0});

    while (!m_stack.empty()) {
        const Row row = m_stack.back();
        m_stack.pop_back();
        m_visible.push_back(row);

        if (document.openRows.count(row.entity.slot()) == 0) continue;

        // In reverse, so that they are popped in their order.
        m_children.clear();
        HierarchyOperations::forEachChild(
            scene,
            row.entity,
            [&](EntityId child) { m_children.push_back(child); }
        );
        for (size_t i = m_children.size(); i-- > 0;) {
            m_stack.push_back({m_children[i], row.depth + 1});
        }
    }
}

void HierarchyPanel::revealSelection(const Scene& scene, Document& document) {
    if (document.selection.active() == m_revealed) return;
    m_revealed = document.selection.active();
    if (!scene.isAlive(m_revealed)) return;

    HierarchyOperations::forSelfAndAncestors(scene, m_revealed, [&](EntityId at) {
        if (at != m_revealed) document.openRows.insert(at.slot());
        return true;
    });
    m_scrollTo = m_revealed;
}

const std::vector<EntityId>& HierarchyPanel::rowEntities() {
    if (m_filter[0] != '\0') return m_filtered;
    m_rowEntities.clear();
    for (const Row& row : m_visible) m_rowEntities.push_back(row.entity);
    return m_rowEntities;
}

void HierarchyPanel::handleKeys(const Scene& scene, EditorState& state) {
    if (!ImGui::IsWindowFocused() || ImGui::IsAnyItemActive()) return;
    const bool up     = ImGui::IsKeyPressed(ImGuiKey_UpArrow);
    const bool down   = ImGui::IsKeyPressed(ImGuiKey_DownArrow);
    const bool left   = ImGui::IsKeyPressed(ImGuiKey_LeftArrow);
    const bool right  = ImGui::IsKeyPressed(ImGuiKey_RightArrow);
    const bool rename = ImGui::IsKeyPressed(RENAME_KEY);
    if (!up && !down && !left && !right && !rename) return;

    const std::vector<EntityId>& rows = rowEntities();
    if (rows.empty()) return;
    const EntityId active = state.document.selection.active();
    const auto at = std::find(rows.begin(), rows.end(), active);
    if (rename) {
        if (at != rows.end()) beginRename(active, entityName(scene, active));
        return;
    }
    if (at == rows.end()) {
        state.document.selection.select(up ? rows.back() : rows.front());
        return;
    }
    if (up || down) {
        const ptrdiff_t next = (at - rows.begin()) + (up ? -1 : 1);
        if (next >= 0 && next < static_cast<ptrdiff_t>(rows.size())) {
            state.document.selection.select(rows[next]);
        }
        return;
    }

    // The list of a search is flat.
    if (m_filter[0] != '\0') return;
    const Hierarchy* node = scene.tryGet<Hierarchy>(active);
    const bool open = state.document.openRows.count(active.slot()) != 0;
    if (left && node && node->firstChild() && open) {
        state.document.openRows.erase(active.slot());
    } else if (left && node && node->parent()) {
        state.document.selection.select(node->parent());
    } else if (right && node && node->firstChild() && !open) {
        state.document.openRows.insert(active.slot());
    } else if (right && node && node->firstChild()) {
        state.document.selection.select(node->firstChild());
    }
}

void HierarchyPanel::clickRow(EditorState& state, EntityId entity) {
    const ImGuiIO& io     = ImGui::GetIO();
    const EntityId anchor = state.document.selection.active();
    if (io.KeyShift && !io.KeyCtrl && anchor && anchor != entity) {
        const std::vector<EntityId>& rows = rowEntities();
        const auto from = std::find(rows.begin(), rows.end(), anchor);
        const auto to   = std::find(rows.begin(), rows.end(), entity);
        if (from != rows.end() && to != rows.end()) {
            const ptrdiff_t step = to > from ? 1 : -1;
            for (auto at = from; at != to;) {
                at += step;
                state.document.selection.add(*at);
            }
            m_revealed = state.document.selection.active();  // already on the screen
            return;
        }
    }
    state.document.selection.click(entity, {io.KeyCtrl, io.KeyShift});
    m_revealed = state.document.selection.active();
}

void HierarchyPanel::dropOnRow(EditorContext& ec, EntityId entity) {
    if (!ImGui::BeginDragDropTarget()) return;

    if (peekAssetDrag()) {
        EditorActions::acceptAssetOn(ec, entity);
        ImGui::EndDragDropTarget();
        return;
    }

    const Scene& scene = ec.world();

    // The top and the bottom quarter place what is dragged before or after this one. On a root they make a child too, because roots have no order of their own.
    const Hierarchy* node = scene.tryGet<Hierarchy>(entity);
    const EntityId parent = node ? node->parent() : EntityId{};
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    const float y    = ImGui::GetMousePos().y;
    const float edge = (max.y - min.y) * 0.25f;
    const bool above = parent && y < min.y + edge;
    const bool below = parent && y > max.y - edge;
    const ImGuiDragDropFlags flags = above || below ? ImGuiDragDropFlags_AcceptNoDrawDefaultRect : 0;

    const ImGuiPayload* pl = ImGui::AcceptDragDropPayload(ENTITY_DRAG, flags);
    if (above || below) {
        const float lineY = above ? min.y : max.y;
        ImGui::GetWindowDrawList()->AddLine(
            ImVec2(min.x, lineY),
            ImVec2(max.x, lineY),
            ImGui::GetColorU32(EditorStyle::ACCENT),
            EditorStyle::px(EditorStyle::RULE_LINE)
        );
    }
    if (pl) {
        const EntityId row = *static_cast<const EntityId*>(pl->Data);
        const std::vector<EntityId> dragged = movedWith(scene, ec.state, row);
        if (above) {
            EditorActions::reparent(ec, dragged, {parent, entity}, "Move Entity");
        } else if (below) {
            // Before the next one is after this one.
            EditorActions::reparent(ec, dragged, {parent, node->nextSibling()}, "Move Entity");
        } else {
            EditorActions::reparent(ec, dragged, {entity}, "Reparent Entity");
        }
    }
    ImGui::EndDragDropTarget();
}

void HierarchyPanel::drawEntityNode(EditorContext& ec, EntityId entity, int depth, bool found) {
    const Scene&     scene = ec.world();
    EditorState&     state = ec.state;
    const Hierarchy* node  = scene.tryGet<Hierarchy>(entity);
    const bool hasChildren = !found && node && node->firstChild();

    const EntityName name = entityName(scene, entity);

    if (m_renameTarget == entity) {
        const float indent = static_cast<float>(depth) * ImGui::GetStyle().IndentSpacing;
        if (indent > 0.0f) ImGui::Indent(indent);
        drawRenameField(ec, entity);
        if (indent > 0.0f) ImGui::Unindent(indent);
        return;
    }

    const bool fromPrefab = static_cast<bool>(Prefab::instanceRootOf(scene, entity));
    const bool open       = hasChildren && state.document.openRows.count(entity.slot()) != 0;
    char rowId[16];
    std::snprintf(rowId, sizeof(rowId), "%u", entity.slot());
    ListRow shown{rowId, entityIconKind(scene, entity), name, state.document.selection.contains(entity)};
    shown.depth       = depth;
    shown.hasChildren = hasChildren;
    shown.open        = open;
    shown.linked      = fromPrefab;
    const ListRowResult row = listRow(shown);
    if (row.toggled) {
        if (open) state.document.openRows.erase(entity.slot());
        else      state.document.openRows.insert(entity.slot());
    }

    if (state.document.selection.active() == entity && ImGui::IsItemHovered()
        && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        beginRename(entity, name);
    }

    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {
        ImGui::SetDragDropPayload(ENTITY_DRAG, &entity, sizeof(EntityId));
        const Selection& selection = state.document.selection;
        const size_t moved = selection.contains(entity) ? selection.entities().size() : 1;
        if (moved > 1) ImGui::Text("Move %zu entities", moved);
        else           ImGui::Text("Move %s", name.buf);
        ImGui::EndDragDropSource();
    }
    dropOnRow(ec, entity);

    if (entity == m_scrollTo) {
        if (!ImGui::IsItemVisible()) ImGui::SetScrollHereY(0.5f);
        m_scrollTo = {};
    }

    if (row.clicked) clickRow(state, entity);
    openRowMenu(state, entity);
    drawViewToggles(state, entity);
}

void HierarchyPanel::openRowMenu(EditorState& state, EntityId entity) {
    // The menu is only opened here. Drawn among the rows, it would get their item spacing of 0.
    const ImGuiHoveredFlags underMenu = ImGuiHoveredFlags_AllowWhenBlockedByPopup;
    if (!ImGui::IsMouseReleased(ImGuiMouseButton_Right) || !ImGui::IsItemHovered(underMenu)) return;
    Selection& selection = state.document.selection;
    if (selection.contains(entity)) selection.makeActive(entity);
    else                            selection.select(entity);
    m_revealed   = entity;
    m_menuEntity = entity;
    ImGui::OpenPopup(ROW_MENU);
}

void HierarchyPanel::drawViewToggles(EditorState& state, EntityId entity) {
    // Shown while the pointer is on the row, and also while one of them is on.
    const bool hidden = isIn(state.document.hiddenInView, entity);
    const bool locked = isIn(state.document.lockedInView, entity);
    // The row must count as hovered while a button is held, or the button would disappear during the click.
    const ImGuiHoveredFlags under = ImGuiHoveredFlags_AllowWhenOverlappedByItem
        | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem;
    const bool hover = ImGui::IsItemHovered(under);
    if (!hover && !hidden && !locked) return;

    const ImVec2 rowMin = ImGui::GetItemRectMin();
    const ImVec2 rowMax = ImGui::GetItemRectMax();
    const float  side   = rowMax.y - rowMin.y;
    const auto toggle = [&](const char* id, float x, EditorIcon icon, bool on, const char* tip) {
        ImGui::SetCursorScreenPos(ImVec2(x, rowMin.y));
        ImGui::PushStyleColor(ImGuiCol_Button, EditorStyle::CLEAR);
        const bool pressed = iconButton(id, icon, tip, side, on ? &EditorStyle::ACCENT : nullptr);
        ImGui::PopStyleColor();
        return pressed;
    };
    const KeyLabel hideKey = keyLabel(state.person.prefs.keybinds.hideSelection);
    char hideTip[96];
    std::snprintf(hideTip, sizeof(hideTip), "Hide in the editor's view (%s)", hideKey.buf);

    ImGui::PushID(static_cast<int>(entity.slot()));
    const float lockX   = rowMax.x - side - EditorStyle::px(EditorStyle::TIGHT);
    const float eyeX    = lockX - side;
    const char* eyeTip  = hidden ? "Show in the editor's view" : hideTip;
    const char* lockTip = locked ? "Let a click in the view pick it" : "Keep a click in the view off it";
    if (toggle("eye", eyeX, hidden ? EditorIcon::EyeOff : EditorIcon::Eye, hidden, eyeTip)) {
        toggleIn(state.document.hiddenInView, entity);
    }
    if (toggle("lock", lockX, locked ? EditorIcon::Lock : EditorIcon::LockOpen, locked, lockTip)) {
        toggleIn(state.document.lockedInView, entity);
    }
    ImGui::PopID();
    // Back to the end of the row, where the next one starts.
    ImGui::SetCursorScreenPos(ImVec2(rowMin.x, rowMax.y));
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
}

void HierarchyPanel::beginRename(EntityId entity, const char* name) {
    m_renameTarget      = entity;
    m_renameFocusNeeded = true;
    m_scrollTo          = entity;
    std::snprintf(m_renameBuf, sizeof(m_renameBuf), "%s", name);
}

void HierarchyPanel::drawRenameField(EditorContext& ec, EntityId entity) {
    ImGui::PushID(static_cast<int>(entity.slot()));
    if (m_renameFocusNeeded) {
        // This scrolls to the field too.
        ImGui::SetKeyboardFocusHere();
        m_renameFocusNeeded = false;
        m_scrollTo          = {};
    }
    ImGui::SetNextItemWidth(-FLT_MIN);
    const bool committed = ImGui::InputText(
        "##rename",
        m_renameBuf,
        sizeof(m_renameBuf),
        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll
    );
    const bool canceled = ImGui::IsKeyPressed(ImGuiKey_Escape);
    // Left without an edit, the field may show the label of an entity that has no name.
    const bool left = ImGui::IsItemDeactivatedAfterEdit() && !canceled;

    if ((committed || left) && m_renameBuf[0] != '\0') {
        if (!ec.world().has<Name>(entity)) {
            EditorActions::addComponent(ec, {entity}, makeName(m_renameBuf), "Name", "Rename");
        } else {
            EditScope<Name> n(ec, entity, "Rename");
            *n = makeName(m_renameBuf);
        }
    }
    if (canceled || ImGui::IsItemDeactivated()) m_renameTarget = {};
    ImGui::PopID();
}

void HierarchyPanel::drawEntityContextMenu(EditorContext& ec, EntityId entity) {
    const Scene& scene = ec.world();
    if (!scene.isAlive(entity)) {
        ImGui::CloseCurrentPopup();
        return;
    }
    const EntityName ctxName = entityName(scene, entity);
    ImGui::TextDisabled("%s", ctxName.buf);
    ImGui::Separator();

    if (ImGui::MenuItem("Rename", ImGui::GetKeyName(RENAME_KEY))) beginRename(entity, ctxName);
    // An instance is built again from the prefab's file, so a child added here would be lost.
    if (Prefab::instanceRootOf(scene, entity)) {
        ImGui::BeginDisabled();
        ImGui::MenuItem("Create Child");
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("A prefab instance is built from its prefab; Unpack it to add to it");
    } else {
        CreateMenu::draw(m_create, ec, entity);
    }
    commandItem(ec, "Copy", EditorCommand::CopyEntity);
    commandItem(ec, "Paste", EditorCommand::PasteEntity);
    commandItem(ec, "Duplicate", EditorCommand::Duplicate);
    commandItem(ec, "Delete", EditorCommand::DeleteEntity);
    commandItem(ec, "Save as Prefab", EditorCommand::SaveAsPrefab);
    if (ec.play.isPlaying()) ImGui::SetItemTooltip("Stop the play session to save a prefab");
    commandItem(ec, "Group", EditorCommand::GroupSelection);
    if (canRun(ec, EditorCommand::Unparent)) commandItem(ec, "Unparent", EditorCommand::Unparent);
}

} // namespace Vkm::Engine
