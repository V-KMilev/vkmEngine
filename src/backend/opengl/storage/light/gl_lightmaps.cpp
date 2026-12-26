#include "storage/light/gl_lightmaps.h"

#include <algorithm>
#include <utility>

#include "vkm_opengl/buffer/buffer.h"
#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/texture/texture.h"

#include "asset/gl_asset_mirror.h"
#include "asset/gl_mesh.h"
#include "asset/gl_spent_textures.h"
#include "asset/gl_upload_id.h"
#include "convention/gl_bindings.h"
#include "base/fnv1a.h"
#include "system/render/data/light_data.h"
#include "core/frame/render_objects.h"

namespace Vkm::Engine {

static_assert(
    sizeof(GLLightmaps::ObjectLightmap) == 32,
    "ObjectLightmap must match shaders/opengl/include/lightmap.glsl"
);

GLLightmaps::GLLightmaps() : m_shown(makeSet(0, {})) {
    const ObjectLightmap none{};
    m_none = Vkm::OpenGL::Buffer("lightmap_no_place", ENTRY_BYTES, &none);
}

GLLightmaps::~GLLightmaps() = default;

void GLLightmaps::beginFrame(bool covered, Vkm::OpenGL::StreamRing& stream, GLSpentTextures& spent) {
    if (covered) return;
    for (std::unique_ptr<Set>& set : m_left) letGo(std::move(set), stream, spent);
    m_left.clear();
}

void GLLightmaps::prepare(
    const RenderObjects& objects,
    const GLAssetMirror& mirror,
    Vkm::OpenGL::StreamRing& stream,
    bool paced
) {
    follow(*m_shown, objects, mirror, &stream, paced);
    if (baking() && m_baking->entries) follow(*m_baking, objects, mirror, nullptr, true);
}

void GLLightmaps::arrive() {
    m_shown->held = {};
    if (m_baking) m_baking->held = {};
}

uint32_t GLLightmaps::placeShown(
    const RenderObjects& objects,
    const GLAssetMirror& mirror,
    Vkm::OpenGL::StreamRing& stream
) {
    return placeMore(*m_shown, objects, mirror, GLHeldObjects::PIECE, &stream);
}

void GLLightmaps::follow(
    Set& set,
    const RenderObjects& objects,
    const GLAssetMirror& mirror,
    Vkm::OpenGL::StreamRing* stream,
    bool paced
) {
    const GLHeldObjects::Follow follow = set.held.follow(objects);
    if (set.entries) {
        makeRoom(set, stream);
        m_again.clear();
        if (follow == GLHeldObjects::Follow::Changed) {
            const auto held = std::lower_bound(objects.remade.begin(), objects.remade.end(), set.held.done());
            m_again.assign(objects.remade.begin(), held);
        }
        listUploaded(set, objects, mirror);
        m_runs.clear();
        for (const uint32_t o : m_again) {
            if (place(*set.entries, objects, mirror, o)) m_runs.add(o);
        }
        for (const auto& [first, end] : m_runs) send(*set.entries, first, end, stream);
    }
    // A set of no entries has nothing to write, so it holds every object at once.
    const bool inPieces = paced && set.entries && set.held.isFirstFill();
    if (!inPieces) placeMore(set, objects, mirror, set.held.total(), stream);
}

void GLLightmaps::listUploaded(Set& set, const RenderObjects& objects, const GLAssetMirror& mirror) {
    if (mirror.meshesRevision() == set.meshesSeen) return;
    set.meshesSeen = mirror.meshesRevision();
    const uint64_t seen = std::exchange(set.uploadsSeen, newUploadId());
    // The last one asked about keeps its answer: props are placed in runs.
    MeshHandle asked;
    bool isAnother = true;
    const auto another = [&](const MeshHandle& handle) {
        if (handle == asked) return isAnother;
        const GLMesh* mesh = mirror.getMesh(handle);
        asked              = handle;
        isAnother          = !mesh || mesh->uploadId() > seen;
        return isAnother;
    };

    const size_t named = m_again.size();
    for (uint32_t o = 0; o < set.held.done(); ++o) {
        if (!objects.draws[o].fixed) continue;
        if (another(objects.draws[o].mesh) || another(objects.bases[o])) m_again.push_back(o);
    }
    if (m_again.size() == named) return;
    std::sort(m_again.begin(), m_again.end());
    m_again.erase(std::unique(m_again.begin(), m_again.end()), m_again.end());
}

void GLLightmaps::makeRoom(Set& set, Vkm::OpenGL::StreamRing* stream) {
    Entries& entries     = *set.entries;
    const uint32_t bytes = std::max(set.held.total(), 1u) * ENTRY_BYTES;
    if (entries.buffer.size() >= bytes) return;
    // Made empty.
    Vkm::OpenGL::Buffer grown("lightmap_places", Vkm::OpenGL::grownTo(bytes));
    const uint32_t held = set.held.done() * ENTRY_BYTES;
    if (held > 0) grown.copyFrom(entries.buffer.span(0, held));
    Vkm::OpenGL::Buffer old = std::exchange(entries.buffer, std::move(grown));
    // The shown set's is read by the frames in flight.
    if (stream) stream->retire(std::move(old));
}

uint32_t GLLightmaps::placeMore(
    Set& set,
    const RenderObjects& objects,
    const GLAssetMirror& mirror,
    uint32_t most,
    Vkm::OpenGL::StreamRing* stream
) {
    const uint32_t first = set.held.done();
    const uint32_t end   = first + std::min(most, set.held.total() - first);
    if (end == first) return 0;
    if (set.entries) {
        Entries& entries = *set.entries;
        if (entries.objects.size() < end) entries.objects.resize(end);
        for (uint32_t o = first; o < end; ++o) place(entries, objects, mirror, o);
        send(entries, first, end, stream);
    }
    set.held.markWritten(objects, end);
    return end - first;
}

void GLLightmaps::send(Entries& entries, uint32_t first, uint32_t end, Vkm::OpenGL::StreamRing* stream) {
    const uint32_t bytes = (end - first) * ENTRY_BYTES;
    // No frame in flight reads a bake's set, so it is written in place.
    if (stream == nullptr) {
        entries.buffer.update(&entries.objects[first], bytes, first * ENTRY_BYTES);
        return;
    }
    // Frames in flight read the shown set's buffer: it is written through the ring and copied after their reads.
    const Vkm::OpenGL::BufferSpan staged = stream->write(&entries.objects[first], bytes);
    if (staged) entries.buffer.copyFrom(staged, first * ENTRY_BYTES);
}

void GLLightmaps::beginBake(
    const RenderObjects& objects,
    const GLAssetMirror& mirror,
    Places places,
    uint32_t pageCount,
    std::vector<BakedLight> lightChannels
) {
    m_baking = makeSet(pageCount, std::move(lightChannels));
    if (pageCount == 0) return;
    // Made empty here, in play too: placeBaking() fills it a piece at a time.
    m_baking->entries.emplace().places = std::move(places);
    follow(*m_baking, objects, mirror, nullptr, true);
}

uint32_t GLLightmaps::placeBaking(const RenderObjects& objects, const GLAssetMirror& mirror, uint32_t most) {
    return placing() ? placeMore(*m_baking, objects, mirror, most, nullptr) : 0u;
}

void GLLightmaps::beginPartialBake(std::vector<BakedLight> lightChannels) {
    m_baking = makeSet(m_shown->pageCount, std::move(lightChannels));
}

int GLLightmaps::channelOf(uint32_t slot, uint64_t shape) const {
    const std::vector<BakedLight>& held = m_shown->lightChannels;
    const auto before = [](const BakedLight& baked, uint32_t other) { return baked.slot < other; };
    const auto found = std::lower_bound(held.begin(), held.end(), slot, before);
    return found != held.end() && found->slot == slot && found->shape == shape ? found->channel : -1;
}

void GLLightmaps::bindBakingObjects(const RenderObjects& objects, const std::vector<uint32_t>& receivers) {
    // Ungated: a receiver drawing a level that reads none of its charts still draws its given mesh into its own square.
    const Places& places = m_baking->entries ? m_baking->entries->places : m_shown->entries->places;
    const auto bytes     = static_cast<uint32_t>(std::max<size_t>(objects.draws.size(), 1)) * ENTRY_BYTES;
    // Made by a bake and again past its room. It holds nothing to keep.
    if (m_drawn.size() < bytes) m_drawn = Vkm::OpenGL::Buffer("lightmap_drawn_places", Vkm::OpenGL::grownTo(bytes));
    for (const uint32_t o : receivers) {
        ObjectLightmap entry{};
        const auto found = places.find(objects.keys[o]);
        if (found != places.end()) entry = found->second.lightmap;
        m_drawn.update(&entry, ENTRY_BYTES, o * ENTRY_BYTES);
    }
    Vkm::OpenGL::bindRange(
        GL_SHADER_STORAGE_BUFFER,
        GLBindings::SSBOBindingPoints::INSTANCE_LIGHTMAP,
        m_drawn.span()
    );
}

uint64_t GLLightmaps::pageBytes() const {
    const Set& set  = m_baking ? *m_baking : *m_shown;
    uint64_t texels = 0;
    for (int level = 0; level < LEVELS; ++level) texels += uint64_t(PAGE_SIZE >> level) * (PAGE_SIZE >> level);
    return texels * set.pageCount * pageLayers(set.lightChannels);
}

uint32_t GLLightmaps::pageLayers(const std::vector<BakedLight>& lights) {
    int last = SKY;
    for (const BakedLight& light : lights) last = std::max(last, light.channel);
    return layerOf(last) + 1;
}

void GLLightmaps::makeLevels(uint32_t layer) {
    // Unscissored, as a blit is cut by the scissor; a linear read of a level halved is the mean of each four.
    Vkm::OpenGL::setScissorTest(false);
    for (uint32_t level = 1; level < static_cast<uint32_t>(LEVELS); ++level) {
        m_levelFrom.attachLayer(GL_COLOR_ATTACHMENT0, *m_baking->pages, level - 1, layer);
        m_levelTo.attachLayer(GL_COLOR_ATTACHMENT0, *m_baking->pages, level, layer);
        const auto from = static_cast<int32_t>(PAGE_SIZE >> (level - 1));
        const auto to   = static_cast<int32_t>(PAGE_SIZE >> level);
        Vkm::OpenGL::FrameBuffer::blit(
            m_levelFrom, m_levelTo, 0, 0, from, from, 0, 0, to, to, GL_COLOR_BUFFER_BIT, GL_LINEAR
        );
    }
}

void GLLightmaps::finishBake(Vkm::OpenGL::StreamRing& stream, GLSpentTextures& spent) {
    // A partial bake's objects lie where the shown set's do, so its entries go on. A set of no page has none to write, so it holds what the shown one did.
    if (!m_baking->entries) {
        if (m_baking->pageCount > 0) m_baking->entries = std::move(m_shown->entries);
        m_baking->held        = m_shown->held;
        m_baking->meshesSeen  = m_shown->meshesSeen;
        m_baking->uploadsSeen = m_shown->uploadsSeen;
    }
    letGo(std::exchange(m_shown, std::move(m_baking)), stream, spent);
}

void GLLightmaps::dropBake(Vkm::OpenGL::StreamRing& stream, GLSpentTextures& spent) {
    // A bake let go of before its set began has none.
    if (m_baking) letGo(std::move(m_baking), stream, spent);
}

void GLLightmaps::clear() {
    m_left.push_back(std::exchange(m_shown, makeSet(0, {})));
    if (m_baking) m_left.push_back(std::move(m_baking));
}

void GLLightmaps::letGo(std::unique_ptr<Set> set, Vkm::OpenGL::StreamRing& stream, GLSpentTextures& spent) {
    spent.add(std::move(*set->pages));
    if (set->entries) stream.retire(std::move(set->entries->buffer));
}

bool GLLightmaps::place(
    Entries& entries,
    const RenderObjects& objects,
    const GLAssetMirror& mirror,
    uint32_t o
) {
    // A moved receiver reads the live shadows until its re-bake lands. One not fixed, or with no place, reads none.
    ObjectLightmap entry{};
    const bool fixed = o < objects.keys.size() && o < objects.bases.size() && objects.draws[o].fixed;
    const auto found = fixed ? entries.places.find(objects.keys[o]) : entries.places.end();
    if (found != entries.places.end() && found->second.model == objects.models[o]) {
        const GLMesh* drawn = mirror.getMesh(objects.draws[o].mesh);
        const GLMesh* given = mirror.getMesh(objects.bases[o]);
        if (drawn && given && drawn->readsChartsOf(*given)) entry = found->second.lightmap;
    }
    ObjectLightmap& held = entries.objects[o];
    const bool changed   = held.page != entry.page || held.scaleOffset != entry.scaleOffset;
    held = entry;
    return changed;
}

std::unique_ptr<GLLightmaps::Set> GLLightmaps::makeSet(
    uint32_t pageCount,
    std::vector<BakedLight> lightChannels
) {
    auto set = std::make_unique<Set>();
    set->lightChannels  = std::move(lightChannels);
    set->pageCount      = pageCount;
    const uint32_t side = pageCount > 0 ? PAGE_SIZE : 1;
    const Vkm::OpenGL::TextureShape shape = {
        GL_TEXTURE_2D_ARRAY,
        GL_R8,
        side,
        side,
        std::max(pageCount * pageLayers(set->lightChannels), 1u),
        pageCount > 0 ? uint32_t(LEVELS) : 1u
    };
    Vkm::OpenGL::Sampling trilinear;
    trilinear.minFilter = GL_LINEAR_MIPMAP_LINEAR;
    set->pages          = std::make_unique<Vkm::OpenGL::Texture>("lightmap_pages", shape, trilinear);
    // The baker opens a bake's pages, a layer a piece. None baked is lit: a texel no light was baked into casts nothing, and one the sky was not baked for sees all of it.
    if (pageCount > 0) return set;
    constexpr uint8_t LIT = 255;
    set->pages->clear(0, GL_RED, GL_UNSIGNED_BYTE, &LIT);
    return set;
}

void GLLightmaps::bindObjects() const {
    const Vkm::OpenGL::Buffer& places = m_shown->entries ? m_shown->entries->buffer : m_none;
    Vkm::OpenGL::bindRange(
        GL_SHADER_STORAGE_BUFFER,
        GLBindings::SSBOBindingPoints::INSTANCE_LIGHTMAP,
        places.span()
    );
}

void GLLightmaps::bindPages() const {
    m_shown->pages->bindSlot(GLBindings::LightmapTextureSlots::PAGES);
}

uint64_t GLLightmaps::shapeOf(const LightData& light) {
    uint64_t shape = FNV1A_OFFSET_BASIS;
    const auto mix = [&shape](const auto& field) { shape = fnv1a64Bytes(&field, sizeof(field), shape); };
    mix(light.type);
    mix(light.position);
    mix(light.direction);
    mix(light.radius);
    mix(light.outerConeAngle);
    mix(light.sourceRadius);
    return shape;
}

void GLLightmaps::bakedLights(const std::vector<LightData>& lights, std::vector<uint32_t>& baked) {
    baked.clear();
    for (uint32_t i = 0; i < lights.size(); ++i) {
        const LightData& light = lights[i];
        if (light.shadows == LightShadows::Baked) baked.push_back(i);
    }
    std::sort(baked.begin(), baked.end(), [&lights](uint32_t a, uint32_t b) {
        return lights[a].entitySlot < lights[b].entitySlot;
    });
}

LightSlots GLLightmaps::channels(const std::vector<LightData>& lights) {
    m_channels.assign(lights.size(), -1);
    bakedLights(lights, m_baked);
    for (const uint32_t i : m_baked) m_channels[i] = channelOf(lights[i].entitySlot, shapeOf(lights[i]));
    return {m_channels.data(), static_cast<uint32_t>(m_channels.size())};
}

} // namespace Vkm::Engine
