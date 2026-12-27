// Create > UI builds each kind with UI::, as a game's code does.

#include <string>

#include "actions/create_entity.h"
#include "actions/edit_actions.h"
#include "actions/prefab_actions.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/ui/ui_button.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/component/ui/ui_text.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/ui_build.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Engine::EditorActions;

TEST("a UI element created with no canvas picked goes on the scene's own that shows, which is made in the same step when there is none") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const auto above = [&](EntityId element) { return HierarchyOperations::parentOf(scene, element); };

    const EntityId button = createEntity(desk.ec, EntityKind::UIButton, {});
    const EntityId canvas = above(button);
    REQUIRE(scene.has<UICanvas>(canvas));
    CHECK(std::string(scene.get<Name>(canvas).value) == "UI Canvas");
    CHECK(desk.state.document.selection.active() == button);
    desk.state.document.commands.endGesture();
    undo(desk.ec);
    CHECK(scene.entityCount() == 0);
    redo(desk.ec);
    REQUIRE(above(button) == canvas);

    createEntity(desk.ec, EntityKind::Cube, {});
    CHECK(above(createEntity(desk.ec, EntityKind::UIText, {})) == canvas);

    // A canvas in a prefab's instance takes an element only while it is picked. Else one of the scene's own is made.
    REQUIRE(saveAsPrefab(desk.ec, canvas));
    desk.state.document.selection.select(canvas);
    CHECK(above(createEntity(desk.ec, EntityKind::UIText, {})) == canvas);
    createEntity(desk.ec, EntityKind::Cube, {});
    const EntityId own = above(createEntity(desk.ec, EntityKind::UIText, {}));
    CHECK(own != canvas);
    CHECK(scene.has<UICanvas>(own));

    // On a hidden one, such as a closed menu, the element would not show.
    setHidden(scene, own, true);
    createEntity(desk.ec, EntityKind::Cube, {});
    const EntityId shown = above(createEntity(desk.ec, EntityKind::UIText, {}));
    CHECK(shown != canvas);
    CHECK(shown != own);
    CHECK(scene.has<UICanvas>(shown));
}
