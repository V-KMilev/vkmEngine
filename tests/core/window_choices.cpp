// A player's window choices, asked of the window only as a game makes them.

#include <optional>

#include "core/graphics.h"
#include "vkm_platform/time/frame_pacer.h"

#include "harness/check.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Platform;

TEST("a game's change asks the window for that choice alone, once, and a reset drops what the game chose") {
    Graphics graphics;
    graphics.setFrameCap(30);
    const WindowChoices asked = graphics.consumeWindowRequest();
    CHECK(asked.frameCap == std::optional<int>(30));
    CHECK(!asked.mode.has_value());
    CHECK(!asked.vsync.has_value());
    CHECK(!graphics.consumeWindowRequest().frameCap.has_value());

    // The cap is the loop's pacer's, window or none.
    FramePacer pacer;
    showWindow(nullptr, pacer, asked);
    CHECK(pacer.rate() == 30);

    graphics.reset();
    CHECK(!graphics.window().frameCap.has_value());
    CHECK(!graphics.consumeWindowRequest().frameCap.has_value());
}
