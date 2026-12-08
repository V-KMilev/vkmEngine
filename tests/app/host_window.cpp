// The icon of a game's window.

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "host_window.h"
#include "io/project/project.h"
#include "io/project/roots.h"

#include "harness/art.h"
#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using Vkm::App::windowIcon;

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

TEST("an icon past the side is refused by its header, before any of it is decoded") {
    const std::filesystem::path root = openProject();
    // A 32 by 32 PNG whose header says 8192 by 8192.
    std::string png = pngBytes(32, 32, 4, std::vector<uint8_t>(32 * 32 * 4, 200));
    // The width and the height in the IHDR chunk, big-endian.
    for (const size_t at : {size_t{16}, size_t{20}}) png.replace(at, 4, std::string("\x00\x00\x20\x00", 4));
    std::filesystem::create_directories(root / Roots::Folder::assets);
    writeText(root / Roots::Folder::assets / "vast.png", png);

    Project game;
    game.icon = "assets/vast.png";
    CHECK(windowIcon(game).pixels == windowIcon(Project{}).pixels);
    CHECK(countInLog("past " + std::to_string(Project::MAX_ICON_SIDE) + " a side") == 1);
}
