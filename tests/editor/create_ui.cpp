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
#include "ecs/component/ui/ui_element.h"
#include "ecs/component/ui/ui_image.h"
#include "ecs/component/ui/ui_scroll.h"
#include "ecs/component/ui/ui_text.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/ui_build.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Engine::EditorActions;

TEST("Create's text says words and its button a caption, in the engine's look, and each UI kind lands in its canvas") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();

    const EntityId canvas = createEntity(desk.ec, EntityKind::UICanvas);
    REQUIRE(scene.has<UICanvas>(canvas));
    CHECK(std::string(scene.get<Name>(canvas).value) == "UI Canvas");

    // A text without words would draw nothing.
    const EntityId text = createEntity(desk.ec, EntityKind::UIText, canvas);
    REQUIRE(scene.has<UIText>(text));
    CHECK(!scene.get<UIText>(text).text.empty());
    CHECK(scene.get<UIText>(text).pixelSize == UI::Style{}.textSize);

    // A button's caption is an entity of its own.
    const EntityId button = createEntity(desk.ec, EntityKind::UIButton, canvas);
    REQUIRE(scene.has<UIButton>(button));
    REQUIRE(scene.has<UIText>(button));
    CHECK(!scene.get<UIText>(button).text.empty());
    CHECK(scene.get<UIButton>(button).normalColor == UI::Style{}.button);

    const EntityId panel  = createEntity(desk.ec, EntityKind::UIPanel, canvas);
    const EntityId scroll = createEntity(desk.ec, EntityKind::UIScrollView, canvas);
    CHECK(scene.has<UIImage>(panel));
    CHECK(scene.has<UIScroll>(scroll));
    CHECK(scene.has<UIImage>(scroll));

    for (const EntityId made : {text, button, panel, scroll}) {
        CHECK(scene.has<UIElement>(made));
        CHECK(scene.get<Hierarchy>(made).parent() == canvas);
    }
}

TEST("a UI element created with no canvas picked goes on the scene's own that shows, which is made in the same step when there is none") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const auto above = [&](EntityId element) { return HierarchyOperations::parentOf(scene, element); };

    const EntityId button = createEntity(desk.ec, EntityKind::UIButton);
    const EntityId canvas = above(button);
    REQUIRE(scene.has<UICanvas>(canvas));
    CHECK(std::string(scene.get<Name>(canvas).value) == "UI Canvas");
    CHECK(desk.state.document.selection.active() == button);
    desk.state.document.commands.endGesture();
    undo(scene, desk.state);
    CHECK(scene.entityCount() == 0);
    redo(scene, desk.state);
    REQUIRE(above(button) == canvas);

    createEntity(desk.ec, EntityKind::Cube);
    CHECK(above(createEntity(desk.ec, EntityKind::UIText)) == canvas);

    // A canvas that a prefab builds takes no element, so one of the scene's own is made.
    REQUIRE(saveAsPrefab(desk.ec, canvas));
    desk.state.document.selection.select(canvas);
    const EntityId own = above(createEntity(desk.ec, EntityKind::UIText));
    CHECK(own != canvas);
    CHECK(scene.has<UICanvas>(own));
    CHECK(desk.said("left outside it"));

    // On a hidden one, such as a closed menu, the element would not show.
    setHidden(scene, own, true);
    createEntity(desk.ec, EntityKind::Cube);
    const EntityId shown = above(createEntity(desk.ec, EntityKind::UIText));
    CHECK(shown != canvas);
    CHECK(shown != own);
    CHECK(scene.has<UICanvas>(shown));
}
