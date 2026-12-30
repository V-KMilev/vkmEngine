#pragma once

#include <chrono>
#include <filesystem>
#include <fstream>
#include <ios>
#include <system_error>

#include "io/list_files.h"

namespace Vkm::Engine {

/**
 * @brief Writes a file so that it is replaced as a whole or not at all.
 *
 * The data goes to a temporary file beside the target, which commit() renames. Without a commit the target stays as it was. The system may keep the new data in memory for a while, and a power cut then takes it (flushBehind). Of two writers of one file, the last to commit wins.
 */
class WholeFileWrite {
    public:
        static const std::chrono::milliseconds PATIENCE;  ///< How long a rename that Windows refuses is tried again, because another program has the file open. The longest frame that the game's clock makes up for, as a save may be made in a frame.

    public:
        /**
         * @brief Open a temporary file beside @p path.
         *
         * Missing folders are created.
         *
         * @param path The target.
         * @param mode Added to `out | trunc`, e.g. std::ios::binary.
         * @param what What the file is, for the log. Not copied.
         */
        WholeFileWrite(const std::filesystem::path& path, std::ios::openmode mode, const char* what);
        ~WholeFileWrite();

        WholeFileWrite(const WholeFileWrite& other) = delete;
        WholeFileWrite& operator=(const WholeFileWrite& other) = delete;

        WholeFileWrite(WholeFileWrite && other) = delete;
        WholeFileWrite& operator=(WholeFileWrite && other) = delete;

    public:
        /// The stream that takes the data.
        std::ofstream& stream() { return m_out; }

        /// False when the temporary file could not be opened, or a write failed.
        explicit operator bool() const { return static_cast<bool>(m_out); }

        /**
         * @brief Close the temporary file and rename it to the target (putInPlace).
         *
         * @return False, after logging why, when a write, the close or the rename failed.
         */
        bool commit();

        /**
         * @brief A name beside @p path that no other thread or process uses.
         *
         * isLeftover() recognizes it.
         *
         * @param path The target.
         * @return The path of the temporary file. Nothing is created.
         */
        static std::filesystem::path temporaryFor(const std::filesystem::path& path);

        /**
         * @brief Rename a file made under a temporaryFor() name to the target.
         *
         * Windows refuses it while another program has one of the two open. It is then tried again for at most PATIENCE.
         *
         * @param made The whole file. It is gone afterwards.
         * @param path The target.
         * @return No error when the file is in place, and else why it is not (Platform::replaceFile). The old file then stays.
         */
        static std::error_code putInPlace(const std::filesystem::path& made, const std::filesystem::path& path);

        /**
         * @brief Copy a file so that the copy is there as a whole or not at all.
         *
         * Missing folders are created. The copy is then on its way to the disk (flushBehind).
         *
         * @param source The file to copy.
         * @param path   The copy. A file of this name is replaced.
         * @return No error when the copy is in place, and else why it is not. Nothing is left of it then.
         */
        static std::error_code copy(const std::filesystem::path& source, const std::filesystem::path& path);

        /**
         * @brief Have a worker wait until the disk holds a file that was just put in place, so that a power cut a moment later leaves it whole (Platform::flushToDisk).
         *
         * For what a person made. It is not worth the wait for what can be made again, such as a cooked file.
         *
         * @param path The file.
         */
        static void flushBehind(const std::filesystem::path& path);

        /**
         * @brief Whether a killed write or copy left @p file behind.
         *
         * @param file Any path.
         * @return True for a name as temporaryFor() makes it, unless this process made it or its stamp is no older than two seconds before this process began. Another process may still be at work on such a file, and a file system may stamp it that much too early.
         */
        static bool isLeftover(const std::filesystem::path& file);

        /**
         * @brief Delete what killed writes and copies left in a folder (isLeftover).
         *
         * @param dir  One that does not exist holds none.
         * @param walk How deep to look.
         */
        static void removeLeftovers(const std::filesystem::path& dir, Walk walk);

    private:
        std::filesystem::path m_path;
        std::filesystem::path m_temp;
        const char*           m_what;
        std::ofstream         m_out;
        bool                  m_done = false;  ///< Committed, or failed and removed.
};

} // namespace Vkm::Engine
