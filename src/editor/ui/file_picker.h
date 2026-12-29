#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <imgui.h>

#include "system/render/editor_render_hooks.h"
#include "ui/style/editor_icons.h"

namespace Vkm::Engine {

/**
 * @brief A modal dialog that picks files or folders, under a folder of the project or, with Options::walk, anywhere on the disk.
 *
 * Call open() once, then draw() every frame until it returns true.
 */
class FilePicker {
    public:
        enum class Kind { Files, Directories };

        using PictureFn = std::function<GpuTextureId(const std::string& path)>;  ///< Gives the picture of a listed path, or 0 when it has none yet.

        struct Options {
            const char*              title      = "Pick asset";  ///< Also the popup's id, so each owner of a picker needs its own.
            std::filesystem::path    root;                       ///< Every file under it is listed, or for Directories every folder, but nothing in the folders that the tools make (Roots::PROJECT_FOLDERS). A walk starts in it.
            Kind                     kind       = Kind::Files;
            std::vector<std::string> extensions;                 ///< In lowercase, such as {".png", ".jpg"}. Empty lists every file. Ignored for Directories.
            std::string              hint;                       ///< A line above the list. Empty for none.
            bool                     many       = false;         ///< Whether several entries can be selected.
            bool                     bringsIn   = false;         ///< For an import: adds a Browse... button that walks the disk for a file outside the project.
            bool                     walk       = false;         ///< Browse the disk one folder at a time. A pick is then an absolute path.
            EditorIcon               glyph      = EditorIcon::None;  ///< Shown on a tile that has no picture, or none yet.
            const char*              confirm    = nullptr;           ///< The confirm button's label. Null for "Open", or "Choose" when picking a folder.
        };

    public:
        FilePicker();
        ~FilePicker();

        FilePicker(const FilePicker& other) = delete;
        FilePicker& operator=(const FilePicker& other) = delete;

        FilePicker(FilePicker && other) = delete;
        FilePicker& operator=(FilePicker && other) = delete;

    public:
        /**
         * @brief Fill the list, and open the dialog at the next draw().
         *
         * @param options What to list, and how.
         */
        void open(Options options);

        /**
         * @brief Draw the dialog, if it is open.
         *
         * Enter in the search field confirms the selection, or the only entry that matches. A double click picks an entry.
         *
         * @param outPaths The picked paths, in the list's order, from the project's root. A path found by walking the disk is absolute.
         * @param picture  Makes the list show tiles. Null shows names, as a walk always does.
         * @return True on the frame the user picks.
         */
        bool draw(std::vector<std::string>& outPaths, const PictureFn& picture = nullptr);

        /**
         * @brief Draw the dialog for a single pick.
         *
         * @param outPath The picked path.
         * @param picture Gives the picture of a listed path, or null.
         * @return True on the frame the user picks.
         */
        bool draw(std::string& outPath, const PictureFn& picture = nullptr);

        /**
         * @brief Draw a row for a path that is picked and never typed, with a folder that opens the picker and a cross that clears the path.
         *
         * One picker can serve several rows, each in an ImGui id scope of its own. The row that opened it receives the pick, so it must be drawn every frame.
         *
         * @param path    Relative to the project's root. Written by a pick or by the cross.
         * @param options What the picker lists.
         * @param picture Gives the picture of a path, for the row and for the picker's tiles. Null for no pictures.
         * @return Whether @p path changed this frame.
         */
        bool pathRow(std::string& path, const Options& options, const PictureFn& picture = nullptr);

        /**
         * @brief Draw a row for a folder that can be typed, or browsed to on the disk.
         *
         * @param id    The text field's ImGui id.
         * @param buf   The folder. A browsed one is written here too.
         * @param size  The size of @p buf.
         * @param title The title of the dialog that Browse... opens.
         * @param from  Where browsing starts when @p buf does not name a folder.
         * @return Whether Enter was pressed in the text field this frame.
         */
        bool folderRow(
            const char* id,
            char* buf,
            size_t size,
            const char* title,
            const std::filesystem::path& from
        );

    private:
        /// What a click on the list did this frame.
        struct ListClick {
            int                                  picked = -1;  ///< The row a double click picked, or -1.
            std::optional<std::filesystem::path> into;         ///< The folder a double click opens, if any.
        };

