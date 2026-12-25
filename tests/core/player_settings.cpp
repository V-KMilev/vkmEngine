// What a player chose: held to what the engine takes, kept in one file, and given to the window as it changes.

#include <cmath>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

#include "vkm_platform/glfw_api.h"
#include "vkm_platform/input/input_state.h"
#include "vkm_platform/time/frame_pacer.h"
#include "vkm_platform/window/window.h"

#include "base/named_value.h"
#include "base/reflect/reflect.h"
#include "core/player_settings.h"
#include "ecs/component/render/camera.h"
#include "io/json/own_file.h"
#include "io/project/project.h"

#include "harness/bare_surface.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/player.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Platform;

TEST("the player's settings are kept in one file and read at the next start, one never made is not in it, and the host's reset leaves the file") {
    const std::filesystem::path file = scratch() / "player" / "settings.json";
    {
        PlayerStore player;
        player.persistIn(file);
        CHECK(player.settings().volume == 1.0f);
        choose(player, [](PlayerSettings& chosen) {
            chosen.volume           = 0.5f;
            chosen.mouseSensitivity = 1.5f;
            chosen.invertY          = true;
            chosen.window.frameCap  = 144;
            setNamed(chosen.buses, "Music", 0.25f);
            setNamed(chosen.choices, "Crosshair", 2.0f);
        });
        player.save();
        CHECK(!readOwnFile(file).contains("fieldOfView"));
        CHECK(readOwnFile(file).at("graphics").empty());
        CHECK(readOwnFile(file).at("window").size() == 1);

        choose(player, [](PlayerSettings& chosen) {
            chosen.showStats                 = true;
            chosen.fieldOfView               = 1.5f;
            chosen.window.mode               = WindowMode::Fullscreen;
            chosen.window.vsync              = false;
            chosen.graphics.occlusionCulling = true;
            chosen.graphics.setQuality(GraphicsPreset::Low);
        });
        player.save();
    }

    PlayerStore next;
    next.persistIn(file);
    const PlayerSettings& read = next.settings();
    CHECK(read.volume == 0.5f);
    CHECK(read.mouseSensitivity == 1.5f);
    CHECK(read.invertY);
    CHECK(read.showStats);
    CHECK(read.fieldOfView == 1.5f);
    REQUIRE(findNamed(read.buses, "Music"));
    CHECK(findNamed(read.buses, "Music")->value == 0.25f);
    REQUIRE(findNamed(read.choices, "Crosshair"));
    CHECK(findNamed(read.choices, "Crosshair")->value == 2.0f);
    CHECK(read.window.mode == WindowMode::Fullscreen);
    CHECK(read.window.vsync == false);
    CHECK(read.window.frameCap == 144);
    CHECK(read.graphics.quality == GraphicsPreset::Low);
    CHECK(read.graphics.occlusionCulling == true);
    CHECK(!read.graphics.bloom.has_value());

    next.reset();
    CHECK(next.settings().volume == 1.0f);
    CHECK(!next.settings().window.mode.has_value());
    next.save();
    CHECK(readOwnFile(file).at("volume") == 0.5f);
}

TEST("a number is held to its range, and one that is not finite or that the renderer does not take counts as not chosen, and says so") {
    PlayerStore player;
    choose(player, [](PlayerSettings& chosen) {
        chosen.volume          = 2.0f;
        chosen.fieldOfView     = 4.0f;
        chosen.window.frameCap = -5;
        setNamed(chosen.buses, "Music", -1.0f);
    });
    CHECK(player.settings().volume == 1.0f);
    CHECK(player.settings().fieldOfView == Camera::MAX_FOV_Y);
    CHECK(player.settings().window.frameCap == 0);
    CHECK(findNamed(player.settings().buses, "Music")->value == 0.0f);
    CHECK(countInLog("counts as not chosen") == 0);

    choose(player, [](PlayerSettings& chosen) {
        chosen.volume               = NAN;
        chosen.mouseSensitivity     = 0.0f;
        chosen.fieldOfView          = INFINITY;
        chosen.graphics.msaaSamples = 3;
        chosen.graphics.bloom       = false;
        setNamed(chosen.buses, "Music", NAN);
    });
    CHECK(player.settings().volume == 1.0f);
    CHECK(player.settings().mouseSensitivity == 1.0f);
    CHECK(!player.settings().fieldOfView.has_value());
    CHECK(player.settings().buses.empty());
    CHECK(!player.settings().graphics.msaaSamples.has_value());
    CHECK(player.settings().graphics.bloom == false);
    CHECK(countInLog("counts as not chosen") == 5);
}

