// A game's own files, such as a player's settings or a save, and the JSON files they are written as.

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "vkm_platform/threading/thread_pool.h"

#include "base/reflect/enum_names.h"
#include "base/reflect/reflect.h"
#include "io/json/json_file.h"
#include "io/json/own_file.h"
#include "io/project/roots.h"
#include "io/whole_file_write.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "harness/workers.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace fs = std::filesystem;
using nlohmann::json;

namespace SaveProbe {

enum class Difficulty { Easy, Hard, Count };

struct Options {
    bool  subtitles = false;
    float volume    = 1.0f;
};

struct Progress {
    int                      level = 1;
    std::string              hero  = "nobody";
    glm::vec3                spawn = {0.0f, 0.0f, 0.0f};
    Difficulty               mode  = Difficulty::Easy;
    std::vector<std::string> keys;
    Options                  options;
    std::vector<Options>     earlier;

    std::map<std::string, Options> heroes;
};

} // namespace SaveProbe

VKM_ENUM_NAMES(::SaveProbe::Difficulty, "Easy", "Hard")

VKM_REFLECT_BEGIN(::SaveProbe::Options)
    VKM_F(subtitles)
    VKM_F(volume)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::SaveProbe::Progress)
    VKM_F(level)
    VKM_F(hero)
    VKM_F(spawn)
    VKM_F(mode)
    VKM_F(keys)
    VKM_F(options)
    VKM_F(earlier)
    VKM_F(heroes)
VKM_REFLECT_END()

using SaveProbe::Progress;

TEST("a game's own file is kept by its field names in the player's folder and read back the same") {
    const std::filesystem::path root = openProject();

    // Under the user's settings, not in the project's or the engine's folder.
    const std::filesystem::path file = Roots::playerFile("Tower Climb", "progress.json");
    CHECK(file.parent_path() == Roots::playerRoot("Tower Climb"));
    CHECK(file.parent_path().filename() == "Tower Climb");
    CHECK(file.string().rfind((scratch() / "home").string(), 0) == 0);
    CHECK(Roots::playerRoot("../../Tower Climb/") == Roots::playerRoot("Tower Climb"));
    CHECK(Roots::playerRoot("").empty());
    CHECK(Roots::playerFile("", "progress.json").empty());
    CHECK(file.string().rfind(root.string(), 0) != 0);

    Progress saved;
    saved.level   = 7;
    saved.hero    = "Ada";
    saved.spawn   = {1.5f, 0.0f, -2.0f};
    saved.mode    = SaveProbe::Difficulty::Hard;
    saved.keys    = {"red", "blue"};
    saved.options = {true, 0.25f};
    saved.earlier = {{false, 0.5f}, {true, 0.75f}};
    saved.heroes  = {{"Ada", {true, 0.5f}}, {"Bo", {}}};
    REQUIRE(writeOwnFile(file, saved));

    const Progress read = readOwnFile<Progress>(file);
    CHECK(read.level == 7);
    CHECK(read.hero == "Ada");
    CHECK(read.spawn == saved.spawn);
    CHECK(read.mode == SaveProbe::Difficulty::Hard);
    CHECK(read.keys == saved.keys);
    CHECK(read.options.subtitles);
    CHECK(read.options.volume == 0.25f);
    REQUIRE(read.earlier.size() == 2u);
    CHECK(read.earlier[1].volume == 0.75f);
    REQUIRE(read.heroes.size() == 2u);
    CHECK(read.heroes.at("Ada").subtitles);
    CHECK(parseJson(readText(file))["mode"] == "Hard");
}

TEST("a title names a file or a folder by what both Windows and Linux allow in one") {
    openProject();

    CHECK(Roots::fileNameOf("Tower Climb 2.5") == "Tower Climb 2.5");
    CHECK(Roots::fileNameOf("Harbor: The \"Last\" Game?") == "Harbor The Last Game");
    CHECK(Roots::fileNameOf(" .<Day|Night/Dusk\\Dawn*>\n\x7f. ") == "DayNightDuskDawn");
    CHECK(Roots::fileNameOf("\xd0\x9a\xd1\x83\xd1\x82\xd0\xb8\xd1\x8f") == "\xd0\x9a\xd1\x83\xd1\x82\xd0\xb8\xd1\x8f");
    CHECK(Roots::fileNameOf("???").empty());
    CHECK(Roots::fileNameOf("Con") == "_Con");
    CHECK(Roots::fileNameOf("aux.the game") == "_aux.the game");
    CHECK(Roots::fileNameOf("LPT1") == "_LPT1");
    CHECK(Roots::fileNameOf("Contact 1") == "Contact 1");
    CHECK(Roots::fileNameOf("Come") == "Come");
    CHECK(Roots::pathOf("levels/Level 1: The Yard") == std::filesystem::path("levels") / "Level 1 The Yard");
    CHECK(Roots::pathOf("/../nul/x") == std::filesystem::path("_nul") / "x");
    CHECK(Roots::playerRoot("Harbor: The Game") == Roots::playerRoot("Harbor The Game"));
    CHECK(Roots::playerRoot("..").empty());
}

