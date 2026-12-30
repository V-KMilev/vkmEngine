#define VKM_LOG_CATEGORY "IO"

#include "io/whole_file_write.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <random>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "vkm_log/logger.h"
#include "vkm_platform/process/file_flush.h"
#include "vkm_platform/process/file_replace.h"
#include "vkm_platform/threading/thread_pool.h"

#include "io/project/tick_rate.h"

namespace Vkm::Engine {

namespace {

constexpr std::string_view TEMPORARY_EXTENSION = ".tmp";
constexpr std::string_view OURS                = ".vkm-";  ///< Begins the part that names the process, so no file of a person's own is taken for ours.

constexpr std::chrono::seconds COARSEST_STAMP{2};  ///< In what steps the coarsest file system counts the time of a file, which is FAT.

const std::filesystem::file_time_type BEGAN = std::filesystem::file_time_type::clock::now() - COARSEST_STAMP;  ///< No file that was written since this process began has an older stamp.

// The part of a temporary name that no other process has.
const std::string& processMark() {
    static const std::string s_mark = [] {
        char text[16];
        std::snprintf(text, sizeof(text), "%08x", static_cast<unsigned int>(std::random_device{}()));
        return std::string(OURS) + text;
    }();
    return s_mark;
}

// Whether an extension is @p start and then only characters of @p allowed, one at least.
bool consistsOf(const std::string& extension, std::string_view start, std::string_view allowed) {
    return extension.size() > start.size() && extension.compare(0, start.size(), start) == 0
        && extension.find_first_not_of(allowed, start.size()) == std::string::npos;
}

} // namespace

const std::chrono::milliseconds WholeFileWrite::PATIENCE =
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::duration<float>(Config::MAX_FRAME_ACCUMULATOR));

std::filesystem::path WholeFileWrite::temporaryFor(const std::filesystem::path& path) {
    static std::atomic<uint32_t> s_next{0};
    const std::string number = "." + std::to_string(s_next.fetch_add(1));
    return std::filesystem::path(path).concat(processMark()).concat(number).concat(TEMPORARY_EXTENSION);
}

std::error_code WholeFileWrite::putInPlace(const std::filesystem::path& made, const std::filesystem::path& path) {
    const std::error_code refused = Platform::replaceFile(made, path, PATIENCE);
    std::error_code ec;
    if (refused) std::filesystem::remove(made, ec);
    return refused;
}

std::error_code WholeFileWrite::copy(const std::filesystem::path& source, const std::filesystem::path& path) {
    const std::filesystem::path made = temporaryFor(path);
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::error_code refused;
    std::filesystem::copy_file(source, made, refused);
    if (!refused) refused = putInPlace(made, path);
    if (refused) std::filesystem::remove(made, ec);
    else         flushBehind(path);
    return refused;
}

void WholeFileWrite::flushBehind(const std::filesystem::path& path) {
    // On a worker, because it can take longer than many frames.
    Platform::addTask([path] { Platform::flushToDisk(path); });
}

bool WholeFileWrite::isLeftover(const std::filesystem::path& file) {
    // As temporaryFor() makes it: "<name>.vkm-<process>.<number>.tmp".
    const std::filesystem::path numbered = file.stem();
    const std::string number  = numbered.extension().string();
    const std::string process = numbered.stem().extension().string();
    const bool named = file.extension() == TEMPORARY_EXTENSION && consistsOf(number, ".", "0123456789")
        && process.size() == processMark().size() && consistsOf(process, OURS, "0123456789abcdef");
    if (!named || process == processMark()) return false;
    std::error_code ec;
    const std::filesystem::file_time_type written = std::filesystem::last_write_time(file, ec);
    return !ec && written < BEGAN;
}

void WholeFileWrite::removeLeftovers(const std::filesystem::path& dir, Walk walk) {
    for (const std::filesystem::path& file : listFiles(dir, walk).value_or(std::vector<std::filesystem::path>{})) {
        if (!isLeftover(file)) continue;
        std::error_code ec;
        if (std::filesystem::remove(file, ec)) LOG_INFO("Deleted '%s': a program ended before it was whole", file.string().c_str());
        else if (ec) LOG_WARNING("Could not delete '%s', which a program left half written: %s", file.string().c_str(), ec.message().c_str());
    }
}

WholeFileWrite::WholeFileWrite(const std::filesystem::path& path, std::ios::openmode mode, const char* what)
    : m_path(path)
    , m_temp(temporaryFor(path))
    , m_what(what)
{
    std::error_code ec;
    if (!path.parent_path().empty()) std::filesystem::create_directories(path.parent_path(), ec);
    m_out.open(m_temp, mode | std::ios::out | std::ios::trunc);
    if (!m_out) LOG_ERROR("%s '%s': cannot open for writing", m_what, m_path.string().c_str());
}

WholeFileWrite::~WholeFileWrite() {
    if (m_done) return;
    m_out.close();
    std::error_code ec;
    std::filesystem::remove(m_temp, ec);
}

bool WholeFileWrite::commit() {
    // A full disk may show only here.
    m_out.close();
    m_done = true;
    if (!m_out) {
        LOG_ERROR("%s '%s': write failed", m_what, m_path.string().c_str());
        std::error_code ec;
        std::filesystem::remove(m_temp, ec);
        return false;
    }
    const std::error_code refused = putInPlace(m_temp, m_path);
    if (refused) LOG_ERROR("%s '%s': cannot publish (%s)", m_what, m_path.string().c_str(), refused.message().c_str());
    return !refused;
}

} // namespace Vkm::Engine
