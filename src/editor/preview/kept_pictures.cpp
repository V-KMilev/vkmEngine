#define VKM_LOG_CATEGORY "EDITOR"

#include "preview/kept_pictures.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <deque>
#include <fstream>
#include <iterator>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include <nlohmann/json.hpp>

// A private copy, so that its settings do not affect other code.
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
#include "stb_image.h"

#include "vkm_log/logger.h"
#include "vkm_platform/threading/thread_pool.h"

#include "base/fnv1a.h"
#include "base/reflect/enum_names.h"
#include "decoded_image.h"
#include "io/asset/asset_folder.h"
#include "io/asset/cooked/asset_cook.h"
#include "io/json/json_file.h"
#include "io/asset/material_file.h"
#include "io/list_files.h"
#include "io/project/roots.h"
#include "io/whole_file_write.h"
#include "resource/asset/material_asset.h"
#include "resource/resource.h"

namespace Vkm::Engine {

namespace {

constexpr const char* PICTURE_EXTENSION = ".png";
constexpr const char* MAKING_EXTENSION  = ".json";
constexpr size_t      NAME_DIGITS       = 16;  ///< Of the hash in hexadecimal that is the name of both files.

std::string makingText(const PictureMaking& making, const std::vector<uint8_t>& png) {
    nlohmann::json sources = nlohmann::json::array();
    for (const PictureSource& source : making.sources) {
        const char* type = Reflect::enumName(source.type);
        sources.push_back({{"type", type}, {"name", source.name}, {"key", source.key}});
    }
    nlohmann::json made;
    made["format"]  = KeptPictures::FORMAT;
    made["look"]    = making.look;
    made["sources"] = std::move(sources);
    made["png"]     = fnv1a64Bytes(png.data(), png.size());
    return made.dump();
}

std::optional<uint64_t> unsignedAt(const nlohmann::json& said, const char* key) {
    const auto it = said.find(key);
    if (it == said.end() || !it->is_number_unsigned()) return std::nullopt;
    return it->get<uint64_t>();
}

std::optional<std::string> stringAt(const nlohmann::json& said, const char* key) {
    const auto it = said.find(key);
    if (it == said.end() || !it->is_string()) return std::nullopt;
    return it->get<std::string>();
}

std::optional<PictureMaking> makingOf(std::string_view text, const std::vector<uint8_t>& png) {
    nlohmann::json said;
    try {
        said = parseJson(text);
    } catch (const nlohmann::json::parse_error&) {
        return std::nullopt;
    }
    if (!said.is_object() || unsignedAt(said, "format") != KeptPictures::FORMAT) return std::nullopt;
    if (unsignedAt(said, "png") != fnv1a64Bytes(png.data(), png.size())) return std::nullopt;
    const std::optional<uint64_t> look = unsignedAt(said, "look");
    const auto sources = said.find("sources");
    if (!look || sources == said.end() || !sources->is_array()) return std::nullopt;
    if (sources->empty()) return std::nullopt;

    PictureMaking making;
    making.look = *look;
    for (const nlohmann::json& entry : *sources) {
        const std::optional<std::string> type = stringAt(entry, "type");
        const std::optional<std::string> name = stringAt(entry, "name");
        const std::optional<uint64_t>    key  = unsignedAt(entry, "key");
        PictureSource source;
        if (!type || !name || !key || !Reflect::enumFromNameChecked(*type, source.type)) return std::nullopt;
        source.name = *name;
        source.key  = *key;
        making.sources.push_back(std::move(source));
    }
    return making;
}

void appendTo(void* context, void* data, int size) {
    const auto* bytes = static_cast<const uint8_t*>(data);
    auto* out = static_cast<std::vector<uint8_t>*>(context);
    out->insert(out->end(), bytes, bytes + size);
}

std::vector<uint8_t> readFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// Without the extension.
std::string pictureName(AssetType type, const std::string& name) {
    const auto kind = static_cast<uint8_t>(type);
    char hash[NAME_DIGITS + 1];
    std::snprintf(
        hash,
        sizeof(hash),
        "%016llx",
        static_cast<unsigned long long>(fnv1a64(name, fnv1a64Bytes(&kind, sizeof(kind))))
    );
    return hash;
}

bool isNamedAsPicture(const std::filesystem::path& file) {
    const std::string name = file.stem().string();
    const bool hash = name.size() == NAME_DIGITS && name.find_first_not_of("0123456789abcdef") == std::string::npos;
    return hash && (file.extension() == PICTURE_EXTENSION || file.extension() == MAKING_EXTENSION);
}

bool writeBytes(const std::filesystem::path& path, const void* bytes, size_t size) {
    WholeFileWrite out(path, std::ios::binary, "Kept picture");
    if (!out) return false;
    out.stream().write(static_cast<const char*>(bytes), static_cast<std::streamsize>(size));
    return out.commit();
}

} // namespace

uint64_t PictureMaking::hash() const {
    if (sources.empty()) return 0;
    uint64_t hash = fnv1a64Bytes(&look, sizeof(look));
    for (const PictureSource& source : sources) {
        const auto type = static_cast<uint8_t>(source.type);
        hash = fnv1a64Bytes(&type, sizeof(type), hash);
        hash = fnv1a64Bytes(&source.key, sizeof(source.key), hash);
        hash = fnv1a64(source.name, hash);
    }
    return hash == 0 ? 1 : hash;
}

struct KeptPictures::Shared {
    struct Write {
        std::filesystem::path path;  ///< Fixed when the write is asked for, because another project may be open when its turn comes.
        PictureMaking         making;
        uint32_t              side = 0;
        std::vector<uint8_t>  pixels;
    };