TEST("a game that writes nothing leaves no player folder, and its first file written makes one") {
    openProject();

    const std::filesystem::path folder = Roots::playerRoot("Tower Climb");
    CHECK(!std::filesystem::exists(folder));
    const std::filesystem::path file = Roots::playerFile("Tower Climb", "progress.json");
    CHECK(readOwnFile(file).empty());
    CHECK(!std::filesystem::exists(folder));

    REQUIRE(writeOwnFile(file, json{{"level", 2}}));
    CHECK(std::filesystem::is_directory(folder));
    CHECK(readOwnFile(file)["level"] == 2);
}

TEST("an own file from an older build, or with a field gone wrong, gives the defaults for what it cannot read") {
    const std::filesystem::path file = scratch() / "save.json";
    // Written before `keys` and `options` existed, with a field of the wrong type and an unknown enum value.
    writeText(file, R"({"level": "seven", "hero": "Ada", "mode": "Nightmare", "earlier": [{"volume": "loud"}, {"volume": 0.5}],
        "heroes": {"Ada": {"volume": 0.25}, "Bo": 3}})");
    const Progress read = readOwnFile<Progress>(file);
    CHECK(read.level == 1);
    CHECK(read.hero == "Ada");
    CHECK(read.mode == SaveProbe::Difficulty::Easy);
    CHECK(read.options.volume == 1.0f);
    REQUIRE(read.earlier.size() == 1u);
    CHECK(read.earlier[0].volume == 0.5f);
    CHECK(countInLog(file.string() + ": 'level' holds a value of the wrong type") == 1);
    CHECK(countInLog(file.string() + ": 'earlier.0' holds a value of the wrong type") == 1);
    REQUIRE(read.heroes.size() == 1u);
    CHECK(read.heroes.at("Ada").volume == 0.25f);
    CHECK(countInLog(file.string() + ": 'heroes.Bo' holds a value of the wrong type") == 1);
    CHECK(countInLog("Nightmare") == 1);

    // A missing file means a first run, and only what stands there and does not parse is reported.
    CHECK(readOwnFile(scratch() / "none.json") == json::object());
    CHECK(readOwnFile<Progress>(scratch() / "none.json").hero == "nobody");
    std::filesystem::create_directories(scratch() / "folder.json");
    CHECK(readOwnFile(scratch() / "folder.json") == json::object());
    CHECK(std::filesystem::is_directory(scratch() / "folder.json"));
    writeText(file, "[1, 2");
    CHECK(readOwnFile<Progress>(file).level == 1);
    writeText(file, "[1, 2]");
    CHECK(readOwnFile(file) == json::object());
    CHECK(countInLog("starting afresh") == 3);
}

TEST("a damaged own file is kept beside the one that the next write makes, and a file that is missing or that reads leaves nothing") {
    const fs::path file    = scratch() / "save.json";
    const fs::path damaged = scratch() / "save.json.damaged";
    CHECK(readOwnFile(file) == json::object());
    writeText(file, R"({"level": 7})");
    CHECK(readOwnFile(file)["level"] == 7);
    CHECK(!fs::exists(damaged));

    // A save with its last brace gone, and then one that holds no object. The later one is kept.
    for (const std::string text : {R"({"level": 7)", "[7]"}) {
        writeText(file, text);
        CHECK(readOwnFile<Progress>(file).level == 1);
        CHECK(!fs::exists(file));
        REQUIRE(writeOwnFile(file, Progress{}));
        CHECK(readText(damaged) == text);
        CHECK(readOwnFile<Progress>(file).level == 1);
        CHECK(readText(damaged) == text);
    }
    CHECK(countInLog("and what it held is in '" + damaged.string() + "'") == 2);
}

