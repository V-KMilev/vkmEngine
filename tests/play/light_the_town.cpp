// Light the Town, played by its keys and its menus.

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>

#include <glm/glm.hpp>

#include "core/clock.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/component/ui/ui_text.h"
#include "ecs/scene.h"
#include "ecs/settings/environment.h"
#include "io/project/roots.h"

#include "harness/check.h"
#include "harness/example.h"

#include "play/lamplighter.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using Vkm::Platform::Key;

namespace {

constexpr const char* UNSET = "\u2013";  ///< How the menus say that a best is not set.

const Leg LANTERN = {Leg::Does::Lantern, {-11.77f, 6.66f}, POLE};  ///< On a table of the square.

void open(Lamplighter& player, std::string_view menu) {
    player.tap(Key::Escape);
    REQUIRE(player.until(1.0f, [&] { return player.menu() == menu; }));
}

void untilLit(Lamplighter& player) {
    REQUIRE(player.until(5.0f, [&] { return player.menu() == "End Screen"; }));
    player.frame();
}

int flameOf(Lamplighter& player) { return std::atoi(player.words("HUD/Flame Left").c_str()); }

void checkStartOf(Lamplighter& player, const std::string& clock, const std::string& lamps) {
    CHECK(player.menu() == "");
    CHECK(player.words("HUD/Clock") == clock);
    CHECK(player.words("HUD/Lamps") == "LAMPS 0 / " + lamps);
}

} // namespace

TEST("a run through Light the Town is held against the best one, and a restart gives its level back as it was entered") {
    Example town("light_the_town");
    Lamplighter player(town.project);
    for (const char* row : {"Level 1", "Level 2", "Town"}) {
        CHECK(player.words("Main Menu/Bests/" + std::string(row) + "/Time") == UNSET);
    }
    player.go("Main Menu/Play", "");
    const glm::vec3 feet = player.feet();
    const glm::vec3 eye  = player.eye();
    checkStartOf(player, "0:00", "6");
    CHECK(player.words("HUD/Lanterns") == "LANTERNS 0 / 5");
    CHECK(player.words("HUD/Best") == "");

    player.walk({LANTERN});
    player.walk(SQUARE);
    CHECK(player.words("HUD/Banner") == "THE SQUARE IS LIT");
    const std::string square = player.words("HUD/Clock");
    player.throughTheGate();
    checkStartOf(player, square, "4");
    player.walk(HARBOR, true);
    CHECK(player.words("HUD/Banner") == "THE HARBOR IS LIT");
    untilLit(player);
    const std::string& folder = town.project.playerFolderOrName();
    for (const char* level : {"THE SQUARE", "THE HARBOR"}) {
        CHECK(std::filesystem::exists(Roots::playerFile(folder, "ghosts/" + std::string(level) + ".json")));
    }
    CHECK(player.words("End Screen/Title") == "THE TOWN IS LIT");
    CHECK(player.words("End Screen/New Best") == "NEW BEST");
    const std::string first = player.words("End Screen/Time");

    player.go("End Screen/Play Again", "");
    checkStartOf(player, "0:00", "6");
    CHECK(player.words("HUD/Lanterns") == "LANTERNS 0 / 5");
    CHECK(player.words("HUD/Best") == "BEST " + first);
    CHECK_NEAR(player.feet(), feet, 0.02f);
    CHECK_NEAR(player.eye(), eye, 0.02f);

    // The best's ghost is slower than the player, so it runs behind them, where the camera is. The camera turns after the ghost hid, so a turn may show it for one frame.
    const EntityId ghost = player.find("Ghost");
    REQUIRE(ghost);
    int shown   = 0;
    int inFront = 0;
    int longest = 0;
    player.seen = [&] {
        const bool shows   = !isHidden(player.scene(), ghost);
        const glm::vec3 at = player.scene().get<Transform>(ghost).position;
        const bool between = shows && glm::distance(player.eye(), at) < glm::distance(player.eye(), player.feet());
        shown  += shows;
        inFront = between ? inFront + 1 : 0;
        longest = std::max(longest, inFront);
    };
    player.walk(SQUARE, true);
    player.seen = {};
    CHECK(shown > 0);
    CHECK(longest <= 1);
    CHECK(player.words("HUD/Split").substr(0, 1) == "-");

    // A square that is lit again counts the second time alone.
    const auto restart = [&] {
        open(player, "Pause Menu");
        player.go("Pause Menu/Restart Level", "");
    };
    restart();
    checkStartOf(player, "0:00", "6");
    CHECK_NEAR(player.feet(), feet, 0.02f);
    player.walk({SQUARE.front()});
    restart();
    checkStartOf(player, "0:00", "6");
    player.walk(SQUARE, true);
    const std::string again = player.words("HUD/Clock");
    player.throughTheGate();
    player.wait(2.0f);
    restart();
    checkStartOf(player, again, "4");
    player.walk(HARBOR, true);
    untilLit(player);
    CHECK(player.words("End Screen/New Best").substr(0, 11) == "NEW BEST  -");
    const std::string second = player.words("End Screen/Time");
    CHECK(player.words("End Screen/Level 1/Name") == "THE SQUARE");
    CHECK(player.words("End Screen/Level 1/Lanterns") == "0 / 5");
    CHECK(player.words("End Screen/Level 2/Name") == "THE HARBOR");

    // The record takes the sooner time, and the most lanterns of any run.
    player.go("End Screen/Main Menu", "Main Menu");
    CHECK(player.words("Main Menu/Bests/Town/Time") == second);
    CHECK(player.words("Main Menu/Bests/Level 1/Lanterns") == "1 / 5");
    failOnLog();
}