TEST("a field or a list's entry that does not read costs the player itself alone, and a file that is no JSON keeps every default with one warning") {
    const std::filesystem::path file = scratch() / "settings.json";
    writeText(file, R"({
        "volume": "loud", "mouseSensitivity": 1.5, "fieldOfView": "wide",
        "buses": [{"name": "Music", "value": null}, {"name": "Effects", "value": 0.5}],
        "window": {"mode": "Sideways", "vsync": "off", "frameCap": 60},
        "graphics": {"quality": "Low", "bloom": "off", "msaaSamples": 3, "renderScale": 0.75}
    })");
    PlayerStore damaged;
    damaged.persistIn(file);
    const PlayerSettings& read = damaged.settings();
    CHECK(read.volume == 1.0f);
    CHECK(read.mouseSensitivity == 1.5f);
    CHECK(!read.fieldOfView.has_value());
    CHECK(Reflect::same(read.buses, {{"Effects", 0.5f}}));
    CHECK(!read.window.mode.has_value());
    CHECK(!read.window.vsync.has_value());
    CHECK(read.window.frameCap == 60);
    CHECK(read.graphics.quality == GraphicsPreset::Low);
    CHECK(!read.graphics.bloom.has_value());
    CHECK(!read.graphics.msaaSamples.has_value());
    CHECK(read.graphics.renderScale == 0.75f);
    CHECK(countInLog("holds a value of the wrong type") == 5);
    CHECK(countInLog("No enumerator called 'Sideways'") == 1);
    CHECK(countInLog("counts as not chosen") == 1);

    writeText(file, "{ not json");
    PlayerStore fresh;
    fresh.persistIn(file);
    CHECK(Reflect::same(fresh.settings(), PlayerSettings{}));
    CHECK(countInLog("starting afresh") == 1);
}

TEST("a bus and a choice of the game's own read the player's value, else the project's, and one that the project does not list warns once") {
    Project project;
    project.soundBuses = {"Effects", "Music"};
    project.choices    = {{"Crosshair", 2.0f}, {"Ghosts", 1.0f}};
    PlayerStore player;
    choose(player, [](PlayerSettings& chosen) {
        chosen.buses   = {{"Music", 0.5f}, {"Radio", 0.25f}};
        chosen.choices = {{"Crosshair", 1.0f}, {"Weather", 3.0f}};
    });
    CHECK(player.busVolume(project, "Music") == 0.5f);
    CHECK(player.busVolume(project, "Effects") == 1.0f);
    CHECK(player.choice(project, "Crosshair") == 1.0f);
    CHECK(player.choice(project, "Ghosts") == 1.0f);
    for (int again = 0; again < 2; ++again) {
        CHECK(player.busVolume(project, "Radio") == 1.0f);
        CHECK(player.choice(project, "Weather") == 0.0f);
    }
    CHECK(countInLog("The project lists no sound bus 'Radio'") == 1);
    CHECK(countInLog("The project lists no choice 'Weather'") == 1);
}

TEST("a change asks the window for what changed alone, once, and a reset drops what was asked") {
    PlayerStore player;
    choose(player, [](PlayerSettings& chosen) { chosen.window.vsync = true; });
    CHECK(player.consumeWindowRequest().vsync == true);
    choose(player, [](PlayerSettings& chosen) { chosen.window.frameCap = 30; });
    const WindowChoices asked = player.consumeWindowRequest();
    CHECK(asked.frameCap == 30);
    CHECK(!asked.mode.has_value());
    CHECK(!asked.vsync.has_value());
    CHECK(!player.consumeWindowRequest().frameCap.has_value());

    choose(player, [](PlayerSettings& chosen) { chosen.window.frameCap = 60; });
    player.reset();
    CHECK(!player.settings().window.frameCap.has_value());
    CHECK(!player.consumeWindowRequest().frameCap.has_value());
}

TEST("a window choice that the player clears gives the window back as the host shows it, in the next frame, and a reset keeps what the host said") {
    // GLFW's null platform has a monitor to fill.
    glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_NULL);
    const WindowChoices host{WindowMode::Fullscreen, true, 0};
    const WindowChoices own{WindowMode::Windowed, false, 1000};
    Game game;
    Window& window = game.engine().openWindow("test", WindowMode::Fullscreen, std::make_unique<BareSurface>());
    FramePacer& pacer = game.engine().pacer();
    PlayerStore& player = game.engine().player();
    player.setHostWindow(host);
    showWindow(window, pacer, host);

    const auto shown = [&] { return WindowChoices{window.mode(), window.vsync(), pacer.rate()}; };
    game.run(3, [&](int frame) {
        if (frame == 1) choose(player, [&](PlayerSettings& chosen) { chosen.window = own; });
        if (frame == 2) {
            CHECK(Reflect::same(shown(), own));
            player.set({});
        }
        if (frame == 3) CHECK(Reflect::same(shown(), host));
    });
    player.reset();
    CHECK(Reflect::same(player.window(), host));
}

TEST("a frame cap that a game sets leaves the pace of a host without a window, such as a server's tick rate") {
    Game server(60, Vkm::App::Shows::Nothing);
    FramePacer& pacer = server.engine().pacer();
    pacer.setRate(1000);
    server.run(2, [&](int frame) {
        if (frame == 1) choose(server.engine().player(), [](PlayerSettings& chosen) { chosen.window.frameCap = 0; });
    });
    CHECK(pacer.rate() == 1000);
}

TEST("a choice that no frame wrote, such as one of a drag still held, is in the player's file once the host has closed") {
    const std::filesystem::path file = scratch() / "settings.json";
    Game game;
    PlayerStore& player = game.engine().player();
    player.persistIn(file);
    game.engine().device().setButton(MouseButton::Left, true);
    game.run(3, [&](int frame) {
        if (frame == 1) choose(player, [](PlayerSettings& chosen) { chosen.volume = 0.25f; });
        CHECK(!std::filesystem::exists(file));
    });
    CHECK(readOwnFile<PlayerSettings>(file).volume == 0.25f);
}
