// The key of a cooked file and the inputs of its row, also when a file is saved during the cook.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "vkm_platform/process/file_lock.h"

#include "cook/cook.h"
#include "ecs/component/render/lod.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_names.h"
#include "io/asset/cooked/asset_cook.h"
#include "io/json/json_file.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/audio_clip_asset.h"

#include "harness/art.h"
#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/gltf.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace fs = std::filesystem;
using nlohmann::json;

namespace {

TableRow rowOf(const std::string& name, const std::string& use = {}) {
    const std::optional<TableRow> row = AssetFolder::project().find(name, use);
    REQUIRE(row);
    return *row;
}

std::string pictured(int shift) {
    Gltf gltf;
    for (int i = 0; i < 2; ++i) {
        const std::vector<uint8_t> texels(8 * 8 * 4, static_cast<uint8_t>(40 * i + shift));
        const std::string png = pngBytes(8, 8, 4, texels);
        gltf.add("images", {{"bufferView", gltf.view(png.data(), png.size())}, {"mimeType", "image/png"}});
    }
    gltf.add("nodes", {{"mesh", addMesh(gltf, boxFaces({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))}});
    gltf.add("scenes", {{"nodes", {0}}});
    return gltf.binary();
}

std::string rigGltf(bool third) {
    json document = parseJson(riggedGltf());
    for (json& skin : document["skins"]) {
        skin.erase("inverseBindMatrices");
        if (third) skin["joints"].push_back(document["nodes"].size());
    }
    if (third) {
        document["nodes"].push_back({{"name", "top"}, {"children", document["scenes"][0]["nodes"]}});
        document["scenes"][0]["nodes"] = {document["nodes"].size() - 1};
    }
    return document.dump();
}

} // namespace

TEST("names of the same bytes asked for by several threads at once share one cooked file, written once") {
    const fs::path root   = openCookingProject();
    AssetFolder& folder   = AssetFolder::project();
    constexpr int SIDE    = 256;
    constexpr int NAMES   = 3;
    constexpr int THREADS = 2 * NAMES;
    const auto linkOf = [&](int round, int thread) {
        return root / ("link" + std::to_string(round * THREADS + thread));
    };
    for (int round = 0; round < 4; ++round) {
        std::vector<uint8_t> texels(SIDE * SIDE * 4);
        for (size_t i = 0; i < texels.size(); ++i) texels[i] = static_cast<uint8_t>(i * (round + 3) % 251);
        const std::string stem = "assets/map" + std::to_string(round) + "_";
        for (int i = 0; i < NAMES; ++i) {
            writeImage(root / (stem + std::to_string(i) + ".png"), SIDE, SIDE, 4, texels);
        }

        std::atomic<int> ready{0};
        std::atomic<int> cooked{0};
        std::vector<std::ifstream> readers(THREADS);  // Open while the others cook.
        std::vector<std::thread>   threads;
        for (int t = 0; t < THREADS; ++t) {
            threads.emplace_back([&, t] {
                const std::string name = stem + std::to_string(t % NAMES) + ".png";
                ++ready;
                while (ready < THREADS) std::this_thread::yield();
                if (!Cook::cookAsset(folder, AssetType::Texture, name, {})) return;
                const std::optional<TableRow> row = folder.find(name, "Color");
                if (!row) return;
                const fs::path file = folder.cookedFile(row->cooked);
                readers[t].open(file, std::ios::binary);
                std::error_code ec;
                fs::create_hard_link(file, linkOf(round, t), ec);
                if (readers[t] && !ec) ++cooked;
            });
        }
        for (std::thread& thread : threads) thread.join();

        REQUIRE(cooked == THREADS);
        // Every thread got the same file, so it was written once.
        const fs::path made = folder.cookedFile(rowOf(stem + "0.png", "Color").cooked);
        for (int t = 0; t < THREADS; ++t) CHECK(fs::equivalent(made, linkOf(round, t)));
    }
}

TEST("the pictures inside one model are cooked beside each other") {
    const fs::path root     = openCookingProject();
    AssetFolder& folder     = AssetFolder::project();
    const std::string crate = "assets/crate.glb";
    writeText(root / crate, pictured(0));
    REQUIRE(Cook::cookFile(folder, crate));

    // With the claim held, a cook writes its file and does not end.
    std::optional<Vkm::Platform::FileLock> held(std::in_place, folder.claimFile());
    REQUIRE(held->held());
    std::vector<std::thread> cooks;
    for (const char* picture : {":img0", ":img1"}) {
        cooks.emplace_back([&folder, name = crate + picture] {
            Cook::cookAsset(folder, AssetType::Texture, name, {});
        });
    }
    WAIT_FOR(filesBeingCooked() == 2);
    held.reset();
    for (std::thread& cook : cooks) cook.join();
}

TEST("a cooked file that another process put in place first is not replaced") {
    const fs::path root    = openCookingProject();
    AssetFolder& folder    = AssetFolder::project();
    const std::string rock = "assets/rock.png";
    writeImage(root / rock, 8, 8, 4, std::vector<uint8_t>(8 * 8 * 4, 90));
    REQUIRE(Cook::cookAsset(folder, AssetType::Texture, rock, {}));
    const fs::path file   = folder.cookedFile(rowOf(rock, "Color").cooked);
    const fs::path theirs = root / "theirs";
    fs::rename(file, theirs);

    // With the claim held, a cook writes its file and does not put it in place.
    std::optional<Vkm::Platform::FileLock> held(std::in_place, folder.claimFile());
    REQUIRE(held->held());
    std::atomic<bool> cooked{false};
    std::thread cooking([&] { cooked = Cook::cookAsset(folder, AssetType::Texture, rock, {}); });
    WAIT_FOR(filesBeingCooked() == 1);
    fs::create_hard_link(theirs, file);
    held.reset();
    cooking.join();
    CHECK(cooked);
    CHECK(fs::equivalent(file, theirs));
    CHECK(filesBeingCooked() == 0);
}

TEST("a sound saved while it is cooked leaves no cooked file of the new bytes under the old ones' key, and is cooked at the next ask") {
    const fs::path root = openCookingProject();
    AssetFolder& folder = AssetFolder::project();
    const std::string name = "assets/hum.wav";
    const fs::path file = root / name;
    constexpr int16_t OLD = 1000;
    constexpr int16_t NEW = 9000;
    constexpr size_t SAMPLES = size_t(1) << 20;
    fs::create_directories(root / "assets");
    writeWav(root / "old.wav", 22050, 1, std::vector<int16_t>(SAMPLES, OLD));
    writeWav(root / "new.wav", 22050, 1, std::vector<int16_t>(SAMPLES, NEW));
    // The copy is renamed over the file, as a program saves. Each is a second later than the last, which neither a coarse file clock nor Windows' copy, keeping its source's time, would give.
    const auto firstSave = fs::last_write_time(root / "old.wav") - std::chrono::hours(1);
    int saves = 0;
    const auto laid = [&](const char* from) {
        fs::copy_file(root / from, root / "saved.wav", fs::copy_options::overwrite_existing);
        fs::last_write_time(root / "saved.wav", firstSave + std::chrono::seconds(++saves));
        return root / "saved.wav";
    };
    const auto heard = [&](uint64_t key) -> int16_t {
        AudioClipAsset clip;
        if (!AssetCook::readAudioClip(folder.cookedFile(key), clip) || clip.samples().empty()) return 0;
        return clip.samples()[0];
    };

    fs::rename(laid("old.wav"), file);
    const auto begun = std::chrono::steady_clock::now();
    REQUIRE(Cook::cookFile(folder, name));
    const auto     took = std::chrono::steady_clock::now() - begun;
    const uint64_t key  = rowOf(name).cooked;
    REQUIRE(heard(key) == OLD);

    // Each round saves later in the cook, in turn with other bytes and with the same.
    constexpr int ROUNDS = 32;
    const std::string stale = "stale";
    int caught = 0;  // Rounds whose save landed inside the cook, so that it gave up.
    for (int round = 0; round < ROUNDS; ++round) {
        writeText(folder.cookedFile(key), stale);
        fs::rename(laid("old.wav"), file);
        const bool     changes = round % 2 == 0;
        const fs::path next    = laid(changes ? "new.wav" : "old.wav");
        std::atomic<bool> cooking{false};
        std::atomic<bool> ended{false};
        std::error_code   held;
        std::thread saver([&] {
            while (!cooking) std::this_thread::yield();
            std::this_thread::sleep_for(took * round / ROUNDS);
            // Windows refuses a rename over a file that the cook has open, until the cook lets go.
            for (fs::rename(next, file, held); held && !ended; fs::rename(next, file, held)) std::this_thread::yield();
            if (held) fs::rename(next, file, held);
        });
        cooking = true;
        const bool cooked = Cook::cookFile(folder, name);
        ended = true;
        saver.join();
        REQUIRE(!held);
        const bool untouched = readText(folder.cookedFile(key)) == stale;
        CHECK((untouched || heard(key) == OLD));
        if (!cooked) {
            ++caught;
            CHECK(untouched);
            CHECK(!folder.failsStill(name, {}));
        }

        REQUIRE(Cook::cookAsset(folder, AssetType::AudioClip, name, {}));
        CHECK(heard(rowOf(name).cooked) == (changes ? NEW : OLD));
    }
    CHECK(caught > 0);
    CHECK(filesBeingCooked() == 0);
}

TEST("a model that does not read fails what reads it, a clip of its rig too, until it is saved mended") {
    const fs::path root = openCookingProject();
    AssetFolder& folder = AssetFolder::project();
    const std::string rig    = "assets/bot.gltf";
    const std::string motion = "assets/sway.gltf";
    const std::string whole  = riggedGltf();
    writeText(root / rig, whole.substr(0, whole.size() / 2));
    writeText(root / motion, motionGltf());
    writeText(root / (motion + ".import"), R"({"clips": {"clip0": {"rig": "assets/bot.gltf:skeleton"}}})");

    for (const std::string& file : {rig, motion}) {
        CHECK(!Cook::cookFile(folder, file));
        CHECK(folder.failsStill(file, {}));
    }
    CHECK(countInLog("Model load failed") == 2);

    saveAgain(root / rig, [&] { writeText(root / rig, whole); });
    for (const std::string& file : {rig, motion}) {
        CHECK(!folder.failsStill(file, {}));
        CHECK(Cook::cookFile(folder, file));
    }
}

TEST("what is made of a model's parse is keyed by the bytes the parse read, its own file's and its rig's") {
    const fs::path root    = openCookingProject();
    AssetFolder& folder    = AssetFolder::project();
    const std::string clip = "assets/sway.gltf:clip0";
    const fs::path bot     = root / "assets/bot.gltf";
    const auto bones = [&] {
        AnimationClipAsset held;
        REQUIRE(AssetCook::readAnimationClip(folder.cookedFile(rowOf(clip).cooked), held));
        return held.bones.size();
    };
    std::string few  = rigGltf(false);
    std::string many = rigGltf(true);
    few.resize(std::max(few.size(), many.size()), ' ');
    many.resize(few.size(), ' ');
    writeText(root / "assets/sway.gltf", motionGltf());
    writeText(
        root / "assets/sway.gltf.import",
        R"({"clips": {"clip0": {"rig": "assets/bot.gltf:skeleton"}}})"
    );
    writeText(bot, few);
    REQUIRE(Cook::cookFile(folder, "assets/sway.gltf"));
    const uint64_t onFew    = rowOf(clip).cooked;
    const size_t   fewBones = bones();

    // Saved with the same size and time, so the kept parse of the old bytes is used.
    const fs::file_time_type time = fs::last_write_time(bot);
    writeText(bot, many);
    fs::last_write_time(bot, time);
    fs::remove(folder.cookedFile(onFew));
    folder.open();
    REQUIRE(Cook::cookFile(folder, "assets/sway.gltf"));
    CHECK(rowOf(clip).cooked == onFew);
    CHECK(bones() == fewBones);

    // With a new time the rig is parsed again.
    fs::last_write_time(bot, time + std::chrono::seconds(2));
    REQUIRE(Cook::cookAsset(folder, AssetType::AnimationClip, clip, {}));
    CHECK(rowOf(clip).cooked != onFew);
    CHECK(bones() > fewBones);
}

TEST("a model's settings are an input of its clips and its levels alone, and a rig's of no clip bound to it") {
    const fs::path root = openCookingProject();
    AssetFolder& folder = AssetFolder::project();
    const std::string crate  = "assets/crate.glb";
    const std::string bot    = "assets/bot.gltf";
    const std::string sway   = "assets/sway.gltf";
    const std::string motion = "assets/sway.gltf.import";
    writeText(root / crate, pictured(0));
    writeText(root / bot, riggedGltf());
    writeText(root / sway, motionGltf());
    writeText(root / motion, R"({"clips": {"clip0": {"rig": "assets/bot.gltf:skeleton"}}})");
    REQUIRE(Cook::cookFile(folder, crate));
    REQUIRE(Cook::cookFile(folder, sway));
    for (const char* picture : {":img0", ":img1"}) {
        REQUIRE(Cook::cookAsset(folder, AssetType::Texture, crate + picture, {}));
        CHECK(rowOf(crate + picture, "Color").inputs == std::vector<std::string>{crate});
    }
    CHECK(rowOf(crate + ":mesh0").inputs == std::vector<std::string>{crate});
    CHECK(rowOf(sway + ":clip0").inputs == std::vector<std::string>{sway, motion, bot});

    // Settings for both models, which ask for levels of detail.
    writeText(root / (crate + ".import"), R"({"lods": {"mesh0": [0.5]}})");
    writeText(root / (bot + ".import"), R"({"lods": {"mesh0": [0.5]}})");
    CHECK(folder.isCurrent(rowOf(crate + ":mesh0")));
    CHECK(folder.isCurrent(rowOf(crate + ":img0", "Color")));
    CHECK(folder.isCurrent(rowOf(crate + ":img1", "Color")));
    CHECK(folder.isCurrent(rowOf(sway + ":clip0")));

    // The model file is an input of its pictures.
    saveAgain(root / crate, [&] { writeText(root / crate, pictured(20)); });
    CHECK(!folder.isCurrent(rowOf(crate + ":img0", "Color")));
}

TEST("a marker moved in a model's settings cooks its clip again and no mesh, rig or material, and a level it makes again is the same") {
    const fs::path root   = openCookingProject();
    AssetFolder& folder   = AssetFolder::project();
    const std::string rig = "assets/bot.gltf";
    const fs::path said   = root / (rig + ".import");
    const auto settings = [](const char* marker) {
        return std::string(R"({"clips": {"clip0": {"markers": [{"name": "step", "time": )") + marker
            + R"(}]}}, "lods": {"mesh0": [0.5]}})";
    };
    const auto cooked = [&](const char* part) { return folder.cookedFile(rowOf(rig + part).cooked); };
    const std::string level = ":" + LOD::levelName("mesh0", 1);
    writeText(root / rig, riggedGltf());
    writeText(said, settings("0.5"));
    REQUIRE(Cook::cookFile(folder, rig));
    const std::vector<const char*> kept = {":mesh0", ":skeleton"};
    std::vector<fs::path>           files;
    for (const char* part : kept) {
        files.push_back(cooked(part));
        fs::last_write_time(files.back(), fs::last_write_time(files.back()) - std::chrono::hours(1));
    }
    const fs::file_time_type written = fs::last_write_time(files[0]);
    const fs::path clip    = cooked(":clip0");
    const fs::path coarser = cooked(level.c_str());
    const std::string bytes = readText(coarser);

    saveAgain(said, [&] { writeText(said, settings("0.25")); });
    REQUIRE(Cook::cookFile(folder, rig));
    CHECK(cooked(":clip0") != clip);
    for (size_t i = 0; i < kept.size(); ++i) CHECK(cooked(kept[i]) == files[i]);
    CHECK(fs::last_write_time(files[0]) == written);
    // It is made from the mesh as it was cooked, and not from the file.
    CHECK(cooked(level.c_str()) != coarser);
    CHECK(readText(cooked(level.c_str())) == bytes);
}

TEST("a cooked file that the disk refuses is no fault of the art, and is made at the next ask") {
    const fs::path root    = openCookingProject();
    AssetFolder& folder    = AssetFolder::project();
    const std::string name = "assets/wall.material";
    writeText(root / name, R"({"roughness": 0.25})");
    const fs::path cooked = folder.cookedDir();
    fs::remove_all(cooked);
    // A file stands where the folder of the cooked files goes.
    writeText(cooked, "in the way");
    CHECK(!Cook::cookFile(folder, name));
    CHECK(!folder.failsStill(name, {}));
    CHECK(!Cook::cookAsset(folder, AssetType::Material, name, {}));
    CHECK(!folder.failsStill(name, {}));

    fs::remove(cooked);
    CHECK(Cook::cookFile(folder, name));
    CHECK(fs::exists(folder.cookedFile(rowOf(name).cooked)));
}

TEST("a cook of a project copied, its files' times moved and their bytes not, saves their stamps and cooks none") {
    const fs::path root = openCookingProject();
    AssetFolder& folder = AssetFolder::project();
    const fs::path file = root / "assets/wall.material";
    writeText(file, R"({"roughness": 0.25})");
    REQUIRE(Cook::cookFolder(folder));
    const uint64_t key = rowOf("assets/wall.material").cooked;
    const fs::file_time_type moved = fs::last_write_time(file) + std::chrono::seconds(2);
    fs::last_write_time(file, moved);

    folder.open();
    REQUIRE(Cook::cookFolder(folder));
    CHECK(rowOf("assets/wall.material").cooked == key);
    const json stamps = parseJson(readText(folder.tableFile())).at("stamps");
    CHECK(stamps.at("assets/wall.material")[1].get<int64_t>() == moved.time_since_epoch().count());
}

TEST("a folder with a part that does not cook fails at each run, this session's and the next's, until it cooks whole") {
    const fs::path root = openCookingProject();
    AssetFolder& folder = AssetFolder::project();
    const std::string settings = "assets/bot.gltf.import";
    writeText(root / "assets/bot.gltf", riggedGltf());
    writeText(root / settings, R"({"clips": {"clip0": {"rig": "assets/gone.gltf:skeleton"}}})");
    for (int session = 0; session < 2; ++session) {
        folder.open();
        CHECK(!Cook::cookFolder(folder));
        CHECK(!Cook::cookFolder(folder));
        CHECK(folder.contains("assets/bot.gltf:mesh0"));
        CHECK(!folder.contains("assets/bot.gltf:clip0"));
    }

    fs::remove(root / settings);
    CHECK(Cook::cookFolder(folder));
    CHECK(folder.contains("assets/bot.gltf:clip0"));
    CHECK(!folder.isIncomplete("assets/bot.gltf"));
    // The next session has nothing to cook, so it does not write the table.
    const fs::path table  = folder.tableFile();
    const auto     before = fs::last_write_time(table) - std::chrono::hours(1);
    fs::last_write_time(table, before);
    folder.open();
    CHECK(Cook::cookFolder(folder));
    CHECK(fs::last_write_time(table) == before);
}

TEST("a cooked file's key tells which of its inputs was there, not only what they held") {
    const TableRow row{"assets/crate.obj:mesh0", {}, AssetType::Mesh, 0, {"assets/a.mtl", "assets/b.mtl"}};
    const FileStamp read{4, 0, 0x1234};
    const uint64_t none  = cookedKey(row, {});
    const uint64_t first = cookedKey(row, {{"assets/a.mtl", read}});
    const uint64_t last  = cookedKey(row, {{"assets/b.mtl", read}});
    CHECK(first != last);
    CHECK(none != first);
    CHECK(none != last);
}

TEST("a file cooked alone has the key its row would have, also where its cook failed, and no file, a model and an image have none") {
    const fs::path root    = openCookingProject();
    AssetFolder& folder    = AssetFolder::project();
    const std::string name = "assets/wall.material";
    CHECK(!Cook::keyNow(folder, name));
    writeText(root / name, R"({"roughness": 0.25})");
    REQUIRE(Cook::cookFile(folder, name));
    CHECK(Cook::keyNow(folder, name) == rowOf(name).cooked);

    const std::optional<uint64_t> whole = Cook::keyNow(folder, name);
    writeText(root / name, "{");
    REQUIRE(!Cook::cookFile(folder, name));
    CHECK(Cook::keyNow(folder, name));
    CHECK(Cook::keyNow(folder, name) != whole);

    for (const char* other : {"assets/crate.obj", "assets/crate.png"}) {
        writeText(root / other, "any");
        CHECK(!Cook::keyNow(folder, other));
    }
}
