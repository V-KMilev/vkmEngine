#define VKM_LOG_CATEGORY "BACKEND::GL"

#include "asset/gl_asset_mirror.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "vkm_log/logger.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/compute_shader.h"
#include "vkm_opengl/texture/texture.h"

#include "base/profiler.h"
#include "core/frame/arrival/arrival_stages.h"
#include "core/frame/ui_draw_data.h"

#include "io/asset/engine_assets.h"
#include "resource/resource_manager.h"
#include "system/render/render_view.h"

#include "asset/gl_mesh.h"
#include "asset/gl_material.h"
#include "asset/gl_asset_texture.h"
#include "asset/gl_spent_textures.h"
#include "asset/gl_upload_sizes.h"
#include "convention/gl_bindings.h"

namespace Vkm::Engine {

namespace {

constexpr uint32_t WORD = 0;  ///< What is written to have the driver make what a first write makes.

template <typename Meter>
constexpr uint8_t meterOf(Meter meter) {
    return static_cast<uint8_t>(meter);
}

} // namespace

GLAssetMirror::GLAssetMirror(GLAssetPrograms& programs, GLSpentTextures& spent)
    : m_blocks(BAND_BYTES)
    , m_programs(programs)
    , m_spent(spent)
    , m_pages(static_cast<float>(RenderSettings{}.textureAnisotropy), programs.levels)
{
    // Its first write makes the stream: made here, with the mirror, so no frame makes it.
    m_blocks.write(&WORD, sizeof(WORD));
    growBlocks();
}

GLAssetMirror::~GLAssetMirror() = default;

void GLAssetMirror::endFrame() {
    m_resources = nullptr;
    m_blocks.endFrame();
    m_pages.endFrame();
    m_meshPool.endFrame();
}

template <typename GLT, typename AssetT>
GLAssetMirror::Slot<GLT>& GLAssetMirror::slotFor(std::vector<Slot<GLT>>& table, const Handle<AssetT>& handle) {
    if (handle.id() >= table.size()) table.resize(handle.id() + 1);
    Slot<GLT>& slot = table[handle.id()];
    if (slot.generation != handle.key.generation) {
        // The asset it was for is gone, its id given to this one.
        slot            = {};
        slot.generation = handle.key.generation;
    }
    return slot;
}

template <typename GLT, typename AssetT>
const GLAssetMirror::Slot<GLT>* GLAssetMirror::slotOf(const std::vector<Slot<GLT>>& table, const Handle<AssetT>& handle) {
    if (!handle || handle.id() >= table.size()) return nullptr;
    const Slot<GLT>& slot = table[handle.id()];
    return slot.generation == handle.key.generation ? &slot : nullptr;
}

template <typename AssetT>
bool GLAssetMirror::isDecoding(const AssetT& asset) {
    if constexpr (std::is_same_v<AssetT, MeshAsset> || std::is_same_v<AssetT, TextureAsset>) return asset.loading;
    else return false;
}

template <typename AssetT>
void GLAssetMirror::refresh(const Handle<AssetT>& handle, const ResourceManager& resources) {
    auto& slot = slotFor(tableOf(handle), handle);
    const AssetT& asset = resources.get(handle);
    if (isDecoding(asset) || slot.version == asset.version()) return;
    bringUp(slot, handle, asset);
    settle(slot, handle, asset, resources);
}

template <typename GLT, typename AssetT>
void GLAssetMirror::settle(
    Slot<GLT>& slot,
    const Handle<AssetT>& handle,
    const AssetT& asset,
    const ResourceManager& resources
) {
    slot.version = asset.version();
    slot.owed    = false;
    slot.whole   = false;
    slot.coming.reset();
    noteUp(handle, resources);
}

void GLAssetMirror::noteUp(const MeshHandle&, const ResourceManager&) {
    ++m_meshesRevision;
    ++m_castersRevision;
    ++m_looksRevision;
}

void GLAssetMirror::noteUp(const MaterialHandle& handle, const ResourceManager& resources) {
    const GLMaterial& material = *m_materials[handle.id()].gl;
    for (const GLMaterial::TextureBinding& binding : material.textureBindings()) addReader(binding.handle, handle.id(), resources);
    for (const MaterialHandle& layer : material.layers()) addReader(layer, handle.id(), resources);
    follow(handle.id());
    follow(m_materials[handle.id()].readers);
}

void GLAssetMirror::noteUp(const TextureHandle& handle, const ResourceManager&) {
    follow(m_textures[handle.id()].readers);
}

void GLAssetMirror::noteGone(const Slot<GLMesh>&) {
    ++m_meshesRevision;
    ++m_castersRevision;
    ++m_looksRevision;
}

void GLAssetMirror::noteGone(const Slot<GLMaterial>& slot) {
    if (slot.gl->layered()) slot.gl->layerMaps()->spend(m_spent);
    if (slot.gl->cutsItsShadow()) ++m_castersRevision;
    ++m_looksRevision;
    follow(slot.readers);
}

void GLAssetMirror::noteGone(const Slot<GLAssetTexture>& slot) {
    follow(slot.readers);
}

template <typename AssetT>
void GLAssetMirror::addReader(const Handle<AssetT>& read, uint32_t material, const ResourceManager& resources) {
    // A handle let go of names a slot that may be another's by now.
    if (!read || !resources.isAlive(read)) return;
    std::vector<uint32_t>& readers = slotFor(tableOf(read), read).readers;
    const auto at = std::lower_bound(readers.begin(), readers.end(), material);
    if (at == readers.end() || *at != material) readers.insert(at, material);
}

void GLAssetMirror::follow(const std::vector<uint32_t>& readers) {
    for (const uint32_t reader : readers) follow(reader);
}

void GLAssetMirror::follow(uint32_t material) {
    GLMaterial* copy = m_materials[material].gl.get();
    if (!copy) return;
    const uint64_t look = copy->look();
    const uint64_t cut  = copy->cut();
    copy->follow(*this);
    if (copy->cut() != cut) ++m_castersRevision;
    if (copy->look() != look) ++m_looksRevision;
}

void GLAssetMirror::bringUp(Slot<GLImage>& slot, const FontHandle&, const FontAsset& asset) {
    slot.gl = std::make_unique<GLImage>(asset);
}

void GLAssetMirror::bringUp(Slot<GLMaterial>& slot, const MaterialHandle& handle, const MaterialAsset& asset) {
    if (slot.gl) {
        if (slot.gl->layered() && !asset.layered()) slot.gl->layerMaps()->spend(m_spent);
        slot.gl->update(asset);
        return;
    }
    const uint32_t page = handle.id() / MATERIALS_PER_PAGE;
    const uint32_t at   = handle.id() % MATERIALS_PER_PAGE * MATERIAL_BLOCK_BYTES;
    while (m_blockPages.size() <= page) growBlocks();
    slot.gl = std::make_unique<GLMaterial>(asset, m_blocks, m_blockPages[page], at);
}

void GLAssetMirror::growBlocks() {
    m_blockPages.emplace_back("materials", BAND_BYTES, nullptr, 0);
}

void GLAssetMirror::bringUp(Slot<GLMesh>& slot, const MeshHandle&, const MeshAsset& asset) {
    putUp(slot, asset, m_meshPool);
}

void GLAssetMirror::bringUp(Slot<GLAssetTexture>& slot, const TextureHandle&, const TextureAsset& asset) {
    if (refuses(slot, asset)) return;
    if (regionBytes(slot, asset)) putRegions(slot, asset);
    else                          putUp(slot, asset, m_pages);
    slot.refused = false;
}

bool GLAssetMirror::refuses(Slot<GLAssetTexture>& slot, const TextureAsset& asset) {
    const std::string fault = asset.pixelData.empty() ? "it has no pixels" : findTextureFault(asset);
    if (fault.empty()) return false;
    // Nothing of it can go up, so what was drawn is drawn on; said once.
    const char* shown = slot.gl ? "it is drawn as it was" : "the missing-texture checker is drawn in its place";
    if (!slot.refused) LOG_WARNING("Texture '%s' cannot be uploaded - %s: %s", asset.name().c_str(), fault.c_str(), shown);
    slot.refused = true;
    return true;
}

std::optional<uint64_t> GLAssetMirror::regionBytes(const Slot<GLAssetTexture>& slot, const TextureAsset& asset) {
    if (!slot.gl || slot.refused || !slot.gl->canWriteRegion(asset)) return std::nullopt;
    const std::optional<std::vector<GridRegion>> regions = asset.changedSince(slot.version);
    if (!regions) return std::nullopt;
    uint64_t bytes = 0;
    for (const GridRegion& region : *regions) bytes += GLAssetTexture::carriedBytes(asset, region);
    return Vkm::OpenGL::StreamRing::roomFor(bytes, static_cast<uint32_t>(regions->size()));
}

void GLAssetMirror::putRegions(Slot<GLAssetTexture>& slot, const TextureAsset& asset) {
    const std::optional<std::vector<GridRegion>> regions = asset.changedSince(slot.version);
    for (const GridRegion& region : *regions) slot.gl->update(asset, region);
}

template <typename GLT, typename AssetT, typename Pool>
void GLAssetMirror::putUp(Slot<GLT>& slot, const AssetT& asset, Pool& pool) {
    if (slot.walked != asset.version()) slot.coming.reset();
    if (!slot.coming) {
        putAll(slot, asset, pool);
        return;
    }
    while (!slot.coming->written()) slot.coming->put(asset, UINT64_MAX);
    slot.gl = std::move(slot.coming);
}

template <typename GLT, typename AssetT, typename Pool>
void GLAssetMirror::putAll(Slot<GLT>& slot, const AssetT& asset, Pool& pool) {
    if (!slot.gl) slot.gl = std::make_unique<GLT>(pool);
    slot.gl->begin(asset);
    while (!slot.gl->written()) slot.gl->put(asset, UINT64_MAX);
}

template <typename GLT, typename AssetT, typename Pool>
uint64_t GLAssetMirror::putPiece(Slot<GLT>& slot, const AssetT& asset, Pool& pool, uint64_t most) {
    if (!slot.coming) {
        slot.coming = std::make_unique<GLT>(pool);
        slot.coming->begin(asset);
    }
    const uint64_t done = slot.coming->put(asset, most);
    if (slot.coming->written()) slot.gl = std::move(slot.coming);
    return done;
}

template <typename AssetT>
bool GLAssetMirror::ensure(const Handle<AssetT>& handle, const ResourceManager& resources) {
    if (!handle) return false;
    auto& slot = slotFor(tableOf(handle), handle);
    if (slot.checked == m_syncStamp) return false;
    slot.checked = m_syncStamp;
    refresh(handle, resources);
    return true;
}

template <typename AssetT>
void GLAssetMirror::releaseRemoved(const ResourceManager& resources) {
    auto& table = tableOf(Handle<AssetT>{});
    for (uint32_t id = 0; id < table.size(); ++id) {
        const Handle<AssetT> handle{StorageIndex{id, table[id].generation}};
        if (resources.isAlive(handle)) continue;
        const auto gone = std::exchange(table[id], {});
        if (gone.gl) noteGone(gone);
    }
}

void GLAssetMirror::releaseRemovedAssets(const ResourceManager& resources) {
    // The copies of assets the graph let go of go with them.
    const uint64_t held = resources.revision<MeshAsset, MaterialAsset, TextureAsset, FontAsset>();
    if (held == m_held) return;
    m_held = held;
    releaseRemoved<MeshAsset>(resources);
    releaseRemoved<MaterialAsset>(resources);
    releaseRemoved<TextureAsset>(resources);
    releaseRemoved<FontAsset>(resources);
}

void GLAssetMirror::invalidate() {
    m_meshes.clear();
    m_materials.clear();
    m_textures.clear();
    m_fontAtlases.clear();
    m_owed.clear();
    m_layered.clear();
    // The arrays stay; each of their layers is filled again as a material of the new graph claims it.
    m_decalLayers.clear();
    m_decalLaid.clear();
    m_decalLayerAt.clear();
    m_walked = 0;
    // Every copy is gone, and the new graph may bring none.
    ++m_meshesRevision;
    ++m_castersRevision;
    ++m_looksRevision;
}

void GLAssetMirror::setTextureAnisotropy(float maxAnisotropy) {
    if (maxAnisotropy == m_pages.anisotropy()) return;
    m_pages.setAnisotropy(maxAnisotropy);
    for (auto& slot : m_materials) {
        if (slot.gl) slot.gl->applyFiltering(maxAnisotropy);
    }
    m_decalMaps.setAnisotropy(maxAnisotropy);
}

void GLAssetMirror::beginChecks(const ResourceManager& resources) {
    ++m_syncStamp;
    releaseRemovedAssets(resources);
    // Here, outside every pass, as an upload draws (GLTexturePages::allocate).
    if (!m_missingTexture) m_missingTexture = std::make_unique<GLAssetTexture>(m_pages, readEngineImage(EngineImages::MISSING));
    if (!m_neutralMaps.isFilled()) m_neutralMaps.build({}, m_programs.layerCopy, m_pages.anisotropy(), m_spent);
}

void GLAssetMirror::ensureTexture(const TextureHandle& handle, const ResourceManager& resources) {
    beginChecks(resources);
    ensure(handle, resources);
}

void GLAssetMirror::ensureDrawn(
    const MeshHandle& mesh,
    const MaterialHandle& material,
    const ResourceManager& resources
) {
    beginChecks(resources);
    ensure(mesh, resources);
    ensureMaterial(material, resources);
}

void GLAssetMirror::ensureMaterial(const MaterialHandle& handle, const ResourceManager& resources) {
    // Its maps were checked with it the first time this stamp reached it.
    if (!ensure(handle, resources)) return;

    GLMaterial& material = *m_materials[handle.id()].gl;
    for (const GLMaterial::TextureBinding& binding : material.textureBindings()) ensure(binding.handle, resources);
    if (!material.layered()) return;
    // A layer's maps upload with it; its own layers, were it layered, are not read.
    for (const MaterialHandle& layer : material.layers()) ensureMaterial(layer, resources);
    // In a frame's sync, the Fills job makes and fills its arrays.
    if (m_resources) return;
    material.layerMaps()->build(layersOf(material.layers()), m_programs.layerCopy, m_pages.anisotropy(), m_spent);
    follow(handle.id());
}

GLLayerMaps::Layer GLAssetMirror::layerOf(const MaterialHandle& handle) const {
    const GLMaterial* material = getMaterial(handle);
    if (!material) return {};
    const auto map = [&](const TextureHandle& texture) {
        const GLAssetTexture* copy = getTexture(texture);
        // Neither up nor coming: it failed, or was removed.
        if (!copy && texture && !lacksCopy(texture)) copy = &missingTexture();
        return copy ? GLLayerMaps::Map{copy->place(), copy->uploadId()} : GLLayerMaps::Map{};
    };
    namespace Slots = GLBindings::TextureSlots;
    const TextureHandle combined = material->mapAt(Slots::AO_METALLIC_ROUGHNESS);
    const TextureHandle gltf     = material->mapAt(Slots::METALLIC_ROUGHNESS);
    return {
        map(material->mapAt(Slots::ALBEDO)),
        map(material->mapAt(Slots::NORMAL)),
        map(combined ? combined : gltf),
        !combined && static_cast<bool>(gltf)
    };
}

template <typename Materials>
const GLLayerMaps::Layers& GLAssetMirror::layersOf(const Materials& materials) const {
    m_layerScratch.clear();
    for (const MaterialHandle& material : materials) m_layerScratch.push_back(layerOf(material));
    return m_layerScratch;
}

std::optional<uint32_t> GLAssetMirror::decalLayerOf(const MaterialHandle& handle) const {
    if (handle.id() >= m_decalLayerAt.size() || m_decalLayerAt[handle.id()] == 0) return std::nullopt;
    const uint32_t layer = m_decalLayerAt[handle.id()] - 1;
    if (!(m_decalLayers[layer] == handle)) return std::nullopt;
    return layer;
}

void GLAssetMirror::claimDecalLayers(const std::vector<MaterialHandle>& materials) {
    // Those that hold a layer mark it first, so none of them loses it to one before it in the list.
    for (const MaterialHandle& material : materials) {
        if (const std::optional<uint32_t> layer = decalLayerOf(material)) m_decalLaid[*layer] = m_syncStamp;
    }
    size_t free = 0;
    for (const MaterialHandle& material : materials) {
        if (!material || decalLayerOf(material)) continue;
        while (free < m_decalLayers.size() && m_decalLaid[free] == m_syncStamp) ++free;
        if (free == m_decalLayers.size()) {
            if (free == GLTexturePages::MOST_LAYERS) {
                if (!std::exchange(m_saidDecalLayers, true)) {
                    LOG_WARNING("Past %u decal materials in a frame: the rest lay their color alone", GLTexturePages::MOST_LAYERS);
                }
                return;
            }
            m_decalLayers.emplace_back();
            m_decalLaid.push_back(0);
        }
        m_decalLayers[free] = material;
        m_decalLaid[free]   = m_syncStamp;
        // Else the material would lay the maps of the one that held it until its own are in.
        m_decalMaps.forget(static_cast<uint32_t>(free));
        if (material.id() >= m_decalLayerAt.size()) m_decalLayerAt.resize(material.id() + 1, 0);
        m_decalLayerAt[material.id()] = static_cast<uint32_t>(free) + 1;
    }
}

bool GLAssetMirror::lacksCopy(const TextureHandle& handle) const {
    const auto* slot = slotOf(m_textures, handle);
    return slot && !slot->gl && !slot->refused;
}

bool GLAssetMirror::lacksCopy(const MaterialHandle& handle) const {
    const auto* slot = slotOf(m_materials, handle);
    if (!slot) return false;
    if (!slot->gl) return true;
    const std::vector<GLMaterial::TextureBinding>& maps = slot->gl->textureBindings();
    return std::any_of(maps.begin(), maps.end(), [&](const GLMaterial::TextureBinding& map) { return lacksCopy(map.handle); });
}

bool GLAssetMirror::isComing(const MeshHandle& handle) const {
    const auto* slot = slotOf(m_meshes, handle);
    return slot && !slot->gl;
}

bool GLAssetMirror::isComing(const MaterialHandle& handle) const {
    if (lacksCopy(handle)) return true;
    const GLMaterial* material = getMaterial(handle);
    if (!material || !material->layered()) return false;
    const auto& layers = material->layers();
    return !material->layerMaps()->isFilled()
        || std::any_of(layers.begin(), layers.end(), [&](const MaterialHandle& layer) { return lacksCopy(layer); });
}

uint32_t GLAssetMirror::leftUpTo(uint64_t mark) const {
    const auto since    = std::partition_point(m_owed.begin(), m_owed.end(), [&](const Owed& owed) { return owed.turn <= mark; });
    const auto unfilled = std::count_if(m_layered.begin(), m_layered.end(), [&](const MaterialHandle& layered) {
        const auto* slot = slotOf(m_materials, layered);
        return slot && slot->turn <= mark && isComing(layered);
    });
    return static_cast<uint32_t>(since - m_owed.begin()) + static_cast<uint32_t>(unfilled);
}

uint32_t GLAssetMirror::deferred() const {
    const auto fills  = std::count_if(m_layered.begin(), m_layered.end(), [&](const MaterialHandle& layered) { return fillOf(layered).has_value(); });
    const bool decals = !m_decalLayers.empty() && m_decalMaps.next(layersOf(m_decalLayers)).has_value();
    return static_cast<uint32_t>(m_owed.size()) + static_cast<uint32_t>(fills) + (decals ? 1u : 0u);
}

void GLAssetMirror::sync(const RenderView& view, const ResourceManager& resources) {
    beginChecks(resources);
    m_resources = &resources;
    m_covered   = view.loadingCovers();
    m_reading   = m_covered && (!view.arrival || view.arrival->stage() <= ArrivalStages::Stage::Loads);
    syncSources(view, resources);
    queueChanged(resources);
    dropSettled();
}

void GLAssetMirror::syncSources(const RenderView& view, const ResourceManager& resources) {
    // Naming every RenderView member keeps the walk complete: a new member stops this compiling until it is classified.
    [[maybe_unused]] const auto& [
        viewportX,
        viewportY,
        viewportWidth,
        viewportHeight,
        surfaceWidth,
        surfaceHeight,
        frameSeconds,
        work,
        worldSeconds,
        arrival,
        camera,
        hasCamera,
        objects,
        lists,
        settings,
        display,
        environment,
        skyImage,
        grading,
        ui,
        splash,
        cover,
        loading,
        debug,
        worldEpoch
    ] = view;
    [[maybe_unused]] const auto& [
        lights,
        keyIndex,
        probes,
        decals,
        outlines,
        particles,
        stripPoints,
        particleTextures,
        irradianceVolume,
        waves,
        skinMatrices
    ] = view.lists;

    // Under the loading cover nothing of the world shows, so all of it is ahead of need.
    if (objects && !view.loadingCovers()) syncVisible(*objects, resources);
    // Decals are gathered scene-wide. A material's maps come ahead of need, not here: its decals wait till the decal arrays hold them. A place no decal uses holds none.
    if (decals.materials) {
        for (const MaterialHandle& material : *decals.materials) ensure(material, resources);
        claimDecalLayers(*decals.materials);
    }
    for (const TextureHandle& texture : particleTextures) ensure(texture, resources);
    // What the frame's settings name: the sky's image its light is baked from, the strip the frame is graded by.
    for (const TextureHandle& texture : {skyImage, grading}) ensure(texture, resources);
    // The cover is drawn as the UI is.
    for (const UIDrawData* overlay : {ui, cover}) {
        if (overlay) syncOverlay(*overlay, resources);
    }
}

void GLAssetMirror::syncVisible(const RenderObjects& objects, const ResourceManager& resources) {
    PROFILE_SCOPE("SyncAssets/Drawables");
    const PagedArray<ObjectFade>& fades = objects.fades;
    // Props are placed in runs, so a handle is mostly the one before it: checked once a run.
    MeshHandle     mesh;
    MaterialHandle material;
    for (const uint32_t object : objects.visible) {
        const ObjectDraw& draw = objects.draws[object];
        if (draw.mesh != mesh) ensure(draw.mesh, resources);
        if (draw.material != material) ensureMaterial(draw.material, resources);
        mesh     = draw.mesh;
        material = draw.material;
        // Across a hand-over the eye draws the next level too.
        if (object < fades.size()) ensure(fades[object].next, resources);
    }
}

void GLAssetMirror::syncOverlay(const UIDrawData& overlay, const ResourceManager& resources) {
    // Font atlases live in FontAssets, so they come from the text commands; images are textures.
    for (const UIDrawCmd& cmd : overlay.commands) {
        ensure(cmd.font, resources);
        ensure(cmd.image, resources);
    }
}

void GLAssetMirror::queueChanged(const ResourceManager& resources) {
    PROFILE_SCOPE("SyncAssets/Ahead");
    const uint64_t graph = resources.revision<MeshAsset, MaterialAsset, TextureAsset, FontAsset>();
    if (graph == m_walked) return;
    m_walked   = graph;
    m_decoding = false;
    m_layered.clear();
    queueStale<MeshAsset>(resources);
    queueStale<MaterialAsset>(resources);
    queueStale<TextureAsset>(resources);
    queueStale<FontAsset>(resources);
}

template <typename AssetT>
void GLAssetMirror::queueStale(const ResourceManager& resources) {
    resources.forEachOfType<AssetT>([&](const Handle<AssetT>& handle, const AssetT& asset) {
        if constexpr (std::is_same_v<AssetT, MaterialAsset>) {
            if (asset.layered()) m_layered.push_back(handle);
        }
        auto& slot = slotFor(tableOf(handle), handle);
        if (isDecoding(asset)) {
            m_decoding = true;
            return;
        }
        const uint64_t last = std::exchange(slot.walked, asset.version());
        if (slot.version == asset.version()) return;
        if (slot.coming && last != asset.version()) {
            // What came is of no version whole, and of one that never holds still the pieces would never be all of one.
            slot.coming.reset();
            slot.whole = true;
        }
        if (std::exchange(slot.owed, true)) return;
        slot.turn = ++m_queued;
        m_owed.push_back({handle, slot.turn});
    });
}

void GLAssetMirror::dropSettled() {
    const auto owes = [&](const Owed& owed) {
        return std::visit([&](const auto& handle) { return this->needsUpload(handle, owed.turn); }, owed.asset);
    };
    while (!m_owed.empty() && !owes(m_owed.front())) m_owed.pop_front();
}

template <typename AssetT>
bool GLAssetMirror::needsUpload(const Handle<AssetT>& handle, uint64_t turn) {
    const auto* found = slotOf(tableOf(handle), handle);
    // One that went up at once and changed since waits by a later turn.
    if (!found || !found->owed || found->turn != turn) return false;
    auto& slot = slotFor(tableOf(handle), handle);
    const AssetT& asset = m_resources->get(handle);
    if (isDecoding(asset)) {
        slot.owed = false;
        return false;
    }
    if (!refuses(slot, asset)) return true;
    settle(slot, handle, asset, *m_resources);
    return false;
}

GLAssetMirror::Plan GLAssetMirror::planFront() {
    if (m_owed.empty()) return {};
    return std::visit([&](const auto& handle) {
        auto& slot = slotFor(tableOf(handle), handle);
        return wayOf(slot, m_resources->get(handle));
    }, m_owed.front().asset);
}

GLAssetMirror::Plan GLAssetMirror::wayOf(Slot<GLMaterial>&, const MaterialAsset&) {
    if (!m_blocks.fits(sizeof(MaterialUBO))) return {};
    return {Way::Block, {meterOf(Meter::Block), 1, true}, {}};
}

GLAssetMirror::Plan GLAssetMirror::wayOf(Slot<GLMesh>& slot, const MeshAsset& asset) {
    // Its page first, in a meter of its own and in the same turn, so what fills a page waits no frame for the next.
    if (!slot.coming && m_meshPool.makesPage(asset)) {
        const auto vertices = static_cast<uint32_t>(asset.vertices.size());
        const auto indices  = static_cast<uint32_t>(asset.indices.size());
        return roomFor({Meter::MeshPage, GLMeshPool::layoutOf(asset), vertices, indices, {}, 0});
    }
    const uint64_t bytes = GLMeshPool::bytesOf(asset);
    if (!slot.coming && (slot.whole || bytes <= BAND_BYTES)) return {Way::Whole, {meterOf(Meter::Mesh), std::max<uint64_t>(bytes, 1), true}, {}};
    const uint64_t least = slot.coming ? slot.coming->least() : GLMeshPool::vertexBytes(GLMeshPool::layoutOf(asset));
    return {Way::Pieces, {meterOf(Meter::Mesh), std::max<uint64_t>(least, 1), true}, {}};
}

GLAssetMirror::Plan GLAssetMirror::wayOf(Slot<GLAssetTexture>& slot, const TextureAsset& asset) {
    // One coming goes on: its regions are of the copy drawn. What goes through the pages' stream waits for a frame whose region holds it; each piece is at most a region, so none waits forever. One past a band that goes up whole waits for none and turns the stream.
    const std::optional<uint64_t> regions = slot.coming ? std::nullopt : regionBytes(slot, asset);
    if (regions && *regions <= BAND_BYTES) {
        if (!m_pages.fits(*regions, 1)) return {};
        return {Way::Regions, {meterOf(Meter::Whole), std::max<uint64_t>(*regions, 1), true}, {}};
    }
    const uint64_t bytes = asset.pixelData.size();
    const bool     whole = !slot.coming && (slot.whole || bytes <= BAND_BYTES);
    if (!slot.coming && GLAssetTexture::makesPage(m_pages, whole ? slot.gl.get() : nullptr, asset)) {
        // An arriving world's page is made for all of its kind, so it waits until the last of them has been read.
        if (m_reading && m_decoding) return {};
        const GLTexturePages::Kind kind = GLTexturePages::kindOf(asset.params);
        return roomFor({Meter::TexturePage, {}, 0, 0, kind, layersFor(kind)});
    }
    if (whole) {
        if (bytes <= BAND_BYTES && !m_pages.fits(bytes, asset.params.mipLevels)) return {};
        return {Way::Whole, {meterOf(Meter::Whole), std::max<uint64_t>(bytes, 1), true}, {}};
    }
    const bool builds = slot.coming && slot.coming->builds();
    if (!builds && !m_pages.fits(BAND_BYTES, 1)) return {};
    const uint64_t least = slot.coming ? slot.coming->least() : GLAssetTexture::leastOf(asset);
    return {Way::Pieces, {meterOf(builds ? Meter::Built : Meter::Carried), std::max<uint64_t>(least, 1), true}, {}};
}

GLAssetMirror::Plan GLAssetMirror::wayOf(Slot<GLImage>&, const FontAsset& asset) {
    return {Way::Whole, {meterOf(Meter::Font), std::max<uint64_t>(asset.atlasPixels.size(), 1), true}, {}};
}

uint64_t GLAssetMirror::runFront(const Plan& plan, uint64_t most) {
    const uint64_t done = std::visit([&](const auto& handle) {
        auto& slot = slotFor(tableOf(handle), handle);
        const auto& asset = m_resources->get(handle);

        const uint64_t units = uploadPiece(slot, handle, asset, plan.way, most);
        if (!slot.coming) settle(slot, handle, asset, *m_resources);
        return std::max<uint64_t>(units, 1);
    }, m_owed.front().asset);
    // It may be up now, and those behind it may have gone up at once before their turn.
    dropSettled();
    return done;
}

uint64_t GLAssetMirror::uploadPiece(Slot<GLMaterial>& slot, const MaterialHandle& handle, const MaterialAsset& asset, Way, uint64_t) {
    bringUp(slot, handle, asset);
    return 1;
}

uint64_t GLAssetMirror::uploadPiece(Slot<GLMesh>& slot, const MeshHandle&, const MeshAsset& asset, Way way, uint64_t most) {
    if (way == Way::Pieces) return putPiece(slot, asset, m_meshPool, std::min<uint64_t>(most, BAND_BYTES));
    putAll(slot, asset, m_meshPool);
    return GLMeshPool::bytesOf(asset);
}

uint64_t GLAssetMirror::uploadPiece(Slot<GLAssetTexture>& slot, const TextureHandle&, const TextureAsset& asset, Way way, uint64_t most) {
    if (way == Way::Pieces) {
        const uint64_t done = putPiece(slot, asset, m_pages, most);
        if (!slot.coming) slot.refused = false;
        return done;
    }
    const uint64_t carried = way == Way::Regions ? *regionBytes(slot, asset) : asset.pixelData.size();
    if (way == Way::Regions) putRegions(slot, asset);
    else                     putAll(slot, asset, m_pages);
    slot.refused = false;
    return carried;
}

uint64_t GLAssetMirror::uploadPiece(
    Slot<GLImage>& slot,
    const FontHandle& handle,
    const FontAsset& asset,
    Way,
    uint64_t
) {
    bringUp(slot, handle, asset);
    return asset.atlasPixels.size();
}

std::optional<FrameJob::Piece> GLAssetMirror::uploadsNext() {
    if (!m_resources) return std::nullopt;
    if (const std::optional<Growth> made = growth()) return roomFor(*made).piece;
    const Plan plan = planFront();
    if (plan.way == Way::None) return std::nullopt;
    return plan.piece;
}

uint64_t GLAssetMirror::uploadsRun(uint64_t most) {
    if (const std::optional<Growth> made = growth()) return make(*made);
    const Plan plan = planFront();
    if (plan.way == Way::Room) return make(plan.room);
    return runFront(plan, most);
}

std::optional<FrameJob::Piece> GLAssetMirror::fillsNext() {
    if (!m_resources) return std::nullopt;
    // No fill has another array replaced while a texture out of use is still to be freed.
    if (m_spent.due()) return std::nullopt;
    const std::optional<Fill> fill = nextFill();
    if (!fill) return std::nullopt;
    return FrameJob::Piece{meterOf(fill->work.layer ? Meter::Layer : Meter::Array), fill->work.texels, true};
}

uint64_t GLAssetMirror::fillsRun(uint64_t) {
    const Fill fill = *nextFill();
    if (!fill.material) {
        m_decalMaps.run(fill.work, layersOf(m_decalLayers), m_programs.layerCopy, m_pages.anisotropy(), m_spent);
        return fill.work.texels;
    }
    GLMaterial& material = *m_materials[fill.material.id()].gl;
    material.layerMaps()->run(fill.work, layersOf(material.layers()), m_programs.layerCopy, m_pages.anisotropy(), m_spent);
    follow(fill.material.id());
    return fill.work.texels;
}

uint32_t GLAssetMirror::layersFor(const GLTexturePages::Kind& kind) const {
    const auto waiting = static_cast<uint32_t>(std::count_if(m_owed.begin(), m_owed.end(), [&](const Owed& owed) {
        const auto* texture = std::get_if<TextureHandle>(&owed.asset);
        return texture && lacksCopy(*texture) && GLTexturePages::kindOf(m_resources->get(*texture).params) == kind;
    }));
    return m_covered ? waiting : std::max(waiting, m_pages.layersOf(kind));
}

std::optional<GLAssetMirror::Growth> GLAssetMirror::growth() const {
    if (const std::optional<VertexLayout> layout = m_meshPool.crowded()) return Growth{Meter::MeshPage, *layout, 0, 0, {}, 0};
    if (pastFillMark(m_materials.size(), m_blockPages.size() * MATERIALS_PER_PAGE)) {
        return Growth{Meter::BlockPage, {}, 0, 0, {}, 0};
    }
    return std::nullopt;
}

uint64_t GLAssetMirror::bytesOf(const Growth& growth) const {
    switch (growth.meter) {
        case Meter::MeshPage:  return m_meshPool.pageBytes(growth.layout, growth.vertices, growth.indices);
        case Meter::BlockPage: return BAND_BYTES;
        default:               return GLTexturePages::pageBytes(growth.kind, growth.layers);
    }
}

GLAssetMirror::Plan GLAssetMirror::roomFor(const Growth& room) const {
    return {Way::Room, {meterOf(room.meter), std::max<uint64_t>(bytesOf(room), 1), true}, room};
}

uint64_t GLAssetMirror::make(const Growth& growth) {
    const uint64_t bytes = std::max<uint64_t>(bytesOf(growth), 1);
    switch (growth.meter) {
        case Meter::MeshPage:  m_meshPool.grow(growth.layout, growth.vertices, growth.indices); break;
        case Meter::BlockPage: growBlocks(); break;
        default:               m_pages.grow(growth.kind, growth.layers); break;
    }
    return bytes;
}

std::optional<GLLayerMaps::Work> GLAssetMirror::fillOf(const MaterialHandle& layered) const {
    const GLMaterial* material = getMaterial(layered);
    if (!material || !material->layered()) return std::nullopt;
    const auto& layers = material->layers();
    if (std::any_of(layers.begin(), layers.end(), [&](const MaterialHandle& layer) { return lacksCopy(layer); })) return std::nullopt;
    return material->layerMaps()->next(layersOf(layers));
}

std::optional<GLAssetMirror::Fill> GLAssetMirror::nextFill() const {
    std::optional<Fill> first;
    for (const MaterialHandle& layered : m_layered) {
        const std::optional<GLLayerMaps::Work> work = fillOf(layered);
        if (work && (!first || work->last < first->work.last)) first = Fill{layered, *work};
    }
    if (m_decalLayers.empty()) return first;
    const std::optional<GLLayerMaps::Work> work = m_decalMaps.next(layersOf(m_decalLayers));
    if (work && (!first || work->last < first->work.last)) first = Fill{{}, *work};
    return first;
}

const GLMesh* GLAssetMirror::getMesh(const MeshHandle& handle) const {
    const auto* slot = slotOf(m_meshes, handle);
    return slot ? slot->gl.get() : nullptr;
}

const GLMaterial* GLAssetMirror::getMaterial(const MaterialHandle& handle) const {
    const auto* slot = slotOf(m_materials, handle);
    return slot ? slot->gl.get() : nullptr;
}

const GLAssetTexture* GLAssetMirror::getTexture(const TextureHandle& handle) const {
    const auto* slot = slotOf(m_textures, handle);
    return slot ? slot->gl.get() : nullptr;
}

const Vkm::OpenGL::Texture* GLAssetMirror::getFontAtlas(const FontHandle& handle) const {
    const auto* slot = slotOf(m_fontAtlases, handle);
    return slot && slot->gl && slot->gl->hasPixels() ? &slot->gl->texture() : nullptr;
}

bool GLAssetMirror::isUploaded(const TextureHandle& handle, uint64_t version) const {
    const auto* slot = slotOf(m_textures, handle);
    return slot && slot->gl && slot->version == version && !slot->refused;
}

bool GLAssetMirror::isUploaded(const MeshHandle& handle, uint64_t version) const {
    const auto* slot = slotOf(m_meshes, handle);
    return slot && slot->gl && slot->version == version;
}

uint64_t GLAssetMirror::textureUploadId(const TextureHandle& handle) const {
    const GLAssetTexture* texture = getTexture(handle);
    return texture ? texture->uploadId() : 0;
}

bool GLAssetMirror::textureFailed(const TextureHandle& handle) const {
    const auto* slot = slotOf(m_textures, handle);
    return slot && slot->refused;
}

const GLAssetTexture& GLAssetMirror::textureOrMissing(const TextureHandle& handle) const {
    const GLAssetTexture* texture = getTexture(handle);
    return texture ? *texture : missingTexture();
}

} // namespace Vkm::Engine
