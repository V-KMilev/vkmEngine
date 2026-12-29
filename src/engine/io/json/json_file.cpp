#define VKM_LOG_CATEGORY "IO"

#include "io/json/json_file.h"

#include <charconv>
#include <cmath>
#include <cstddef>
#include <exception>
#include <fstream>
#include <ios>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"

#include "io/json/json_number.h"
#include "io/whole_file_write.h"

namespace Vkm::Engine {

namespace {

void tidySubtree(nlohmann::json& node, const char* what, std::string& path) {
    if (node.is_object()) {
        const std::size_t parent = path.size();
        for (auto& field : node.items()) {
            path += '/';
            path += field.key();
            tidySubtree(field.value(), what, path);
            path.resize(parent);
        }
        return;
    }
    if (node.is_array()) {
        const std::size_t parent = path.size();
        for (std::size_t i = 0; i < node.size(); ++i) {
            path += '/';
            path += std::to_string(i);
            tidySubtree(node[i], what, path);
            path.resize(parent);
        }
        return;
    }
    if (!node.is_number_float()) return;

    const double value = node.get<double>();
    if (!std::isfinite(value)) {
        LOG_WARNING("%s: %s is not a finite number; written as 0", what, path.c_str());
        node = 0.0;
        return;
    }
    const auto single = static_cast<float>(value);
    if (static_cast<double>(single) != value) return;
    char shortest[32];
    const std::to_chars_result written = std::to_chars(shortest, shortest + sizeof(shortest) - 1, single);
    *written.ptr = '\0';
    // Unlike strtod, from_chars ignores the host's locale.
    double tidy = 0.0;
    const std::from_chars_result read = std::from_chars(shortest, written.ptr, tidy);
    if (read.ec == std::errc{} && read.ptr == written.ptr) node = tidy;
}

std::optional<std::string> fileText(
    nlohmann::json& doc,
    const std::filesystem::path& path,
    const char* what
) {
    tidyNumbers(doc, what);
    try {
        return doc.dump(2) + '\n';
    } catch (const nlohmann::json::exception& e) {
        LOG_ERROR("%s: cannot write '%s': %s", what, path.string().c_str(), e.what());
        return std::nullopt;
    }
}

bool writeText(const std::filesystem::path& path, const std::string& text, const char* what) {
    // Binary, because a text stream writes CRLF on Windows and fileEquals would never match.
    WholeFileWrite file(path, std::ios::binary, what);
    if (!file) return false;
    file.stream() << text;
    return file.commit();
}

bool fileEquals(const std::filesystem::path& path, const std::string& text) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::string held(text.size() + 1, '\0');
    in.read(held.data(), static_cast<std::streamsize>(held.size()));
    return static_cast<std::size_t>(in.gcount()) == text.size() && held.compare(0, text.size(), text) == 0;
}

} // namespace

nlohmann::json parseJson(std::string_view text) {
    return nlohmann::json::parse(text);
}

bool readJsonFile(const std::filesystem::path& path, nlohmann::json& out, const char* what) {
    std::ifstream in(path);
    if (!in) {
        LOG_ERROR("%s: cannot open '%s'", what, path.string().c_str());
        return false;
    }
    // An exception would leave half a document in `out`.
    nlohmann::json read;
    try {
        in >> read;
    } catch (const std::exception& e) {
        LOG_ERROR("%s: malformed JSON in '%s': %s", what, path.string().c_str(), e.what());
        return false;
    }
    out = std::move(read);
    return true;
}

bool readForWrite(const std::filesystem::path& path, nlohmann::json& out, const char* what) {
    std::error_code ec;
    out = nlohmann::json::object();
    if (!std::filesystem::exists(path, ec)) return true;
    if (readJsonFile(path, out, what) && out.is_object()) return true;
    LOG_ERROR("'%s' does not read as a JSON object; not written over, so mend it by hand", path.string().c_str());
    return false;
}

bool readsFormatVersion(const nlohmann::json& doc, int newest, const char* what, const char* source) {
    const auto found  = doc.find("version");
    const bool whole  = found != doc.end() && found->is_number_integer() && fitsIn<int>(*found);
    const int version = whole ? found->get<int>() : 0;
    if (version <= 0) {
        LOG_ERROR("%s '%s' has no valid 'version'; refusing to load", what, source);
        return false;
    }
    if (version > newest) {
        LOG_ERROR(
            "%s '%s' is version %d, newer than this build reads (%d); refusing to load",
            what,
            source,
            version,
            newest
        );
        return false;
    }
    return true;
}

void tidyNumbers(nlohmann::json& doc, const char* what) {
    std::string path;
    tidySubtree(doc, what, path);
}

bool writeJsonFile(const std::filesystem::path& path, nlohmann::json& doc, const char* what) {
    const std::optional<std::string> text = fileText(doc, path, what);
    if (!text || !writeText(path, *text, what)) return false;
    WholeFileWrite::flushBehind(path);
    return true;
}

bool writeJsonFileIfChanged(const std::filesystem::path& path, nlohmann::json& doc, const char* what) {
    const std::optional<std::string> text = fileText(doc, path, what);
    return text && (fileEquals(path, *text) || writeText(path, *text, what));
}

} // namespace Vkm::Engine
