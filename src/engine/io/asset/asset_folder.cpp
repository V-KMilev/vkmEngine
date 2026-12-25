#define VKM_LOG_CATEGORY "IO"

#include "io/asset/asset_folder.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <mutex>
#include <set>
#include <system_error>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"
#include "vkm_platform/process/file_lock.h"

#include "base/fnv1a.h"
#include "base/reflect/enum_names.h"
#include "io/asset/asset_loader.h"
#include "io/asset/asset_names.h"
#include "io/asset/cooked/asset_cook.h"
#include "io/json/json_file.h"
#include "io/list_files.h"
#include "io/project/roots.h"
#include "io/whole_file_write.h"
#include "resource/asset/texture_asset.h"

namespace Vkm::Engine {

namespace {

constexpr int TABLE_VERSION = 1;

constexpr const char*      TABLE_FILE       = "table";
constexpr const char*      CLAIM_FILE       = "table.lock";
constexpr std::string_view COOKED_EXTENSION = ".vkmc";

std::string hex(uint64_t value) {
    std::array<char, 17> text{};
    std::snprintf(text.data(), text.size(), "%016llx", static_cast<unsigned long long>(value));
    return text.data();
}

bool fromHex(const std::string& text, uint64_t& value) {
    if (text.size() != 16 || text.find_first_not_of("0123456789abcdef") != std::string::npos) return false;
    value = std::stoull(text, nullptr, 16);
    return true;
}

nlohmann::json rowJson(const TableRow& row, bool withInputs) {
    nlohmann::json json = {
        {"name",   row.name},
        {"kind",   Reflect::enumName(row.kind)},
        {"cooked", hex(row.cooked)},
    };
    if (!row.use.empty()) json["use"] = row.use;
    if (withInputs) json["inputs"] = row.inputs;
    return json;
}

std::optional<TableRow> rowFrom(const nlohmann::json& json) {
    TableRow row;
    if (!json.is_object()) return std::nullopt;
    row.name = json.value("name", std::string{});
    row.use  = json.value("use", std::string{});
    if (row.name.empty() || !Reflect::enumFromNameChecked(json.value("kind", std::string{}), row.kind)
        || !fromHex(json.value("cooked", std::string{}), row.cooked)) {
        return std::nullopt;
    }
    row.inputs = json.value("inputs", std::vector<std::string>{});
    return row;
}

bool readsInput(const TableRow& row, const std::string& file) {
    return std::find(row.inputs.begin(), row.inputs.end(), file) != row.inputs.end();
}

bool sameRow(const TableRow& a, const TableRow& b) {
    return a.name == b.name && a.use == b.use && a.kind == b.kind && a.cooked == b.cooked && a.inputs == b.inputs;
}

template<typename Rows>
Rows merged(const Rows& mine, const Rows& base, Rows theirs) {
    for (const auto& [key, row] : mine) {
        const auto was = base.find(key);
        if (was == base.end() || !sameRow(was->second, row)) theirs[key] = row;
    }
    for (const auto& [key, row] : base) {
        if (mine.count(key) == 0) theirs.erase(key);
    }
    return theirs;
}

// Waits while another holds it. None for a folder this process cannot write, and none where the file system takes no lock, which FileLock logs.
std::optional<Platform::FileLock> claimTable(const std::filesystem::path& file) {
    if (file.empty()) return std::nullopt;
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    if (!std::ofstream(file, std::ios::app)) return std::nullopt;
    Platform::FileLock claim = Platform::FileLock::wait(file);
    if (!claim.held()) return std::nullopt;
    return claim;
}

template<typename Rows, typename Which>
bool eraseWhere(Rows& rows, Which&& which) {
    const size_t before = rows.size();
    for (auto it = rows.begin(); it != rows.end();) {
        it = which(it->second) ? rows.erase(it) : std::next(it);
    }
    return rows.size() != before;
}

std::optional<FileStamp> sizeAndTime(const std::filesystem::path& path) {
    std::error_code ec;
    const uint64_t size = std::filesystem::file_size(path, ec);
    if (ec) return std::nullopt;
    const auto time = std::filesystem::last_write_time(path, ec);
    if (ec) return std::nullopt;
    FileStamp stamp;
    stamp.size = size;
    stamp.time = static_cast<int64_t>(time.time_since_epoch().count());
    return stamp;
}

std::optional<uint64_t> hashOf(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    // In pieces, because this hashes the largest files that a project holds.
    std::array<char, 64 * 1024> buffer;
    uint64_t hash = FNV1A_OFFSET_BASIS;
    while (in.read(buffer.data(), buffer.size()) || in.gcount() > 0) {
        hash = fnv1a64Bytes(buffer.data(), static_cast<size_t>(in.gcount()), hash);
    }
    if (in.bad()) return std::nullopt;
    return hash;
}

// Whether a file holds the start of another and no more, as a copy that was stopped leaves it.
bool isCutShort(const std::filesystem::path& file, const std::filesystem::path& whole) {
    const std::optional<FileStamp> has   = sizeAndTime(file);
    const std::optional<FileStamp> needs = sizeAndTime(whole);
    if (!has || !needs || has->size >= needs->size) return false;
    std::ifstream held(file, std::ios::binary);
    std::ifstream start(whole, std::ios::binary);
    using Bytes = std::istreambuf_iterator<char>;
    return held && start && std::equal(Bytes(held), Bytes(), Bytes(start));
}

// Leaves nothing behind when it fails.
std::error_code copyBeside(const std::filesystem::path& source, const std::filesystem::path& made) {
    std::error_code refused;
    std::filesystem::copy_file(source, made, refused);
    std::error_code ec;
    if (refused) std::filesystem::remove(made, ec);
    return refused;
}

// Through a temporary file, because a copy may be stopped at any byte.
bool copyFile(const std::filesystem::path& source, const std::filesystem::path& target) {
    std::error_code ec;
    std::filesystem::create_directories(target.parent_path(), ec);
    const std::filesystem::path made = WholeFileWrite::temporaryFor(target);
    std::error_code refused = copyBeside(source, made);
    if (!refused) refused = WholeFileWrite::putInPlace(made, target);
    if (refused) LOG_ERROR("Could not copy %s to %s: %s", source.string().c_str(), target.string().c_str(), refused.message().c_str());
    return !refused;
}

nlohmann::json tableJson(
    const std::map<std::pair<std::string, std::string>, TableRow>& rows,
    const std::map<std::pair<std::string, std::string>, TableRow>& failed,
    const std::unordered_map<std::string, FileStamp>& taken
) {
    // Only the stamps of files that a row still reads.
    std::set<std::string> read;
    std::set<std::string> served;
    nlohmann::json assets = nlohmann::json::array();
    for (const auto& [key, row] : rows) {
        assets.push_back(rowJson(row, true));
        read.insert(row.inputs.begin(), row.inputs.end());
        served.insert(AssetName::fileOf(row.name));
    }
    // A file without any row is cooked again anyway.
    std::vector<std::string> incomplete;
    for (const auto& [key, row] : failed) {
        if (row.use.empty() && served.count(row.name) > 0) incomplete.push_back(row.name);
    }
    nlohmann::json stamps = nlohmann::json::object();
    for (const std::string& file : read) {
        const auto it = taken.find(file);
        if (it != taken.end()) stamps[file] = {it->second.size, it->second.time, hex(it->second.hash)};
    }
    nlohmann::json doc;
    doc["version"] = TABLE_VERSION;
    doc["stamps"]  = std::move(stamps);
    doc["assets"]  = std::move(assets);
    if (!incomplete.empty()) doc["incomplete"] = std::move(incomplete);
    return doc;
}

} // namespace

std::string rowUse(AssetType kind, const TextureUse& use) {
    return kind == AssetType::Texture ? use.spelled() : std::string{};
}

uint64_t cookedKey(const TableRow& row, const std::unordered_map<std::string, FileStamp>& stamps) {
    const std::string file = AssetName::fileOf(row.name);
    const uint16_t tag[2] = {cookedKindOf(row.kind), AssetCook::COOKER_VERSION};
    uint64_t key = fnv1a64Bytes(tag, sizeof(tag));
    if (AssetName::isModel(file)) key = fnv1a64(file, key);
    key = fnv1a64(AssetName::partOf(row.name), key);
    key = fnv1a64(row.use, key);
    for (const std::string& input : row.inputs) {
        const auto read = stamps.find(input);
        key = read == stamps.end()
            ? fnv1a64("vkm:absent", key)
            : fnv1a64Bytes(&read->second.hash, sizeof(read->second.hash), key);
    }
    return key;
}

std::optional<FileStamp> FileStamp::of(const std::filesystem::path& path) {
    std::optional<FileStamp> stamp = sizeAndTime(path);
    if (!stamp) return std::nullopt;
    const std::optional<uint64_t> hash = hashOf(path);
    if (!hash) return std::nullopt;
    stamp->hash = *hash;
    return stamp;
}

bool isAsStamped(const std::filesystem::path& path, const std::optional<FileStamp>& stamp) {
    if (!stamp) return !FileStamp::of(path);
    const std::optional<FileStamp> now = sizeAndTime(path);
    return now && now->size == stamp->size && now->time == stamp->time;
}

AssetFolder::AssetFolder(std::filesystem::path root, std::filesystem::path cooked)
    : m_root(std::move(root))
    , m_cooked(std::move(cooked))
{}

AssetFolder& AssetFolder::project() {
    static AssetFolder s_project(Roots::projectRoot(), Roots::cooked());
    return s_project;
}

AssetFolder& AssetFolder::engine() {
    static AssetFolder s_engine(Roots::engineRoot(), Roots::engineCooked());
    [[maybe_unused]] static const bool s_opened = (s_engine.open(), true);
    return s_engine;
}

void AssetFolder::open() {
    // A host sets the project root before it opens the folder.
    if (this == &project()) {
        const std::unique_lock<std::shared_mutex> lock(m_lock);
        m_root   = Roots::projectRoot();
        m_cooked = Roots::cooked();
    }
    // Claimed by a host that cooks: on Windows, another process's save cannot replace the file while it is read.
    std::optional<Platform::FileLock> claim;
    if (cooks()) claim = claimTable(claimFile());
    std::map<RowKey, TableRow>                 rows;
    std::map<RowKey, TableRow>                 failed;
    std::unordered_map<std::string, FileStamp> stamps;
    const std::optional<uint64_t> table = hashOf(tableFile());
    readTable(rows, failed, stamps);

    const std::unique_lock<std::shared_mutex> lock(m_lock);
    m_rows.swap(rows);
    m_failed.swap(failed);
    m_stamps.swap(stamps);
    m_savedRows   = m_rows;
    m_savedFailed = m_failed;
    m_savedTable  = table;
    m_unsaved     = false;
    ++m_revision;
    ++m_namesRevision;
}

void AssetFolder::mergeSaved() {
    // By its bytes, because two saves within the file system's time step can leave the same size and time.
    const std::optional<uint64_t> table = hashOf(tableFile());
    {
        const std::shared_lock<std::shared_mutex> lock(m_lock);
        if (table == m_savedTable) return;
    }
    std::map<RowKey, TableRow>                 rows;
    std::map<RowKey, TableRow>                 failed;
    std::unordered_map<std::string, FileStamp> stamps;
    readTable(rows, failed, stamps);

    const std::unique_lock<std::shared_mutex> lock(m_lock);
    m_rows   = merged(m_rows, m_savedRows, rows);
    m_failed = merged(m_failed, m_savedFailed, failed);
    for (auto& [file, stamp] : stamps) m_stamps.emplace(file, stamp);
    m_savedRows   = std::move(rows);
    m_savedFailed = std::move(failed);
    m_savedTable  = table;
    ++m_revision;
    ++m_namesRevision;
}

void AssetFolder::readTable(
    std::map<RowKey, TableRow>& rows,
    std::map<RowKey, TableRow>& failed,
    std::unordered_map<std::string, FileStamp>& stamps
) const {
    const std::filesystem::path path = tableFile();
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        LOG_INFO("No asset table at %s yet; a cook makes it", path.string().c_str());
        return;
    }
    nlohmann::json doc;
    if (!readJsonFile(path, doc, "Asset table")) return;

