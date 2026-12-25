#include "actions/asset_users.h"

#include "actions/asset_use.h"
#include "core/frame_context.h"
#include "ecs/scene.h"
#include "editor_core_context.h"
#include "editor_state.h"
#include "io/scene/asset_refs.h"
#include "resource/resource_manager.h"
#include "session/play_session.h"

namespace Vkm::Engine {

const AssetUsers::Kind& AssetUsers::of(const EditorCoreContext& ec, AssetType type) {
    const Scene& scene = ec.frame.scene;
    const ResourceManager& resources = ec.frame.resources;
    const CommandStack& history = ec.state.document.commands;
    const WorldStamp now = WorldStamp::of(scene, history, resources);
    const bool moved      = m_made && *m_made != now && settled(history, ec.play.isPlaying());
    const bool otherWorld = m_made && (m_made->world != now.world || m_graph != resources.epoch());
    if (!m_made || moved || otherWorld) {
        work(scene, resources);
        m_made  = now;
        m_graph = resources.epoch();
    }
    return m_kinds[static_cast<size_t>(type)];
}

void AssetUsers::work(const Scene& scene, const ResourceManager& resources) {
    for (Kind& kind : m_kinds) kind.entities.clear();

    // An entity counts once for each slot that it names.
    SceneAssets::EntityAssetRefs refs;
    scene.forEachEntity([&](EntityId id) {
        refs = SceneAssets::EntityAssetRefs{};
        SceneAssets::collectAssetRefs(scene, id, resources, refs);
        for (const AssetType type : ASSET_DEPENDENCY_ORDER) {
            m_marked.clear();
            UsedSlots named{m_marks, &m_marked};
            AssetUse::markNamed(type, refs, resources, named);
            std::vector<uint32_t>& entities = m_kinds[static_cast<size_t>(type)].entities;
            for (const uint32_t slot : m_marked) {
                if (slot >= entities.size()) entities.resize(slot + 1, 0);
                ++entities[slot];
                m_marks[slot] = 0;
            }
        }
    });

    // With no entity's names, markUsed adds only what the sky or another asset uses, and every read of a used texture's file.
    const SceneAssets::EntityAssetRefs none;
    for (const AssetType type : ASSET_DEPENDENCY_ORDER) {
        Kind& kind = m_kinds[static_cast<size_t>(type)];
        kind.used.assign(kind.entities.size(), 0);
        for (size_t slot = 0; slot < kind.entities.size(); ++slot) kind.used[slot] = kind.entities[slot] != 0;
        UsedSlots used{kind.used};
        AssetUse::markUsed(type, none, scene, resources, used);
    }
}

} // namespace Vkm::Engine
