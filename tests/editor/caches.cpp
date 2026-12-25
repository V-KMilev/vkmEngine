// The caches of what the world holds, and the one stamp they share.

#include "actions/asset_users.h"
#include "actions/create_entity.h"
#include "ecs/component/render/mesh.h"
#include "resource/asset/material_asset.h"
#include "resource/resource_manager.h"
#include "undo/component_edit.h"
#include "world_stamp.h"

#include "editor/desk.h"
#include "harness/check.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

uint32_t entitiesUsing(Desk& desk, MaterialHandle material) {
    return desk.assetUsers.of(desk.ec, AssetType::Material).entitiesUsing(material.key.index);
}

bool marked(Desk& desk, MaterialHandle material) {
    return desk.assetUsers.of(desk.ec, AssetType::Material).isUsed(material.key.index);
}

} // namespace

TEST("who uses an asset is one walk for the Assets panel and its window, held through a drag and a play session, worked again once the world settles") {
    Bench bench;
    Desk& desk = bench.desk;
    ResourceManager& resources = desk.resources();
    const MaterialHandle first  = resources.add(MaterialAsset{}, "test:first");
    const MaterialHandle second = resources.add(MaterialAsset{}, "test:second");
    const EntityId holder = EditorActions::createEntity(desk.ec, EditorActions::EntityKind::Empty);
    Mesh drawn;
    drawn.material = first;
    desk.scene().add(holder, drawn);
    desk.state.document.commands.endGesture();

    CHECK(entitiesUsing(desk, first) == 1u);
    CHECK(marked(desk, first));
    CHECK(!marked(desk, second));

    // Until the drag ends, both still describe the world it started from.
    {
        EditScope<Mesh> mesh(desk.ec, holder, "Material");
        mesh->material = second;
    }
    REQUIRE(desk.state.document.commands.mergeTarget() != nullptr);
    CHECK(entitiesUsing(desk, first) == 1u);
    CHECK(marked(desk, first));
    CHECK(!marked(desk, second));
    desk.state.document.commands.endGesture();
    CHECK(entitiesUsing(desk, first) == 0u);
    CHECK(!marked(desk, first));
    CHECK(entitiesUsing(desk, second) == 1u);
    CHECK(marked(desk, second));

    // During play both stay as Play found them, and Stop brings back the world they describe.
    desk.startPlay();
    desk.scene().get<Mesh>(holder).material = first;
    CHECK(entitiesUsing(desk, second) == 1u);
    CHECK(marked(desk, second));
    CHECK(!marked(desk, first));
    desk.stop();
    CHECK(entitiesUsing(desk, second) == 1u);
    CHECK(!marked(desk, first));
}

TEST("who uses an asset is told of the world that is open, though Play began before anything asked in it") {
    Bench bench;
    Desk& desk = bench.desk;
    const MaterialHandle material = desk.resources().add(MaterialAsset{}, "test:material");
    CHECK(entitiesUsing(desk, material) == 0u);

    desk.scene().clear();
    Mesh drawn;
    drawn.material = material;
    desk.scene().add(desk.scene().createEntity(), drawn);
    desk.startPlay();
    CHECK(entitiesUsing(desk, material) == 1u);
    CHECK(marked(desk, material));
    desk.stop();
}

TEST("what is worked out of the world stands while its stamp does, and never in play, whose world moves outside the history") {
    Bench bench;
    Desk& desk = bench.desk;
    CommandStack& history = desk.state.document.commands;
    const auto now = [&] { return WorldStamp::of(desk.scene(), history, desk.resources()); };

    const WorldStamp made = now();
    CHECK(stands(made, now(), false));
    CHECK(!stands(std::nullopt, now(), false));
    CHECK(!stands(made, now(), true));

    const MaterialHandle loaded = desk.resources().add(MaterialAsset{}, "test:loaded");
    EditorActions::createEntity(desk.ec, EditorActions::EntityKind::Empty);
    CHECK(!stands(made, now(), false));
    const WorldStamp edited = now();
    desk.resources().remove(loaded);
    CHECK(!stands(edited, now(), false));
    const WorldStamp removed = now();
    desk.scene().clear();
    CHECK(!stands(removed, now(), false));

    CHECK(!settled(history, false));
    history.endGesture();
    CHECK(settled(history, false));
    CHECK(!settled(history, true));

    // A gesture that pushes its step at its end is open from its beginning, and no push is merged into the step before it.
    history.beginGesture();
    CHECK(!settled(history, false));
    CHECK(history.mergeTarget() == nullptr);
    history.endGesture();
    CHECK(settled(history, false));
}