    // nlohmann throws on a field of the wrong type.
    try {
        if (doc.value("version", 0) != TABLE_VERSION) {
            LOG_WARNING(
                "Asset table %s is of another version; read as empty, a cook makes it again",
                path.string().c_str()
            );
            return;
        }
        const nlohmann::json held = doc.value("stamps", nlohmann::json::object());
        for (const auto& [file, stamp] : held.items()) {
            FileStamp read;
            const bool triple = stamp.is_array() && stamp.size() == 3;
            if (!triple || !fromHex(stamp[2].get<std::string>(), read.hash)) continue;
            read.size    = stamp[0].get<uint64_t>();
            read.time    = stamp[1].get<int64_t>();
            stamps[file] = read;
        }
        for (const nlohmann::json& entry : doc.value("assets", nlohmann::json::array())) {
            std::optional<TableRow> row = rowFrom(entry);
            if (!row) {
                LOG_WARNING("Asset table %s: a row is not whole and is left out", path.string().c_str());
                continue;
            }
            RowKey key{row->name, row->use};
            rows[std::move(key)] = std::move(*row);
        }
        // Without a key, so that each is tried again in this session.
        for (const std::string& file : doc.value("incomplete", std::vector<std::string>{})) {
            failed[{file, {}}] = TableRow{file, {}, AssetType::Count, 0, {}};
        }
    } catch (const nlohmann::json::exception& e) {
        rows.clear();
        failed.clear();
        stamps.clear();
        LOG_WARNING(
            "Asset table %s does not read (%s); read as empty, a cook makes it again",
            path.string().c_str(),
            e.what()
        );
        return;
    }
    LOG_INFO("Asset table: %zu row(s) from %s", rows.size(), path.string().c_str());
}

