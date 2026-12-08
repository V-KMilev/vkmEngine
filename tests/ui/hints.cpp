// A hint line: the words of the row under the pointer, such as a settings screen's line at its foot.

#include <string>

#include <glm/glm.hpp>

#include "core/cursor_asks.h"
#include "ecs/component/ui/ui_hint.h"
#include "ecs/component/ui/ui_text.h"

#include "harness/check.h"
#include "harness/screen.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

const std::string& textOf(Scene& scene, EntityId entity) { return scene.get<UIText>(entity).text; }

} // namespace

TEST("a hint shows in its line while the pointer is over its element or anything below it, and nowhere else") {
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId canvas = UI::canvas(scene, "Settings");
    const EntityId line   = UI::text(scene, canvas, topLeft({100.0f, 900.0f}, {800.0f, 40.0f}), "");
    const EntityId other  = UI::text(scene, canvas, topLeft({100.0f, 960.0f}, {800.0f, 40.0f}), "");

    const EntityId volume = screen.image(canvas, topLeft({100.0f, 100.0f}, {800.0f, 60.0f}), glm::vec4(0.0f));
    scene.add(volume, UIHint{"HOW LOUD", line});
    const EntityId slider = UI::slider(scene, volume, topLeft({400.0f, 20.0f}, {300.0f, 20.0f}), 0.0f, 1.0f, 0.5f);
    const EntityId mouse = screen.image(canvas, topLeft({100.0f, 200.0f}, {800.0f, 60.0f}), glm::vec4(0.0f));
    scene.add(mouse, UIHint{"HOW FAST", line});
    const EntityId elsewhere = screen.image(canvas, topLeft({100.0f, 300.0f}, {800.0f, 60.0f}), glm::vec4(0.0f));
    scene.add(elsewhere, UIHint{"SOMEWHERE ELSE", other});
    const EntityId bare = screen.image(canvas, topLeft({100.0f, 400.0f}, {800.0f, 60.0f}), glm::vec4(0.0f));

    screen.show();
    screen.pointAt(screen.middleOf(volume) - glm::vec2(300.0f, 0.0f));
    screen.show();
    CHECK(textOf(scene, line) == "HOW LOUD");
    CHECK(textOf(scene, other).empty());

    // Over the row's slider, the row's hint stays.
    screen.pointAt(screen.middleOf(slider));
    screen.show();
    CHECK(textOf(scene, line) == "HOW LOUD");

    screen.pointAt(screen.middleOf(mouse));
    screen.show();
    CHECK(textOf(scene, line) == "HOW FAST");

    // A hint writes its own line only, and empties the line of the hints it is not.
    screen.pointAt(screen.middleOf(elsewhere));
    screen.show();
    CHECK(textOf(scene, other) == "SOMEWHERE ELSE");
    CHECK(textOf(scene, line).empty());

    screen.pointAt(screen.middleOf(bare));
    screen.show();
    CHECK(textOf(scene, line).empty());
    CHECK(textOf(scene, other).empty());
}

TEST("a hint's line is empty while the pointer looks around or the editor holds it, as nothing is under it") {
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId canvas = UI::canvas(scene, "Settings");
    const EntityId line   = UI::text(scene, canvas, topLeft({100.0f, 900.0f}, {800.0f, 40.0f}), "");
    const EntityId row    = screen.image(canvas, topLeft({100.0f, 100.0f}, {800.0f, 60.0f}), glm::vec4(0.0f));
    scene.add(row, UIHint{"HOW LOUD", line});

    screen.show();
    screen.pointAt(screen.middleOf(row));
    screen.show();
    CHECK(textOf(scene, line) == "HOW LOUD");

    screen.frame.cursor.game = Vkm::Platform::CursorMode::Disabled;
    screen.show();
    CHECK(textOf(scene, line).empty());

    screen.frame.cursor.game = Vkm::Platform::CursorMode::Normal;
    screen.show();
    CHECK(textOf(scene, line) == "HOW LOUD");
    screen.frame.chrome.capturePointer = true;
    screen.show();
    CHECK(textOf(scene, line).empty());
}
