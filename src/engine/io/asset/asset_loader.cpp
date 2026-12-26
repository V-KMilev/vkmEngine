#define VKM_LOG_CATEGORY "IO"

#include "io/asset/asset_loader.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "vkm_log/assert.h"
#include "vkm_log/logger.h"
#include "vkm_platform/threading/thread_pool.h"

#include "base/reflect/enum_names.h"
#include "debug/error/engine_error_log.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_names.h"
#include "io/asset/cooked/asset_cook.h"
#include "io/asset/material_file.h"
#include "io/asset/terrain_file.h"
#include "io/json/json_file.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/font_asset.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset_set.h"
#include "resource/async_load_queue.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine {

namespace {

using Path = std::filesystem::path;

std::atomic<Cooker> g_cooker{nullptr};  ///< The cook that the host installed. Set before any load.

template<typename Asset>
Handle<Asset> load(const Loader& loader, const std::string& name, const TextureUse& use);

template<typename Asset>
void markUsed(const Loader& loader, const Handle<Asset>& handle);

template<typename Asset>
void prefetch(WorldReads& reads, const std::string& name);

// How a cooked file is read.
struct ReadAs {
    TextureUse use;             ///< Of a texture. No other kind has one.
    bool       unseen = false;  ///< AsyncLoadQueue::isUnseen() of the graph that asked.
};

template<typename Asset>
struct KindDefaults {
    static Handle<Asset> find(const ResourceManager& resources, const std::string& name, const TextureUse&) {
        return resources.findByName<Asset>(name);
    }
    static void loadNamed(const Loader&, const std::string&, Asset&) {}
    static void markNamedUsed(const Loader&, const Asset&) {}

    template<typename Body>
    static void prefetchNamed(WorldReads&, const Body&) {}
};

template<typename Asset, bool (*READ)(const Path&, Asset&), bool READS_ON_POOL = false>
struct PlainKind : KindDefaults<Asset> {
    using Body = Asset;

    static constexpr bool ON_POOL = READS_ON_POOL;

    static bool read(const Path& path, const ReadAs&, Body& body) { return READ(path, body); }
    static Asset stub(const TextureUse&) { return {}; }
    static Asset make(const Loader&, const std::string&, Body body) { return body; }
};

// One specialization for each row of VKM_ASSET_KINDS.
template<typename Asset>
struct CookedKind;

template<>
struct CookedKind<MeshAsset> : PlainKind<MeshAsset, &AssetCook::readMesh, true> {
    static void loadNamed(const Loader& loader, const std::string& name, MeshAsset& mesh) {
        mesh.levels = loadLevels(name, loader);
    }

    static void markNamedUsed(const Loader& loader, const MeshAsset& mesh) {
        for (const MeshHandle& level : mesh.levels) markUsed(loader, level);
    }

    static void push(AsyncLoadQueue& queue, MeshLoadCompletion read) { queue.pushMesh(std::move(read)); }
};

template<> struct CookedKind<SkeletonAsset>      : PlainKind<SkeletonAsset, &AssetCook::readSkeleton> {};
template<> struct CookedKind<AnimationClipAsset> : PlainKind<AnimationClipAsset, &AssetCook::readAnimationClip> {};
template<> struct CookedKind<FontAsset>          : PlainKind<FontAsset, &AssetCook::readFont> {};

template<>
struct CookedKind<AudioClipAsset> : PlainKind<AudioClipAsset, &AssetCook::readAudioClip> {
    static bool read(const Path& path, const ReadAs& as, Body& sound) {
        const auto readFile = as.unseen ? &AssetCook::readAudioClipLength : &AssetCook::readAudioClip;
        return readFile(path, sound);
    }
};

// Its cooked file does not hold all of the use (TextureAsset::setUse).
template<>
struct CookedKind<TextureAsset> : PlainKind<TextureAsset, &AssetCook::readTexture, true> {
    static bool read(const Path& path, const ReadAs& as, Body& texture) {
        const auto readFile = as.unseen ? &AssetCook::readTextureParams : &AssetCook::readTexture;
        if (!readFile(path, texture)) return false;
        texture.setUse(as.use);
        return true;
    }

