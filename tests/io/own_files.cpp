// A game's own files, such as a player's settings or a save, and the JSON files they are written as.

#include <algorithm>
#include <chrono>
#include <cstdio>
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
    // A game that writes nothing leaves no folder.
    CHECK(readOwnFile(file).empty());
    CHECK(!std::filesystem::exists(file.parent_path()));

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

TEST("an own file is written whole or not at all") {
    const fs::path folder = scratch() / "saves";
    const fs::path file   = folder / "slot1.json";
    REQUIRE(writeOwnFile(file, {{"level", 3}}));
    REQUIRE(writeOwnFile(file, {{"level", 4}}));
    CHECK(parseJson(readText(file))["level"] == 4);
    const std::string before = readText(file);

    // A folder in its place, so the file cannot be replaced.
    const fs::path blocked = folder / "slot2.json";
    fs::create_directories(blocked);
    CHECK(!writeOwnFile(blocked, {{"level", 6}}));
    CHECK(countInLog("cannot publish") == 1);
    CHECK(fs::is_directory(blocked));

    // A folder that takes no new file, which some systems and some users do not know.
    const fs::path probe = folder / "probe";
    fs::permissions(folder, fs::perms::owner_read | fs::perms::owner_exec);
    const bool takesFiles = std::ofstream(probe).is_open();
    const bool wrote      = !takesFiles && writeOwnFile(file, {{"level", 5}});
    fs::permissions(folder, fs::perms::owner_all);
    if (takesFiles) std::printf("  this user makes files in a read-only folder\n");
    fs::remove(probe);
    CHECK(!wrote);
    CHECK(readText(file) == before);

    std::vector<std::string> entries;
    for (const auto& entry : fs::directory_iterator(folder)) entries.push_back(entry.path().filename().string());
    std::sort(entries.begin(), entries.end());
    CHECK(entries == std::vector<std::string>{"slot1.json", "slot2.json"});

#if defined(_WIN32)
    // Open in another program, a save and a damaged one that is to be kept are tried again for a while.
    using Clock = std::chrono::steady_clock;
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
#endif
}

TEST("a copy takes the place of the file there as a whole, and one that fails leaves it, with nothing beside it") {
    const fs::path source = scratch() / "download" / "crate.bin";
    const fs::path folder = scratch() / "assets" / "models";
    const fs::path file   = folder / "crate.bin";
    writeText(source, "the new crate");
    CHECK(!WholeFileWrite::copy(source, file));
    CHECK(readText(file) == "the new crate");

    // Another name of the file there shows whether the copy wrote into it.
    writeText(file, "the old crate");
    const fs::path old = scratch() / "old";
    fs::create_hard_link(file, old);
    CHECK(!WholeFileWrite::copy(source, file));
    CHECK(readText(file) == "the new crate");
    CHECK(readText(old) == "the old crate");

    CHECK(WholeFileWrite::copy(scratch() / "none.bin", file));
    CHECK(readText(file) == "the new crate");
    const fs::path blocked = folder / "blocked";
    fs::create_directories(blocked / "inside");
    CHECK(WholeFileWrite::copy(source, blocked));
    CHECK(fs::is_directory(blocked / "inside"));
    int entries = 0;
    for (const auto& entry : fs::directory_iterator(folder)) entries += entry.path() != file && entry.path() != blocked;
    CHECK(entries == 0);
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
    // The editor's saves go the same way. What a tool can make again does not wait for the disk.
    json scene = {{"entities", json::array()}};
    REQUIRE(writeJsonFile(scratch() / "level.json", scene, "Test file"));
    CHECK(Vkm::Platform::runQueued());
    REQUIRE(writeJsonFileIfChanged(scratch() / "table.json", scene, "Test file"));
    CHECK(!Vkm::Platform::runQueued());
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
