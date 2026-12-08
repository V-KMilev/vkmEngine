// A menu that pauses a running game, and a canvas that is hidden.

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <utility>
#include <vector>

#include "core/cursor_asks.h"
#include "core/frame_context.h"
#include "core/input_map.h"
#include "core/system.h"
#include "core/frame/ui_draw_data.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/ui_build.h"
#include "system/script/behavior.h"
#include "system/script/behavior_system.h"
#include "system/script/behaviors.h"

#include "harness/check.h"
#include "harness/screen.h"
#include "harness/world.h"

namespace UiMenus {

namespace Engine = Vkm::Engine;

class MenuPlay : public Engine::Behavior<MenuPlay> {
    public:
        void onStart() override {
            onClick(play, [this] { Engine::setHidden(scene(), menu, true); });
        }
        void onFixedUpdate(float) override { ++ticks; }

    public:
        Engine::EntityId menu;
        Engine::EntityId play;
        int              ticks = 0;
};

} // namespace UiMenus

VKM_BEHAVIOR(::UiMenus::MenuPlay)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Platform;

namespace {

class CursorHeard : public System {
    public:
        CursorHeard()  = default;
        ~CursorHeard() override = default;

        CursorHeard(const CursorHeard& other) = delete;
        CursorHeard& operator=(const CursorHeard& other) = delete;

        CursorHeard(CursorHeard && other) = delete;
        CursorHeard& operator=(CursorHeard && other) = delete;

    public:
        void update(FrameContext& ctx) override { m_menuFreed = ctx.cursor.menu; }

        bool menuFreed() const { return m_menuFreed; }

    private:
        bool m_menuFreed = false;
};

} // namespace

TEST("a pausing menu holds the world and frees the cursor while it shows, its action showing and hiding it") {
    Game game;
    game.engine().input().setActions({{"Menu", {InputBinding::key(Key::Escape)}}});
    Scene& scene = game.scene();
    const EntityId menu = UI::canvas(scene, "Pause");
    UICanvas& canvas = scene.get<UICanvas>(menu);
    canvas.pausesGame   = true;
    canvas.toggleAction = "Menu";
    scene.add(menu, Hidden{});
    InputState& keys = game.engine().device();
    const CursorHeard& cursor = game.engine().addSystem<CursorHeard>(SystemStage::Editor);

    // The world runs from the second frame. Escape is pressed after frames 2 and 5.
    std::vector<float> passed;
    std::vector<bool>  shown, freed;
    game.run(8, [&](int frame) {
        if (frame == 1) game.clock().setPaused(false);
        passed.push_back(game.clock().simDelta());
        shown.push_back(!scene.has<Hidden>(menu));
        freed.push_back(cursor.menuFreed());
        keys.setKey(Key::Escape, frame == 2 || frame == 5);
    }, 0);

    // The menu shows in frame 3 and hides in frame 6. The clock follows one frame later, so it stands in frames 4 to 6.
    CHECK(shown == std::vector<bool>({false, false, true, true, true, false, false, false}));
    CHECK(freed == shown);
    CHECK(passed[1] > 0.0f);
    CHECK(passed[3] == 0.0f);
    CHECK(passed[4] == 0.0f);
    CHECK(passed[5] == 0.0f);
    CHECK(passed[6] > 0.0f);
    CHECK(!game.clock().isStopped());
}

TEST("a pausing menu leaves a world the host paused to the host: its steps run, its cursor stays") {
    Game game;
    const EntityId menu = UI::canvas(game.scene(), "Pause");
    game.scene().get<UICanvas>(menu).pausesGame = true;
    const CursorHeard& cursor = game.engine().addSystem<CursorHeard>(SystemStage::Editor);

    // Game::run pauses the world and steps it, as an editor does.
    int ticks = 0;
    game.run(5, [&](int) { ticks = static_cast<int>(game.clock().tick()); });

    CHECK(ticks == 5);
    game.clock().setPaused(false);
    CHECK(!game.clock().isStopped());
    CHECK(!cursor.menuFreed());
}

