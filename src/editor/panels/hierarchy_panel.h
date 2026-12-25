#pragma once

#include <cstddef>
#include <vector>

#include "ecs/entity.h"
#include "ui/widgets/lists.h"

namespace Vkm::Engine {

class Scene;
struct Document;
struct EditorState;
struct EditorContext;

/// The Hierarchy panel, which shows the scene's entities as a tree, or the matches of a search as a flat list.
class HierarchyPanel {
    public:
        HierarchyPanel() = default;
        ~HierarchyPanel() = default;

        HierarchyPanel(const HierarchyPanel& other) = delete;
        HierarchyPanel& operator=(const HierarchyPanel& other) = delete;

        HierarchyPanel(HierarchyPanel && other) = delete;
        HierarchyPanel& operator=(HierarchyPanel && other) = delete;

    public:
        void draw(EditorContext& ec);

    private:
        struct Row {
            EntityId entity;
            int      depth = 0;
        };

    private:
        /**
         * @brief Draw one row of the tree: the entity, without its children.
         *
         * @param ec     The editor context. The row's actions change the selection and add undo steps.
         * @param entity The row's entity.
         * @param depth  How many ancestors the entity has.
         * @param found  Whether the row is a match of a search. Such a row has no indent and cannot be opened.
         */
        void drawEntityNode(EditorContext& ec, EntityId entity, int depth, bool found = false);

        /// Draw the search field and the Create button above the tree.
        void drawToolbar(EditorContext& ec);

        /// Draw the content of the tree: the rows, the empty space under them, and the menus.
        void drawTree(EditorContext& ec);

        /**
         * @brief Draw what the tree shows when it has no rows.
         *
         * @p searched says whether a search is typed.
         */
        void drawNoRows(EditorContext& ec, bool searched);

        /// Draw those of the tree's rows that are on the screen: the matches of the search when @p searched, or else the open part of the tree.
        void drawRows(EditorContext& ec, bool searched);

        /**
         * @brief Draw the empty space under the rows.
         *
         * An entity dropped there becomes a root, and an asset is placed where the view looks.
         */
        void drawRootDrop(EditorContext& ec);

        /**
         * @brief Fill @ref m_visible again with the rows that the tree shows, each entity before its children.
         *
         * Not used during a search.
         *
         * @param scene    Holds the entities.
         * @param document Holds the open rows.
         */
        void buildVisibleRows(const Scene& scene, const Document& document);

        /**
         * @brief When the active entity has changed in any way but a click on its row, open all its ancestors and scroll to its row.
         *
         * @param scene    Holds the selection.
         * @param document Supplies the active entity, and takes the opened rows.
         */
        void revealSelection(const Scene& scene, Document& document);

        /// The entities of all rows in order, whether or not they are on the screen.
        const std::vector<EntityId>& rowEntities();

        /**
         * @brief Handle a click on a row.
         *
         * With Shift it selects all rows from the active one to this one.
         *
         * @param state  Holds the selection to change.
         * @param entity The entity of the clicked row.
         */
        void clickRow(EditorState& state, EntityId entity);

        /**
         * @brief Handle the arrow keys and the rename key, while the tree has the keyboard.
         *
         * Left closes the active row, or selects its parent. Right opens it, or selects its first child.
         *
         * @param scene Holds the parents and the children.
         * @param state Holds the selection to change.
         */
        void handleKeys(const Scene& scene, EditorState& state);

        /**
         * @brief Make a row a drop target.
         *
         * An entity dropped on its middle becomes a child, and one dropped on its top or bottom edge goes before or after it. A root has no such edges. A selected entity brings the rest of the selection.
         *
         * An asset dropped from the Assets panel is assigned to the entity (EditorActions::acceptAssetOn).
         *
         * @param ec     The editor context.
         * @param entity The row's entity.
         */
        void dropOnRow(EditorContext& ec, EntityId entity);

        /**
         * @brief Draw the items of the menu that a right click on a row opened.
         *
         * The menu closes when the entity no longer exists.
         *
         * Rename and Create Child act on this entity. The other items act on the selection.
         *
         * @param ec     The editor context.
         * @param entity The row's entity.
         */
        void drawEntityContextMenu(EditorContext& ec, EntityId entity);

        /**
         * @brief From the next frame on, draw a text field in place of the row of @p entity, and give it the keyboard.
         *
         * @param entity The entity to rename.
         * @param name   The text that the field starts with.
         */
        void beginRename(EntityId entity, const char* name);

        /**
         * @brief Draw the text field that replaces a row while its entity is renamed.
         *
         * Enter sets the name, as one undo step, and so does leaving the field once something was typed. Escape cancels, and so does an empty name.
         *
         * @param ec     The editor context.
         * @param entity The entity to rename.
         */
        void drawRenameField(EditorContext& ec, EntityId entity);

        /**
         * @brief Draw the eye and the lock at the right end of a row.
         *
         * They are never saved.
         *
         * @param state  Holds the lists of hidden and locked entities.
         * @param entity The row's entity.
         */
        void drawViewToggles(EditorState& state, EntityId entity);

        /**
         * @brief Open the row's menu when the right mouse button is released over the row that was just drawn.
         *
         * The row is selected first.
         *
         * @param state  Holds the selection that the menu acts on.
         * @param entity The row's entity.
         */
        void openRowMenu(EditorState& state, EntityId entity);

    private:
        char m_filter[64] = {};
        // Members only so that their memory is reused.
        std::vector<EntityId> m_roots;
        std::vector<EntityId> m_filtered;  ///< The entities that match the search.
        std::vector<Row>      m_visible;   ///< The rows of the tree.
        std::vector<Row>      m_stack;     ///< The rows that buildVisibleRows has still to visit.
        std::vector<EntityId> m_children;  ///< The children of one entity, before they are pushed onto m_stack in reverse.

        std::vector<EntityId> m_rowEntities;  ///< What rowEntities returns for the tree.

        EntityId m_revealed{};    ///< The active entity that needs no scrolling to.
        EntityId m_scrollTo{};    ///< The entity whose row is scrolled to when it is drawn, or null.
        EntityId m_menuEntity{};  ///< The entity whose row the menu was opened on.

        SectionedPicker m_create;  ///< The picker for a new entity.

        // The rename in progress. An empty m_renameTarget means none.
        EntityId m_renameTarget{};
        char     m_renameBuf[64]     = {};
        bool     m_renameFocusNeeded = false;
};

} // namespace Vkm::Engine
