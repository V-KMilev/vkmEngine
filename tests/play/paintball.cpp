// Paintball, played in whole rounds by players who hunt each other.

#include <cstddef>
#include <vector>

#include "ecs/scene.h"

#include "harness/check.h"
#include "harness/example.h"

#include "play/marksman.h"
#include "play/paintball_types.h"
#include "play/referee.h"
#include "play/yard.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using Paintball::Ammo;
using Paintball::PaintColor;
using Paintball::Phase;
using Vkm::Platform::Key;

namespace {

std::vector<Marksman> marksmenOf(Yard& yard) {
    std::vector<Marksman> marksmen;
    for (size_t i = 0; i < yard.players(); ++i) marksmen.emplace_back(yard, i);
    return marksmen;
}

bool playing(Yard& yard) { return yard.round() && yard.round()->phase == Phase::Play; }

// Everyone joins and hunts the others, until @p rounds rounds are over, somebody won one, and the next is in play.
void playRounds(Yard& yard, int rounds, float most) {
    Referee referee(yard);
    std::vector<Marksman> marksmen = marksmenOf(yard);
    for (size_t i = 0; i < yard.players(); ++i) yard.join(i);
    yard.play(most, {[&] { return referee.rounds() >= rounds && referee.wins() > 0 && playing(yard); }}, [&] {
        referee.watch();
        for (Marksman& marksman : marksmen) marksman.play();
    });
    failOnLog();
}

} // namespace

TEST("two players of Paintball play three short rounds by its rules, and each round begins with an empty board") {
    Example paintball("paintball");
    Yard yard(paintball, 2);
    yard.shorten = [](Paintball::Match& match) {
        match.hitsToOut   = 3;
        match.roundLength = 25.0f;
        match.wonPause    = 3.0f;
    };
    playRounds(yard, 3, 300.0f);
}

TEST("a player of Paintball holds the board up in play, and wears the paint they choose unless another has it, in the next round too") {
    Example paintball("paintball");
    Yard yard(paintball, 4);
    yard.shorten = [](Paintball::Match& match) {
        match.hitsToOut   = 3;
        match.roundLength = 20.0f;
        match.wonPause    = 2.0f;
    };
    Referee referee(yard);
    std::vector<Marksman> marksmen = marksmenOf(yard);
    Seat& seat = yard.player(0);
    int waited = 0;
    bool busy = false;
    // Half a second, in which what was pressed is there and back.
    const auto settled = [&] { return ++waited % 15 == 0; };
    const auto choose = [&](Key key) {
        return [&, key] {
            seat.hold(key);
            return true;
        };
    };
    for (size_t i = 0; i < 3; ++i) yard.join(i);
    yard.play(90.0f, {
        [&] { return playing(yard) && referee.outs() >= 2; },
        [&] {
            busy = true;
            marksmen[0].rest();
            CHECK(!seat.shows("Scores"));
            seat.hold(Key::Tab);
            return true;
        },
        settled,
        [&] {
            CHECK(!seat.shows("Game"));
            referee.checkBoard(0);
            seat.hold(Key::Tab, false);
            return true;
        },
        // Blue is the second player's, and nobody has yellow.
        choose(Key::Digit2),
        settled,
        [&] {
            CHECK(seat.shows("Game"));
            CHECK(!seat.shows("Scores"));
            CHECK(yard.standing(0).paint == PaintColor::Red);
            CHECK(yard.standing(1).paint == PaintColor::Blue);
            return true;
        },
        choose(Key::Digit4),
        settled,
        [&] {
            CHECK(yard.standing(0).paint == PaintColor::Yellow);
            busy = false;
            return true;
        },
        [&] { return referee.rounds() == 1 && playing(yard) && yard.seated(0); },
        [&] {
            CHECK(yard.standing(0).paint == PaintColor::Yellow);
            yard.join(3);
            return true;
        },
        [&] { return static_cast<bool>(yard.seated(3)); },
        [&] {
            CHECK(yard.standing(3).paint == PaintColor::Red);
            return true;
        },
    }, [&] {
        referee.watch();
        for (size_t i = busy ? 1 : 0; i < marksmen.size(); ++i) marksmen[i].play();
    });
    failOnLog();
}

TEST("the marker of a player of Paintball reloads by itself until no paint is left, and the pod box fills it and is empty for a while") {
    Example paintball("paintball");
    Yard yard(paintball, 2);
    Marksman runner(yard, 0);
    Seat& seat   = yard.player(0);
    Seat& other  = yard.player(1);
    int frame    = 0;
    double taken = 0.0;
    const auto ammo = [&]() -> Ammo& { return yard.scene().get<Ammo>(yard.seated(0)); };
    const auto pods = [&](Seat& at) { return at.shows("Pod Box/Pods"); };
    // One ball a press.
    const auto fires = [&] { seat.hold(Vkm::Platform::MouseButton::Left, ++frame % 6 < 3); };
    yard.join(0);
    yard.join(1);
    yard.play(90.0f, {
        [&] { return playing(yard) && yard.seated(0) && yard.seated(1); },
        [&] {
            // Up, where nobody is.
            seat.look({0.0f, 1.0f, 0.3f});
            ammo().hopper = 6;
            ammo().pods   = 8;
            return true;
        },
        [&] {
            fires();
            return ammo().pods == 0;
        },
        [&] {
            CHECK(ammo().hopper == 8);
            return true;
        },
        [&] {
            fires();
            return ammo().hopper == 0;
        },
        [&] {
            CHECK(seat.words("Prompt") == "OUT OF PAINT");
            CHECK(pods(seat));
            seat.hold(Vkm::Platform::MouseButton::Left, false);
            return true;
        },
        [&] {
            runner.runTo({0.0f, 0.0f, 0.0f});
            taken = yard.now();
            return ammo().pods > 0;
        },
        [&] {
            runner.rest();
            CHECK(ammo().pods == 300);
            return !pods(seat) && !pods(other);
        },
        [&] {
            CHECK(pods(seat) == pods(other));
            return pods(seat) && pods(other);
        },
        [&] {
            CHECK_NEAR(yard.now() - taken, 20.0, 0.5);
            return true;
        },
    }, [] {});
    failOnLog();
}
