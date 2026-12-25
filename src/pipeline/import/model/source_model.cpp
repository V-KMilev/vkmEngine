#define VKM_LOG_CATEGORY "IMPORT"

#include "import/model/source_model.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <future>
#include <mutex>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "vkm_log/logger.h"

#include "base/profiler.h"
#include "base/utf8.h"
#include "io/asset/asset_names.h"
#include "import/model/gltf_reader.h"
#include "import/model/ufbx_reader.h"

namespace Vkm::Engine {

namespace {

bool isGltf(const std::filesystem::path& path) {
    const std::string extension = lowercaseExtension(path);
    return extension == ".gltf" || extension == ".glb";
}

std::unique_ptr<SourceModel> parseModel(const std::string& path, const std::string& ref) {
    PROFILE_SCOPE("ModelParse");
    return isGltf(path) ? ModelReaders::parseGltf(path, ref) : ModelReaders::parseUfbx(path, ref);
}

} // namespace

bool isSeenThrough(float opacity) {
    return std::lround(opacity * 255.0f) < 255;
}

std::vector<std::filesystem::path> filesNamedBy(const std::filesystem::path& path, ModelFiles which) {
    const std::vector<std::filesystem::path> named = isGltf(path)
        ? ModelReaders::filesNamedByGltf(path, which)
        : ModelReaders::filesNamedByUfbx(path, which);

    std::vector<std::filesystem::path> files{path};
    for (const std::filesystem::path& file : named) {
        const std::filesystem::path normal = file.lexically_normal();
        if (std::find(files.begin(), files.end(), normal) == files.end()) files.push_back(normal);
    }
    return files;
}

namespace {

// When it throws, files holds those stamped so far.
void stampFiles(const std::filesystem::path& path, std::vector<SourceFile>& files) {
    // Stamped before it is read for the names, or a save in between goes unnoticed.
    files.push_back({path, FileStamp::of(path)});
    const std::vector<std::filesystem::path> named = filesNamedBy(path, ModelFiles::Read);
    for (size_t i = 1; i < named.size(); ++i) files.push_back({named[i], FileStamp::of(named[i])});
}

void warnOfMissing(const std::vector<SourceFile>& files, const std::string& ref) {
    for (size_t i = 1; i < files.size(); ++i) {
        if (files[i].stamp) continue;
        LOG_WARNING(
            "Model '%s' names a file that is not there: %s",
            ref.c_str(),
            Utf8::mended(files[i].path.string()).c_str()
        );
    }
}

bool haveUtf8Names(const std::vector<SourceFile>& files, const std::string& ref) {
    const std::filesystem::path folder = files.front().path.lexically_normal().parent_path();
    for (const SourceFile& file : files) {
        // The path of the project itself does not matter.
        const std::string name = file.path.lexically_normal().lexically_relative(folder).generic_string();
        if (Utf8::isValid(name)) continue;
        LOG_ERROR(
            "Model load failed '%s': it reads '%s', whose name is not UTF-8; rename that file and name it so "
            "in the model",
            ref.c_str(),
            Utf8::mended(name).c_str()
        );
        return false;
    }
    return true;
}

bool areAsStamped(const std::vector<SourceFile>& files) {
    return std::all_of(files.begin(), files.end(), [](const SourceFile& file) {
        return isAsStamped(file.path, file.stamp);
    });
}

// Each entry holds a future, so that a thread can wait for another one that is parsing the same file.
class ModelCache {
    public:
        ModelCache() = default;
        ~ModelCache() = default;

        ModelCache(const ModelCache& other) = delete;
        ModelCache& operator=(const ModelCache& other) = delete;

        ModelCache(ModelCache && other) = delete;
        ModelCache& operator=(ModelCache && other) = delete;

