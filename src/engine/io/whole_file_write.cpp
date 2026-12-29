#define VKM_LOG_CATEGORY "IO"

#include "io/whole_file_write.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <random>
#include <string>
#include <system_error>

#include "vkm_log/logger.h"
#include "vkm_platform/process/file_replace.h"

#include "io/project/tick_rate.h"

namespace Vkm::Engine {

namespace {

constexpr std::string_view TEMPORARY_EXTENSION = ".tmp";

} // namespace

const std::chrono::milliseconds WholeFileWrite::PATIENCE =
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::duration<float>(Config::MAX_FRAME_ACCUMULATOR));

std::filesystem::path WholeFileWrite::temporaryFor(const std::filesystem::path& path) {
    static const uint32_t s_process = std::random_device{}();
    static std::atomic<uint32_t> s_next{0};
    char suffix[32];
    std::snprintf(suffix, sizeof(suffix), ".%08x.%u", s_process, s_next.fetch_add(1));
    return std::filesystem::path(path).concat(suffix).concat(TEMPORARY_EXTENSION);
}

std::error_code WholeFileWrite::putInPlace(const std::filesystem::path& made, const std::filesystem::path& path) {
    const std::error_code refused = Platform::replaceFile(made, path, PATIENCE);
    std::error_code ec;
    if (refused) std::filesystem::remove(made, ec);
    return refused;
}

bool WholeFileWrite::isLeftover(const std::filesystem::path& file, std::string_view extension) {
    const std::string name = file.filename().string();
    return file.extension() == TEMPORARY_EXTENSION
        && name.find(std::string(extension) + ".") != std::string::npos;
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