std::filesystem::path AssetFolder::root() const {
    const std::shared_lock<std::shared_mutex> lock(m_lock);
    return m_root;
}

std::filesystem::path AssetFolder::resolve(const std::string& path) const {
    return root() / path;
}

std::filesystem::path AssetFolder::assetsDir() const {
    const std::filesystem::path at = root();
    return at.empty() ? at : at / Roots::Folder::assets;
}

std::filesystem::path AssetFolder::cookedDir() const {
    const std::shared_lock<std::shared_mutex> lock(m_lock);
    return m_cooked;
}

std::filesystem::path AssetFolder::cookedFile(uint64_t key) const {
    const std::shared_lock<std::shared_mutex> lock(m_lock);
    if (m_cooked.empty()) return m_cooked;
    return m_cooked / (hex(key) + std::string(COOKED_EXTENSION));
}

std::filesystem::path AssetFolder::tableFile() const {
    const std::shared_lock<std::shared_mutex> lock(m_lock);
    if (m_cooked.empty()) return m_cooked;
    return m_cooked / TABLE_FILE;
}

std::filesystem::path AssetFolder::claimFile() const {
    const std::shared_lock<std::shared_mutex> lock(m_lock);
    if (m_cooked.empty()) return m_cooked;
    return m_cooked / CLAIM_FILE;
}

