#define VKM_LOG_CATEGORY "RENDER"

#include "system/render/decal_table.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>

#include "vkm_log/logger.h"
#include "vkm_platform/threading/thread_pool.h"

#include "base/profiler.h"
#include "core/frame/hidden_set.h"
#include "ecs/scene.h"
#include "ecs/component/effect/decal.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/scene/world_transform.h"
#include "system/render/render_limits.h"

namespace Vkm::Engine {

namespace {

constexpr uint32_t NONE = std::numeric_limits<uint32_t>::max();

std::atomic<uint64_t> s_sources{0};

const Math::AABB UNIT_BOX{glm::vec3(-0.5f), glm::vec3(0.5f)};

} // namespace

bool DecalTable::Made::operator==(const Made& other) const {
    return landsOn == other.landsOn && material == other.material && angleFade == other.angleFade
        && tint == other.tint && world == other.world;
}

DecalTable::DecalTable()  = default;
DecalTable::~DecalTable() = default;

uint64_t DecalTable::newSource() {
    return s_sources.fetch_add(1, std::memory_order_relaxed) + 1;
}

void DecalTable::update(const Scene& scene, const HiddenSet* hidden) {
    PROFILE_SCOPE("DecalTable::update");
    if (&scene != m_scene || scene.epoch() != m_epoch || m_source == 0) restart(scene);
    m_touchFirst = NONE;
    m_touchEnd   = 0;

    const SparseSet<Decal>* decals = scene.storage<Decal>();
    const Found found = compare(scene, hidden);
    for (uint32_t i = 0; i < found.changed; ++i) {
        const uint32_t place = m_changed[i];
        const EntityId id    = m_entries[place].id;
        redo(place, madeOf(scene, hidden, id, decals->get(id.slot())));
    }
    // Each Decal not fresh found its entry, so fewer than the entries with an entity means some are gone.
    const uint32_t count = decals ? static_cast<uint32_t>(decals->size()) : 0u;
    if (count - found.fresh < m_found) vacateGone(scene);
    appendFresh(scene, hidden, found.fresh);
    if (m_entries.size() - m_found > m_found) pack();
    if (m_laying != m_measuredAt && (m_laying >= 2 * m_measuredAt || 2 * m_laying < m_measuredAt)) measure();

    // The readers take this update's range at the next version; a packing may have cut its end.
    if (m_touchFirst != NONE) {
        const auto end = static_cast<uint32_t>(m_records.size());
        ++m_version;
        m_changedEnd   = std::min(m_touchEnd, end);
        m_changedFirst = std::min(m_touchFirst, m_changedEnd);
    }
    if (m_records.size() > Config::MAX_DECALS && !m_past) {
        m_past = true;
        LOG_WARNING("Past %u decals, the oldest are no longer drawn", Config::MAX_DECALS);
    }
}

DecalSet DecalTable::set() const {
    const auto count = static_cast<uint32_t>(m_records.size());
    DecalSet   out;
    out.records      = &m_records;
    out.materials    = &m_materials;
    out.first        = count > Config::MAX_DECALS ? count - Config::MAX_DECALS : 0u;
    out.laying       = m_laying;
    out.bounds       = m_bounds;
    out.size         = m_size;
    out.source       = m_source;
    out.version      = m_version;
    out.changedFirst = m_changedFirst;
    out.changedEnd   = m_changedEnd;
    return out;
}

DecalTable::Made DecalTable::madeOf(
    const Scene& scene,
    const HiddenSet* hidden,
    EntityId id,
    const Decal& decal
) {
    Made made;
    const SparseSet<Transform>* transforms = scene.storage<Transform>();
    if (!decal.material || !transforms || !transforms->contains(id.slot()) || isHidden(hidden, id)) return made;
    made.world     = resolvedWorldMatrix(scene, id, transforms->get(id.slot()));
    made.tint      = glm::vec4(decal.color, decal.strength);
    made.angleFade = decal.angleFade;
    made.material  = decal.material;
    made.landsOn   = surfaceBits(decal.landsOn);
    return made;
}

DecalTable::Found DecalTable::compare(const Scene& scene, const HiddenSet* hidden) {
    PROFILE_SCOPE("DecalTable/Compare");
    const SparseSet<Decal>* decals = scene.storage<Decal>();
    const size_t count = decals ? decals->size() : 0;
    if (m_changed.size() < count) m_changed.resize(count);
    if (m_fresh.size() < count) m_fresh.resize(count);
    std::atomic<uint32_t> changed{0};
    std::atomic<uint32_t> fresh{0};
    Platform::parallelFor(count, [&](size_t i) {
        const auto at = static_cast<uint32_t>(i);
        const EntityId id = scene.liveAt(decals->keyAt(at));
        const uint32_t slot  = id.slot();
        const uint32_t entry = slot < m_placeOf.size() ? m_placeOf[slot] : 0u;
        if (entry == 0 || m_entries[entry - 1].id != id) {
            m_fresh[fresh.fetch_add(1, std::memory_order_relaxed)] = at;
        } else if (!(madeOf(scene, hidden, id, decals->dataAt(at)) == m_entries[entry - 1].made)) {
            m_changed[changed.fetch_add(1, std::memory_order_relaxed)] = entry - 1;
        }
    });
    const Found found{changed.load(), fresh.load()};
    // In the order of their places and of their adding, so neither a material's place nor a record's depends on the threads.
    std::sort(m_changed.begin(), m_changed.begin() + found.changed);
    std::sort(m_fresh.begin(), m_fresh.begin() + found.fresh,
        [decals](uint32_t a, uint32_t b) { return decals->stampAt(a) < decals->stampAt(b); });
    return found;
}

void DecalTable::redo(uint32_t place, const Made& made) {
    Entry& entry = m_entries[place];
    DecalData& record = m_records[place];
    if (record.landsOn != 0) {
        release(record.material);
        --m_laying;
    }
    entry.made = made;
    record     = DecalData{};
    // A box of no volume holds no surface, and has no inverse to place it by.
    const float volume = std::abs(glm::determinant(glm::mat3(made.world)));
    if (made.landsOn != 0 && volume > 0.0f && std::isfinite(volume)) {
        record.placeAt(made.world);
        record.tint      = made.tint;
        record.angleFade = made.angleFade;
        record.material  = acquire(made.material);
        record.landsOn   = made.landsOn;
        entry.box        = Math::transform(made.world, UNIT_BOX);
        m_bounds.expand(entry.box);
        ++m_laying;
    }
    touch(place);
}

void DecalTable::vacateGone(const Scene& scene) {
    const SparseSet<Decal>* decals = scene.storage<Decal>();
    for (uint32_t place = 0; place < m_entries.size(); ++place) {
        Entry& entry = m_entries[place];
        if (!entry.id) continue;
        if (scene.liveAt(entry.id.slot()) == entry.id && decals && decals->contains(entry.id.slot())) continue;
        redo(place, Made{});
        m_placeOf[entry.id.slot()] = 0;
        entry.id = {};
        --m_found;
    }
}

void DecalTable::appendFresh(const Scene& scene, const HiddenSet* hidden, uint32_t fresh) {
    if (fresh == 0) return;
    const SparseSet<Decal>& decals = *scene.storage<Decal>();
    for (uint32_t i = 0; i < fresh; ++i) {
        const uint32_t at    = m_fresh[i];
        const EntityId id    = scene.liveAt(decals.keyAt(at));
        const auto     place = static_cast<uint32_t>(m_entries.size());
        if (m_placeOf.size() <= id.slot()) m_placeOf.resize(id.slot() + 1, 0);
        m_placeOf[id.slot()] = place + 1;
        m_entries.push_back(Entry{id, Made{}, {}});
        m_records.push_back(DecalData{});
        ++m_found;
        redo(place, madeOf(scene, hidden, id, decals.dataAt(at)));
    }
}

void DecalTable::pack() {
    uint32_t next = 0;
    for (uint32_t place = 0; place < m_entries.size(); ++place) {
        if (!m_entries[place].id) continue;
        if (next != place) {
            m_entries[next] = m_entries[place];
            m_records[next] = m_records[place];
            m_placeOf[m_entries[next].id.slot()] = next + 1;
            touch(next);
        }
        ++next;
    }
    m_entries.resize(next);
    m_records.resize(next);
    // Measured again, as the gaps went.
    m_measuredAt = 0;
    measure();
}

void DecalTable::measure() {
    m_bounds = Math::AABB::empty();
    m_widest.clear();
    for (uint32_t place = 0; place < m_entries.size(); ++place) {
        if (m_records[place].landsOn == 0) continue;
        const Math::AABB& box = m_entries[place].box;
        m_bounds.expand(box);
        const glm::vec3 sides = box.max - box.min;
        m_widest.push_back(std::max({sides.x, sides.y, sides.z}));
    }
    m_measuredAt = m_laying;
    m_size       = 0.0f;
    if (m_widest.empty()) return;
    const auto middle = m_widest.begin() + static_cast<std::ptrdiff_t>(m_widest.size() / 2);
    std::nth_element(m_widest.begin(), middle, m_widest.end());
    m_size = *middle;
}

void DecalTable::touch(uint32_t place) {
    m_touchFirst = std::min(m_touchFirst, place);
    m_touchEnd   = std::max(m_touchEnd, place + 1);
}

uint32_t DecalTable::acquire(MaterialHandle material) {
    const uint32_t id = material.id();
    if (m_materialAt.size() <= id) m_materialAt.resize(id + 1, 0);
    uint32_t& at = m_materialAt[id];
    if (at != 0 && m_materials[at - 1] == material) {
        ++m_uses[at - 1];
        return at - 1;
    }
    if (m_freeMaterials.empty()) {
        m_freeMaterials.push_back(static_cast<uint32_t>(m_materials.size()));
        m_materials.emplace_back();
        m_uses.push_back(0);
    }
    const uint32_t place = m_freeMaterials.back();
    m_freeMaterials.pop_back();
    m_materials[place] = material;
    m_uses[place]      = 1;
    at                 = place + 1;
    return place;
}

void DecalTable::release(uint32_t at) {
    if (--m_uses[at] != 0) return;
    m_materialAt[m_materials[at].id()] = 0;
    m_materials[at] = {};
    m_freeMaterials.push_back(at);
}

void DecalTable::restart(const Scene& scene) {
    m_scene  = &scene;
    m_epoch  = scene.epoch();
    m_source = newSource();
    m_entries.clear();
    m_records.clear();
    m_placeOf.clear();
    m_found  = 0;
    m_laying = 0;
    m_materials.clear();
    m_uses.clear();
    m_materialAt.clear();
    m_freeMaterials.clear();
    m_bounds       = Math::AABB::empty();
    m_size         = 0.0f;
    m_measuredAt   = 0;
    m_version      = 0;
    m_changedFirst = 0;
    m_changedEnd   = 0;
    m_past         = false;
}

} // namespace Vkm::Engine