    // The format that the use has for four channels, so that the stub is found under its use.
    static TextureAsset stub(const TextureUse& use) {
        TextureAsset texture;
        texture.params.internalFormat = inferInternalFormat(4, use.usage);
        texture.setUse(use);
        return texture;
    }

    static TextureHandle find(
        const ResourceManager& resources,
        const std::string& name,
        const TextureUse& use
    ) {
        return resources.findTexture(name, use);
    }

    static void push(AsyncLoadQueue& queue, TextureLoadCompletion read) { queue.pushTexture(std::move(read)); }
};

template<>
struct CookedKind<MaterialAsset> : KindDefaults<MaterialAsset> {
    using Body = nlohmann::json;

    static constexpr bool ON_POOL = false;

    static bool read(const Path& path, const ReadAs&, Body& document) {
        std::string text;
        if (!AssetCook::readMaterial(path, text)) return false;
        try {
            document = parseJson(text);
        } catch (const nlohmann::json::parse_error&) {
            document = nullptr;  // Logged below, as a document that is no object is.
        }
        if (document.is_object()) return true;
        LOG_ERROR("Cooked material %s: its document does not parse", path.string().c_str());
        return false;
    }

    static MaterialAsset make(const Loader& loader, const std::string& name, const Body& document) {
        const auto named = materialMaps(document);
        std::array<TextureHandle, MATERIAL_MAP_COUNT> maps{};
        for (size_t i = 0; i < maps.size(); ++i) {
            const auto& [map, use] = named[i];
            maps[i] = load<TextureAsset>(loader, map, use);
        }
        return materialFromJson(document, name, maps, loader.resources());
    }

    static void markNamedUsed(const Loader& loader, const MaterialAsset& material) {
        for (const TexField& map : MATERIAL_TEXTURE_FIELDS) {
            if (material.*map.member) markUsed(loader, material.*map.member);
        }
    }
};

template<>
struct CookedKind<TerrainAsset> : KindDefaults<TerrainAsset> {
    using Body = TerrainFile::Decoded;

    static constexpr bool ON_POOL = false;

    static bool read(const Path& path, const ReadAs&, Body& body) {
        std::vector<uint8_t> bytes;
        if (!AssetCook::readTerrain(path, bytes)) return false;
        body = TerrainFile::decode(bytes.data(), bytes.size());
        if (body.error.empty()) return true;
        LOG_ERROR("Cooked terrain %s: its body %s", path.string().c_str(), body.error.c_str());
        return false;
    }

    static size_t missingIn(const TerrainAsset& terrain) {
        size_t missing = 0;
        for (const auto& layer : terrain.layers) missing += !layer.missingName.empty();
        for (const TerrainFoliage& foliage : terrain.foliage) {
            for (const TerrainPlantPart& part : foliage.parts) {
                missing += !part.mesh.missingName.empty();
                missing += !part.material.missingName.empty();
            }
        }
        return missing;
    }

    // TerrainFile::resolve looks up the names that the assets have in the graph.
    static TerrainAsset make(const Loader& loader, const std::string& name, Body body) {
        TerrainFile::Names& names = body.names;
        for (std::string& layer : names.layers) {
            load<MaterialAsset>(loader, layer, {});
            layer = loader.graphName(layer);
        }
        for (auto& parts : names.plants) {
            for (auto& [mesh, material] : parts) {
                load<MeshAsset>(loader, mesh, {});
                load<MaterialAsset>(loader, material, {});
                mesh     = loader.graphName(mesh);
                material = loader.graphName(material);
            }
        }
        TerrainFile::resolve(body.terrain, names, loader.resources());
        if (const size_t missing = missingIn(body.terrain)) {
            LOG_ERROR("'%s' names %zu material(s) or mesh(es) that did not load, each reported above. Pick them again in the editor's Terrain window.", name.c_str(), missing);
        }
        return std::move(body.terrain);
    }

    static void markNamedUsed(const Loader& loader, const TerrainAsset& terrain) {
        terrain.forEachReference(
            [&](MaterialHandle material) { markUsed(loader, material); },
            [&](MeshHandle mesh) { markUsed(loader, mesh); }
        );
    }