TEST("the flame of Light the Town burns twice as fast at a sprint, warns in its last seconds, lights no lamp once out, and catches again at a brazier") {
    Example town("light_the_town");
    Lamplighter player(town.project);
    player.go("Main Menu/Play", "");
    const int full = flameOf(player);
    player.walkTo({4.5f, 1.0f});  // Out of the brazier's reach.

    const EntityId label = player.find("HUD/Flame Left");
    const EntityId meter = player.find("HUD/Flame");
    REQUIRE((label && meter));
    constexpr int LOW = 5;
    const glm::vec4 color = player.scene().get<UIText>(label).color;
    int early = 0;
    int red   = 0;
    float dimmest   = 1.0f;
    float brightest = 0.0f;
    player.seen = [&] {
        const int left = flameOf(player);
        const bool warns = player.scene().get<UIText>(label).color != color;
        const float opacity = player.scene().get<UIElement>(meter).opacity;
        if (left > LOW) early += warns || opacity < 1.0f;
        if (left == 0 || left >= LOW) return;
        red      += warns;
        dimmest   = std::min(dimmest, opacity);
        brightest = std::max(brightest, opacity);
    };
    const int before = flameOf(player);
    player.wait(4.0f);
    const int stood = flameOf(player);
    CHECK_NEAR(before - stood, 4, 1);
    player.look({-1.0f, 0.0f, 0.0f});
    player.hold(Key::W);
    player.hold(Key::LeftShift);
    player.wait(2.0f);
    player.look({1.0f, 0.0f, 0.0f});
    player.wait(2.0f);
    player.hold(Key::W, false);
    player.hold(Key::LeftShift, false);
    CHECK_NEAR(stood - flameOf(player), 8, 1);
    REQUIRE(player.until(static_cast<float>(full), [&] { return flameOf(player) == 0; }));
    player.seen = {};
    CHECK(early == 0);
    CHECK(red > 0);
    CHECK(brightest - dimmest > 0.3f);

    REQUIRE(player.reach(SQUARE.front()));
    CHECK(player.words("HUD/Prompt") == "NO FLAME");
    player.tap(Key::E);
    player.wait(1.0f);
    CHECK(player.words("HUD/Lamps") == "LAMPS 0 / 6");
    player.walkTo({-3.4f, 4.2f});
    player.wait(0.2f);
    CHECK(flameOf(player) == full);
    failOnLog();
}