TEST("a game that paused itself still shows and hides its pausing menu with the menu's action") {
    Game game;
    game.engine().input().setActions({{"Menu", {InputBinding::key(Key::Escape)}}});
    Scene& scene = game.scene();
    const EntityId menu = UI::canvas(scene, "Pause");
    UICanvas& canvas = scene.get<UICanvas>(menu);
    canvas.pausesGame   = true;
    canvas.toggleAction = "Menu";
    scene.add(menu, Hidden{});
    InputState& keys = game.engine().device();

    // The host lets the world run, and the game pauses itself. Escape is pressed after frame 2.
    std::vector<bool> shown;
    game.run(5, [&](int frame) {
        if (frame == 1) {
            game.clock().setPaused(false);
            game.clock().setGamePaused(true);
        }
        shown.push_back(!scene.has<Hidden>(menu));
        keys.setKey(Key::Escape, frame == 2);
    }, 0);

    CHECK(shown == std::vector<bool>({false, false, true, true, true}));
}

TEST("a pausing menu that shows hides the canvases under it but another that pauses, and what is drawn over it still draws") {
    Screen screen;
    Scene& scene = screen.scene();
    const glm::vec4 hudColor(1.0f, 0.0f, 0.0f, 1.0f);
    const glm::vec4 settingsColor(0.0f, 1.0f, 0.0f, 1.0f);
    const glm::vec4 pauseColor(0.0f, 0.0f, 1.0f, 1.0f);
    const glm::vec4 cursorColor(1.0f, 1.0f, 0.0f, 1.0f);
    // Side by side, so no panel covers another.
    const auto layer = [&](const char* name, int sortOrder, bool pauses, const glm::vec4& color, float x) {
        const EntityId canvas = UI::canvas(scene, name, sortOrder);
        scene.get<UICanvas>(canvas).pausesGame = pauses;
        screen.image(canvas, topLeft({x, 0.0f}, {100.0f, 100.0f}), color);
        return canvas;
    };
    const EntityId hud      = layer("HUD", 0, false, hudColor, 0.0f);
    const EntityId settings = layer("Settings", 5, true, settingsColor, 300.0f);
    const EntityId pause    = layer("Pause", 10, true, pauseColor, 600.0f);
    layer("Cursor", 20, false, cursorColor, 900.0f);
    UI::button(scene, hud, topLeft({0.0f, 200.0f}, {200.0f, 100.0f}), "");

    // A click lands on what the last frame laid out.
    screen.show();
    screen.click({100.0f, 250.0f});
    const UIDrawData& paused = *screen.frame.ctx.ui;
    CHECK(!holdsColor(paused, hudColor));
    CHECK(holdsColor(paused, settingsColor));
    CHECK(holdsColor(paused, pauseColor));
    CHECK(holdsColor(paused, cursorColor));
    CHECK(screen.clicks.empty());

    setHidden(scene, settings, true);
    setHidden(scene, pause, true);
    screen.show();
    screen.click({100.0f, 250.0f});
    CHECK(holdsColor(*screen.frame.ctx.ui, hudColor));
    CHECK(screen.clicks.size() == 1);
}

TEST("a hidden canvas draws nothing, takes no click and pauses nothing, and is back as it was once shown") {
    Screen screen;
    Scene& scene = screen.scene();
    const glm::vec4 color(0.0f, 0.0f, 1.0f, 1.0f);
    const EntityId menu = UI::canvas(scene, "Pause");
    scene.get<UICanvas>(menu).pausesGame = true;
    const EntityId panel = screen.image(menu, topLeft({0.0f, 0.0f}, {100.0f, 100.0f}), color);
    UI::button(scene, menu, topLeft({0.0f, 200.0f}, {200.0f, 100.0f}), "");
    scene.add(menu, Hidden{});

    // A click lands on what the last frame laid out.
    screen.show();
    screen.click({100.0f, 250.0f});
    CHECK(!holdsColor(*screen.frame.ctx.ui, color));
    CHECK(screen.clicks.empty());
    CHECK(!screen.frame.ctx.cursor.menu);
    CHECK(screen.rectOf(panel).size == glm::vec2(0.0f));

    scene.remove<Hidden>(menu);
    screen.show();
    screen.click({100.0f, 250.0f});
    CHECK(holdsColor(*screen.frame.ctx.ui, color));
    CHECK(screen.clicks.size() == 1);
    CHECK(screen.frame.ctx.cursor.menu);
    CHECK(screen.rectOf(panel).size == glm::vec2(100.0f));
}

