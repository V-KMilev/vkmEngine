#define VKM_LOG_CATEGORY "IO"

#include "io/json/own_file.h"

#include <exception>
#include <fstream>
#include <system_error>

#include "vkm_log/logger.h"

#include "io/json/json_file.h"

namespace Vkm::Engine {

nlohmann::json readOwnFile(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return nlohmann::json::object();
    nlohmann::json doc;
    std::ifstream  in(path);
    try {
        in >> doc;
    } catch (const std::exception& e) {
        LOG_WARNING("'%s' cannot be read (%s); starting afresh", path.string().c_str(), e.what());
        return nlohmann::json::object();
    }
    if (!doc.is_object()) {
        LOG_WARNING("'%s' holds no object; starting afresh", path.string().c_str());
        return nlohmann::json::object();
    }
    return doc;
}

bool writeOwnFile(const std::filesystem::path& path, nlohmann::json doc) {
    return writeJsonFile(path, doc, "Player file");
}

} // namespace Vkm::Engine
