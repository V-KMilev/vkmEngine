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
