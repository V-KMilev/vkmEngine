#define VKM_LOG_CATEGORY "IO"

#include "io/json/own_file.h"

#include <exception>
#include <fstream>
#include <string>
#include <system_error>

#include "vkm_log/logger.h"
#include "vkm_platform/process/file_flush.h"
#include "vkm_platform/process/file_replace.h"
#include "vkm_platform/threading/thread_pool.h"

#include "io/json/json_file.h"
#include "io/whole_file_write.h"

namespace Vkm::Engine {

namespace {

// Empty when the file gave an object, or else what is wrong with it. It leaves the file closed, because Windows renames none that is open.
std::string readObject(const std::filesystem::path& path, nlohmann::json& doc) {
    std::ifstream in(path);
    try {
        in >> doc;
    } catch (const std::exception& e) {
        return e.what();
    }
    return doc.is_object() ? "" : "it holds no object";
}

// Its new name, or empty when it stays where it is, as a folder in the file's place does.
std::string setAside(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) return {};
    std::filesystem::path aside = path;
    aside += ".damaged";
    return Platform::replaceFile(path, aside, WholeFileWrite::PATIENCE) ? std::string() : aside.string();
}

} // namespace

nlohmann::json readOwnFile(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return nlohmann::json::object();
    nlohmann::json doc;
    const std::string wrong = readObject(path, doc);
    if (wrong.empty()) return doc;

    // The next write would wipe what it held.
    const std::string aside = setAside(path);
    const std::string kept  = aside.empty() ? "" : ", and what it held is in '" + aside + "'";
    LOG_WARNING("'%s' cannot be read (%s); starting afresh%s", path.string().c_str(), wrong.c_str(), kept.c_str());
    return nlohmann::json::object();
}

bool writeOwnFile(const std::filesystem::path& path, nlohmann::json doc) {
    if (!writeJsonFile(path, doc, "Player file")) return false;
    // The system may keep a new file in memory alone for long after this. A worker flushes it, because that can take longer than many frames.
    Platform::addTask([path] { Platform::flushToDisk(path); });
    return true;
}

} // namespace Vkm::Engine