TEST("an own file in a folder that takes no new file is left as it was, with nothing beside it") {
    const std::filesystem::path folder = scratch() / "saves";
    const std::filesystem::path file   = folder / "slot1.json";
    REQUIRE(writeOwnFile(file, {{"level", 3}}));
    const std::string before = readText(file);

    std::filesystem::permissions(
        folder,
        std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec
    );
    const bool takesFiles = std::ofstream(folder / "probe").is_open();
    const bool wrote      = !takesFiles && writeOwnFile(file, {{"level", 5}});
    std::filesystem::permissions(folder, std::filesystem::perms::owner_all);
    if (takesFiles) skip("this user makes files in a read-only folder");

    CHECK(!wrote);
    CHECK(readText(file) == before);
    int entries = 0;
    for (const auto& entry : std::filesystem::directory_iterator(folder)) entries += entry.path() != file;
    CHECK(entries == 0);
}

TEST("an own file is written whole or not at all") {
    const std::filesystem::path folder = scratch() / "saves";
    const std::filesystem::path file   = folder / "slot1.json";
    REQUIRE(writeOwnFile(file, {{"level", 3}}));
    REQUIRE(writeOwnFile(file, {{"level", 4}}));
    CHECK(parseJson(readText(file))["level"] == 4);

    // A folder in its place, so the file cannot be replaced.
    const std::filesystem::path blocked = folder / "slot2.json";
    std::filesystem::create_directories(blocked);
    CHECK(!writeOwnFile(blocked, {{"level", 6}}));
    CHECK(countInLog("cannot publish") == 1);
    CHECK(std::filesystem::is_directory(blocked));
    int entries = 0;
    for (const auto& entry : std::filesystem::directory_iterator(folder)) entries += entry.path() != blocked;
    CHECK(entries == 1);
}

TEST("a save is there when the call returns, and a worker flushes it afterwards, saying nothing about one that is deleted by then") {
    const fs::path file = scratch() / "save.json";
    HeldWorkers held;
    REQUIRE(writeOwnFile(file, {{"level", 3}}));
    CHECK(readOwnFile(file)["level"] == 3);
    CHECK(Vkm::Platform::runQueued());
    CHECK(!Vkm::Platform::runQueued());

    REQUIRE(writeOwnFile(file, {{"level", 4}}));
    fs::remove(file);
    CHECK(Vkm::Platform::runQueued());
    CHECK(!fs::exists(file));
    CHECK(countInLog("flush") == 0);
}

TEST("the worker flushes the very file that was saved") {
    const fs::path file = scratch() / "save.json";
    HeldWorkers held;
    REQUIRE(writeOwnFile(file, {{"level", 3}}));
    // One that cannot be opened is named in the log.
    fs::permissions(file, fs::perms::none, fs::perm_options::replace);
    const bool opens = std::ofstream(file, std::ios::app).is_open();
    CHECK(Vkm::Platform::runQueued());
    fs::permissions(file, fs::perms::owner_all, fs::perm_options::replace);
    if (opens) skip("this user opens every file");
    CHECK(countInLog("Cannot open '" + file.string() + "' to flush it") == 1);
}

TEST("a save, and a damaged one that is kept, are tried again on Windows for as long as the file stays open in another program") {
#if defined(_WIN32)
    using Clock = std::chrono::steady_clock;
    const fs::path file = scratch() / "save.json";
    writeText(file, "{ half");
    const std::ifstream reading(file);
    REQUIRE(reading.is_open());

    Clock::time_point began = Clock::now();
    CHECK(readOwnFile(file).empty());
    CHECK(Clock::now() - began >= WholeFileWrite::PATIENCE);

    began = Clock::now();
    CHECK(!writeOwnFile(file, {{"level", 4}}));
    CHECK(Clock::now() - began >= WholeFileWrite::PATIENCE);
    CHECK(readText(file) == "{ half");
#else
    skip("only Windows keeps an open file from being replaced");
#endif
}

TEST("a JSON file that would hold text that is not UTF-8 is not written, said, and the one there is left") {
    const fs::path file = scratch() / "kept.json";
    json kept = {{"name", "quay"}};
    REQUIRE(writeJsonFile(file, kept, "Test file"));
    const std::string before = readText(file);
    json unheld = {{"name", "caf\xe9"}};
    CHECK(!writeJsonFile(file, unheld, "Test file"));
    CHECK(!writeJsonFileIfChanged(file, unheld, "Test file"));
    CHECK(countInLog("Test file: cannot write") == 2);
    CHECK(readText(file) == before);
}