TEST("in the harbor of Light the Town a gust eats the flame of a player in the open and leaves a harder weather as it is, and the deep sea puts them back") {
    Example town("light_the_town");
    Lamplighter player(town.project);
    player.playAlone("Level 2");
    const glm::vec3 start = player.feet();
    // The flame that a gust takes where the player stands, besides what burns meanwhile.
    const auto gustTakes = [&] {
        REQUIRE(player.until(20.0f, [&] { return !player.shows("HUD/Wind"); }));
        REQUIRE(player.until(20.0f, [&] { return player.shows("HUD/Wind"); }));
        const int held = flameOf(player);
        int frames     = 0;
        REQUIRE(player.until(20.0f, [&] {
            ++frames;
            return !player.shows("HUD/Wind");
        }));
        REQUIRE(flameOf(player) > 0);
        return static_cast<float>(held - flameOf(player)) - static_cast<float>(frames) * player.game().clock().fixedStep();
    };
    player.walkTo({0.0f, 52.6f});
    player.walkTo({-0.75f, 60.0f});
    CHECK_NEAR(gustTakes(), 4.0f, 1.0f);

    // Full again at the brazier, then behind the pier's first crates.
    const auto intoTheLee = [&] {
        player.walkTo({0.0f, 51.5f});
        player.walkTo({-1.6f, 50.2f});
        player.walkTo({0.0f, 51.5f});
        player.walkTo({0.6f, 55.2f});
    };
    player.walkTo({-0.75f, 55.6f});
    intoTheLee();
    CHECK_NEAR(gustTakes(), 0.0f, 1.0f);

    // What somebody sets while it is played stays, and the wind of the gust that blows meanwhile is not theirs.
    WeatherSettings& weather = player.scene().environment().weather;
    const auto untilGust = [&](bool gust) {
        REQUIRE(player.until(20.0f, [&] { return player.shows("HUD/Wind") == gust; }));
        player.frame();
    };
    const float calm = weather.windSpeed;
    untilGust(true);
    weather.fog = 0.6f;
    untilGust(false);
    CHECK(weather.windSpeed == calm);
    CHECK(weather.fog == 0.6f);
    // The crates give the lee in a weather that has no wind of its own too.
    weather.set(WeatherPreset::Clear);
    intoTheLee();
    CHECK_NEAR(gustTakes(), 0.0f, 1.0f);
    // A harder one blows through the next gust as hard as before.
    weather.set(WeatherPreset::Hurricane);
    const float hurricane = weather.windSpeed;
    for (const bool gust : {true, false}) {
        untilGust(gust);
        CHECK(weather.windSpeed == hurricane);
    }
    CHECK(weather.rain == 1.0f);

    player.walkTo({0.0f, 51.5f});
    player.walkTo({start.x, start.z});
    player.walkTo({5.0f, 51.6f});
    player.look({0.0f, 0.0f, 1.0f});
    player.hold(Key::W);
    CHECK(player.until(30.0f, [&] { return glm::distance(player.feet(), start) < 0.3f; }));
    player.hold(Key::W, false);
    failOnLog();
}

TEST("what a player of Light the Town won and chose is there at the next start") {
    Example town("light_the_town");
    std::string won;
    {
        Lamplighter player(town.project);
        player.playAlone("Level 1");
        player.walk(SQUARE, true);
        untilLit(player);
        won = player.words("End Screen/Time");
        CHECK(player.words("End Screen/Title") == "THE SQUARE IS LIT");
        player.go("End Screen/Main Menu", "Main Menu");
        player.go("Main Menu/Settings", "Settings");
        player.click("Settings/Game Page/Ghost/Back");
        CHECK(player.words("Settings/Game Page/Ghost") == "OFF");
        player.click("Settings/Controls Tab");
        player.click("Settings/Controls Page/Light Key");
        player.tap(Key::K);
    }
    Lamplighter player(town.project);
    CHECK(player.words("Main Menu/Bests/Level 1/Time") == won);
    CHECK(player.words("Main Menu/Bests/Level 1/Medal") == "Gold");
    CHECK(player.words("Main Menu/Bests/Town/Time") == UNSET);

    player.playAlone("Level 1");
    const EntityId ghost = player.find("Ghost");
    int shown = 0;
    player.seen = [&] { shown += !isHidden(player.scene(), ghost); };
    REQUIRE(player.reach(SQUARE.front()));
    player.wait(1.0f);
    CHECK(shown == 0);
    CHECK(player.words("HUD/Prompt") == "K  LIGHT");
    player.tap(Key::E);
    player.wait(1.0f);
    CHECK(player.words("HUD/Lamps") == "LAMPS 0 / 6");
    player.tap(Key::K);
    player.wait(1.0f);
    CHECK(player.words("HUD/Lamps") == "LAMPS 1 / 6");

    open(player, "Pause Menu");
    player.go("Pause Menu/Settings", "Settings");
    player.click("Settings/Game Page/Ghost/Next");
    player.go("Settings/Back", "Pause Menu");
    player.go("Pause Menu/Resume", "");
    player.wait(1.0f);
    CHECK(shown > 0);
    failOnLog();
}
