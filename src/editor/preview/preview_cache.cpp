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
#include "world_stamp.h"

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
        if (!mesh || mesh->loading || !material || !PreviewCache::mapsRead(resources, *material)) return false;
    }
    return true;
}

bool drawable(const ResourceManager& resources, const std::vector<PreviewDraw>& draws) {
    return std::all_of(draws.begin(), draws.end(), [&](const PreviewDraw& draw) {
        const MeshAsset* mesh = resources.tryGet(draw.mesh);
        return draw.mesh && draw.material && !(mesh && mesh->loading);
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
    m_lane.add({*this, &PreviewCache::nextPiece, &PreviewCache::runPiece}, 0, "PreviewCache/Pictures");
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

bool PreviewCache::mapsRead(const ResourceManager& resources, const MaterialAsset& material) {
    bool read = true;
    const auto check = [&](TextureHandle map) {
        const TextureAsset* texture = map ? resources.tryGet(map) : nullptr;
        if (texture && texture->loading) read = false;
    };
#define VKM_PREVIEW_CHECK_MAP(key, member, slot, usage) check(material.member);
    VKM_MATERIAL_MAPS(VKM_PREVIEW_CHECK_MAP)
#undef VKM_PREVIEW_CHECK_MAP
    return read;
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
    if (cached && it != m_shown.end() && it->second.look == version) return cached;
    if (m_hooks.renderPreview(req, resources)) noted(req.key, version, {}, {});
    return latest(req.key);
}

GpuTextureId PreviewCache::textureViewport(
    const ResourceManager& resources,
    const TexturePictureRequest& req,
    uint64_t version
) {
    const GpuTextureId cached = latest(req.key);
    const auto it = m_shown.find(req.key);
    if (cached && it != m_shown.end() && it->second.look == version) return cached;
    if (m_hooks.renderTexturePicture(req, resources)) noted(req.key, version, {}, {});
    return latest(req.key);
}

GpuTextureId PreviewCache::thumbnail(
    ResourceManager& resources,
    uint64_t key,
    uint64_t stamp,
    const Figure& figure,
    std::initializer_list<Pictured> pictured,
    float framed
) {
    // Both pieces can run in one frame, and the figure is made for them once.
    std::optional<std::vector<PreviewDraw>> made;
    const auto draws = [&]() -> const std::vector<PreviewDraw>& {
        if (!made) made = figure();
        return *made;
    };
    const auto from = [&] {
        return pictured.size() > 0 ? makingOf(pictured, draws(), resources) : PictureMaking{};
    };
    const auto draw = [&](Drawn& drawn) {
        if (draws().empty()) {
            m_hooks.releasePreview(key);
            return true;
        }
        if (!drawable(resources, draws())) return false;
        drawn.whole = complete(resources, draws());
        PreviewRequest req;
        req.key   = key;
        req.draws = draws();
        frameTile(req, resources, framed);
        return m_hooks.renderPreview(req, resources) != 0;
    };
    return make(key, stamp, DRAWN, from, draw);
}

bool PreviewCache::isToBeDrawn(uint64_t key) const {
    const auto it   = m_shown.find(key);
    const Step step = it == m_shown.end() ? Step::Ask : it->second.step;
    return step == Step::Draw || (step == Step::Ask && !settled());
}

GpuTextureId PreviewCache::picture(
    const ResourceManager& resources,
    uint64_t key,
    uint64_t stamp,
    Pictured pictured,
    const std::function<std::vector<uint8_t>()>& paint
) {
    const auto from = [&] { return makingOf({pictured}, {}, resources); };
    const auto draw = [&](Drawn& drawn) {
        drawn.pixels = paint();
        return m_hooks.uploadPicture(key, THUMB_SIZE, drawn.pixels) != 0;
    };
    return make(key, stamp, PAINTED, from, draw);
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
    const auto draw = [&](Drawn& drawn) {
        drawn.whole = !asset->loading;
        return m_hooks.renderTexturePicture(textureTile(key, THUMB_SIZE, texture, *asset), resources) != 0;
    };
    return make(key, stamp, DRAWN, from, draw);
}

GpuTextureId PreviewCache::make(
    uint64_t key,
    uint64_t stamp,
    Meter meter,
    const std::function<PictureMaking()>& from,
    const std::function<bool(Drawn&)>& draw
) {
    const uint64_t look = looked(stamp);
    Shown& shown = m_shown[key];
    if (shown.look != look && shown.step != Step::Waiting) {
        shown.look = look;
        shown.step = Step::Ask;
    }

    // Ask the disk, else draw. A step that this frame has no room for is the next frame's.
    const bool asks = settled();
    if (shown.step == Step::Ask && asks) {
        spend(ASKED, [&] {
            readFromDisk(key, from());
            return true;
        });
    }
    if (isToBeDrawn(key)) {
        spend(meter, [&] {
            Drawn drawn;
            if (!draw(drawn)) return false;
            noted(key, look, asks && drawn.whole ? from() : PictureMaking{}, std::move(drawn.pixels));
            // Nothing to show is no measure of what a picture costs.
            return latest(key) != 0;
        });
    }
    return latest(key);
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
    return it == m_shown.end() || it->second.step == Step::Waiting;
}

GpuTextureId PreviewCache::libraryPicture(uint64_t key, AssetType type, const std::string& name) {
    // An entry holds its picture, one still to come, or none.
    if (m_shown.count(key) != 0) return latest(key);
    if (!settled()) return 0;
    spend(ASKED, [&] {
        PictureMaking wanted;
        if (const uint64_t row = KeptPictures::keyInLibrary(type, name)) {
            wanted.look = diskLook();
            wanted.sources.push_back({type, name, row});
        }
        readFromDisk(key, std::move(wanted));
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
    if (!pictured.begin()->asset || pictured.begin()->asset->isHidden()) return {};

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
    const auto addNamedBy = [&](const MeshAsset* mesh) {
        const uint64_t key = mesh ? KeptPictures::keyInLibrary(AssetType::Material, mesh->material) : 0;
        if (key != 0) making.sources.push_back({AssetType::Material, mesh->material, key});
    };
    for (const Pictured& asset : pictured) add(asset.type, asset.asset);
    for (const PreviewDraw& draw : draws) {
        add(AssetType::Mesh, resources.tryGet(draw.mesh));
        const MaterialAsset* material = resources.tryGet(draw.material);
        if (!material) {
            addNamedBy(resources.tryGet(draw.mesh));
            continue;
        }
        // The materials that it blends would not be listed as sources.
        if (material->layered()) keepable = false;
        add(AssetType::Material, material);
#define VKM_PREVIEW_ADD_MAP(key, member, slot, usage) add(AssetType::Texture, resources.tryGet(material->member));
        VKM_MATERIAL_MAPS(VKM_PREVIEW_ADD_MAP)
#undef VKM_PREVIEW_ADD_MAP
    }
    return keepable ? making : PictureMaking{};
}

void PreviewCache::readFromDisk(uint64_t key, PictureMaking making) {
    Shown& shown = m_shown[key];
    const uint64_t made = making.hash();
    // The stamp changed but the picture would show the same, as when a map finished loading after the picture came from the disk.
    if (made != 0 && made == shown.made) {
        shown.step = Step::Made;
        return;
    }
    // It is never kept, or the disk had none that fits.
    if (made == 0 || made == shown.asked) {
        shown.step = Step::Draw;
        return;
    }
    shown.asked = made;
    shown.step  = Step::Waiting;
    const PictureSource& first = making.sources.front();
    m_disk.read(key, KeptPictures::pathOf(first.type, first.name), making);
}

void PreviewCache::noted(uint64_t key, uint64_t look, PictureMaking making, std::vector<uint8_t> pixels) {
    Shown& shown = m_shown[key];
    shown.look = look;
    shown.made = making.hash();
    shown.step = Step::Made;
    if (shown.made == 0) return;

    if (!pixels.empty()) {
        m_disk.write(std::move(making), THUMB_SIZE, std::move(pixels));
    } else if (const auto it = m_keeping.find(key); it != m_keeping.end()) {
        // One read of a key at a time.
        it->second.next = std::move(making);
    } else if (m_hooks.readPicture(key)) {
        m_keeping.emplace(key, Keeping{std::move(making), {}});
    }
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

void PreviewCache::follow(const std::filesystem::path& project) {
    if (project == m_project) return;
    m_project = project;
    m_shown.clear();
    for (auto& [key, keeping] : m_keeping) keeping = {};
    m_inMemory.clear();
    m_disk.forget();
    KeptPictures::removeUnread();
    m_answer.reset();
    m_hooks.releaseAllPreviews();
}

bool PreviewCache::settled() const {
    return m_history && Engine::settled(*m_history, m_playing);
}

void PreviewCache::onFrameBegin(FrameWork& work, const CommandStack& history, bool playing) {
    m_work    = &work;
    m_history = &history;
    m_playing = playing;
    m_full.reset();

    PictureRead read;
    while (m_hooks.collectPicture(read)) {
        const auto it = m_keeping.find(read.key);
        if (it == m_keeping.end()) continue;
        m_disk.write(std::move(it->second.making), read.side, std::move(read.pixels));
        PictureMaking next = std::move(it->second.next);
        m_keeping.erase(it);
        // By now the key can have another picture still, or none.
        const auto     shown = m_shown.find(read.key);
        const uint64_t made  = next.hash();
        if (made == 0 || shown == m_shown.end() || shown->second.made != made) continue;
        if (m_hooks.readPicture(read.key)) m_keeping.emplace(read.key, Keeping{std::move(next), {}});
    }

    while (m_answer || (m_answer = m_disk.nextAnswer())) {
        const auto it = m_shown.find(m_answer->key);
        const bool awaited = it != m_shown.end() && it->second.step == Step::Waiting;
        if (awaited && it->second.asked == m_answer->made) {
            Shown& shown = it->second;
            bool laid    = false;
            const auto lay = [&] {
                laid = m_hooks.uploadPicture(m_answer->key, m_answer->side, m_answer->pixels) != 0;
                return laid;
            };
            if (!m_answer->pixels.empty() && !spend(LAID, lay)) break;
            shown.step = laid ? Step::Made : Step::Draw;
            if (laid) shown.made = m_answer->made;
        }
        m_answer.reset();
    }
}

} // namespace Vkm::Engine
