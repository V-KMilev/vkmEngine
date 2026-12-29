#include "net/replication/snapshot.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "vkm_log/assert.h"

#include "base/container/slot_allocator.h"
#include "base/profiler.h"
#include "ecs/component/net/net_jumps.h"
#include "ecs/component/net/net_spawn.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "net/replication/silence.h"
#include "net/wire/codecs.h"
#include "net/wire/quantize.h"

namespace Vkm::Engine {

namespace {

constexpr uint32_t MAX_LOST_PER_SNAPSHOT = 64;  ///< The most entities that one snapshot reports as gone. The rest go in the next one.
constexpr uint32_t LOST_COUNT_BITS       = bitsFor(MAX_LOST_PER_SNAPSHOT);
constexpr uint32_t EMPTY_BITS            = LOST_COUNT_BITS + 1;         ///< Of a snapshot that says nothing: the count of the ends, and the bit after the last entry.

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

void writeLost(Network::BitWriter& out, const NetBaseline::Lost& gone) {
    const bool taken = gone.since != NET_NEVER;
    out.writeBits(gone.slot, LARGE_GAP_BITS);
    out.writeBool(taken);
    if (taken) out.writeU32(gone.since);
}

// Gives the slot, and in @p since what NetBaseline::Lost has.
uint32_t readLost(Network::BitReader& in, uint32_t& since) {
    const uint32_t slot = in.readBits(LARGE_GAP_BITS);
    since = in.readBool() ? in.readU32() : NET_NEVER;
    return slot;
}

uint32_t lostBits(const NetBaseline::Lost& gone) {
    return LARGE_GAP_BITS + 1 + (gone.since != NET_NEVER ? 32u : 0u);
}

struct Candidate {
    struct Encoded {
        std::vector<uint8_t> bytes;
        uint32_t             bits = 0;  ///< The last byte can be partly empty.
        uint32_t             type = 0;
    };

    EntityId             entity;               ///< The entity itself, as its slot can be used again.
    uint32_t             slot        = 0;
    uint32_t             mask        = 0;
    uint32_t             removed     = 0;      ///< One bit for each type that the client may have and the entity does not.
    std::vector<Encoded> components;
    uint32_t             bits        = 0;      ///< Of its entry, without the bit that says one follows and the gap to its slot.
    uint32_t             spawnBits   = 0;      ///< The part of bits that is its NetSpawn, which goes only until it is confirmed.
    uint64_t             describedIn = 0;      ///< The newest snapshot that described it, or 0 (NetBaseline::describedIn).
    bool                 loaded      = false;  ///< The client has it from the world it loaded.
    bool                 owner       = false;
};

// What the entry of @p one adds to a snapshot between those of the slots @p before and @p next, each zero for none.
uint32_t addedBits(const Candidate& one, uint32_t before, uint32_t next) {
    const uint32_t bits = 1 + gapBits(one.slot - before) + one.bits;
    return next == 0 ? bits : bits + gapBits(next - one.slot) - gapBits(next - before);
}

// Cleared and not freed, so the lists keep their capacity from one snapshot to the next.
struct SnapshotScratch {
    std::vector<NetBaseline::Lost> lost;
    std::vector<uint32_t>          early;       // The slots whose new entity is not described yet.
    std::vector<Candidate>         candidates;
    std::vector<Candidate*>        chosen;
    std::vector<uint8_t>           encoded;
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
            m_scratch.early.clear();
            m_scratch.candidates.clear();
            m_scratch.chosen.clear();
        }

        ~SnapshotWriter() = default;

        SnapshotWriter(const SnapshotWriter& other) = delete;
        SnapshotWriter& operator=(const SnapshotWriter& other) = delete;

        SnapshotWriter(SnapshotWriter && other) = delete;
        SnapshotWriter& operator=(SnapshotWriter && other) = delete;

    public:
        void gatherLost(uint32_t tick);

        void gatherCandidates();

        void choose(uint32_t budgetBits);

        NetSnapshotStats write(uint16_t sequence, Network::BitWriter& out);

    private:
        std::optional<Candidate> candidateOf(EntityId entity, bool silenced);

        uint32_t headerBits() const;

