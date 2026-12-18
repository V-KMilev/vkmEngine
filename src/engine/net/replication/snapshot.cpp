#include "net/replication/snapshot.h"

#include <algorithm>
#include <optional>

#include "base/container/slot_allocator.h"
#include "base/profiler.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "net/replication/names.h"
#include "net/replication/silence.h"
#include "net/wire/codecs.h"
#include "net/wire/quantize.h"

namespace Vkm::Engine {

namespace {

constexpr uint32_t MAX_LOST_PER_SNAPSHOT = 64;  ///< The most entities that one snapshot reports as gone. The rest go in the next one.
constexpr uint32_t LOST_COUNT_BITS       = bitsFor(MAX_LOST_PER_SNAPSHOT);

constexpr uint32_t SMALL_GAP_BITS = 7;
constexpr uint32_t LARGE_GAP      = 1u << SMALL_GAP_BITS;               ///< From here on a gap is written as a full slot index.
constexpr uint32_t LARGE_GAP_BITS = SlotAllocator::CLAIMED_INDEX_BITS;  ///< They hold every slot a client makes.

uint32_t gapFieldBits(bool small) {
    return small ? SMALL_GAP_BITS : LARGE_GAP_BITS;
}

void writeGap(Network::BitWriter& out, uint32_t gap) {
    const bool small = gap < LARGE_GAP;
    out.writeBool(small);
    out.writeBits(gap, gapFieldBits(small));
}

uint32_t readGap(Network::BitReader& in) {
    const bool small = in.readBool();
    return in.readBits(gapFieldBits(small));
}

uint32_t gapBits(uint32_t gap) {
    return 1 + gapFieldBits(gap < LARGE_GAP);
}

struct Candidate {
    struct Encoded {
        std::vector<uint8_t> bytes;
        uint32_t             bits = 0;  ///< The last byte can be partly empty.
        uint32_t             type = 0;
    };

    EntityId             entity;       ///< The entity itself, as its slot can be used again.
    uint32_t             slot    = 0;
    uint32_t             mask    = 0;
    uint32_t             removed = 0;  ///< One bit for each type that the client has and the entity no longer does.
    std::vector<Encoded> components;
    uint32_t             bits    = 0;
    uint32_t             age     = 0;  ///< How many snapshots ago the oldest of its changed components was last confirmed.
    bool                 owner   = false;
};

// Cleared and not freed, so the lists keep their capacity from one snapshot to the next.
struct SnapshotScratch {
    std::vector<EntityId>   lost;
    std::vector<uint32_t>   unreported;
    std::vector<Candidate>  candidates;
    std::vector<Candidate*> chosen;
    std::vector<uint8_t>    encoded;
};

thread_local SnapshotScratch t_scratch;

class SnapshotWriter {
    public:
        SnapshotWriter(
            const Scene& scene,
            const NetSilenceMap& silence,
            NetBaseline& baseline,
            EntityId owner
        )
            : m_scene(scene)
            , m_silence(silence)
            , m_baseline(baseline)
            , m_types(NetSchema::types())
            , m_spawnType(NetSchema::indexOf(Reflect::Traits<NetSpawn>::NAME))
            , m_ownerSlot(owner ? owner.slot() : UINT32_MAX)
            , m_scratch(t_scratch)
        {
            m_scratch.unreported.clear();
            m_scratch.candidates.clear();
            m_scratch.chosen.clear();
        }

        ~SnapshotWriter() = default;

        SnapshotWriter(const SnapshotWriter& other) = delete;
        SnapshotWriter& operator=(const SnapshotWriter& other) = delete;

        SnapshotWriter(SnapshotWriter && other) = delete;
        SnapshotWriter& operator=(SnapshotWriter && other) = delete;

    public:
        void gatherLost();

        void gatherCandidates();

        void choose(uint32_t budgetBits);

        NetSnapshotStats write(uint16_t sequence, uint32_t budgetBits, Network::BitWriter& out);

    private:
        std::optional<Candidate> candidateOf(EntityId entity, bool silenced);

        uint32_t headerBits() const;

        void writeChosen(
            uint32_t budgetBits,
            uint32_t writtenBits,
            Network::BitWriter& out,
            NetBaseline::Pending& pending
        );

