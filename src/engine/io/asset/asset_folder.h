#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

#include "resource/asset/texture_asset.h"
#include "resource/asset_type.h"

namespace Vkm::Engine {

/**
 * @brief What a file was like when it was last read.
 *
 * While its size and its time stay the same, it is not read again.
 */
struct FileStamp {
    uint64_t size = 0;
    int64_t  time = 0;  ///< Of the last write, in ticks of the file clock. It only means something on this machine.
    uint64_t hash = 0;  ///< Of the bytes.

    /**
     * @brief The stamp of a file as it is now.
     *
     * @param path Any path.
     * @return The stamp, or none when there is no file or it cannot be read.
     */
    static std::optional<FileStamp> of(const std::filesystem::path& path);
};

/**
 * @brief Whether a file still has the size and the write time of @p stamp.
 *
 * @param path  The file.
 * @param stamp Its stamp from before, or none when there was no file then.
 * @return True as well when there was no file and there still is none.
 */
bool isAsStamped(const std::filesystem::path& path, const std::optional<FileStamp>& stamp);

/**
 * @brief One row of a folder's table: the cooked file that serves an asset's name under one use, and the files that it was cooked from.
 */
struct TableRow {
    std::string              name;
    std::string              use;                        ///< As rowUse() writes it.
    AssetType                kind   = AssetType::Count;
    uint64_t                 cooked = 0;                 ///< The key of the cooked file (cookedKey(), AssetFolder::cookedFile).
    std::vector<std::string> inputs;                     ///< Every file that the cook read or looked for, as paths from the folder's root. A file that did not exist is listed too.
};

/**
 * @brief The key of the cooked file for a row: a hash of the cooker's version, the row's kind, part and use, and the bytes of its inputs.
 *
 * A file's name is not in it, so two files with the same bytes share one cooked file. A model's name is, because its parts refer to each other by name.
 *
 * @param row    Its `cooked` is not read.
 * @param stamps Of the inputs, by path from the folder's root. An input without a stamp counts as a file that does not exist.
 * @return The key.
 */
uint64_t cookedKey(const TableRow& row, const std::unordered_map<std::string, FileStamp>& stamps);

/**
 * @brief The TableRow::use of a mesh with lightmap coordinates (MeshAsset::lightmapUVs).
 *
 * The row of the same mesh without them has no use.
 */
inline constexpr const char* LIGHTMAP_USE = "lightmap";

/**
 * @brief The text that TableRow::use holds for an asset as its files give it.
 *
 * @param kind The kind of the asset.
 * @param use  How a texture is read.
 * @return @p use as text (TextureUse::spelled) for a texture, and an empty string for every other kind.
 */
std::string rowUse(AssetType kind, const TextureUse& use);

/**
 * @brief The use that a loaded @p asset is read under.
 *
 * Only a texture has one.
 */
template<typename Asset>
TextureUse useOf(const Asset& asset) {
    if constexpr (ASSET_TYPE<Asset> == AssetType::Texture) {
        return asset.use();
    } else {
        return {};
    }
}

/**
 * @brief A folder of assets: the files that people made, the cooked files, and the table that connects the two.
 *
 * An asset is found through the table alone.
 *
 * Any thread may call any function. Another process may cook into the same folder: a save keeps the rows it saved meanwhile.
 */
class AssetFolder {
    public:
        /**
         * @brief Make a folder whose asset names are paths from @p root.
         *
         * @param root   The folder that asset names start from.
         * @param cooked Where the cooked files and the table are. When it is empty, nothing is written or served.
         */
        AssetFolder(std::filesystem::path root, std::filesystem::path cooked);
        ~AssetFolder() = default;

        AssetFolder(const AssetFolder& other) = delete;
        AssetFolder& operator=(const AssetFolder& other) = delete;

        AssetFolder(AssetFolder && other) = delete;
        AssetFolder& operator=(AssetFolder && other) = delete;

    public:
        /**
         * @brief The folder of the open project.
         *
         * While none is open its paths are empty, and a save is refused.
         */
        static AssetFolder& project();

        /**
         * @brief The engine's own folder.
         *
         * Its table is read on the first call.
         */
        static AssetFolder& engine();

        /**
         * @brief Read the table from disk.
         *
         * For project(), this also takes the root that the project has now.
         *
         * A missing table, one of another version and one that cannot be read all give an empty table.
         */
        void open();

        /// The folder that asset names start from.
        std::filesystem::path root() const;

        /// The file at @p path, which is a path from the root.
        std::filesystem::path resolve(const std::string& path) const;

        /// The folder of the files that people made.
        std::filesystem::path assetsDir() const;

        /// The folder of the cooked files and the table.
        std::filesystem::path cookedDir() const;