        void writeChosen(Network::BitWriter& out, NetBaseline::Pending& pending);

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

void SnapshotWriter::gatherLost(uint32_t tick) {
    std::vector<NetBaseline::Lost>& lost = m_scratch.lost;
    m_baseline.gatherLost(m_scene, tick, MAX_LOST_PER_SNAPSHOT, lost);

    // A new entity in the slot of a loss is not described yet where the loss does not fit, as the client would read it onto the old one, nor where the tick repeats, as each snapshot that says the loss ends the new one too.
    std::vector<uint32_t>& early = m_scratch.early;
    for (const NetBaseline::Lost& gone : lost) {
        if (gone.since > tick) early.push_back(gone.slot);
    }
    if (lost.size() > MAX_LOST_PER_SNAPSHOT) lost.resize(MAX_LOST_PER_SNAPSHOT);
    m_stats.entitiesLost = static_cast<uint32_t>(lost.size());
}

void SnapshotWriter::gatherCandidates() {
    const std::vector<uint32_t>& early = m_scratch.early;
    std::vector<Candidate>& candidates = m_scratch.candidates;
    m_scene.forEachEntity([&](EntityId entity) {
        ++m_stats.entitiesConsidered;

        // Off the wire, but the client must still know which prefab it is.
        const bool silenced = m_silence.of(entity) != NetSilence::None;
        if (silenced && (m_spawnType < 0 || !m_types[m_spawnType].has(m_scene, entity))) return;

        if (std::binary_search(early.begin(), early.end(), entity.slot())) {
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

    // The client's own entity, then what was sent longest ago. By what was confirmed longest ago, the same ones would go for a whole round trip while the others wait. Who joins sees at first what no file gives, such as the other players.
    std::stable_sort(
        candidates.begin(),
        candidates.end(),
        [](const Candidate& a, const Candidate& b) {
            if (a.owner != b.owner)             return a.owner;
            if (a.describedIn != b.describedIn) return a.describedIn < b.describedIn;
            if (a.loaded != b.loaded)           return b.loaded;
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

    const bool spawned = m_spawnType >= 0 && m_types[m_spawnType].has(m_scene, entity);
    for (uint32_t type = 0; type < typeCount; ++type) {
        const NetType& row     = m_types[type];
        const bool     isSpawn = static_cast<int>(type) == m_spawnType;
        if (silenced && !isSpawn) continue;

        // One that the entity has lost is removed at the client too, and so is one that the client's prediction added.
        if (!row.has(m_scene, entity)) {
            const bool predictable = out.owner && row.predicted;
            if (predictable || m_baseline.mayHave(entity, type, spawned)) out.removed |= 1u << type;
            continue;
        }

        uint64_t foundFrom = 0;  // From which snapshot on the client finds every entity that the component names.
        auto bySlot = [&](EntityId named) {
            // Zero for one that is gone, as in NetType::encode().
            if (!m_scene.isAlive(named)) return 0u;
            foundFrom = std::max(foundFrom, m_baseline.foundFrom(named));
            return named.slot();
        };
        Network::BitWriter writer(encoded, MAX_COMPONENT_BYTES);
        row.encodeWith(m_scene, entity, writer, EntityNamer(bySlot));
        if (writer.overflowed()) {
            m_stats.oversized |= 1u << type;
            continue;
        }

        // One that the client read before it had an entity that the component names holds none in its place.
        const NetBaseline::Told* told = m_baseline.find(entity, type);
        const bool isRead  = told && told->settled() && told->confirmed >= foundFrom;
        const bool isKnown = isRead && told->as == NetBaseline::Told::As::There && told->bytes == encoded;

        // What the client has for certain is left out. The client's own entity is sent again, because the client has overwritten it with its prediction, except for its NetSpawn.
        const bool resent = out.owner && !isSpawn;
        if (!resent && isKnown) continue;

        const uint32_t bits = static_cast<uint32_t>(writer.bitCount());
        out.mask |= 1u << type;
        out.bits += bits;
        if (isSpawn) out.spawnBits = bits;
        out.components.push_back({encoded, bits, type});
    }

    if (out.mask == 0 && out.removed == 0) return std::nullopt;
    // The mask, the bit that says whether removals follow, and their mask.
    out.bits += typeCount + 1 + (out.removed != 0 ? typeCount : 0);
    out.describedIn = m_baseline.describedIn(entity);
    out.loaded      = m_baseline.isLoaded(entity);
    return out;
}

uint32_t SnapshotWriter::headerBits() const {
    uint32_t bits = EMPTY_BITS;
    for (const NetBaseline::Lost& gone : m_scratch.lost) bits += lostBits(gone);
    return bits;
}

// The gap to an entry counts from the one before it, so each candidate is counted at its place among those chosen already. Then all that is chosen fits, and none is left out as it is written.
void SnapshotWriter::choose(uint32_t budgetBits) {
    std::vector<Candidate*>& chosen = m_scratch.chosen;
    uint32_t used    = headerBits();
    uint32_t withOwn = EMPTY_BITS;  // Of a snapshot of the client's own entity alone, already spawned.
    for (Candidate& candidate : m_scratch.candidates) {
        const auto after = std::lower_bound(
            chosen.begin(),
            chosen.end(),
            candidate.slot,
            [](const Candidate* one, uint32_t slot) { return one->slot < slot; }
        );
        const uint32_t before = after == chosen.begin() ? 0 : (*(after - 1))->slot;
        const uint32_t next   = after == chosen.end() ? 0 : (*after)->slot;
        const uint32_t added  = addedBits(candidate, before, next);
        if (used + added > budgetBits) {
            ++m_stats.entitiesDeferred;
            if (withOwn + addedBits(candidate, 0, 0) > budgetBits) m_stats.tooLarge = candidate.entity;
            continue;
        }
        used += added;
        if (candidate.owner) withOwn += added - candidate.spawnBits;
        chosen.insert(after, &candidate);
    }
}

NetSnapshotStats SnapshotWriter::write(uint16_t sequence, Network::BitWriter& out) {
    const std::vector<NetBaseline::Lost>& lost = m_scratch.lost;
    const size_t startBits = out.bitCount();

    out.writeBits(static_cast<uint32_t>(lost.size()), LOST_COUNT_BITS);
    for (const NetBaseline::Lost& gone : lost) writeLost(out, gone);

    NetBaseline::Pending pending;
    pending.sequence = sequence;
    for (const NetBaseline::Lost& gone : lost) pending.ended.push_back(gone.slot);

    writeChosen(out, pending);
    out.writeBool(false);

    if (out.overflowed()) return m_stats;

    m_baseline.recordPending(std::move(pending));
    m_stats.bytesWritten = static_cast<uint32_t>((out.bitCount() - startBits + 7u) / 8u);
    return m_stats;
}

void SnapshotWriter::writeChosen(Network::BitWriter& out, NetBaseline::Pending& pending) {
    const uint32_t typeCount = static_cast<uint32_t>(m_types.size());
    uint32_t previous = 0;
    for (Candidate* candidate : m_scratch.chosen) {
        out.writeBool(true);
        writeGap(out, candidate->slot - previous);
        previous = candidate->slot;

        out.writeBits(candidate->mask, typeCount);
        out.writeBool(candidate->removed != 0);
        if (candidate->removed != 0) out.writeBits(candidate->removed, typeCount);
        for (uint32_t type = 0; type < typeCount; ++type) {
            if (candidate->removed & (1u << type)) {
                pending.changes.push_back({candidate->entity, type, {}, true});
            }
        }
        for (Candidate::Encoded& component : candidate->components) {
            out.append(component.bytes.data(), component.bits);
            pending.changes.push_back({candidate->entity, component.type, std::move(component.bytes)});
        }
        ++m_stats.entitiesWritten;
        m_stats.componentsWritten += static_cast<uint32_t>(candidate->components.size());
    }
}

} // namespace

const NetBaseline::Told* NetBaseline::find(EntityId entity, uint32_t type) const {
    const auto found = m_entities.find(entity.slot());
    if (found == m_entities.end() || found->second.entity != entity) return nullptr;
    if (type >= found->second.components.size()) return nullptr;
    const Told& told = found->second.components[type];
    return told.as != Told::As::Nothing ? &told : nullptr;
}

bool NetBaseline::mayHave(EntityId entity, uint32_t type, bool spawned) const {
    if (const Told* told = find(entity, type)) return told->as == Told::As::There || !told->settled();
    return spawned || isLoaded(entity);
}

bool NetBaseline::isLoaded(EntityId entity) const {
    const auto found = m_entities.find(entity.slot());
    return found != m_entities.end() && found->second.entity == entity && found->second.loaded;
}

uint64_t NetBaseline::describedIn(EntityId entity) const {
    const auto found = m_entities.find(entity.slot());
    return found != m_entities.end() && found->second.entity == entity ? found->second.describedIn : 0;
}

uint64_t NetBaseline::foundFrom(EntityId named) const {
    const auto found = m_entities.find(named.slot());
    if (found == m_entities.end() || found->second.entity != named || found->second.loaded) return 0;
    // One that took the slot of another is described in the snapshot that says the other's end.
    const EntityRecord& record = found->second;
    return record.describedIn != 0 || record.ending ? record.foundFrom : 0;
}

void NetBaseline::recordPending(Pending && pending) {
    pending.order = ++m_recorded;
    for (Pending::Change& change : pending.changes) {
        // gatherLost() has seen this world, so a record of the slot is of this entity.
        EntityRecord& record = m_entities.try_emplace(change.entity.slot(), EntityRecord{change.entity}).first->second;
        if (record.components.size() <= change.type) record.components.resize(change.type + 1);
        record.describedIn = pending.order;

        Told& told = record.components[change.type];
        const Told::As as = change.removed ? Told::As::Gone : Told::As::There;
        if (told.as != as || told.bytes != change.bytes) told.since = pending.order;
        told.as    = as;
        told.bytes = std::move(change.bytes);
    }

    m_pending.push_back(std::move(pending));
    while (m_pending.front().order + m_reach <= m_recorded) m_pending.erase(m_pending.begin());
}

uint64_t NetBaseline::confirm(uint16_t sequence) {
    const auto found = std::find_if(
        m_pending.begin(),
        m_pending.end(),
        [sequence](const Pending& p) { return p.sequence == sequence; }
    );
    if (found == m_pending.end()) return 0;
    const uint64_t order = found->order;

    // An older snapshot can be acknowledged after a newer one.
    for (const Pending::Change& change : found->changes) {
        const auto record = m_entities.find(change.entity.slot());
        if (record == m_entities.end() || record->second.entity != change.entity) continue;
        uint64_t& confirmed = record->second.components[change.type].confirmed;
        uint64_t& foundFrom = record->second.foundFrom;
        confirmed = std::max(confirmed, found->order);
        foundFrom = std::min(foundFrom, found->order);
    }
    for (const uint32_t slot : found->ended) {
        const auto record = m_entities.find(slot);
        if (record == m_entities.end() || found->order < record->second.endedIn) continue;
        record->second.ending = false;
        if (!record->second.entity) m_entities.erase(record);
    }

    m_pending.erase(found);
    return order;
}

void NetBaseline::gatherLost(const Scene& scene, uint32_t tick, size_t most, std::vector<Lost>& out) {
    out.clear();
    for (auto& [slot, record] : m_entities) {
        const EntityId now = scene.liveAt(slot);
        if (record.entity != now) {
            if (record.entity) {
                record.ending  = true;
                record.endedIn = UINT64_MAX;
                record.components.clear();
            }
            record.entity      = now;
            record.loaded      = false;
            record.describedIn = 0;
            record.foundFrom   = UINT64_MAX;
            record.since       = NET_NEVER;
        }
        if (record.ending) out.push_back({slot});
    }

    // A server whose time stands makes several snapshots of one tick, and a client knows them by their tick alone.
    const uint32_t from = tick == std::exchange(m_tick, tick) ? tick + 1 : tick;

    // The same world gives the same bytes, and the writer searches them by slot.
    std::sort(out.begin(), out.end(), [](const Lost& a, const Lost& b) { return a.slot < b.slot; });
    for (size_t i = 0; i < out.size(); ++i) {
        EntityRecord& record = m_entities.at(out[i].slot);
        if (i >= most) {
            // This snapshot has no room to say it, so the count of those that did starts over.
            record.since = NET_NEVER;
            continue;
        }
        record.endedIn = std::min(record.endedIn, m_recorded + 1);
        if (record.entity && record.since == NET_NEVER) record.since = from;
        out[i].since = record.since;
    }
}

NetSnapshotStats writeSnapshot(
    const Scene& scene,
    const NetSilenceMap& silence,
    uint32_t tick,
    uint16_t sequence,
    const NetBudget& budget,
    NetBaseline& baseline,
    Network::BitWriter& out
) {
    PROFILE_SCOPE("writeSnapshot");
    SnapshotWriter writer(scene, silence, baseline, budget.owner);
    writer.gatherLost(tick);
    writer.gatherCandidates();
    writer.choose(budget.bytes * 8);
    return writer.write(sequence, out);
}

bool outlineSnapshot(Network::BitReader& in, uint32_t heard, NetSnapshotOutline& outline) {
    PROFILE_SCOPE("outlineSnapshot");
    outline.lost.clear();
    outline.described.clear();
    outline.spawned.clear();

    const uint32_t lostCount = in.readBits(LOST_COUNT_BITS);
    for (uint32_t i = 0; i < lostCount; ++i) {
        uint32_t since = NET_NEVER;
        const uint32_t slot = readLost(in, since);
        if (since > heard) outline.lost.push_back(slot);
    }

    const std::vector<NetType>& types = NetSchema::types();
    const int transform = NetSchema::indexOf(Reflect::Traits<Transform>::NAME);
    const int body      = NetSchema::indexOf(Reflect::Traits<Rigidbody>::NAME);
    const int spawn     = NetSchema::indexOf(Reflect::Traits<NetSpawn>::NAME);
    const int jumps     = NetSchema::indexOf(Reflect::Traits<NetJumps>::NAME);

    uint32_t slot = 0;
    while (in.readBool()) {
        slot += readGap(in);
        NetSnapshotOutline::Described& entity = outline.described.emplace_back();
        entity.slot    = slot;
        entity.said    = in.readBits(static_cast<uint32_t>(types.size()));
        entity.removed = in.readBool() ? in.readBits(static_cast<uint32_t>(types.size())) : 0;
        entity.from    = in.bitCount();
        if (in.failed() || slot == 0 || slot > SlotAllocator::MAX_CLAIMED_INDEX) return false;
        for (int type = 0; type < static_cast<int>(types.size()); ++type) {
            if (!(entity.said & (1u << type))) continue;
            if (type == transform) {
                netDecode(entity.at.emplace(), in);
            } else if (type == body) {
                Rigidbody said;
                netDecode(said, in);
                entity.jumps = said.teleports;
            } else if (type == jumps) {
                NetJumps said;
                netDecode(said, in);
                entity.jumps = said.count;
            } else if (type == spawn) {
                NetSpawn said;
                netDecode(said, in);
                // The decoder clears the path of a spawn it refuses.
                if (!said.prefab.empty()) outline.spawned.push_back(std::move(said.prefab));
            } else {
                types[static_cast<size_t>(type)].skip(in);
            }
            if (in.failed()) return false;
        }
    }
    return !in.failed();
}

void readDescribed(
    Scene& scene,
    EntityId entity,
    uint32_t types,
    const std::vector<uint8_t>& packet,
    const NetSnapshotOutline::Described& described,
    const EntityResolver& resolve
) {
    const std::vector<NetType>& schema = NetSchema::types();
    for (uint32_t type = 0; type < schema.size(); ++type) {
        if (described.removed & types & (1u << type)) schema[type].remove(scene, entity);
    }
    Network::BitReader in(packet.data(), packet.size(), described.from);
    for (uint32_t type = 0; type < schema.size(); ++type) {
        if (!(described.said & (1u << type))) continue;
        if (types & (1u << type)) schema[type].decode(scene, entity, in, resolve);
        else                      schema[type].skip(in);
    }
    VKM_ASSERT(!in.failed(), "outlineSnapshot() accepted this body");
}

} // namespace Vkm::Engine
