// The player's volume: what an options menu sets, and what the player's file keeps of it.

#include <cmath>
#include <filesystem>

#include "core/sound.h"

#include "harness/check.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

TEST("a player's volume is held to silent .. full, kept in their file and played at from the next start") {
    const std::filesystem::path file = scratch() / "player" / "sound.json";
    {
        Sound sound;
        sound.persistChoicesIn(file);
        CHECK(sound.volume() == 1.0f);
        sound.setVolume(2.0f);
        CHECK(sound.volume() == 1.0f);
        sound.setVolume(NAN);
        CHECK(sound.volume() == 1.0f);
        sound.setVolume(0.5f);
        CHECK(sound.gain() == 0.25f);
    }

    Sound next;
    next.persistChoicesIn(file);
    CHECK(next.volume() == 0.5f);
    // What the editor's Stop drops is the game's change, never the player's file.
    next.reset();
    CHECK(next.volume() == 1.0f);
    Sound after;
    after.persistChoicesIn(file);
    CHECK(after.volume() == 0.5f);
}

TEST("a damaged sound file plays at full, and says so") {
    const std::filesystem::path file = scratch() / "sound.json";
    writeText(file, R"({"volume": "quiet"})");
    Sound sound;
    sound.persistChoicesIn(file);
    CHECK(sound.volume() == 1.0f);
    CHECK(countInLog("holds volume as") == 1);
}