        /// The cooked file with the key @p key: `<cooked>/<16 hex digits>.vkmc`.
        std::filesystem::path cookedFile(uint64_t key) const;

        /// The file of the table: `<cooked>/table`.
        std::filesystem::path tableFile() const;

        /// The file a process holds while it reads or writes the table or puts a cooked file in place, so that no other process does meanwhile: `<cooked>/table.lock`.
        std::filesystem::path claimFile() const;

        /**
         * @brief Find a row.
         *
         * @param name The name of an asset.
         * @param use  The use of the row (rowUse()).
         * @return A copy of the row, or none when there is none.
         */
        std::optional<TableRow> find(const std::string& name, const std::string& use) const;

        /// Whether there is a row for @p name, under any use.
        bool contains(const std::string& name) const;

        /// Whether one of the rows for @p name, under any use, has the cooked file @p cooked.
        bool serves(const std::string& name, uint64_t cooked) const;

        /// The name of every asset of @p kind that has a row, sorted, each once.
        std::vector<std::string> namesOf(AssetType kind) const;

        /// Every row, ordered by name and then by use.
        std::vector<TableRow> rows() const;

        /// Grows with every change of the rows.
        uint64_t revision() const;

        /// Grows when namesOf() may give other names, so not for one more use of an asset that has a row.
        uint64_t namesRevision() const;

        /**
         * @brief Whether the table was on disk when this folder last read or wrote it.
         *
         * Without one, a host that does not cook loads nothing here (loadsNothing).
         */
        bool hasTable() const;

        /**
         * @brief Whether the inputs of @p row as they are now still make its key (cookedKey()), and this build can read the cooked file.
         *
         * For a host that cooks.
         *
         * @param row A row of this folder.
         * @return True when the row can be used as it is.
         */
        bool isCurrent(const TableRow& row);

        /**
         * @brief Put a cooked file in place, unless another process has put the same file there meanwhile.
         *
         * That one stays, because Windows lets nobody open a file while it is replaced, and the other process may be about to load it.
         *
         * @param made The whole file, beside @p path. It is gone afterwards.
         * @param path Where it belongs, as cookedFile() gave it when the cook began.
         * @param kind The kind of the asset in it.
         * @return No error when the file is in place, and else why it is not.
         */
        std::error_code putCooked(
            const std::filesystem::path& made,
            const std::filesystem::path& path,
            AssetType kind
        );

        /**
         * @brief Put rows in the table, each in place of the one with the same name and use.
         *
         * @param rows   The rows that a cook made.
         * @param stamps The stamps of the files that the cook read, by path from the root. A file that did not exist has none.
         */
        void addRows(std::vector<TableRow> rows, const std::unordered_map<std::string, FileStamp>& stamps);

        /**
         * @brief Put in the table what a cook of a whole file made, and take out its other rows of no use and the failure noted for the file (fail()).
         *
         * A row with a use stays, but not that of a mesh that changed (LIGHTMAP_USE).
         *
         * @param file   The file that was cooked, as a path from the root.
         * @param rows   Every row that its cook made.
         * @param stamps As addRows() takes them.
         */
        void replaceFileRows(
            const std::string& file,
            std::vector<TableRow> rows,
            const std::unordered_map<std::string, FileStamp>& stamps
        );

        /**
         * @brief Note that a cook failed, and take the row of the same name and use out of the table.
         *
         * A cook that makes the row ends the note.
         *
         * @param row What was to be cooked, with its inputs and the key that they made (cookedKey()). A key of 0 means that the next cook is tried even if no input changes.
         */
        void fail(TableRow row);

        /**
         * @brief Whether a cook would only fail again, because the last one failed and none of its inputs has changed since.
         *
         * @param name The name of an asset, or of a file that was cooked whole.
         * @param use  The use of the row (rowUse()).
         * @return True when it would fail again.
         */
        bool failsStill(const std::string& name, const std::string& use);

        /**
         * @brief Whether the last cook of a whole file failed for some part of it, also in an earlier session.
         *
         * @param file The file, as a path from the root.
         * @return True when it should be cooked again, even if every row that it has is current.
         */
        bool isIncomplete(const std::string& file) const;

        /**
         * @brief The stamps of files as they are now.
         *
         * A file is read only when it has changed since its last stamp.
         *
         * @param files Paths from the root.
         * @return By path. A file that does not exist, or cannot be read, has none.
         */
        std::unordered_map<std::string, FileStamp> stampsNow(const std::vector<std::string>& files);

        /**
         * @brief Take out every row of a deleted file, and every row that was cooked from it.
         *
         * @param file The file, as a path from the root.
         * @return Whether any row or noted failure was taken out.
         */
        bool dropFile(const std::string& file);