std::optional<TableRow> AssetFolder::find(const std::string& name, const std::string& use) const {
    const std::shared_lock<std::shared_mutex> lock(m_lock);
    const auto it = m_rows.find({name, use});
    if (it == m_rows.end()) return std::nullopt;
    return it->second;
}

bool AssetFolder::contains(const std::string& name) const {
    const std::shared_lock<std::shared_mutex> lock(m_lock);
    return hasRow(name);
}

bool AssetFolder::hasRow(const std::string& name) const {
    const auto it = m_rows.lower_bound({name, std::string{}});
    return it != m_rows.end() && it->first.first == name;
}

bool AssetFolder::serves(const std::string& name, uint64_t cooked) const {
    const std::shared_lock<std::shared_mutex> lock(m_lock);
    // The rows of one name are next to each other.
    for (auto it = m_rows.lower_bound({name, std::string{}}); it != m_rows.end() && it->first.first == name; ++it) {
        if (it->second.cooked == cooked) return true;
    }
    return false;
}

std::vector<std::string> AssetFolder::namesOf(AssetType kind) const {
    std::vector<std::string> names;
    const std::shared_lock<std::shared_mutex> lock(m_lock);
    for (const auto& [key, row] : m_rows) {
        // The rows of one name are next to each other.
        if (row.kind == kind && (names.empty() || names.back() != row.name)) names.push_back(row.name);
    }
    return names;
}

std::vector<TableRow> AssetFolder::rows() const {
    std::vector<TableRow> all;
    const std::shared_lock<std::shared_mutex> lock(m_lock);
    all.reserve(m_rows.size());
    for (const auto& [key, row] : m_rows) all.push_back(row);
    return all;
}

