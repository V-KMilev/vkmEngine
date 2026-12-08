#include "terrain_tool.h"

#include "core/frame_context.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/scene.h"
#include "editor_core_context.h"
#include "editor_state.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine {

std::pair<float, float> brushRadii(const TerrainAsset& terrain) {
    return {terrain.spacing(), terrain.size * 0.5f};
}

EntityId terrainToolTarget(const EditorCoreContext& ec) {
    const Scene&   scene = ec.frame.scene;
    const EntityId id    = ec.state.document.terrainTarget;
    const bool     alive = id && scene.isAlive(id) && scene.has<Terrain>(id) && scene.has<Transform>(id);
    return alive ? id : EntityId{};
}

bool terrainToolApplies(const EditorCoreContext& ec) {
    const EditorState& state  = ec.state;
    const EntityId     target = terrainToolTarget(ec);
    const bool brushing = state.person.panels.showTerrain
        && state.shell.terrainTool.tool != TerrainTool::None;
    return brushing && !ec.input.gameHasViewport()
        && target && ec.frame.resources.isAlive(ec.frame.scene.get<Terrain>(target).terrain);
}

const char* terrainToolHint(TerrainTool tool) {
    switch (tool) {
        case TerrainTool::Raise:   return "Drag to raise the ground; Shift lowers it";
        case TerrainTool::Lower:   return "Drag to lower the ground; Shift raises it";
        case TerrainTool::Smooth:  return "Drag to soften bumps and edges";
        case TerrainTool::Flatten: return "Drag to level the ground; Ctrl+click takes a height";
        case TerrainTool::Paint:   return "Drag to paint the chosen layer";
        case TerrainTool::Plants:  return "Drag to grow the chosen plants; Shift thins them";
        case TerrainTool::None:
        case TerrainTool::Count:   break;
    }
    return "";
}

void followTerrainSelection(EditorState& state, const Scene& scene) {
    Document& document = state.document;
    const EntityId selected = document.selection.active();
    if (selected != document.terrainFollowed) {
        document.terrainFollowed = selected;
        if (selected && scene.isAlive(selected) && scene.has<Terrain>(selected)) {
            document.terrainTarget = selected;
        }
    }
    const EntityId target = document.terrainTarget;
    if (target && (!scene.isAlive(target) || !scene.has<Terrain>(target))) document.terrainTarget = {};
}

} // namespace Vkm::Engine