        /**
         * @brief Update the table after a file was moved.
         *
         * The rows of a single asset are renamed. The rows of a model, and those of other files that were cooked from this one, are taken out and cooked again.
         *
         * @param from The old path, from the root.
         * @param to   The new path, from the root.
         */
        void moveFile(const std::string& from, const std::string& to);

        /**
         * @brief Copy a file to the same path in this folder, with its settings, its rows and their cooked files.
         *
         * A file that is already there is left alone, unless it is the start of the one in @p from and then nothing but zeros, as a copy that was stopped or a power cut leaves it. That one is copied again.
         *
         * @param from The folder to copy from.
         * @param file The path from both roots.
         * @return Whether this folder has the file now. False is logged, with the reason.
         */
        bool copyFileFrom(AssetFolder& from, const std::string& file);

        /**
         * @brief Write the table, if it lacks a change, as a whole or not at all.
         *
         * What another process saved since this folder last read or wrote the table is taken first, except where this folder changed the same row since. No other process that saves reads or writes the table meanwhile.
         *
         * @return False, after logging why, when it could not be written.
         */
        bool save();

        /**
         * @brief save(), unless no row, no failure and no stamp changed since the last save, also one that failed.
         *
         * So a table that cannot be written is tried, and logged, once for each change and not at every look. Whoever closes the folder calls save(), which tries it once more.
         *
         * No change of the rows saves them, because the table is written as a whole. Whoever makes the changes calls this after the last.
         */
        void saveChanges();

        /**
         * @brief Write rows as a table without stamps, such as a game's package holds.
         *
         * @param rows The rows, in this order.
         * @param path The file to write.
         * @return False, after logging why, when it could not be written.
         */
        static bool writeTable(const std::vector<TableRow>& rows, const std::filesystem::path& path);

        /**
         * @brief Delete every cooked file that no row names, and what a killed cook left behind.
         *
         * Only for the host that cooks into the folder.
         *
         * A row another process saved names its file too, and a file written since the table was last saved is left, as another process may be about to name it.
         *
         * @return How many files were deleted.
         */
        size_t removeUnnamedCooked() const;

    private:
        using RowKey = std::pair<std::string, std::string>;  ///< The name and the use.

        /// How the table on disk stands against this folder.
        enum class Table : uint8_t {
            Saved,    ///< It has every change.
            Changed,  ///< It lacks one that no save has tried to write.
            Refused   ///< It lacks one, and the last save failed.
        };

    private:
        /// contains() for a caller that holds m_lock.
        bool hasRow(const std::string& name) const;

        /**
         * @brief Note that the rows changed, but not the names in them.
         *
         * The caller holds m_lock.
         */
        void rowsChanged();

        /// rowsChanged() for a change that may have brought a name or taken one away.
        void namesChanged();

        /// The key that the inputs of @p row make as they are now.
        uint64_t keyNow(const TableRow& row) { return cookedKey(row, stampsNow(row.inputs)); }

        /**
         * @brief The stamp of @p input as it is now, or none when it cannot be read.
         *
         * The bytes are read only when the size or the time has changed.
         */
        std::optional<FileStamp> stampNow(const std::string& input);

        /**
         * @brief Merge in what another process saved since this folder last read or wrote the table (save()).
         *
         * The caller holds the table's claim and m_saving.
         */
        void mergeSaved();

        /**
         * @brief Read the table at tableFile().
         *
         * All three stay empty when it cannot be read, which is logged.
         */
        void readTable(
            std::map<RowKey, TableRow>& rows,
            std::map<RowKey, TableRow>& failed,
            std::unordered_map<std::string, FileStamp>& stamps
        ) const;

    private:
        std::filesystem::path                      m_root;
        std::filesystem::path                      m_cooked;
        std::map<RowKey, TableRow>                 m_rows;
        std::map<RowKey, TableRow>                 m_failed;                 ///< What the last cook could not make (fail()).
        std::unordered_map<std::string, FileStamp> m_stamps;                 ///< The last stamp taken of each file, by its path from the root. It can be newer than the cook of a row.
        uint64_t                                   m_revision      = 0;
        uint64_t                                   m_namesRevision = 0;
        Table                                      m_table         = Table::Saved;
        mutable std::shared_mutex                  m_lock;
        std::mutex                                 m_saving;                 ///< Held during a save, so that two saves write in the order in which they read the rows. Held while a cooked file is put in place too, so that one thread at a time waits for the claim.
        std::map<RowKey, TableRow>                 m_savedRows;              ///< m_rows as the table on disk held them when this folder last read or wrote it.
        std::map<RowKey, TableRow>                 m_savedFailed;            ///< The same of m_failed.
        std::optional<uint64_t>                    m_savedTable;             ///< The hash of the table file's bytes then, or none when there was none.
};

} // namespace Vkm::Engine
