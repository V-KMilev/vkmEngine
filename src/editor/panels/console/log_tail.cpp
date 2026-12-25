#include "panels/console/log_tail.h"

#include <algorithm>
#include <fstream>
#include <optional>
#include <string_view>
#include <system_error>

#include "vkm_log/log_file.h"

namespace Vkm::Engine {

namespace {

constexpr std::uintmax_t MAX_READ = 1u << 20;  ///< In bytes, for one poll.

LogLine lineOf(std::string_view text) {
    const std::optional<Log::Line> line = Log::parseLine(text);
    return line ? LogLine{line->time, line->category, line->message, line->level} : LogLine{{}, {}, text};
}

} // namespace

void LogTail::open(const std::filesystem::path& path, std::uintmax_t offset) {
    m_path   = path;
    m_offset = offset;
    m_partial.clear();
    clear();
}

LogLine LogTail::line(size_t index) const {
    const Row& row = m_rows[index];
    LogLine line   = lineOf(std::string_view(m_text).substr(row.offset, row.length));
    line.repeats = row.repeats;
    return line;
}

bool LogTail::poll() {
    if (m_path.empty()) return false;
    std::error_code ec;
    const std::uintmax_t size = std::filesystem::file_size(m_path, ec);
    if (ec) return false;
    // A file that is shorter than before was started again.
    if (size < m_offset) {
        m_offset = 0;
        m_partial.clear();
    }
    if (size == m_offset) return false;

    const std::uintmax_t count = std::min(size - m_offset, MAX_READ);
    std::ifstream in(m_path, std::ios::binary);
    in.seekg(static_cast<std::streamoff>(m_offset));
    std::string chunk(static_cast<size_t>(count), '\0');
    in.read(chunk.data(), static_cast<std::streamsize>(count));
    chunk.resize(static_cast<size_t>(in.gcount()));
    m_offset += chunk.size();
    m_partial += chunk;

    bool any     = false;
    size_t start = 0;
    for (size_t end = m_partial.find('\n'); end != std::string::npos; end = m_partial.find('\n', start)) {
        std::string_view line(m_partial.data() + start, end - start);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const LogLine parsed = lineOf(line);
        any   = true;
        start = end + 1;
        // Counted and not added, so that the number of warnings is a number of lines and not of repeats.
        const LogLine last = m_rows.empty() ? LogLine{} : this->line(m_rows.size() - 1);
        if (!m_rows.empty() && last.level == parsed.level && last.category == parsed.category
            && last.text == parsed.text) {
            ++m_rows.back().repeats;
            continue;
        }
        m_rows.push_back({m_text.size(), static_cast<uint32_t>(line.size()), 1, parsed.level});
        m_text += line;
        ++m_counts[static_cast<size_t>(parsed.level)];
    }
    m_partial.erase(0, start);
    return any;
}

void LogTail::clear() {
    m_text.clear();
    m_rows.clear();
    m_counts.fill(0);
}

} // namespace Vkm::Engine
