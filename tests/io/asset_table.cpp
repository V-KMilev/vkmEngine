// A folder's table: a row for each name, with the cooked file and the stamps of its source files.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "vkm_platform/process/file_lock.h"

#include "debug/error/engine_error_log.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/cooked/asset_cook.h"
#include "io/json/json_file.h"
#include "io/project/roots.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "system/async_loader/async_loader_system.h"

#include "harness/art.h"
#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using nlohmann::json;
namespace fs = std::filesystem;

namespace {

std::vector<uint8_t> shaded(uint8_t shade) {
    return {shade, 10, 20, 255, 30, shade, 40, 255, 50, 60, shade, 255, shade, shade, 0, 255};
}

void loadAgain(const std::string& name) {
    ResourceManager resources;
    REQUIRE(loadTexture(name, {}, resources));
    REQUIRE(awaitAsyncLoads(resources));
}

TableRow colorRow(const std::string& name) {
    const std::optional<TableRow> row = AssetFolder::project().find(name, "Color");
    REQUIRE(row);
    return *row;
}

// Set the file's time back an hour, so that writing it again shows as another time.
fs::file_time_type markBack(const fs::path& path) {
    const fs::file_time_type back = fs::last_write_time(path) - std::chrono::hours(1);
    fs::last_write_time(path, back);
    return back;
}

} // namespace