    private:
        const Scene&                m_scene;
        const NetSilenceMap&        m_silence;
        NetBaseline&                m_baseline;
        const std::vector<NetType>& m_types;
        const int                   m_spawnType;  ///< NetSpawn's index in m_types, or -1 when it has none.
        const uint32_t              m_ownerSlot;  ///< Of the client's own entity, which is sent even when it has not changed. It matches no slot when the client has no entity.
        SnapshotScratch&            m_scratch;
        NetSnapshotStats            m_stats;
};

void SnapshotWriter::gatherLost() {
    std::vector<EntityId>& lost = m_scratch.lost;
    m_baseline.gatherLost(m_scene, lost);

    // A new entity in the slot of a loss that does not fit is not described yet, as the client would read it onto the old one.
    std::vector<uint32_t>& unreported = m_scratch.unreported;
    for (size_t i = MAX_LOST_PER_SNAPSHOT; i < lost.size(); ++i) unreported.push_back(lost[i].slot());
    if (lost.size() > MAX_LOST_PER_SNAPSHOT) lost.resize(MAX_LOST_PER_SNAPSHOT);
    m_stats.entitiesLost = static_cast<uint32_t>(lost.size());
}

void SnapshotWriter::gatherCandidates() {
    const std::vector<uint32_t>& unreported = m_scratch.unreported;
    std::vector<Candidate>& candidates = m_scratch.candidates;
    m_scene.forEachEntity([&](EntityId entity) {
        ++m_stats.entitiesConsidered;

        // Off the wire, but the client must still know which prefab it is.
        const bool silenced = m_silence.of(entity) != NetSilence::None;
        if (silenced && (m_spawnType < 0 || !m_types[m_spawnType].has(m_scene, entity))) return;

        if (std::binary_search(unreported.begin(), unreported.end(), entity.slot())) {
            ++m_stats.entitiesDeferred;
            return;
        }
        // A client makes no entity past this slot, and would refuse a whole snapshot that names one.
        if (entity.slot() > SlotAllocator::MAX_CLAIMED_INDEX) {
            ++m_stats.entitiesUnmade;
            return;
        }
        if (std::optional<Candidate> candidate = candidateOf(entity, silenced)) {
            candidates.push_back(std::move(*candidate));
        }
    });

    std::stable_sort(
        candidates.begin(),
        candidates.end(),
        [](const Candidate& a, const Candidate& b) {
            if (a.owner != b.owner) return a.owner;
            if (a.age != b.age)     return a.age > b.age;
            return a.slot < b.slot;
        }
    );
}

std::optional<Candidate> SnapshotWriter::candidateOf(EntityId entity, bool silenced) {
    const uint32_t typeCount = static_cast<uint32_t>(m_types.size());
    std::vector<uint8_t>& encoded = m_scratch.encoded;

    Candidate out;
    out.entity = entity;
    out.slot   = entity.slot();
    out.owner  = out.slot == m_ownerSlot;

    uint32_t oldest = 0;
    for (uint32_t type = 0; type < typeCount; ++type) {
        const NetType& row     = m_types[type];
        const bool     isSpawn = static_cast<int>(type) == m_spawnType;
        if (silenced && !isSpawn) continue;

        // A component that the client has and the entity has lost is removed at the client too.
        if (!row.has(m_scene, entity)) {
            if (m_baseline.find(entity, type)) out.removed |= 1u << type;
            continue;
        }

        Network::BitWriter writer(encoded, MAX_COMPONENT_BYTES);
        row.encode(m_scene, entity, writer);
        if (writer.overflowed()) {
            m_stats.oversized |= 1u << type;
            continue;
        }

        const NetBaseline::Confirmed* confirmed = m_baseline.find(entity, type);

        // An unchanged component is left out. The client's own entity is sent again, because the client has overwritten it with its prediction, except for its NetSpawn.
        const bool resent = out.owner && !isSpawn;
        if (!resent && confirmed && confirmed->bytes == encoded) continue;

        const uint64_t since = confirmed ? m_baseline.nextOrder() - confirmed->order : UINT16_MAX;
        const uint32_t age   = static_cast<uint32_t>(std::min<uint64_t>(since, UINT16_MAX));
        oldest = std::max(oldest, age);

        out.mask |= 1u << type;
        out.bits += static_cast<uint32_t>(writer.bitCount());
        out.components.push_back({encoded, static_cast<uint32_t>(writer.bitCount()), type});
    }

    if (out.mask == 0 && out.removed == 0) return std::nullopt;
    out.age = oldest;
    // The mask, the bit that says whether removals follow, and their mask.
    out.bits += typeCount + 1 + (out.removed != 0 ? typeCount : 0);
    return out;
}

uint32_t SnapshotWriter::headerBits() const {
    return LOST_COUNT_BITS + static_cast<uint32_t>(m_scratch.lost.size()) * LARGE_GAP_BITS + 1;
}

// Each candidate is counted at its smallest size, as the gap to its slot is known only once the order is. writeChosen() decides which ones really fit.
void SnapshotWriter::choose(uint32_t budgetBits) {
    std::vector<Candidate*>& chosen = m_scratch.chosen;
    uint32_t used = headerBits();
    for (Candidate& candidate : m_scratch.candidates) {
        const uint32_t cost = candidate.bits + gapBits(1) + 1;
        // Its gap counts from the entry before it, so it is never larger than its own slot.
        if (candidate.owner && used + candidate.bits + gapBits(candidate.slot) + 1 > budgetBits) {
            ++m_stats.entitiesDeferred;
            m_stats.ownerTooLarge = true;
            continue;
        }
        if (used + cost > budgetBits && !candidate.owner) {
            ++m_stats.entitiesDeferred;
            continue;
        }
        used += cost;
        chosen.push_back(&candidate);
    }

    // In slot order, so that each slot is a small gap from the one before.
    std::sort(
        chosen.begin(),
        chosen.end(),
        [](const Candidate* a, const Candidate* b) { return a->slot < b->slot; }
    );
}

NetSnapshotStats SnapshotWriter::write(uint16_t sequence, uint32_t budgetBits, Network::BitWriter& out) {
    const std::vector<EntityId>& lost = m_scratch.lost;
    const size_t startBits = out.bitCount();

    out.writeBits(static_cast<uint32_t>(lost.size()), LOST_COUNT_BITS);
    for (EntityId gone : lost) out.writeBits(gone.slot(), LARGE_GAP_BITS);

    uint32_t written = headerBits();
    for (const Candidate* candidate : m_scratch.chosen) {
        if (candidate->owner) {
            written += 1 + gapBits(LARGE_GAP) + candidate->bits;
            break;
        }
    }

    NetBaseline::Pending pending;
    pending.sequence = sequence;
    pending.forgotten.assign(lost.begin(), lost.end());

    writeChosen(budgetBits, written, out, pending);
    out.writeBool(false);

    if (out.overflowed()) return m_stats;

    m_baseline.recordPending(std::move(pending));
    m_stats.bytesWritten = static_cast<uint32_t>((out.bitCount() - startBits + 7u) / 8u);
    return m_stats;
}

// The caller has already counted the client's own entity in @p writtenBits, at the widest gap.
void SnapshotWriter::writeChosen(
    uint32_t budgetBits,
    uint32_t writtenBits,
    Network::BitWriter& out,
    NetBaseline::Pending& pending
) {
    const uint32_t typeCount = static_cast<uint32_t>(m_types.size());
    uint32_t previous = 0;
    for (Candidate* candidate : m_scratch.chosen) {
        // An entry that does not fit is skipped, so that a smaller one after it can still go.
        const uint32_t gap  = candidate->slot - previous;
        const uint32_t cost = 1 + gapBits(gap) + candidate->bits;
        if (!candidate->owner) {
            if (writtenBits + cost > budgetBits) {
                ++m_stats.entitiesDeferred;
                continue;
            }
            writtenBits += cost;
        }

        out.writeBool(true);
        writeGap(out, gap);
        previous = candidate->slot;

        out.writeBits(candidate->mask, typeCount);
        out.writeBool(candidate->removed != 0);
        if (candidate->removed != 0) out.writeBits(candidate->removed, typeCount);
        for (uint32_t type = 0; type < typeCount; ++type) {
            if (candidate->removed & (1u << type)) {
                pending.changes.push_back({candidate->entity, candidate->slot, type, {}, true});
            }
        }
        for (Candidate::Encoded& component : candidate->components) {
            out.append(component.bytes.data(), component.bits);
            pending.changes.push_back(
                {candidate->entity, candidate->slot, component.type, std::move(component.bytes)}
            );
        }
        ++m_stats.entitiesWritten;
        m_stats.componentsWritten += static_cast<uint32_t>(candidate->components.size());
    }
}

} // namespace

const NetBaseline::Confirmed* NetBaseline::find(EntityId entity, uint32_t type) const {
    const auto found = m_entities.find(entity.slot());
    if (found == m_entities.end() || found->second.entity != entity) return nullptr;
    if (type >= found->second.components.size()) return nullptr;
    const Confirmed& confirmed = found->second.components[type];
    return confirmed.held ? &confirmed : nullptr;
}

void NetBaseline::recordPending(Pending && pending) {
    pending.order = ++m_recorded;
    m_pending.push_back(std::move(pending));
    while (m_pending.front().order + m_reach <= m_recorded) m_pending.erase(m_pending.begin());

    // Remembered while an older snapshot can still be confirmed.
    const uint64_t oldest = m_pending.front().order;
    for (auto it = m_vacated.begin(); it != m_vacated.end();) {
        it = it->second < oldest ? m_vacated.erase(it) : std::next(it);
    }
}

void NetBaseline::confirm(uint16_t sequence) {
    const auto found = std::find_if(
        m_pending.begin(),
        m_pending.end(),
        [sequence](const Pending& p) { return p.sequence == sequence; }
    );
    if (found == m_pending.end()) return;

    // An older snapshot can be acknowledged after a newer one. What it said of a slot no longer counts when the slot was emptied or given to another entity since.
    const auto isNewer = [&found](uint64_t said) { return said > found->order; };

    for (Pending::Change& change : found->changes) {
        const auto vacated = m_vacated.find(change.slot);
        if (vacated != m_vacated.end() && isNewer(vacated->second)) continue;

        EntityRecord& record = m_entities[change.slot];

        // The slot has another entity now.
        if (record.entity != change.entity) {
            if (record.entity && isNewer(record.seated)) continue;
            record = EntityRecord{change.entity, found->order, {}};
        }
        if (record.components.size() <= change.type) record.components.resize(change.type + 1);

        Confirmed& confirmed = record.components[change.type];

        // A removal is a change like any other, so a late, older change does not bring the component back.
        if (confirmed.folded && isNewer(confirmed.order)) continue;

        confirmed.bytes  = std::move(change.bytes);
        confirmed.order  = found->order;
        confirmed.held   = !change.removed;
        confirmed.folded = true;
    }
    // Another entity in its slot may be confirmed by now.
    for (EntityId gone : found->forgotten) {
        const auto record = m_entities.find(gone.slot());
        if (record != m_entities.end() && record->second.entity == gone) {
            m_entities.erase(record);
            m_vacated[gone.slot()] = found->order;
        }
    }

    m_pending.erase(found);
}

void NetBaseline::gatherLost(const Scene& scene, std::vector<EntityId>& out) const {
    out.clear();
    for (const auto& [slot, record] : m_entities) {
        if (!scene.isAlive(record.entity)) out.push_back(record.entity);
    }
    // The same world gives the same bytes, and the writer searches them by slot.
    std::sort(out.begin(), out.end(), [](EntityId a, EntityId b) { return a.slot() < b.slot(); });
}

NetSnapshotStats writeSnapshot(
    const Scene& scene,
    const NetSilenceMap& silence,
    uint16_t sequence,
    const NetBudget& budget,
    NetBaseline& baseline,
    Network::BitWriter& out
) {
    PROFILE_SCOPE("writeSnapshot");
    SnapshotWriter writer(scene, silence, baseline, budget.owner);
    writer.gatherLost();
    writer.gatherCandidates();
    writer.choose(budget.bytes * 8);
    return writer.write(sequence, budget.bytes * 8, out);
}

bool readSnapshot(
    Scene& scene,
    Network::BitReader& reader,
    NetNames& names,
    std::vector<EntityId>* touched,
    std::vector<EntityId>* lost
) {
    PROFILE_SCOPE("readSnapshot");
    const std::vector<NetType>& types = NetSchema::types();
    const uint32_t typeCount = static_cast<uint32_t>(types.size());
    // A component names another entity by the server's slot.
    auto byServerSlot = [&](uint32_t slot) { return names.find(scene, slot); };
    const EntityResolver resolve(byServerSlot);

    const uint32_t lostCount = reader.readBits(LOST_COUNT_BITS);
    for (uint32_t i = 0; i < lostCount; ++i) {
        const uint32_t slot = reader.readBits(LARGE_GAP_BITS);
        if (reader.failed()) return false;
        if (const EntityId named = names.find(scene, slot); named && lost) lost->push_back(named);
        names.forget(scene, slot);
    }

    uint32_t previous = 0;
    while (reader.readBool()) {
        if (reader.failed()) return false;

        const uint32_t slot = previous + readGap(reader);
        previous = slot;

        const uint32_t mask    = reader.readBits(typeCount);
        const uint32_t removed = reader.readBool() ? reader.readBits(typeCount) : 0;
        if (reader.failed()) return false;

        // The server may have made it since the last snapshot.
        const EntityId entity = names.claim(scene, slot);
        if (!entity) return false;

        for (uint32_t type = 0; type < typeCount; ++type) {
            if (removed & (1u << type)) types[type].remove(scene, entity);
        }

        for (uint32_t type = 0; type < typeCount; ++type) {
            if (!(mask & (1u << type))) continue;
            if (!types[type].decode(scene, entity, reader, resolve)) return false;
        }
        if (touched) touched->push_back(entity);
    }
    return !reader.failed();
}

} // namespace Vkm::Engine
