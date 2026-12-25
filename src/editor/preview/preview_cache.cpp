#include "preview/preview_cache.h"

#include <algorithm>
#include <utility>

#include "base/fnv1a.h"
#include "core/frame_work.h"
#include "io/asset/asset_folder.h"
#include "preview/preview_assets.h"
#include "preview/preview_framing.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "system/render/editor_render_hooks.h"

namespace Vkm::Engine {

namespace {

constexpr uint32_t KIND_SHIFT = 40;  ///< The lowest bit of the asset's kind in a key. Its slot is below.

constexpr uint64_t VIEWPORT_KEY_BIT = 1ull << 56;
constexpr uint64_t PREFAB_KEY_BIT   = 1ull << 57;  ///< Above the hash of the prefab's path.
constexpr uint64_t LIBRARY_KEY_BIT  = 1ull << 58;  ///< Above the asset's kind and the hash of its name.
constexpr uint64_t PLAYING_KEY      = 1ull << 59;  ///< The one key of playing pictures.
static_assert(
    ((static_cast<uint64_t>(AssetType::Count) + 1ull) << KIND_SHIFT) < VIEWPORT_KEY_BIT,
    "A thumbnail's key stops below the viewports'"
);

constexpr bool THUMBNAIL_SKY = false;  ///< Whether a thumbnail is drawn under the scene's sky.

bool complete(const ResourceManager& resources, const std::vector<PreviewDraw>& draws) {
    for (const PreviewDraw& draw : draws) {
        const MeshAsset* mesh = resources.tryGet(draw.mesh);
        const MaterialAsset* material = resources.tryGet(draw.material);
        if (!mesh || mesh->loading || !material) return false;
        bool landed = true;
        const auto check = [&](TextureHandle map) {
            const TextureAsset* texture = map ? resources.tryGet(map) : nullptr;
            if (texture && texture->loading) landed = false;
        };
#define VKM_PREVIEW_CHECK_MAP(key, member, slot, usage) check(material->member);
        VKM_MATERIAL_MAPS(VKM_PREVIEW_CHECK_MAP)
#undef VKM_PREVIEW_CHECK_MAP
        if (!landed) return false;
    }
    return true;
}

bool drawable(const ResourceManager& resources, const std::vector<PreviewDraw>& draws) {
    return !draws.empty() && std::none_of(draws.begin(), draws.end(), [&](const PreviewDraw& draw) {
        const MeshAsset* mesh = resources.tryGet(draw.mesh);
        return mesh && mesh->loading;
    });
}

void frameTile(PreviewRequest& req, const ResourceManager& resources, float framed) {
    req.width  = PreviewCache::THUMB_SIZE;
    req.height = PreviewCache::THUMB_SIZE;
    const Math::AABB box = previewBox(resources, req.draws);
    PreviewFraming framing;
    framing.frame(box, framed);
    framing.apply(req, box);
}

} // namespace

PreviewCache::PreviewCache(EditorRenderHooks& hooks)
    : m_hooks(hooks)
    , m_lane(hooks.pictureTimer()) {
    m_lane.add(m_job, 0, "previews");
    m_full.set();
}

uint64_t PreviewCache::thumbnailKey(AssetType type, uint32_t id) {
    return ((static_cast<uint64_t>(type) + 1ull) << KIND_SHIFT) | id;
}

uint64_t PreviewCache::viewportKey(AssetType type, StorageIndex key) {
    return VIEWPORT_KEY_BIT | (static_cast<uint64_t>(type) << KIND_SHIFT) | key.index;
}

uint64_t PreviewCache::prefabKey(const std::string& path) {
    return PREFAB_KEY_BIT | (fnv1a64(path) & (VIEWPORT_KEY_BIT - 1));
}

uint64_t PreviewCache::libraryKey(AssetType type, const std::string& name) {
    const uint64_t named = fnv1a64(name) & ((1ull << KIND_SHIFT) - 1);
    return LIBRARY_KEY_BIT | (static_cast<uint64_t>(type) << KIND_SHIFT) | named;
}

uint64_t PreviewCache::materialStamp(const ResourceManager& resources, MaterialHandle material) {
    const MaterialAsset* asset = resources.tryGet(material);
    if (!asset) return 0;

    // A texture that loads later changes the stamp.
    uint64_t stamp = FNV1A_OFFSET_BASIS;
    const auto fold = [&](const Resource* shown) {
        const uint64_t parts[] = {shown ? shown->uid() : 0, shown ? shown->version() : 0};
        stamp = fnv1a64Bytes(parts, sizeof(parts), stamp);
    };
    fold(asset);
#define VKM_PREVIEW_FOLD_MAP(key, member, slot, usage) fold(resources.tryGet(asset->member));
    VKM_MATERIAL_MAPS(VKM_PREVIEW_FOLD_MAP)
#undef VKM_PREVIEW_FOLD_MAP
    return stamp;
}

GpuTextureId PreviewCache::viewport(ResourceManager& resources, PreviewRequest req, uint64_t version) {
    if (req.draws.empty()) return 0;
    for (const PreviewDraw& draw : req.draws) {
        if (!draw.material || !draw.mesh) return 0;
    }

    version = fnv1a64Bytes(&version, sizeof(version), m_hooks.previewLook(req.sky));
    for (const PreviewDraw& draw : req.draws) {
        const uint64_t material = materialStamp(resources, draw.material);
        version = fnv1a64Bytes(&material, sizeof(material), version);
    }

    const GpuTextureId cached = latest(req.key);
    const auto it = m_shown.find(req.key);
    if (cached && it != m_shown.end() && it->second.stamp == version) return cached;
    return noted(req.key, version, m_hooks.renderPreview(req, resources), {});
}

GpuTextureId PreviewCache::textureViewport(
    const ResourceManager& resources,
    const TexturePictureRequest& req,
    uint64_t version
) {
    const GpuTextureId cached = latest(req.key);
    const auto it = m_shown.find(req.key);
    if (cached && it != m_shown.end() && it->second.stamp == version) return cached;
    return noted(req.key, version, m_hooks.renderTexturePicture(req, resources), {});
}

bool PreviewCache::due(uint64_t key, uint64_t stamp, bool onDisk) const {
    const uint64_t look = looked(stamp);
    const auto it = m_shown.find(key);
    if (it != m_shown.end()) {
        if (it->second.waiting) return false;
        if (it->second.stamp == look && latest(key)) return false;
    }
    return !m_full[DRAWN] || (onDisk && m_settled && !m_full[ASKED] && worthReading(key, look));
}

GpuTextureId PreviewCache::thumbnail(
    ResourceManager& resources,
    PreviewRequest req,
    uint64_t stamp,
    std::initializer_list<Pictured> pictured,
    float framed
) {
    for (const PreviewDraw& draw : req.draws) {
        if (!draw.material || !draw.mesh) return latest(req.key);
    }
    const auto from = [&] { return makingOf(pictured, req.draws, resources); };
    std::function<GpuTextureId(std::vector<uint8_t>&)> draw;
    if (drawable(resources, req.draws)) draw = [&](std::vector<uint8_t>&) {
        frameTile(req, resources, framed);
        return m_hooks.renderPreview(req, resources);
    };
    return make(req.key, stamp, DRAWN, complete(resources, req.draws), from, draw);
}

GpuTextureId PreviewCache::picture(
    const ResourceManager& resources,
    uint64_t key,
    uint64_t stamp,
    Pictured pictured,
    const std::function<std::vector<uint8_t>()>& paint
) {
    const auto from = [&] { return makingOf({pictured}, {}, resources); };
    const auto draw = [&](std::vector<uint8_t>& pixels) {
        pixels = paint();
        return m_hooks.uploadPicture(key, THUMB_SIZE, pixels);
    };
    return make(key, stamp, PAINTED, true, from, draw);
}

GpuTextureId PreviewCache::texturePicture(
    ResourceManager& resources,
    uint64_t key,
    uint64_t stamp,
    TextureHandle texture
) {
    const TextureAsset* asset = resources.tryGet(texture);
    if (!asset) return latest(key);
    const auto from = [&] { return makingOf({{AssetType::Texture, asset}}, {}, resources); };
    const auto draw = [&](std::vector<uint8_t>&) {
        return m_hooks.renderTexturePicture(textureTile(key, THUMB_SIZE, texture, *asset), resources);
    };
    return make(key, stamp, DRAWN, !asset->loading, from, draw);
}

GpuTextureId PreviewCache::make(
    uint64_t key,
    uint64_t stamp,
    Meter meter,
    bool whole,
    const std::function<PictureMaking()>& from,
    const std::function<GpuTextureId(std::vector<uint8_t>&)>& draw
) {
    const uint64_t look = looked(stamp);
    std::optional<PictureMaking> making;
    bool stays = false;
    if (m_settled && worthReading(key, look)) {
        spend(ASKED, [&] {
            making = from();
            stays  = fromDisk(key, look, *making);
            return true;
        });
    }
    if (stays || !draw) return latest(key);

    GpuTextureId drawn = 0;
    std::vector<uint8_t> pixels;
    spend(meter, [&] {
        if (m_settled && !making) making = from();
        drawn = draw(pixels);
        return drawn != 0;
    });
    if (!whole || !making) making = PictureMaking{};
    return noted(key, look, drawn, std::move(*making), std::move(pixels));
}

bool PreviewCache::spend(Meter meter, const std::function<bool()>& make) {
    if (m_full[meter]) return false;
    m_meter = meter;
    m_make  = &make;
    m_work->run(m_lane);
    const bool ran = !std::exchange(m_make, nullptr);
    m_full[meter] = !ran;
    return ran;
}

std::optional<FrameJob::Piece> PreviewCache::nextPiece() {
    if (!m_make) return std::nullopt;
    return FrameJob::Piece{m_meter, 1, m_meter != ASKED};
}

uint64_t PreviewCache::runPiece(uint64_t) {
    return (*std::exchange(m_make, nullptr))() ? 1 : 0;
}

void PreviewCache::reserve() {
    m_full.set(DRAWN).set(PAINTED);
}

bool PreviewCache::coming(uint64_t key) const {
    const auto it = m_shown.find(key);
    return it == m_shown.end() || it->second.waiting;
}

GpuTextureId PreviewCache::libraryPicture(uint64_t key, AssetType type, const std::string& name) {
    // An entry holds its picture, one still to come, or none.
    if (m_shown.count(key) != 0) return latest(key);
    if (!m_settled) return 0;
    spend(ASKED, [&] {
        Shown& shown = m_shown[key];
        const uint64_t row = KeptPictures::keyInLibrary(type, name);
        if (row == 0) return true;
        PictureMaking wanted;
        wanted.look = diskLook();
        wanted.sources.push_back({type, name, row});
        shown.asked   = wanted.hash();
        shown.waiting = true;
        m_disk.read(key, KeptPictures::pathOf(type, name), std::move(wanted), false);
        return true;
    });
    return 0;
}

GpuTextureId PreviewCache::playing(ResourceManager& resources, PreviewRequest req) {
    if (req.draws.empty()) return 0;
    for (const PreviewDraw& draw : req.draws) {
        if (!draw.material || !draw.mesh) return 0;
    }
    req.key = PLAYING_KEY;
    spend(PLAYING, [&] {
        frameTile(req, resources, PreviewFraming{}.distance);
        return m_hooks.renderPreview(req, resources) != 0;
    });
    return latest(PLAYING_KEY);
}

void PreviewCache::stopPlaying() {
    evict(PLAYING_KEY);
}

uint64_t PreviewCache::looked(uint64_t stamp) const {
    return fnv1a64Bytes(&stamp, sizeof(stamp), m_hooks.previewLook(THUMBNAIL_SKY));
}

uint64_t PreviewCache::diskLook() const {
    const uint64_t parts[] = {KeptPictures::FORMAT, m_hooks.previewLook(THUMBNAIL_SKY), THUMB_SIZE};
    return fnv1a64Bytes(parts, sizeof(parts));
}

bool PreviewCache::worthReading(uint64_t key, uint64_t look) const {
    const auto it = m_shown.find(key);
    if (it == m_shown.end()) return true;
    const Shown& shown = it->second;
    if (shown.asked != 0 && shown.askedAt == look) return false;
    return shown.made != 0 || !latest(key);
}

uint64_t PreviewCache::inMemory(AssetType type, const Resource& asset, const ResourceManager& resources) {
    const uint64_t revision = AssetFolder::project().revision();
    InMemory& known = m_inMemory[asset.uid()];
    // An asset's version is never 0, so a new entry is always filled here.
    if (known.version != asset.version() || known.revision != revision) {
        known = {asset.version(), revision, KeptPictures::keyInMemory(type, asset, resources)};
    }
    return known.key;
}

PictureMaking PreviewCache::makingOf(
    std::initializer_list<Pictured> pictured,
    const std::vector<PreviewDraw>& draws,
    const ResourceManager& resources
) {
    if (pictured.size() == 0 || !pictured.begin()->asset || pictured.begin()->asset->isHidden()) return {};

    PictureMaking making;
    making.look = diskLook();
    bool keepable = true;
    // Hidden assets are the stage's own, so KeptPictures::FORMAT covers a change to them.
    const auto add = [&](AssetType type, const Resource* asset) {
        if (!keepable || !asset || asset->isHidden()) return;
        for (const PictureSource& source : making.sources) {
            if (source.type == type && source.name == asset->name()) return;
        }
        const uint64_t key = inMemory(type, *asset, resources);
        if (key == 0) keepable = false;
        making.sources.push_back({type, asset->name(), key});
    };
    for (const Pictured& asset : pictured) add(asset.type, asset.asset);
    for (const PreviewDraw& draw : draws) {
        add(AssetType::Mesh, resources.tryGet(draw.mesh));
        const MaterialAsset* material = resources.tryGet(draw.material);
        if (!material) continue;
        // The materials that it blends would not be listed as sources.
        if (material->layered()) keepable = false;
        add(AssetType::Material, material);
#define VKM_PREVIEW_ADD_MAP(key, member, slot, usage) add(AssetType::Texture, resources.tryGet(material->member));
        VKM_MATERIAL_MAPS(VKM_PREVIEW_ADD_MAP)
#undef VKM_PREVIEW_ADD_MAP
    }
    return keepable ? making : PictureMaking{};
}

bool PreviewCache::fromDisk(uint64_t key, uint64_t look, const PictureMaking& making) {
    const uint64_t made = making.hash();
    if (made == 0) return false;

    Shown& shown = m_shown[key];
    // The stamp changed but the picture would show the same, as when a map finished loading after the picture came from the disk.
    if (made == shown.made && latest(key)) {
        shown.stamp = look;
        return true;
    }
    // The disk had no picture that fits.
    if (made == shown.asked) return false;

    shown.asked   = made;
    shown.askedAt = look;
    shown.waiting = true;
    const PictureSource& first = making.sources.front();
    m_disk.read(key, KeptPictures::pathOf(first.type, first.name), making, true);
    return true;
}

GpuTextureId PreviewCache::noted(
    uint64_t key,
    uint64_t look,
    GpuTextureId drawn,
    PictureMaking making,
    std::vector<uint8_t> pixels
) {
    if (!drawn) return latest(key);
    Shown& shown = m_shown[key];
    shown.stamp = look;
    shown.made  = making.hash();
    if (shown.made == 0) return drawn;

    if (!pixels.empty()) {
        m_disk.write(std::move(making), THUMB_SIZE, std::move(pixels));
    } else if (m_keeping.count(key) == 0 && m_hooks.readPicture(key)) {
        // One read of a key at a time.
        m_keeping.emplace(key, std::move(making));
    }
    return drawn;
}

void PreviewCache::evict(uint64_t key) {
    m_shown.erase(key);
    // The GPU still hands the picture over, and by then the key may be of another asset.
    if (const auto it = m_keeping.find(key); it != m_keeping.end()) it->second = {};
    m_hooks.releasePreview(key);
}

void PreviewCache::evictOther(AssetType type, StorageIndex asset) {
    const uint64_t key = thumbnailKey(type, asset.index);
    if (m_shown[key].generation == asset.generation) return;
    evict(key);
    m_shown[key].generation = asset.generation;
}

void PreviewCache::follow(uint64_t graph) {
    if (graph == m_graph) return;
    m_graph = graph;
    m_shown.clear();
    for (auto& [key, making] : m_keeping) making = {};
    m_inMemory.clear();
    m_disk.forget();
    m_answer.reset();
    m_hooks.releaseAllPreviews();
}

void PreviewCache::onFrameBegin(FrameWork& work, bool settled) {
    m_work    = &work;
    m_settled = settled;
    m_full.reset();

    PictureRead read;
    while (m_hooks.collectPicture(read)) {
        const auto it = m_keeping.find(read.key);
        if (it == m_keeping.end()) continue;
        m_disk.write(std::move(it->second), read.side, std::move(read.pixels));
        m_keeping.erase(it);
    }

    while (m_answer || (m_answer = m_disk.nextAnswer())) {
        const auto it = m_shown.find(m_answer->key);
        if (it != m_shown.end() && it->second.asked == m_answer->made) {
            Shown& shown = it->second;
            bool laid    = false;
            const auto lay = [&] {
                laid = m_hooks.uploadPicture(m_answer->key, m_answer->side, m_answer->pixels) != 0;
                return laid;
            };
            if (!m_answer->pixels.empty() && !spend(LAID, lay)) break;
            shown.waiting = false;
            if (laid) {
                shown.stamp = shown.askedAt;
                shown.made  = m_answer->made;
            }
        }
        m_answer.reset();
    }
}

} // namespace Vkm::Engine
