#define VKM_LOG_CATEGORY "IO"

#include "io/list_files.h"

#include <algorithm>
#include <mutex>
#include <set>
#include <string>
#include <system_error>
#include <type_traits>
#include <utility>

#include "vkm_log/logger.h"

#include "base/utf8.h"

namespace Vkm::Engine {

namespace {

bool hasUtf8Name(const std::filesystem::path& path) {
    std::string shown = "a name of no text";
    try {
        const std::string name = path.filename().string();
        if (Utf8::isValid(name)) return true;
        shown = Utf8::mended(name);
    } catch (const std::system_error&) {
        // A Windows name can hold half of a surrogate pair.
    }
    static std::mutex                      s_lock;
    static std::set<std::filesystem::path> s_said;
    const std::lock_guard<std::mutex> lock(s_lock);
    if (s_said.insert(path).second) {
        LOG_WARNING(
            "'%s' in %s is left out: its name is not UTF-8, so nothing can name it; rename it",
            shown.c_str(),
            path.parent_path().string().c_str()
        );
    }
    return false;
}

template<typename Iterator>
std::error_code collect(
    const std::filesystem::path& dir,
    bool (*wanted)(const std::filesystem::directory_entry&, std::error_code&),
    std::vector<std::filesystem::path>& found
) {
    std::error_code ec;
    // A range-for would throw when a step fails.
    for (Iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        // Apart from the walk's, so that an entry that cannot be read is skipped.
        std::error_code entry;
        if (hasUtf8Name(it->path())) {
            if (wanted(*it, entry)) found.push_back(it->path());
        } else if constexpr (std::is_same_v<Iterator, std::filesystem::recursive_directory_iterator>) {
            it.disable_recursion_pending();
        }
    }
    return ec;
}

bool isFile(const std::filesystem::directory_entry& entry, std::error_code& ec) {
    return entry.is_regular_file(ec);
}

bool isFolder(const std::filesystem::directory_entry& entry, std::error_code& ec) {
    return entry.is_directory(ec);
}

std::optional<std::vector<std::filesystem::path>> walked(
    const std::filesystem::path& dir,
    std::error_code ec,
    std::vector<std::filesystem::path> found
) {
    if (ec && ec != std::errc::no_such_file_or_directory) {
        LOG_ERROR("Could not read '%s': %s", dir.string().c_str(), ec.message().c_str());
        return std::nullopt;
    }
    std::sort(found.begin(), found.end());
    return found;
}

} // namespace

std::optional<std::vector<std::filesystem::path>> listFiles(const std::filesystem::path& dir, Walk walk) {
    std::vector<std::filesystem::path> files;
    const std::error_code ec = walk == Walk::Tree
        ? collect<std::filesystem::recursive_directory_iterator>(dir, isFile, files)
        : collect<std::filesystem::directory_iterator>(dir, isFile, files);
    return walked(dir, ec, std::move(files));
}

std::optional<std::vector<std::filesystem::path>> listFolders(const std::filesystem::path& dir) {
    std::vector<std::filesystem::path> folders;
    const std::error_code ec = collect<std::filesystem::directory_iterator>(dir, isFolder, folders);
    return walked(dir, ec, std::move(folders));
}

} // namespace Vkm::Engine