    public:
        ModelParse get(const std::string& path, const std::string& ref) {
            std::error_code ec;
            const auto canonicalPath    = std::filesystem::weakly_canonical(path, ec);
            const std::string canonical = ec ? path : canonicalPath.string();

            std::promise<ModelParse> promise;
            uint64_t ticket = 0;
            while (ticket == 0) {
                // The files are checked without the lock. An entry without files is still being parsed, so this thread waits for it.
                const std::optional<Entry> entry = find(canonical);
                if (entry && (entry->files.empty() || areAsStamped(entry->files))) {
                    toFront(entry->ticket);
                    return entry->parse.get();
                }
                ticket = claim(canonical, entry ? entry->ticket : 0, promise);
            }

            ModelParse parse;
            try {
                // Before the parsing, so that a file that is written meanwhile does not count as new with its old content.
                stampFiles(path, parse.files);
                warnOfMissing(parse.files, ref);
                if (haveUtf8Names(parse.files, ref)) parse.model = parseModel(path, ref);
            } catch (const std::exception& e) {
                LOG_ERROR(
                    "Model load failed '%s': its parse ended in an exception: %s",
                    ref.c_str(),
                    e.what()
                );
            }

            if (!parse.model) {
                forget(ticket);
            } else {
                const std::lock_guard<std::mutex> lock(m_mutex);
                for (Entry& entry : m_entries) {
                    if (entry.ticket == ticket) entry.files = parse.files;
                }
            }
            promise.set_value(parse);
            return parse;
        }

    private:
        struct Entry {
            std::string                    path;
            std::vector<SourceFile>        files;  ///< The files of the parse. Empty while it runs.
            uint64_t                       ticket = 0;
            std::shared_future<ModelParse> parse;
        };

        static constexpr size_t MAX_CACHED = 8;  ///< The most files that are kept.

    private:
        std::optional<Entry> find(const std::string& canonical) {
            const std::lock_guard<std::mutex> lock(m_mutex);
            const auto it = std::find_if(
                m_entries.begin(),
                m_entries.end(),
                [&](const Entry& e) { return e.path == canonical; }
            );
            if (it == m_entries.end()) return std::nullopt;
            return *it;
        }

        void toFront(uint64_t ticket) {
            const std::lock_guard<std::mutex> lock(m_mutex);
            const auto it = std::find_if(
                m_entries.begin(),
                m_entries.end(),
                [&](const Entry& e) { return e.ticket == ticket; }
            );
            if (it != m_entries.end()) std::rotate(m_entries.begin(), it, it + 1);
        }

        uint64_t claim(const std::string& canonical, uint64_t seen, std::promise<ModelParse>& promise) {
            const std::lock_guard<std::mutex> lock(m_mutex);
            const auto it = std::find_if(
                m_entries.begin(),
                m_entries.end(),
                [&](const Entry& e) { return e.path == canonical; }
            );
            if ((it != m_entries.end() ? it->ticket : 0) != seen) return 0;
            if (it != m_entries.end()) m_entries.erase(it);
            const uint64_t ticket = ++m_lastTicket;
            Entry entry{canonical, {}, ticket, promise.get_future().share()};
            m_entries.insert(m_entries.begin(), std::move(entry));
            if (m_entries.size() > MAX_CACHED) {
                m_entries.erase(m_entries.begin() + MAX_CACHED, m_entries.end());
            }
            return ticket;
        }

        // A file that could not be parsed is not kept, so the next request tries again.
        void forget(uint64_t ticket) {
            const std::lock_guard<std::mutex> lock(m_mutex);
            const auto finished = std::remove_if(
                m_entries.begin(),
                m_entries.end(),
                [&](const Entry& e) { return e.ticket == ticket; }
            );
            m_entries.erase(finished, m_entries.end());
        }

    private:
        std::vector<Entry> m_entries;
        uint64_t           m_lastTicket = 0;
        std::mutex         m_mutex;
};

} // namespace

ModelParse parseSourceModel(const std::string& path, const std::string& ref) {
    static ModelCache s_cache;
    return s_cache.get(path, ref);
}

std::shared_ptr<const SourceModel> loadSourceModel(const std::string& path, const std::string& ref) {
    return parseSourceModel(path, ref).model;
}

} // namespace Vkm::Engine
