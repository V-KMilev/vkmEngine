#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "vkm_log/logger.h"

namespace Vkm::Engine {

/**
 * @brief One line of the log, split into its parts by Log::parseLine.
 *
 * Its text stands until the next LogTail::poll.
 */
struct LogLine {
    std::string_view time;                        ///< As in the file: "YYYY-MM-DD HH:MM:SS.mmm".
    std::string_view category;                    ///< Empty when the line has none.
    std::string_view text;                        ///< The message. For a line that vkmLog did not write, the whole line.
    Log::Level       level   = Log::Level::Info;
    uint32_t         repeats = 1;                 ///< How many times in a row the same line was logged.
};

/**
 * @brief Reads the log file as it grows, and holds every line that this run wrote.
 */
class LogTail {
    public:
        LogTail() = default;
        ~LogTail() = default;

        LogTail(const LogTail& other) = delete;
        LogTail& operator=(const LogTail& other) = delete;

        LogTail(LogTail && other) = delete;
        LogTail& operator=(LogTail && other) = delete;

    public:
        /**
         * @brief Start to read the file at @p path from @p offset.
         *
         * All lines held before are dropped.
         *
         * @param path   The log file.
         * @param offset In bytes from the start of the file: where the lines of this run begin.
         */
        void open(const std::filesystem::path& path, std::uintmax_t offset);

        /**
         * @brief Read the lines that were written since the last call.
         *
         * One call reads a limited number of bytes.
         *
         * @return Whether any new line was read.
         */
        bool poll();

        /**
         * @brief Drop all lines that are held.
         *
         * Lines that are written later are still read.
         */
        void clear();

    public:
        size_t size() const { return m_rows.size(); }

        /// The line at @p index, the oldest first.
        LogLine line(size_t index) const;

        /// The level of the line at @p index.
        Log::Level level(size_t index) const { return m_rows[index].level; }

        /// How many of the lines that are held have each level.
        const std::array<size_t, static_cast<size_t>(Log::Level::Count)>& counts() const { return m_counts; }

        const std::filesystem::path& path() const { return m_path; }

    private:
        /// Where a line is in m_text.
        struct Row {
            size_t     offset  = 0;
            uint32_t   length  = 0;
            uint32_t   repeats = 1;  ///< LogLine::repeats.
            Log::Level level   = Log::Level::Info;
        };

    private:
        std::filesystem::path m_path;
        std::uintmax_t        m_offset = 0;
        std::string           m_partial;  ///< The text read after the last newline.
        std::string           m_text;     ///< The lines, one after another.
        std::vector<Row>      m_rows;
        std::array<size_t, static_cast<size_t>(Log::Level::Count)> m_counts{};
};

} // namespace Vkm::Engine
