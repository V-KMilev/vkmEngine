// How a game's window opens, and its icon.

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "vkm_platform/window/window.h"

#include "core/player_settings.h"
#include "host_window.h"
#include "io/project/project.h"
#include "io/project/roots.h"

#include "harness/art.h"
#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using Vkm::App::gameWindow;
using Vkm::App::windowIcon;
using Vkm::Platform::WindowMode;

TEST("a game opens as its player left it, and until they choose, fullscreen once packaged and in a window while it is made") {
    struct Row {
        bool                      packaged;
        std::optional<WindowMode> left;
        WindowMode                opens;
    };
    const Row rows[] = {
        {true,  std::nullopt,           WindowMode::Fullscreen},
        {true,  WindowMode::Windowed,   WindowMode::Windowed},
        {true,  WindowMode::Borderless, WindowMode::Borderless},
        {false, std::nullopt,           WindowMode::Windowed},
        {false, WindowMode::Fullscreen, WindowMode::Fullscreen},
    };
    for (const Row& row : rows) {
        PlayerStore player;
        PlayerSettings chosen;
        chosen.window.mode = row.left;
        player.set(chosen);
        CHECK(gameWindow(player, row.packaged, false).mode == row.opens);
        // As --windowed and a bench ask.
        CHECK(gameWindow(player, row.packaged, true).mode == WindowMode::Windowed);
    }
}

TEST("a project naming an icon gets it in its window, and one naming none, a file past the side or no PNG the engine's") {
    const std::filesystem::path root = openProject();
    const std::vector<uint8_t> gray(32 * 32 * 4, 200);
    writeImage(root / Roots::Folder::assets / "icon.png", 32, 32, 4, gray);
    const std::vector<uint8_t> large(300 * 300 * 4, 200);
    writeImage(root / Roots::Folder::assets / "large.png", 300, 300, 4, large);
    writeImage(root / Roots::Folder::assets / "photo.jpg", 32, 32, 3, std::vector<uint8_t>(32 * 32 * 3, 200));

    const DecodedImage engines = windowIcon(Project{});
    REQUIRE(engines.isValid());

    Project game;
    game.icon = "assets/icon.png";
    const DecodedImage own = windowIcon(game);
    CHECK(own.width == 32);
    CHECK(own.pixels == decodeImageRGBA((root / Roots::Folder::assets / "icon.png").string()).pixels);

    for (const char* refused : {"assets/large.png", "assets/photo.jpg", "assets/gone.png"}) {
        game.icon = refused;
        CHECK(windowIcon(game).pixels == engines.pixels);
    }
}
