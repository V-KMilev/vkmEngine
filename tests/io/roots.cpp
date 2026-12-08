// Where the engine's folders and a project's are, as engine.json and the open project say.

#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

#include "io/project/project.h"
#include "io/project/roots.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"

namespace fs    = std::filesystem;
namespace Roots = Vkm::Engine::Roots;

TEST("the engine's folder, its templates, its examples and vkm are where engine.json beside the program says: this tree, built") {
    const std::filesystem::path tree = Vkm::Test::testProjects().parent_path().parent_path();
    std::error_code ec;
    CHECK(std::filesystem::equivalent(Roots::engineRoot(), tree, ec));
    CHECK(std::filesystem::is_regular_file(Roots::templates() / "default" / Vkm::Engine::Project::FILE, ec));
    CHECK(std::filesystem::equivalent(Roots::examples(), tree / "examples", ec));
    CHECK(std::filesystem::is_regular_file(Roots::vkmTool(), ec));
    // The engine.json of a packaged game names the game, and the tree's does not.
    CHECK(Roots::packagedGame().empty());
    CHECK(!Roots::isPackagedGame());
}

TEST("with no project open, no project folder is anywhere: nothing lands in the engine's folder or the working directory") {
    const std::filesystem::path was = Roots::projectRoot();
    Roots::setProjectRoot({});
    CHECK(Roots::projectRoot().empty());
    CHECK(Roots::logs().empty());
    CHECK(Roots::cooked().empty());
    CHECK(Roots::gameplayModule().empty());
    CHECK(Roots::resolveProjectPath("scenes/main.json").empty());
    // Made absolute by the platform, because "/abs" has no drive on Windows.
    const std::filesystem::path elsewhere = std::filesystem::absolute("scene.json");
    CHECK(Roots::resolveProjectPath(elsewhere.string()) == elsewhere);
    Roots::setProjectRoot(was);
}

TEST("a file's path from a folder is the same by any path to either, a link's too, and one outside has none") {
    const fs::path maps = Vkm::Test::scratch() / "maps";
    fs::create_directories(maps / "harbor");
    CHECK(Roots::below(maps, maps) == ".");
    CHECK(Roots::below(maps / "harbor" / ".." / "new.json", maps) == "new.json");
    CHECK(Roots::below(maps / "..new.json", maps) == "..new.json");
    CHECK(Roots::below(maps / ".." / "new.json", maps).empty());
    CHECK(Roots::below(maps.string() + "-old", maps).empty());

    // Windows may refuse to make a link.
    std::error_code ec;
    const fs::path link = Vkm::Test::scratch() / "link";
    fs::create_directory_symlink(maps, link, ec);
    if (ec) return;
    CHECK(Roots::below(link / "harbor" / "new.json", maps) == fs::path("harbor") / "new.json");
    CHECK(Roots::below(maps / "harbor", link) == "harbor");

    // So a file stores one by its place in the project, and a link in the project by its own.
    const fs::path was = Roots::projectRoot();
    Roots::setProjectRoot(maps);
    CHECK(Roots::toProjectRelative((link / "harbor" / "new.json").string()) == "harbor/new.json");
    const fs::path shared = Vkm::Test::scratch() / "shared";
    fs::create_directories(shared);
    fs::create_directory_symlink(shared, maps / "shared", ec);
    CHECK(Roots::toProjectRelative((maps / "shared" / "new.json").string()) == "shared/new.json");
    CHECK(Roots::toProjectRelative((shared / "new.json").string()) == (shared / "new.json").generic_string());
    Roots::setProjectRoot(was);
}

TEST("tools/generated.txt lists the folders the tools make in a project, as Roots' one table says, in its order") {
    std::ifstream file(Roots::engineRoot() / "tools" / "generated.txt");
    REQUIRE(file);
    std::vector<std::string> listed;
    for (std::string line; std::getline(file, line);) {
        if (line.empty() || line[0] == '#') continue;
        if (line.front() == '/') line.erase(0, 1);
        if (!line.empty() && line.back() == '/') line.pop_back();
        listed.push_back(line);
    }
    std::vector<std::string> made;
    for (const Roots::ProjectFolder& folder : Roots::PROJECT_FOLDERS) {
        if (folder.made) made.emplace_back(folder.name);
    }
    CHECK(listed == made);
}