TEST("a HUD element shown and hidden every frame by its own Hidden allocates no more than one kept shown, and each frame's time is printed") {
    constexpr int PANELS = 64;
    constexpr int FRAMES = 300;
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId hud = UI::canvas(scene, "HUD");
    for (int i = 1; i < PANELS; ++i) {
        const glm::vec2 at(static_cast<float>(i % 16) * 100.0f, static_cast<float>(i / 16) * 100.0f);
        screen.image(hud, topLeft(at, {80.0f, 80.0f}));
    }
    const EntityId prompt = screen.image(hud, topLeft({0.0f, 0.0f}, {80.0f, 80.0f}));

    // Each way runs until its buffers reach their full size, then as long again, counted and timed.
    using Clock = std::chrono::steady_clock;
    const auto cost = [&](bool toggled) {
        uint64_t before = 0;
        Clock::time_point began;
        for (int frame = 0; frame < 2 * FRAMES; ++frame) {
            if (frame == FRAMES) {
                before = allocations();
                began  = Clock::now();
            }
            if (toggled) setHidden(scene, prompt, frame % 2 == 0);
            screen.show();
        }
        const std::chrono::duration<double, std::micro> took = Clock::now() - began;
        return std::pair{allocations() - before, took.count() / FRAMES};
    };
    const auto [keptAllocations, keptTime]       = cost(false);
    const auto [toggledAllocations, toggledTime] = cost(true);
    std::printf(
        "  a frame of %d panels kept shown: %.2f us, %llu allocations; one shown and hidden by turns: %.2f us, %llu\n",
        PANELS,
        keptTime,
        static_cast<unsigned long long>(keptAllocations),
        toggledTime,
        static_cast<unsigned long long>(toggledAllocations)
    );
    CHECK(toggledAllocations <= keptAllocations);
}

TEST("a pausing menu shown from the first frame holds the world, and the behavior answering it starts under it and lets the world go") {
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId menu = UI::canvas(scene, "Main Menu");
    scene.get<UICanvas>(menu).pausesGame = true;
    UiMenus::MenuPlay& answer = addBehavior<UiMenus::MenuPlay>(scene, scene.createEntity());
    answer.menu = menu;
    answer.play = UI::button(scene, menu, topLeft({100.0f, 100.0f}, {200.0f, 80.0f}), "PLAY");
    BehaviorSystem behaviors;
    behaviors.init(screen.frame.ctx);
    // One frame as the host plays it: its ticks, the behaviors' frame pass, the screen.
    Clock& clock = screen.frame.clock;
    const auto play = [&] {
        clock.beginFrame();
        while (clock.consumeFixedStep()) {
            screen.frame.events.flush();
            behaviors.fixedUpdate(screen.frame.ctx);
        }
        screen.frame.events.flush();
        behaviors.update(screen.frame.ctx);
        screen.show();
    };

    // The first frame lasts no time, and the second starts the behavior.
    play();
    play();
    const bool held     = clock.isStopped();
    const int heldTicks = answer.ticks;
    screen.click(screen.middleOf(answer.play));
    play();
    play();
    const bool letGo = !clock.isStopped();
    clock.requestStep(1);
    play();
    behaviors.shutdown(screen.frame.ctx);

    CHECK(held);
    CHECK(heldTicks == 0);
    CHECK(scene.has<Hidden>(menu));
    CHECK(letGo);
    CHECK(answer.ticks > 0);
}