uint64_t AssetFolder::revision() const {
    const std::shared_lock<std::shared_mutex> lock(m_lock);
    return m_revision;
}

bool AssetFolder::hasTable() const {
    const std::shared_lock<std::shared_mutex> lock(m_lock);
    return m_savedTable.has_value();
}

uint64_t AssetFolder::namesRevision() const {
    const std::shared_lock<std::shared_mutex> lock(m_lock);
    return m_namesRevision;
}

void AssetFolder::rowsChanged() {
    ++m_revision;
    m_unsaved = true;
}

void AssetFolder::namesChanged() {
    ++m_namesRevision;
    rowsChanged();
}

std::optional<FileStamp> AssetFolder::stampNow(const std::string& input) {
    const std::filesystem::path file = resolve(input);
    std::optional<FileStamp> kept;
    {
        const std::shared_lock<std::shared_mutex> lock(m_lock);
        if (const auto it = m_stamps.find(input); it != m_stamps.end()) kept = it->second;
    }
    if (kept && isAsStamped(file, kept)) return kept;
    const std::optional<FileStamp> now = FileStamp::of(file);
    if (!now) return std::nullopt;
    const std::unique_lock<std::shared_mutex> lock(m_lock);
    m_stamps[input] = *now;
    m_unsaved       = true;
    return now;
}

std::unordered_map<std::string, FileStamp> AssetFolder::stampsNow(const std::vector<std::string>& files) {
    std::unordered_map<std::string, FileStamp> stamps;
    for (const std::string& file : files) {
        if (const std::optional<FileStamp> now = stampNow(file)) stamps[file] = *now;
    }
    return stamps;
}

bool AssetFolder::isCurrent(const TableRow& row) {
    return keyNow(row) == row.cooked && AssetCook::isCookedCurrent(row.kind, cookedFile(row.cooked));
}

std::error_code AssetFolder::putCooked(
    const std::filesystem::path& made,
    const std::filesystem::path& path,
    AssetType kind
) {
    const std::lock_guard<std::mutex> saving(m_saving);
    const std::optional<Platform::FileLock> claim = claimTable(path.parent_path() / CLAIM_FILE);
    if (!AssetCook::isCookedCurrent(kind, path)) return WholeFileWrite::putInPlace(made, path);
    std::error_code ec;
    std::filesystem::remove(made, ec);
    return {};
}

void AssetFolder::addRows(
    std::vector<TableRow> rows,
    const std::unordered_map<std::string, FileStamp>& stamps
) {
    const std::unique_lock<std::shared_mutex> lock(m_lock);
    for (const auto& [file, stamp] : stamps) m_stamps[file] = stamp;
    bool named = false;
    for (TableRow& row : rows) {
        named = named || !hasRow(row.name);
        RowKey key{row.name, row.use};
        m_failed.erase(key);
        m_rows[std::move(key)] = std::move(row);
    }
    if (named) namesChanged();
    else       rowsChanged();
}

void AssetFolder::replaceFileRows(
    const std::string& file,
    std::vector<TableRow> rows,
    const std::unordered_map<std::string, FileStamp>& stamps
) {
    {
        const std::unique_lock<std::shared_mutex> lock(m_lock);
        const auto isSame = [&](const std::string& name) {
            const auto plain = m_rows.find({name, {}});
            return plain != m_rows.end() && std::any_of(rows.begin(), rows.end(), [&](const TableRow& made) {
                return made.name == name && made.cooked == plain->second.cooked;
            });
        };
        const bool charts = eraseWhere(m_rows, [&](const TableRow& row) {
            return row.use == LIGHTMAP_USE && AssetName::fileOf(row.name) == file && !isSame(row.name);
        });
        const bool plain = eraseWhere(m_rows, [&](const TableRow& row) {
            return row.use.empty() && AssetName::fileOf(row.name) == file;
        });
        m_failed.erase({file, {}});
        // The new rows may lack a name that these had, and addRows() sees only names that come.
        if (charts || plain) namesChanged();
    }
    addRows(std::move(rows), stamps);
}

void AssetFolder::fail(TableRow row) {
    const std::unique_lock<std::shared_mutex> lock(m_lock);
    RowKey key{row.name, row.use};
    if (m_rows.erase(key) > 0) namesChanged();
    m_failed[std::move(key)] = std::move(row);
}

