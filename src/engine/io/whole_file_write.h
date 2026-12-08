#pragma once

#include <filesystem>
#include <string_view>
#include <fstream>
#include <ios>

namespace Vkm::Engine {

/**
 * @brief Writes a file so that it is replaced as a whole or not at all.
 *
 * The data goes to a temporary file beside the target, which commit() renames. Without a commit the target stays as it was. Nothing is flushed to the disk, so a power cut can lose the new data. Of two writers of one file, the last to commit wins.
 */
class WholeFileWrite {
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
         * @brief Close the temporary file and rename it to the target.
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
         * @brief Whether a crashed write left @p file behind.
         *
         * @param file      Any path.
         * @param extension The targets' extension, e.g. ".vkmc".
         * @return True when it is the temporary file of such a target.
         */
        static bool isLeftover(const std::filesystem::path& file, std::string_view extension);

    private:
        std::filesystem::path m_path;
        std::filesystem::path m_temp;
        const char*           m_what;
        std::ofstream         m_out;
        bool                  m_done = false;  ///< Committed, or failed and removed.
};

} // namespace Vkm::Engine