    struct Read {
        std::filesystem::path path;
        PictureMaking         wanted;
        uint64_t              generation = 0;  ///< Shared::generation when the read was asked for.
        Answer                answer;
    };

    struct Reply {
        uint64_t generation = 0;
        Answer   answer;
    };

    std::mutex        lock;
    std::deque<Reply> answers;
    std::deque<Write> writes;
    uint64_t          generation = 0;      ///< Raised by forget(), which drops the answers of older reads.
    bool              draining   = false;  ///< A task is writing the queue.

    void answer(const Read& read);

    void drain();
};

void KeptPictures::Shared::answer(const Read& read) {
    Reply reply{read.generation, read.answer};
    const std::vector<uint8_t> said = readFile(makingPathOf(read.path));
    const KeptFiles            files{readFile(read.path), std::string(said.begin(), said.end())};
    std::optional<KeptPicture> kept = decode(files);
    if (kept && fits(kept->making, read.wanted)) {
        reply.answer.side   = kept->side;
        reply.answer.pixels = std::move(kept->pixels);
    }
    const std::lock_guard<std::mutex> guard(lock);
    answers.push_back(std::move(reply));
}

void KeptPictures::Shared::drain() {
    for (;;) {
        Write write;
        {
            const std::lock_guard<std::mutex> guard(lock);
            if (writes.empty()) {
                draining = false;
                return;
            }
            write = std::move(writes.front());
            writes.pop_front();
        }
        const KeptFiles files = encode(write.making, write.side, write.pixels);
        if (files.png.empty()) continue;
        // The PNG goes first. Until its JSON follows, the old JSON does not match it, and the picture is not used.
        if (!writeBytes(write.path, files.png.data(), files.png.size())) continue;
        writeBytes(makingPathOf(write.path), files.making.data(), files.making.size());
    }
}

KeptPictures::KeptPictures()
    : m_shared(std::make_shared<Shared>()) {}

KeptPictures::~KeptPictures() = default;

void KeptPictures::read(uint64_t key, std::filesystem::path path, PictureMaking wanted) {
    Shared::Read read{std::move(path), std::move(wanted), 0, Answer{key, 0, 0, {}}};
    read.answer.made = read.wanted.hash();
    {
        const std::lock_guard<std::mutex> guard(m_shared->lock);
        read.generation = m_shared->generation;
    }
    Platform::addTask([shared = m_shared, read = std::move(read)] { shared->answer(read); });
}

std::optional<KeptPictures::Answer> KeptPictures::nextAnswer() {
    const std::lock_guard<std::mutex> guard(m_shared->lock);
    while (!m_shared->answers.empty()) {
        Shared::Reply reply = std::move(m_shared->answers.front());
        m_shared->answers.pop_front();
        if (reply.generation == m_shared->generation) return std::move(reply.answer);
    }
    return std::nullopt;
}

void KeptPictures::write(PictureMaking making, uint32_t side, std::vector<uint8_t> pixels) {
    if (making.sources.empty()) return;
    const PictureSource& first = making.sources.front();
    const std::filesystem::path path = pathOf(first.type, first.name);
    {
        const std::lock_guard<std::mutex> guard(m_shared->lock);
        m_shared->writes.push_back({path, std::move(making), side, std::move(pixels)});
        if (m_shared->draining) return;
        m_shared->draining = true;
    }
    // One task writes at a time, so when a picture is kept twice, the later one stays.
    Platform::addTask([shared = m_shared] { shared->drain(); });
}

void KeptPictures::forget() {
    const std::lock_guard<std::mutex> guard(m_shared->lock);
    ++m_shared->generation;
    m_shared->answers.clear();
}

void KeptPictures::removeUnread() {
    Platform::addTask([pictures = folder(), project = AssetFolder::project().root()] {
        const AssetFolder& library = AssetFolder::project();
        std::set<std::string> read;
        for (const TableRow& row : library.rows()) read.insert(pictureName(row.kind, row.name));
        // Another project may be open by now, whose assets are not those of these pictures.
        if (read.empty() || library.root() != project) return;
        WholeFileWrite::removeLeftovers(pictures, Walk::Folder);
        const std::optional<std::vector<std::filesystem::path>> files = listFiles(pictures, Walk::Folder);
        if (!files) return;
        for (const std::filesystem::path& file : *files) {
            if (!isNamedAsPicture(file) || read.count(file.stem().string()) > 0) continue;
            std::error_code ec;
            std::filesystem::remove(file, ec);
            if (ec) LOG_WARNING("Could not delete '%s', a picture of an asset that is gone: %s", file.string().c_str(), ec.message().c_str());
        }
    });
}

std::filesystem::path KeptPictures::pathOf(AssetType type, const std::string& name) {
    return folder() / (pictureName(type, name) + PICTURE_EXTENSION);
}

std::filesystem::path KeptPictures::makingPathOf(const std::filesystem::path& picture) {
    return std::filesystem::path(picture).replace_extension(MAKING_EXTENSION);
}

std::filesystem::path KeptPictures::folder() {
    return Roots::cooked() / "pictures";
}

uint64_t KeptPictures::keyInLibrary(AssetType type, const std::string& name) {
    const std::optional<TableRow> row = AssetFolder::project().find(name, rowUse(type, TextureUse{}));
    return row && row->kind == type ? row->cooked : 0;
}

uint64_t KeptPictures::keyInMemory(AssetType type, const Resource& asset, const ResourceManager& resources) {
    if (type == AssetType::Terrain || asset.isHidden() || asset.name().empty()) return 0;
    const TextureUse use = type == AssetType::Texture
        ? static_cast<const TextureAsset&>(asset).use()
        : TextureUse{};
    const AssetFolder& folder = AssetFolder::project();
    const std::optional<TableRow> row = folder.find(asset.name(), rowUse(type, use));
    if (!row || row->kind != type) return 0;
    // A mesh may have been read with its lightmap coordinates, which are in another row and change nothing in a picture.
    if (type != AssetType::Material) return folder.serves(asset.name(), asset.cooked()) ? row->cooked : 0;

    // A material that differs from its cooked file has an edit that is not saved yet.
    nlohmann::json saved = materialToJson(static_cast<const MaterialAsset&>(asset), resources);
    tidyNumbers(saved, "Material");
    std::string cooked;
    if (!AssetCook::readMaterial(folder.cookedFile(row->cooked), cooked)) return 0;
    try {
        return parseJson(cooked).dump() == saved.dump() ? row->cooked : 0;
    } catch (const nlohmann::json::parse_error&) {
        return 0;
    }
}

KeptFiles KeptPictures::encode(
    const PictureMaking& making,
    uint32_t side,
    const std::vector<uint8_t>& pixels
) {
    KeptFiles files;
    const size_t size = static_cast<size_t>(side) * side * 4;
    if (side == 0 || making.sources.empty() || pixels.size() != size) return files;

    // The rows run from the bottom up in memory and from the top down in the file.
    const int row  = static_cast<int>(side) * 4;
    const int edge = static_cast<int>(side);
    const uint8_t* top = pixels.data() + static_cast<size_t>(side - 1) * static_cast<size_t>(row);
    if (stbi_write_png_to_func(appendTo, &files.png, edge, edge, 4, top, -row) == 0) return {};
    files.making = makingText(making, files.png);
    return files;
}

std::optional<KeptPicture> KeptPictures::decode(const KeptFiles& files) {
    std::optional<PictureMaking> making = makingOf(files.making, files.png);
    if (!making) return std::nullopt;

    int width    = 0;
    int height   = 0;
    int channels = 0;
    decodeImagesBottomUp();
    const int pngSize = static_cast<int>(files.png.size());
    stbi_uc*  decoded = stbi_load_from_memory(files.png.data(), pngSize, &width, &height, &channels, 4);
    if (!decoded) return std::nullopt;
    std::optional<KeptPicture> kept;
    if (width > 0 && width == height) {
        KeptPicture picture;
        picture.making = std::move(*making);
        picture.side   = static_cast<uint32_t>(width);
        const size_t size = static_cast<size_t>(width) * static_cast<size_t>(height) * 4;
        picture.pixels.assign(decoded, decoded + size);
        kept = std::move(picture);
    }
    stbi_image_free(decoded);
    return kept;
}

bool KeptPictures::fits(const PictureMaking& made, const PictureMaking& wanted) {
    if (made.look != wanted.look || wanted.sources.empty()) return false;
    const auto lists = [](const PictureMaking& making, const PictureSource& source) {
        return std::find(making.sources.begin(), making.sources.end(), source) != making.sources.end();
    };
    const auto shown = [&](const PictureSource& source) { return lists(made, source); };
    const auto still = [&](const PictureSource& source) {
        return lists(wanted, source) || AssetFolder::project().serves(source.name, source.key);
    };
    return std::all_of(wanted.sources.begin(), wanted.sources.end(), shown)
        && std::all_of(made.sources.begin(), made.sources.end(), still);
}

} // namespace Vkm::Engine