bool AssetFolder::failsStill(const std::string& name, const std::string& use) {
    std::optional<TableRow> failed;
    {
        const std::shared_lock<std::shared_mutex> lock(m_lock);
        if (const auto it = m_failed.find({name, use}); it != m_failed.end()) failed = it->second;
    }
    return failed && keyNow(*failed) == failed->cooked;
}

bool AssetFolder::isIncomplete(const std::string& file) const {
    const std::shared_lock<std::shared_mutex> lock(m_lock);
    return m_failed.count({file, {}}) > 0;
}

bool AssetFolder::dropFile(const std::string& file) {
    const std::unique_lock<std::shared_mutex> lock(m_lock);
    const auto own    = [&](const TableRow& row) { return AssetName::fileOf(row.name) == file; };
    const auto reads  = [&](const TableRow& row) { return own(row) || readsInput(row, file); };
    const bool served = eraseWhere(m_rows, reads);
    const bool failed = eraseWhere(m_failed, own);
    m_stamps.erase(file);
    m_stamps.erase(AssetName::settingsOf(file));
    if (!served && !failed) return false;
    namesChanged();
    return true;
}

void AssetFolder::moveFile(const std::string& from, const std::string& to) {
    if (AssetName::isModel(from)) {
        dropFile(from);
        return;
    }
    const std::string fromSettings = AssetName::settingsOf(from);
    const std::string toSettings   = AssetName::settingsOf(to);
    const std::unique_lock<std::shared_mutex> lock(m_lock);
    std::vector<TableRow> moved;
    for (auto it = m_rows.begin(); it != m_rows.end();) {
        TableRow&  row   = it->second;
        const bool own   = AssetName::fileOf(row.name) == from;
        const bool reads = own || readsInput(row, from);
        if (own) {
            row.name = to + row.name.substr(from.size());
            for (std::string& input : row.inputs) {
                if (input == from)         input = to;
                if (input == fromSettings) input = toSettings;
            }
            moved.push_back(std::move(row));
        }
        it = reads ? m_rows.erase(it) : std::next(it);
    }
    for (TableRow& row : moved) {
        RowKey key{row.name, row.use};
        m_rows[std::move(key)] = std::move(row);
    }
    for (const auto& [was, now] : {std::pair{from, to}, std::pair{fromSettings, toSettings}}) {
        auto stamp = m_stamps.extract(was);
        if (stamp.empty()) continue;
        stamp.key() = now;
        m_stamps.insert(std::move(stamp));
    }
    namesChanged();
}

bool AssetFolder::copyFileFrom(AssetFolder& from, const std::string& file) {
    if (cookedDir().empty()) {
        LOG_ERROR("No project is open to take %s into", file.c_str());
        return false;
    }
    std::error_code ec;
    const auto isThere = [&](const std::string& input) {
        return std::filesystem::exists(resolve(input), ec) && !isCutShort(resolve(input), from.resolve(input));
    };
    if (isThere(file)) return true;

    std::vector<TableRow> rows;
    std::set<std::string> inputs;
    for (TableRow& row : from.rows()) {
        if (AssetName::fileOf(row.name) != file || !from.isCurrent(row)) continue;
        inputs.insert(row.inputs.begin(), row.inputs.end());
        rows.push_back(std::move(row));
    }
    // The file itself comes last, because the next call copies nothing once it is there.
    inputs.erase(file);
    std::vector<std::string> files(inputs.begin(), inputs.end());
    files.push_back(file);
    // An input that does not exist gets no stamp.
    std::unordered_map<std::string, FileStamp> stamps;
    for (const std::string& input : files) {
        if (!std::filesystem::exists(from.resolve(input), ec)) continue;
        if (!isThere(input) && !copyFile(from.resolve(input), resolve(input))) return false;
        if (const std::optional<FileStamp> stamp = FileStamp::of(resolve(input))) stamps[input] = *stamp;
    }
    if (stamps.count(file) == 0) {
        LOG_ERROR("%s holds no file %s to copy", from.root().string().c_str(), file.c_str());
        return false;
    }

    // A row whose cooked file could not be copied is left to a later cook.
    std::filesystem::create_directories(cookedDir(), ec);
    const auto uncopied = [&](const TableRow& row) {
        const std::filesystem::path target = cookedFile(row.cooked);
        if (AssetCook::isCookedCurrent(row.kind, target)) return false;
        const std::filesystem::path made = WholeFileWrite::temporaryFor(target);
        std::error_code refused = copyBeside(from.cookedFile(row.cooked), made);
        if (!refused) refused = putCooked(made, target, row.kind);
        if (refused) LOG_WARNING("%s: its cooked file could not be copied (%s), so it has to be cooked again", row.name.c_str(), refused.message().c_str());
        return bool(refused);
    };
    rows.erase(std::remove_if(rows.begin(), rows.end(), uncopied), rows.end());
    if (rows.empty()) return true;
    addRows(std::move(rows), stamps);
    // When the save fails, the rows still serve this session.
    save();
    return true;
}