    private:
        /**
         * @brief Fill m_entries again.
         *
         * Clears the search and the selection.
         */
        void rescan();

        /// Fill m_entries with the folders inside m_folder, then its files of the wanted types.
        void listWalkedFolder();

        /// Fill m_entries with what lies under Options::root.
        void listUnderRoot();

        /**
         * @brief Open @p folder in a walk.
         *
         * @param folder A folder on the disk.
         */
        void walkTo(const std::filesystem::path& folder);

        /**
         * @brief Draw an import's first line and its Browse... button.
         *
         * @return The files on the frame they are picked.
         */
        std::optional<std::vector<std::string>> drawBringIn();

        /// Fill m_view again from what is in the search field.
        void search();

        /// Draw what stands over the list: the folder or the path bar, and the hint.
        void drawHeading();

        /// Draw a walk's path bar: a button that goes up one folder, and the folder's path, which can be typed.
        void drawPathBar();

        /**
         * @brief Draw the entries in @p view, as tiles when @p picture is given and else as names.
         *
         * @param view    The entries the search shows, in list order.
         * @param picture Gives the picture of a listed path, or null.
         * @return What a double click did this frame.
         */
        ListClick drawList(const std::vector<int>& view, const PictureFn& picture);

        /// Draw the text that stands in place of an empty list.
        void drawNothingListed() const;

        /// Draw the entries in @p view as names.
        ListClick drawRows(const std::vector<int>& view);

        /**
         * @brief Draw the dialog's buttons.
         *
         * @return The picks on the frame they are confirmed.
         */
        std::optional<std::vector<std::string>> drawFooter(const std::vector<int>& chosen);

        /**
         * @brief Whether entry @p i can be picked.
         *
         * In a walk for files, a folder cannot.
         */
        bool pickable(int i) const;

        /// What pickOf gives for each of @p rows.
        std::vector<std::string> picksOf(const std::vector<int>& rows) const;

        /**
         * @brief Draw the entries in @p view as tiles.
         *
         * Asks @p picture for at most one new picture a frame.
         *
         * @param view    The entries the search shows, in list order.
         * @param picture Gives the picture of a listed path.
         * @return The entry double-clicked this frame, or -1.
         */
        int drawTiles(const std::vector<int>& view, const PictureFn& picture);

        /**
         * @brief The path that entry @p i stands for: relative to the project's root, or absolute in a walk.
         *
         * @param i An index into m_entries.
         * @return The path that draw() gives when the entry is picked.
         */
        std::string pickOf(int i) const;

        /**
         * @brief Change the selection for a click on an entry.
         *
         * With Options::many, Ctrl adds or removes it, and Shift selects up to it.
         *
         * @param shown   The entries the search shows, in list order.
         * @param clicked The entry clicked.
         */
        void click(const std::vector<int>& shown, int clicked);

    private:
        Options                  m_options;
        bool                     m_wantOpen   = false;
        char                     m_filter[64] = {};
        std::vector<int>         m_selected;            ///< Indexes into m_entries, in list order.
        int                      m_anchor     = -1;     ///< The last entry clicked without Shift, where a Shift selection starts.
        std::vector<std::string> m_entries;             ///< Paths relative to the project's root, or in a walk names inside m_folder.
        std::vector<int>         m_view;                ///< Indexes of the entries that the search shows, in list order.
        std::string              m_searched;            ///< The search that m_view was made for.
        std::vector<uint8_t>     m_pictured;            ///< For each entry, whether its picture was ready when last asked for.
        int                      m_askFrom    = 0;      ///< The first entry that may ask for a new picture this frame.
        ImGuiID                  m_row        = 0;      ///< The id of the folder button of the row that opened the picker, while it is open. 0 for none.

        std::filesystem::path       m_folder;
        size_t                      m_folders    = 0;      ///< How many entries, at the start of a walk's list, are folders.
        char                        m_typed[512] = {};     ///< The text in the path bar.
        bool                        m_typedWrong = false;  ///< Whether the path last confirmed in the path bar named no folder.
        std::unique_ptr<FilePicker> m_browser;             ///< The picker that an import's Browse... opens.
};

} // namespace Vkm::Engine