TEST("a host says it cooks once a cooker is installed, and not once it is taken away") {
    setCooker(&Cook::cookAsset);
    CHECK(cooks());
    setCooker(nullptr);
    CHECK(!cooks());
TEST("the names in a folder's table have a revision of their own, which one more use of an asset does not move") {
    openCookingProject();
    AssetFolder& folder     = AssetFolder::project();
    const std::string crate = "assets/crate.gltf:mesh0";
    folder.addRows({{crate, {}, AssetType::Mesh, 21, {}}}, {});

    const uint64_t rows  = folder.revision();
    const uint64_t names = folder.namesRevision();
    folder.addRows({{crate, LIGHTMAP_USE, AssetType::Mesh, 22, {}}}, {});
    CHECK(folder.revision() != rows);
    CHECK(folder.namesRevision() == names);

    folder.addRows({{"assets/barrel.gltf:mesh0", {}, AssetType::Mesh, 23, {}}}, {});
    const uint64_t added = folder.namesRevision();
    CHECK(added != names);
    folder.dropFile("assets/barrel.gltf");
    CHECK(folder.namesRevision() != added);
}

TEST("the names' revision moves when a file cooked again gives fewer names, or none") {
    openCookingProject();
    AssetFolder& folder = AssetFolder::project();
    const TableRow crate{"assets/crate.gltf:mesh0", {}, AssetType::Mesh, 21, {}};
    const TableRow lid{"assets/crate.gltf:mesh1", {}, AssetType::Mesh, 22, {}};
    folder.addRows({crate, lid, {crate.name, LIGHTMAP_USE, AssetType::Mesh, 23, {}}}, {});

    // The crate is as it was, so the row with its coordinates for baked light stays.
    const uint64_t both = folder.namesRevision();
    folder.replaceFileRows("assets/crate.gltf", {crate}, {});
    REQUIRE(folder.namesOf(AssetType::Mesh) == std::vector<std::string>{crate.name});
    const uint64_t one = folder.namesRevision();
    CHECK(one != both);

    folder.replaceFileRows("assets/crate.gltf", {}, {});
    REQUIRE(folder.namesOf(AssetType::Mesh).empty());
    CHECK(folder.namesRevision() != one);
}

TEST("while a large table is saved, whoever reads the folder goes on") {
    openCookingProject();
    AssetFolder& folder = AssetFolder::project();
    std::vector<TableRow> rows;
    for (int i = 0; i < 20000; ++i) {
        const std::string file = "assets/models/box" + std::to_string(i) + ".gltf";
        rows.push_back({file + ":mesh0", {}, AssetType::Mesh, static_cast<uint64_t>(i) + 1, {file}});
    }
    folder.addRows(std::move(rows), {});

    // The best of a few saves, because a busy machine can hold up any one of them.
    using Clock = std::chrono::steady_clock;
    double least = 1.0;
    for (int save = 0; save < 5; ++save) {
        folder.addRows({{"assets/chime.wav", {}, AssetType::AudioClip, static_cast<uint64_t>(save) + 1, {}}}, {});
        bool saved = false;
        std::atomic<bool> saving{true};
        const Clock::time_point began = Clock::now();
        std::thread writer([&] {
            saved  = folder.save();
            saving = false;
        });
        // Between two answers, so that a lock held for long shows even when this thread did not ask at that moment.
        Clock::duration longest{};
        Clock::time_point answered = began;
        while (saving) {
            folder.revision();
            const Clock::time_point now = Clock::now();
            longest  = std::max(longest, now - answered);
            answered = now;
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
        writer.join();
        REQUIRE(saved);
        least = std::min(least, std::chrono::duration<double>(longest) / (Clock::now() - began));
    }
    CHECK(least < 0.1);
}

TEST("a cook writes each name's row and the stamps of what it read, and the table reads back as written") {
    const fs::path root = openCookingProject();
    writeImage(root / "assets/rock.png", 2, 2, 4, shaded(100));
    writeText(root / "assets/box.obj", objText(boxFaces({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f})));
    writeWav(root / "assets/chime.wav", 22050, 1, std::vector<int16_t>(64, 900));
    {
        ResourceManager resources;
        REQUIRE(loadTexture("assets/rock.png", {}, resources));
        REQUIRE(loadAsset<MeshAsset>("assets/box.obj:mesh0", resources));
        REQUIRE(loadAsset<AudioClipAsset>("assets/chime.wav", resources));
        REQUIRE(awaitAsyncLoads(resources));
    }

    // The settings file is in the list although there is none. A texture's row is kept under its use.
    AssetFolder& folder = AssetFolder::project();
    const TableRow rock = colorRow("assets/rock.png");
    CHECK(rock.kind == AssetType::Texture);
    CHECK(rock.inputs == std::vector<std::string>{"assets/rock.png", "assets/rock.png.import"});
    const std::optional<TableRow> box = folder.find("assets/box.obj:mesh0", "");
    REQUIRE(box);
    CHECK(box->kind == AssetType::Mesh);
    CHECK(box->inputs == std::vector<std::string>{"assets/box.obj"});
    CHECK(!folder.find("assets/rock.png", "Data"));
    for (const TableRow& row : folder.rows()) {
        CHECK(AssetCook::isCookedCurrent(row.kind, folder.cookedFile(row.cooked)));
        CHECK(folder.cookedFile(row.cooked).parent_path() == root / Roots::Folder::cooked);
    }
    CHECK(folder.namesOf(AssetType::Mesh) == std::vector<std::string>{"assets/box.obj:mesh0"});
    CHECK(folder.contains("assets/chime.wav"));
    CHECK(!folder.contains("assets/none.png"));

    // The settings file is not there, so it has no stamp.
    const json table = parseJson(readText(folder.tableFile()));
    CHECK(table.value("version", 0) == 1);
    const json& stamps = table.at("stamps");
    REQUIRE(stamps.contains("assets/rock.png"));
    CHECK(stamps["assets/rock.png"][0].get<uint64_t>() == fs::file_size(root / "assets/rock.png"));
    CHECK(!stamps.contains("assets/rock.png.import"));

    const std::vector<TableRow> before = folder.rows();
    const uint64_t revision = folder.revision();
    folder.open();
    CHECK(folder.revision() != revision);
    const std::vector<TableRow> after = folder.rows();
    REQUIRE(after.size() == before.size());
    for (size_t i = 0; i < after.size(); ++i) {
        CHECK(after[i].name == before[i].name);
        CHECK(after[i].use == before[i].use);
        CHECK(after[i].kind == before[i].kind);
        CHECK(after[i].cooked == before[i].cooked);
        CHECK(after[i].inputs == before[i].inputs);
        CHECK(folder.isCurrent(after[i]));
    }
}

TEST("a file saved again with the same bytes stays current, its stamp moved on, and is not cooked again") {
    const fs::path root = openCookingProject();
    const fs::path rock = root / "assets/rock.png";
    writeImage(rock, 2, 2, 4, shaded(100));
    loadAgain("assets/rock.png");
    AssetFolder& folder = AssetFolder::project();
    const TableRow row = colorRow("assets/rock.png");
    const fs::path cooked = folder.cookedFile(row.cooked);
    const fs::file_time_type mark = markBack(cooked);

    const std::string bytes = readText(rock);
    saveAgain(rock, [&] { writeText(rock, bytes); });
    CHECK(folder.isCurrent(row));
    // The stamp holds the new time, so the next look reads no bytes.
    REQUIRE(folder.save());
    const json stamp = parseJson(readText(folder.tableFile())).at("stamps").at("assets/rock.png");
    const auto now   = static_cast<int64_t>(fs::last_write_time(rock).time_since_epoch().count());
    CHECK(stamp[1].get<int64_t>() == now);

    loadAgain("assets/rock.png");
    CHECK(colorRow("assets/rock.png").cooked == row.cooked);
    CHECK(fs::last_write_time(cooked) == mark);
}

TEST("a changed file, a settings file appearing, a file gone or its cooked file gone makes a row stale") {
    const fs::path root = openCookingProject();
    uint8_t shade = 100;
    for (const char* name : {"assets/a.png", "assets/b.png", "assets/c.png", "assets/d.png"}) {
        writeImage(root / name, 2, 2, 4, shaded(shade));
        shade = static_cast<uint8_t>(shade + 10);
        loadAgain(name);
    }
    writeImage(root / "assets/twin.png", 2, 2, 4, shaded(100));
    loadAgain("assets/twin.png");
    AssetFolder& folder = AssetFolder::project();
    const TableRow a    = colorRow("assets/a.png");
    const TableRow b    = colorRow("assets/b.png");
    const TableRow c    = colorRow("assets/c.png");
    const TableRow d    = colorRow("assets/d.png");
    // The key comes from what a file holds and not from its name.
    CHECK(colorRow("assets/twin.png").cooked == a.cooked);
    CHECK(b.cooked != a.cooked);

    saveAgain(root / "assets/a.png", [&] { writeImage(root / "assets/a.png", 2, 2, 4, shaded(101)); });
    writeText(root / "assets/b.png.import", R"({"wrap": "clamp"})");
    fs::remove(folder.cookedFile(c.cooked));
    fs::remove(root / "assets/d.png");
    CHECK(!folder.isCurrent(a));
    CHECK(!folder.isCurrent(b));
    CHECK(!folder.isCurrent(c));
    CHECK(!folder.isCurrent(d));

    loadAgain("assets/a.png");
    loadAgain("assets/b.png");
    loadAgain("assets/c.png");
    CHECK(colorRow("assets/a.png").cooked != a.cooked);
    CHECK(colorRow("assets/b.png").cooked != b.cooked);
    CHECK(colorRow("assets/c.png").cooked == c.cooked);
    CHECK(fs::exists(folder.cookedFile(c.cooked)));
    TextureAsset clamped;
    REQUIRE(AssetCook::readTexture(folder.cookedFile(colorRow("assets/b.png").cooked), clamped));
    CHECK(clamped.params.wrapS == TextureWrapMode::ClampToEdge);
    CHECK(colorRow("assets/b.png").inputs == b.inputs);
}

TEST("a table of another version, or one that does not parse, reads as empty, and a host that cooks makes it again") {
    const fs::path root = openCookingProject();
    writeImage(root / "assets/rock.png", 2, 2, 4, shaded(100));
    loadAgain("assets/rock.png");
    AssetFolder& folder  = AssetFolder::project();
    const json   written = parseJson(readText(folder.tableFile()));

    for (const int other : {-1, +1}) {
        json table = written;
        table["version"] = written["version"].get<int>() + other;
        writeText(folder.tableFile(), table.dump());
        folder.open();
        CHECK(folder.rows().empty());
    }
    CHECK(countInLog("is of another version") == 2);
    writeText(folder.tableFile(), "{ \"version\": 1, \"assets\": [");
    folder.open();
    CHECK(folder.rows().empty());

    // The runtime does not cook, so it finds nothing in a table of another version.
    openAsRuntime();
    ResourceManager runtime;
    CHECK(!loadTexture("assets/rock.png", {}, runtime));
    CHECK(countInLog("is not in the asset table") == 1);

    // The editor cooks the row again, and writes the table in this build's version.
    setCooker(&Cook::cookAsset);
    loadAgain("assets/rock.png");
    CHECK(folder.find("assets/rock.png", "Color"));
    CHECK(parseJson(readText(folder.tableFile())).value("version", 0) == written["version"].get<int>());
}

TEST("the cooked files no row names any more are deleted, and those a row names are kept") {
    const fs::path root = openCookingProject();
    const fs::path rock = root / "assets/rock.png";
    writeImage(rock, 2, 2, 4, shaded(100));
    loadAgain("assets/rock.png");
    AssetFolder& folder   = AssetFolder::project();
    const fs::path before = folder.cookedFile(colorRow("assets/rock.png").cooked);

    // A file that an older cooker wrote, and a temporary one that a killed cook left, both before the last save.
    const fs::path older     = folder.cookedFile(0x0123456789abcdefULL);
    const fs::path temporary = fs::path(before).concat(".0a1b2c3d.0.tmp");
    writeText(older, "older");
    writeText(temporary, "half");
    markBack(older);
    markBack(temporary);
    saveAgain(rock, [&] { writeImage(rock, 2, 2, 4, shaded(150)); });
    loadAgain("assets/rock.png");
    const fs::path after = folder.cookedFile(colorRow("assets/rock.png").cooked);
    REQUIRE(after != before);
    CHECK(fs::exists(before));
    markBack(before);  // a coarse file clock can give the first cook the last save's time

    CHECK(folder.removeUnnamedCooked() == 3u);
    CHECK(!fs::exists(before));
    CHECK(!fs::exists(older));
    CHECK(!fs::exists(temporary));
    CHECK(fs::exists(after));
    CHECK(fs::exists(folder.tableFile()));
    CHECK(folder.removeUnnamedCooked() == 0u);
}

TEST("a save keeps the rows another process saved meanwhile and leaves out the one it dropped, while the saver's own rows stay") {
    const fs::path root = openCookingProject();
    for (const char* name : {"rock", "sand", "clay"}) writeImage(root / "assets" / (std::string(name) + ".png"), 2, 2, 4, shaded(100));
    AssetFolder& mine = AssetFolder::project();
    AssetFolder theirs(Roots::projectRoot(), Roots::cooked());
    theirs.open();
    const auto served = [&](const std::string& name) {
        AssetFolder read(Roots::projectRoot(), Roots::cooked());
        read.open();
        return read.find(name, "Color").has_value();
    };

    REQUIRE(Cook::cookAsset(mine, AssetType::Texture, "assets/rock.png", {}));
    const fs::file_time_type mineSaved = fs::last_write_time(mine.tableFile());
    REQUIRE(Cook::cookAsset(theirs, AssetType::Texture, "assets/sand.png", {}));
    CHECK(served("assets/rock.png"));
    CHECK(served("assets/sand.png"));

    // Dropped by the other while this one holds it as read. The table keeps the size and time of the one this saved, as two saves in one step of the file system's clock can.
    REQUIRE(theirs.dropFile("assets/rock.png"));
    REQUIRE(theirs.save());
    fs::last_write_time(mine.tableFile(), mineSaved);
    REQUIRE(Cook::cookAsset(mine, AssetType::Texture, "assets/clay.png", {}));
    CHECK(!served("assets/rock.png"));
    CHECK(served("assets/sand.png"));
    CHECK(served("assets/clay.png"));
    CHECK(mine.find("assets/sand.png", "Color").has_value());
}

TEST_WITH_INFO_LOG("two processes that save the table at once keep both rows, however long the claim was held") {
#if defined(_WIN32)
    skip("the other process is a fork");
#else
    openCookingProject();
    AssetFolder& mine = AssetFolder::project();
    const auto rowOf = [](const std::string& name, uint64_t cooked) {
        return TableRow{name, "", AssetType::Material, cooked, {}};
    };
    const std::string waiting = "Waiting for '" + mine.claimFile().string() + "'";
    std::optional<Vkm::Platform::FileLock> held(std::in_place, mine.claimFile());
    REQUIRE(held->held());

    std::atomic<bool> saved{false};
    std::thread saving([&] {
        mine.addRows({rowOf("assets/rock.material", 1)}, {});
        saved = mine.save();
    });
    WAIT_FOR(saved || countInLog(waiting) == 1);
    // A save that stopped waiting would have written while the claim was held.
    CHECK(!saved);
    std::thread letting([&] {
        WAIT_FOR(saved || countInLog(waiting) == 2);
        held.reset();
    });
    const Ended ended = inChild([&] {
        AssetFolder theirs(Roots::projectRoot(), Roots::cooked());
        theirs.open();
        theirs.addRows({rowOf("assets/sand.material", 2)}, {});
        REQUIRE(theirs.save());
    });
    letting.join();
    saving.join();
    CHECK(ended == Ended::Returned);
    CHECK(saved);
    AssetFolder read(Roots::projectRoot(), Roots::cooked());
    read.open();
    CHECK(read.find("assets/rock.material", "").has_value());
    CHECK(read.find("assets/sand.material", "").has_value());
#endif
}

TEST("the cooked files another process named, or wrote since the table was last saved, are kept") {
    const fs::path root = openCookingProject();
    writeImage(root / "assets/rock.png", 2, 2, 4, shaded(100));
    writeImage(root / "assets/sand.png", 2, 2, 4, shaded(150));
    AssetFolder& mine = AssetFolder::project();
    AssetFolder theirs(Roots::projectRoot(), Roots::cooked());
    theirs.open();
    REQUIRE(Cook::cookAsset(mine, AssetType::Texture, "assets/rock.png", {}));
    REQUIRE(Cook::cookAsset(theirs, AssetType::Texture, "assets/sand.png", {}));
    const fs::path sand = theirs.cookedFile(theirs.find("assets/sand.png", "Color")->cooked);
    // One another process is about to name.
    const fs::path coming = mine.cookedFile(0x0123456789abcdefULL);
    writeText(coming, "coming");
    fs::last_write_time(coming, fs::last_write_time(mine.tableFile()));

    CHECK(mine.removeUnnamedCooked() == 0u);
    CHECK(fs::exists(sand));
    CHECK(fs::exists(coming));
    markBack(coming);
    CHECK(mine.removeUnnamedCooked() == 1u);
    CHECK(!fs::exists(coming));
}

TEST("a cooked file of another version of the cooker is stale, cooked again before it is read") {
    const fs::path root = openCookingProject();
    writeImage(root / "assets/rock.png", 2, 2, 4, shaded(100));
    loadAgain("assets/rock.png");
    AssetFolder&   folder = AssetFolder::project();
    const TableRow row    = colorRow("assets/rock.png");

    // As the previous cooker wrote it. The version comes after the magic, the endian sentinel and the kind.
    const fs::path cooked = folder.cookedFile(row.cooked);
    std::string bytes     = readText(cooked);
    const uint16_t older  = static_cast<uint16_t>(AssetCook::COOKER_VERSION - 1);
    std::memcpy(bytes.data() + 4 + sizeof(uint32_t) + sizeof(uint16_t), &older, sizeof(older));
    writeText(cooked, bytes);
    TextureAsset refused;
    REQUIRE(!AssetCook::readTexture(cooked, refused));

    CHECK(!folder.isCurrent(row));
    ResourceManager resources;
    const TextureHandle rock = loadTexture("assets/rock.png", {}, resources);
    REQUIRE(rock);
    CHECK(awaitAsyncLoads(resources));
    CHECK(!resources.get(rock).pixelData.empty());
}

TEST("a host that cooks nothing reads a cooked mesh's file where it reads the mesh, off the frame, and one gone is said once") {
    const fs::path root = openCookingProject();
    writeText(root / "assets/kept.obj", objText(boxFaces({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f})));
    writeText(root / "assets/gone.obj", objText(boxFaces({0.0f, 0.0f, 0.0f}, {2.0f, 1.0f, 1.0f})));
    {
        ResourceManager cooked;
        REQUIRE(loadAsset<MeshAsset>("assets/kept.obj:mesh0", cooked));
        REQUIRE(loadAsset<MeshAsset>("assets/gone.obj:mesh0", cooked));
        REQUIRE(awaitAsyncLoads(cooked));
    }
    const std::optional<TableRow> gone = AssetFolder::project().find("assets/gone.obj:mesh0", "");
    REQUIRE(gone);
    fs::remove(AssetFolder::project().cookedFile(gone->cooked));

    // Each is at once an asset without data. The one whose file is missing is reported once.
    openAsRuntime();
    ResourceManager resources;
    const MeshHandle lost = loadAsset<MeshAsset>("assets/gone.obj:mesh0", resources);
    const MeshHandle kept = loadAsset<MeshAsset>("assets/kept.obj:mesh0", resources);
    REQUIRE(lost);
    REQUIRE(kept);
    CHECK(resources.get(lost).loading);
    CHECK(!awaitAsyncLoads(resources));
    CHECK(resources.get(lost).vertices.empty());
    CHECK(!resources.get(kept).vertices.empty());
    CHECK(drainErrorReports().size() == 1u);
}