void AssetFolder::saveChanges() {
    {
        const std::shared_lock<std::shared_mutex> lock(m_lock);
        if (!m_unsaved) return;
    }
    save();
}

bool AssetFolder::save() {
    // An empty path would mean the working directory.
    if (tableFile().empty()) {
        LOG_ERROR("The asset table has no folder to be written to: no project is open");
        return false;
    }
    const std::lock_guard<std::mutex> saving(m_saving);
    const std::optional<Platform::FileLock> claim = claimTable(claimFile());
    mergeSaved();
    std::map<RowKey, TableRow>                 rows;
    std::map<RowKey, TableRow>                 failed;
    std::unordered_map<std::string, FileStamp> taken;
    {
        const std::unique_lock<std::shared_mutex> lock(m_lock);
        m_unsaved = false;
    }
    {
        // Copied under a shared lock and written out after it, because a frame reads this folder and may not wait for a large table.
        const std::shared_lock<std::shared_mutex> lock(m_lock);
        rows   = m_rows;
        failed = m_failed;
        taken  = m_stamps;
    }
    nlohmann::json doc = tableJson(rows, failed, taken);
    if (!writeJsonFileIfChanged(tableFile(), doc, "Asset table")) return false;
    const std::optional<uint64_t> table = hashOf(tableFile());

    // Swapped, so that the old rows are freed after the lock.
    const std::unique_lock<std::shared_mutex> lock(m_lock);
    m_savedRows.swap(rows);
    m_savedFailed.swap(failed);
    m_savedTable = table;
    return true;
}

bool AssetFolder::writeTable(const std::vector<TableRow>& rows, const std::filesystem::path& path) {
    nlohmann::json assets = nlohmann::json::array();
    for (const TableRow& row : rows) assets.push_back(rowJson(row, false));
    nlohmann::json doc = {{"version", TABLE_VERSION}, {"assets", std::move(assets)}};
    return writeJsonFileIfChanged(path, doc, "Asset table");
}

size_t AssetFolder::removeUnnamedCooked() const {
    const std::optional<std::vector<std::filesystem::path>> files = listFiles(cookedDir(), Walk::Folder);
    if (!files) return 0;
    // Claimed, so the rows another process saved are read whole and none is saved meanwhile.
    const std::optional<Platform::FileLock> claim = claimTable(claimFile());
    std::map<RowKey, TableRow>                 saved;
    std::map<RowKey, TableRow>                 failed;
    std::unordered_map<std::string, FileStamp> stamps;
    readTable(saved, failed, stamps);
    std::set<std::filesystem::path> named;
    for (const TableRow& row : rows()) named.insert(cookedFile(row.cooked));
    for (const auto& [key, row] : saved) named.insert(cookedFile(row.cooked));
    // A file written since the last save may be one another process is about to name; with no table, any may be.
    std::error_code ec;
    const auto lastSave = std::filesystem::last_write_time(tableFile(), ec);
    if (ec) return 0;

    size_t removed = 0;
    for (const std::filesystem::path& file : *files) {
        const bool cooked = file.extension() == COOKED_EXTENSION;
        const bool left   = WholeFileWrite::isLeftover(file, COOKED_EXTENSION);
        if (!(cooked || left) || named.count(file) > 0) continue;
        const auto written = std::filesystem::last_write_time(file, ec);
        if (!ec && written < lastSave && std::filesystem::remove(file, ec)) ++removed;
    }
    if (removed > 0) LOG_INFO("Asset table: removed %zu cooked file(s) no row names", removed);
    return removed;
}

} // namespace Vkm::Engine