    static void prefetchNamed(WorldReads& reads, const Body& body) {
        for (const std::string& layer : body.names.layers) prefetch<MaterialAsset>(reads, layer);
        for (const auto& parts : body.names.plants) {
            for (const auto& [mesh, material] : parts) prefetch<MaterialAsset>(reads, material);
        }
    }
};

template<typename Asset>
using Body = typename CookedKind<Asset>::Body;

// The content of a cooked file, and the file's key.
template<typename Asset>
struct ReadBody {
    Body<Asset> body;
    uint64_t    cooked = 0;
};

template<typename Asset>
struct KindReads {
    std::unordered_set<std::string>                  namesAsRead;  ///< What the graph held as its file gave it when the load began. None of it is prefetched.
    std::unordered_map<std::string, ReadBody<Asset>> bodies;       ///< What was prefetched, by name. The build takes each body out.
};

// Joined by tuple_cat, because a list made from the rows ends in a comma, which a list of types does not allow.
#define VKM_KIND_READS(tag, Asset, kindName, cooked) std::declval<std::tuple<KindReads<Asset>>>(),
using EveryKindReads = decltype(std::tuple_cat(VKM_ASSET_KINDS(VKM_KIND_READS) std::declval<std::tuple<>>()));
#undef VKM_KIND_READS

} // namespace

struct WorldReads {
    EveryKindReads kinds;
    AssetSet       used;
    AssetSet       added;
    bool           unseen = false;  ///< AsyncLoadQueue::isUnseen() of the graph that the world is loaded into.
};

