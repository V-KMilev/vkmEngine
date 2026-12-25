// Light the Town, played by its keys and its menus.

#include <string>
#include <string_view>

#include "harness/check.h"
#include "harness/example.h"

#include "play/lamplighter.h"

using namespace Vkm::Test;
using Vkm::Platform::Key;

namespace {

void open(Lamplighter& player, std::string_view menu) {
    player.tap(Key::Escape);
    REQUIRE(player.until(1.0f, [&] { return player.menu() == menu; }));
}

} // namespace