namespace {

std::string described(AssetType type, const std::string& name, const TextureUse& use) {
    std::string what = std::string(Reflect::enumName(type)) + " '" + name + "'";
    const std::string spelled = rowUse(type, use);
    if (!spelled.empty()) what += " (read as " + spelled + ")";
    return what;
}

// What the exception that is being handled says.
std::string thrownWords() {
    try {
        throw;
    } catch (const std::exception& e) {
        return e.what();
    } catch (...) {
        return "an exception of an unknown kind";
    }
}

struct Served {
    std::optional<TableRow> row;
    std::string             why;  ///< Why no row serves the asset. Empty when one does.
};

// On any thread, so it reports nothing itself.
Served currentRow(AssetFolder& folder, AssetType type, const std::string& name, const TextureUse& use) {
    std::optional<TableRow> row = servingRow(folder, type, name, use);
    // The row of a mesh does not show that the settings of its file list other levels now, so the cook looks.
    if (const Cooker cooker = g_cooker.load(); cooker && (!row || type == AssetType::Mesh)) {
        cooker(folder, type, name, use);
        row = servingRow(folder, type, name, use);
        if (!row) return {{}, "its files did not cook (the log says why)"};
    }
    if (!row) {
        const std::string table = folder.tableFile().string();
        return {{}, "it is not in the asset table " + table + ": cook the project"};
    }
    if (row->kind != type) {
        const char* is = Reflect::enumName(row->kind);
        return {{}, std::string("it is a ") + is + ", not a " + Reflect::enumName(type)};
    }
    return {row, {}};
}

std::optional<TableRow> rowOrReport(
    const Loader& loader,
    AssetType type,
    const std::string& name,
    const TextureUse& use
) {
    Served served = currentRow(loader.folder(), type, name, use);
    if (!served.row) loader.reportMissing(type, name, use, std::move(served.why));
    return std::move(served.row);
}

// Refuse a name that nothing can serve before a stub is made for it, so that the reference does not point to an empty asset.
bool canServe(const Loader& loader, AssetType type, const std::string& name, const TextureUse& use) {
    if (!g_cooker.load()) return rowOrReport(loader, type, name, use).has_value();
    std::string why;
    std::error_code ec;
    if (AssetName::kindOf(name) != type) {
        why = std::string("it names no ") + Reflect::enumName(type) + " file";
    } else if (!std::filesystem::exists(loader.folder().resolve(AssetName::fileOf(name)), ec)) {
        why = "its file " + AssetName::fileOf(name) + " is not there";
    }
    if (why.empty()) return true;
    loader.reportMissing(type, name, use, std::move(why));
    return false;
}

template<typename Asset>
std::optional<ReadBody<Asset>> readCooked(AssetFolder& folder, const TableRow& row, const ReadAs& as) {
    const Path path = folder.cookedFile(row.cooked);
    ReadBody<Asset> read{{}, row.cooked};
    if (CookedKind<Asset>::read(path, as, read.body)) return read;
    // The header was good and the body was not. Without the file, the next load cooks it again.
    if (g_cooker.load()) {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
    return std::nullopt;
}

ReadAs readAs(const Loader& loader, const TextureUse& use) {
    return {use, loader.resources().loads()->isUnseen()};
}

template<typename Asset>
std::optional<ReadBody<Asset>> readBody(const Loader& loader, const std::string& name) {
    const std::optional<TableRow> row = rowOrReport(loader, ASSET_TYPE<Asset>, name, {});
    if (!row) return std::nullopt;
    std::optional<ReadBody<Asset>> read = readCooked<Asset>(loader.folder(), *row, readAs(loader, {}));
    if (!read) loader.reportMissing(ASSET_TYPE<Asset>, name, {}, "its cooked file could not be read - it is left out");
    return read;
}

// It must not throw, or the asset that waits for this read would stay in loading.
template<typename Asset>
Asset readOrEmpty(AssetFolder& folder, const std::string& name, const ReadAs& as) {
    std::string why;
    try {
        Served served = currentRow(folder, ASSET_TYPE<Asset>, name, as.use);
        why = std::move(served.why);
        std::optional<ReadBody<Asset>> read;
        if (served.row) read = readCooked<Asset>(folder, *served.row, as);
        if (read) {
            read->body.setCooked(read->cooked);
            return std::move(read->body);
        }
    } catch (...) {
        why = "its cooked file does not read (" + thrownWords() + ")";
    }
    // Empty when a cooked file could not be read, which was logged.
    if (!why.empty()) LOG_ERROR("%s: %s", described(ASSET_TYPE<Asset>, name, as.use).c_str(), why.c_str());
    return {};
}

template<typename Asset>
std::function<void()> readOnPool(
    const Loader& loader,
    const Handle<Asset>& handle,
    const std::string& name,
    const TextureUse& use
) {
    AssetFolder* folder = &loader.folder();
    const uint64_t uid = loader.resources().get(handle).uid();
    std::weak_ptr<AsyncLoadQueue> loads = loader.resources().loads();
    const ReadAs as = readAs(loader, use);
    return [folder, loads, handle, uid, name, as]() {
        Asset read = readOrEmpty<Asset>(*folder, name, as);
        if (const std::shared_ptr<AsyncLoadQueue> queue = loads.lock()) {
            CookedKind<Asset>::push(*queue, {handle, uid, std::move(read)});
        }
    };
}

template<typename Asset>
Handle<Asset> addAsRead(const Loader& loader, Asset asset, const std::string& name) {
    ResourceManager& resources = loader.resources();
    Handle<Asset>    added;
    if (loader.isEngine()) added = resources.addPrivate(std::move(asset), loader.graphName(name));
    else                   added = resources.add(std::move(asset), name);
    if (added) {
        resources.markRead(added);
        resources.noteLoaded(ASSET_TYPE<Asset>, loader.graphName(name), useOf(resources.get(added)));
    }
    return added;
}

template<typename Asset>
std::optional<Asset> readAsset(const Loader& loader, const std::string& name) {
    std::optional<ReadBody<Asset>> read;
    if (WorldReads* world = loader.world()) {
        auto& bodies = std::get<KindReads<Asset>>(world->kinds).bodies;
        if (auto ahead = bodies.extract(name)) read = std::move(ahead.mapped());
    }
    if (!read) read = readBody<Asset>(loader, name);
    if (!read) return std::nullopt;
    Asset asset = CookedKind<Asset>::make(loader, name, std::move(read->body));
    asset.setCooked(read->cooked);
    return asset;
}

template<typename Asset>
Handle<Asset> addLoading(const Loader& loader, const std::string& name, const TextureUse& use) {
    if (!canServe(loader, ASSET_TYPE<Asset>, name, use)) return {};
    if (loader.readsNow()) {
        Asset read = readOrEmpty<Asset>(loader.folder(), name, readAs(loader, use));
        if (hasContent(read)) {
            CookedKind<Asset>::loadNamed(loader, name, read);
            return addAsRead(loader, std::move(read), name);
        }
        const Handle<Asset> empty = addAsRead(loader, CookedKind<Asset>::stub(use), name);
        loader.reportMissing(ASSET_TYPE<Asset>, name, use, "its file could not be read - it is left empty");
        return empty;
    }

    Asset stub = CookedKind<Asset>::stub(use);
    stub.loading = true;
    CookedKind<Asset>::loadNamed(loader, name, stub);

    const Handle<Asset> handle = addAsRead(loader, std::move(stub), name);
    std::function<void()> read   = readOnPool(loader, handle, name, use);
    if (DeferredReads* later = loader.later()) later->push_back(std::move(read));
    else                                       Platform::addTask(std::move(read));
    return handle;
}

template<typename Asset>
Handle<Asset> add(const Loader& loader, const std::string& name, const TextureUse& use) {
    if constexpr (CookedKind<Asset>::ON_POOL) {
        return addLoading<Asset>(loader, name, use);
    } else {
        std::optional<Asset> asset = readAsset<Asset>(loader, name);
        return asset ? addAsRead(loader, std::move(*asset), name) : Handle<Asset>{};
    }
}

// Every handle stays valid. When the file cannot be read, which is reported, the asset stays as it was.
template<typename Asset>
bool readAgain(
    const Loader& loader,
    const Handle<Asset>& handle,
    const std::string& name,
    const TextureUse& use
) {
    if constexpr (CookedKind<Asset>::ON_POOL) {
        Platform::addTask(readOnPool(loader, handle, name, use));
        return true;
    } else {
        try {
            std::optional<Asset> value = readAsset<Asset>(loader, name);
            if (!value || !loader.resources().swapValue(handle, *value)) return false;
            loader.resources().markRead(handle);
            return true;
        } catch (...) {
            loader.reportFailure(
                "Asset",
                described(ASSET_TYPE<Asset>, name, use),
                "its cooked file does not read (" + thrownWords() + "); left as it was"
            );
            return false;
        }
    }
}

// A hidden asset has no file.
bool isChanged(const Resource& asset) {
    return !asset.isHidden() && !asset.isAsRead();
}

template<typename Asset>
void markUsed(const Loader& loader, const Handle<Asset>& handle) {
    // A game's code may have removed an asset that another one still names.
    if (loader.resources().isAlive(handle)) loader.world()->used.add(handle);
}

template<typename Asset>
bool isLoading(const Asset& asset) {
    if constexpr (CookedKind<Asset>::ON_POOL) return asset.loading;
    else                                      return false;
}

// Marks what the asset names after it was read again, because its file can name other assets.
template<typename Asset>
void completeUse(const Loader& loader, const Handle<Asset>& handle) {
    ResourceManager& resources = loader.resources();
    if (!resources.isAlive(handle)) return;
    const Asset& asset = resources.get(handle);
    if (isChanged(asset) && !isLoading(asset)) {
        const std::string name = asset.name();
        readAgain(loader, handle, name, useOf(asset));
        if constexpr (CookedKind<Asset>::ON_POOL) {
            // So that the load waits for it as for a first read.
            resources.edit(handle).loading = true;
        }
    }
    CookedKind<Asset>::markNamedUsed(loader, resources.get(handle));
}

template<typename Asset>
Handle<Asset> load(const Loader& loader, const std::string& name, const TextureUse& use) {
    if (name.empty()) return {};
    if (const Handle<Asset> held = CookedKind<Asset>::find(loader.resources(), loader.graphName(name), use)) {
        if (loader.world()) markUsed(loader, held);
        return held;
    }
    try {
        const Handle<Asset> added = add<Asset>(loader, name, use);
        if (added && loader.world()) {
            loader.world()->used.add(added);
            loader.world()->added.add(added);
        }
        return added;
    } catch (...) {
        loader.reportMissing(
            ASSET_TYPE<Asset>,
            name,
            use,
            "its cooked file does not read (" + thrownWords() + "); left unresolved"
        );
        return {};
    }
}

template<typename Asset>
void prefetch(WorldReads& reads, const std::string& name) {
    if constexpr (!CookedKind<Asset>::ON_POOL) {
        KindReads<Asset>& kind = std::get<KindReads<Asset>>(reads.kinds);
        if (name.empty() || kind.namesAsRead.count(name) > 0 || kind.bodies.count(name) > 0) return;
        AssetFolder& folder = AssetFolder::project();
        std::optional<ReadBody<Asset>> read;
        try {
            const Served served = currentRow(folder, ASSET_TYPE<Asset>, name, {});
            if (served.row) read = readCooked<Asset>(folder, *served.row, {{}, reads.unseen});
        } catch (...) {
            LOG_DEBUG("%s is not prefetched (%s); its build reads it again", name.c_str(), thrownWords().c_str());
            return;
        }
        if (!read) return;
        CookedKind<Asset>::prefetchNamed(reads, read->body);
        kind.bodies.emplace(name, std::move(*read));
    }
}

} // namespace

void setCooker(Cooker cooker) {
    g_cooker.store(cooker);
}

bool cooks() {
    return g_cooker.load() != nullptr;
}

bool canRead(const AssetFolder& folder, const std::string& name) {
    if (folder.contains(name)) return true;
    std::error_code error;
    return cooks() && std::filesystem::is_regular_file(folder.resolve(name), error);
}

bool loadsNothing(const AssetFolder& folder) {
    return !cooks() && !folder.hasTable();
}

std::optional<TableRow> servingRow(
    AssetFolder& folder,
    AssetType type,
    const std::string& name,
    const TextureUse& use
) {
    const auto usable = [&](const std::string& spelled) {
        std::optional<TableRow> row = folder.find(name, spelled);
        if (row && g_cooker.load() && !folder.isCurrent(*row)) row.reset();
        return row;
    };
    if (type == AssetType::Mesh) {
        if (std::optional<TableRow> unwrapped = usable(LIGHTMAP_USE)) return unwrapped;
    }
    return usable(rowUse(type, use));
}

Loader::Loader(ResourceManager& resources)
    : m_resources(&resources)
    , m_folder(&AssetFolder::project())
{}

Loader Loader::engine(ResourceManager& resources) {
    Loader loader(resources);
    loader.m_folder = &AssetFolder::engine();
    return loader;
}

Loader Loader::readingNow() const {
    Loader loader = *this;
    loader.m_readsNow = true;
    return loader;
}

Loader Loader::readingLater(DeferredReads& reads) const {
    Loader loader = *this;
    loader.m_later = &reads;
    return loader;
}

Loader Loader::building(WorldAssets& world) const {
    VKM_ASSERT(!isEngine(), "a world's build loads the project's assets");
    Loader loader = *this;
    loader.m_world = world.m_reads.get();
    return loader;
}

Loader Loader::notingFailures(LoadFailures& failures) const {
    Loader loader = *this;
    loader.m_failures = &failures;
    return loader;
}

void Loader::reportFailure(const char* category, std::string source, std::string message) const {
    if (m_failures) m_failures->push_back({category ? category : "", source, message});
    reportError(category, std::move(source), std::move(message));
}

void Loader::reportMissing(
    AssetType type,
    const std::string& name,
    const TextureUse& use,
    std::string why
) const {
    std::string source = described(type, name, use);
    const auto same = [&](const ErrorReport& failure) { return failure.source == source; };
    if (m_failures && std::none_of(m_failures->begin(), m_failures->end(), same)) {
        m_failures->push_back({"Asset", source, why});
    }
    if (!m_resources->noteMissing(type, graphName(name), use)) return;
    // The host said once, as it opened the project, that nothing here loads (Host::start).
    if (!loadsNothing(*m_folder)) reportError("Asset", std::move(source), std::move(why));
}

bool Loader::isEngine() const {
    return m_folder == &AssetFolder::engine();
}

std::string Loader::graphName(const std::string& name) const {
    return isEngine() && !name.empty() ? engineAssetName(name) : name;
}

template<typename Asset>
Handle<Asset> loadAsset(const std::string& name, const Loader& loader) {
    return load<Asset>(loader, name, {});
}

#define VKM_LOAD_ASSET(tag, Asset, kindName, cooked) \
    template Handle<Asset> loadAsset<Asset>(const std::string&, const Loader&);
VKM_ASSET_KINDS(VKM_LOAD_ASSET)
#undef VKM_LOAD_ASSET

TextureHandle loadTexture(const std::string& name, const TextureUse& use, const Loader& loader) {
    return load<TextureAsset>(loader, name, use);
}

std::vector<MeshHandle> loadLevels(const std::string& mesh, const Loader& loader) {
    std::vector<MeshHandle> levels;
    for (uint32_t number = 1;; ++number) {
        const std::string name = AssetName::level(mesh, number);
        if (!servingRow(loader.folder(), AssetType::Mesh, name, {})) return levels;
        if (const MeshHandle level = load<MeshAsset>(loader, name, {})) levels.push_back(level);
    }
}

StorageIndex loadAsset(AssetType type, const std::string& name, const Loader& loader) {
    return withAssetKind(type, [&](auto kind) {
        return load<typename decltype(kind)::Type>(loader, name, {}).key;
    });
}

bool reloadAsset(AssetType type, const std::string& name, const TextureUse& use, const Loader& loader) {
    return withAssetKind(type, [&](auto kind) {
        using Asset = typename decltype(kind)::Type;
        const Handle<Asset> held = CookedKind<Asset>::find(
            loader.resources(),
            loader.graphName(name),
            use
        );
        return held && readAgain(loader, held, name, use);
    });
}

std::string engineAssetName(const std::string& name) {
    return AssetFolder::engine().resolve(name).generic_string();
}

void startReads(DeferredReads& reads) {
    for (std::function<void()>& read : reads) Platform::addTask(std::move(read));
    reads.clear();
}

TextureAsset readTexture(AssetFolder& folder, const std::string& name, const TextureUse& use) {
    TextureAsset texture = readOrEmpty<TextureAsset>(folder, name, {use});
    if (!hasContent(texture)) reportError("Asset", name, "could not be read - it is left empty");
    return texture;
}

AudioClipAsset readSound(AssetFolder& folder, const std::string& name) {
    return readOrEmpty<AudioClipAsset>(folder, name, {});
}

WorldAssets::WorldAssets(const ResourceManager& resources)
    : m_reads(std::make_unique<WorldReads>())
{
    m_reads->unseen = resources.loads()->isUnseen();
    forEachAssetKind([&](auto kind) {
        using Asset = typename decltype(kind)::Type;
        if constexpr (!CookedKind<Asset>::ON_POOL) {
            std::unordered_set<std::string>& asRead = std::get<KindReads<Asset>>(m_reads->kinds).namesAsRead;
            resources.forEachOfType<Asset>([&](Handle<Asset>, const Asset& asset) {
                if (!asset.isHidden() && asset.isAsRead()) asRead.insert(asset.name());
            });
        }
    });
}

WorldAssets::~WorldAssets() = default;

void WorldAssets::prefetch(const AssetNames& names) {
    for (const auto& [type, name] : names) {
        withAssetKind(type, [this, &assetName = name](auto kind) {
            Vkm::Engine::prefetch<typename decltype(kind)::Type>(*m_reads, assetName);
        });
    }
}

void WorldAssets::completeUsed(const Loader& loader) {
    const Loader world = loader.building(*this);
    AssetSet completed;
    const auto left = [&] {
        std::vector<std::pair<AssetType, StorageIndex>> found;
        m_reads->used.forEach([&](AssetType type, StorageIndex key) {
            if (completed.add(type, key)) found.emplace_back(type, key);
        });
        return found;
    };
    // Each one can name others, which are then used too.
    for (auto found = left(); !found.empty(); found = left()) {
        for (const auto& [type, key] : found) {
            withAssetKind(type, [&, index = key](auto kind) {
                completeUse(world, Handle<typename decltype(kind)::Type>{index});
            });
        }
    }
}

const AssetSet& WorldAssets::used() const {
    return m_reads->used;
}

const AssetSet& WorldAssets::added() const {
    return m_reads->added;
}

} // namespace Vkm::Engine
