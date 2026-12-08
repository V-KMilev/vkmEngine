// What a host does first: its name, its log and the project it plays.

#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "io/asset/asset_folder.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "system/script/module/script_module.h"
#include "host.h"
#include "host_boot.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Test;
using Vkm::App::LogClaim;
using Vkm::App::claimLog;
namespace Roots = Vkm::Engine::Roots;

TEST("a second host on a project logs to a file of its own, and the first's name is free once that host ends") {
    const std::filesystem::path logs = openProject() / Roots::Folder::logs;
    std::filesystem::create_directories(logs);
    LogClaim first = claimLog(logs, "host.log");
    const LogClaim second = claimLog(logs, "host.log");
    CHECK(first.name == "host.log");
    CHECK(first.lock.has_value());
    CHECK(second.name == "host-2.log");
    CHECK(second.lock.has_value());

    first.lock.reset();
    const LogClaim again = claimLog(logs, "host.log");
    CHECK(again.name == "host.log");
}

TEST("every host on a project logs to a file of its own, however many run, and only the files it names stay in the folder") {
    const std::filesystem::path logs = openProject() / Roots::Folder::logs;
    std::filesystem::create_directories(logs);
    constexpr size_t HOSTS = 40;
    std::vector<LogClaim> claims;
    std::set<std::string> names;
    for (size_t i = 0; i < HOSTS; ++i) {
        claims.push_back(claimLog(logs, "host.log"));
        CHECK(claims.back().lock.has_value());
        names.insert(claims.back().name);
    }
    CHECK(names.size() == HOSTS);
    for (const auto& entry : std::filesystem::directory_iterator(logs)) {
        CHECK(names.count(entry.path().filename().string()) == 1u);
    }
}

TEST("a host whose log folder takes no file of the name is given the name alone, for the log to say why it cannot be written") {
    const std::filesystem::path root = openProject();
    const LogClaim nowhere = claimLog(root / "not there", "host.log");
    CHECK(nowhere.name == "host.log");
    CHECK(!nowhere.lock.has_value());

    const std::string tooLong(1000, 'a');
    const LogClaim unnamed = claimLog(root, tooLong);
    CHECK(unnamed.name == tooLong);
    CHECK(!unnamed.lock.has_value());
}

TEST("a program is called as it was started, so a packaged game's runtime tells its player of the game") {
    std::string started = "/games/Tower Climb/bin/Tower Climb";
    char* asGame[] = {started.data()};
    CHECK(Vkm::App::programName(1, asGame) == "Tower Climb");
#if defined(_WIN32)
    std::string windows = "C:\\Games\\Harbor\\bin\\Harbor.exe";
    char* asExe[] = {windows.data()};
    CHECK(Vkm::App::programName(1, asExe) == "Harbor");
#endif
    CHECK(Vkm::App::programName(0, nullptr).empty());
}

TEST("a host that plays a project never cooked says so once, with the command that cooks it") {
    const std::filesystem::path root = openProject("raw");
    Vkm::App::HostRole role;
    role.plays = Vkm::App::PlayedWorld{"play", "playing"};
    Vkm::Engine::ScriptModule module;
    Vkm::App::Host host(role, Vkm::Engine::Project{}, module);
    CHECK(!host.start());
    const std::string folder = Vkm::Engine::AssetFolder::project().root().string();
    CHECK(countInLog("has no asset table") == 1);
    CHECK(countInLog("`vkm cook " + folder + "`") == 1);
}

TEST("a host that plays a project and is given none says so, and not that a project nobody named is not built") {
    const std::filesystem::path was = Roots::projectRoot();
    Roots::setProjectRoot({});
    Vkm::App::HostRole role;
    role.plays = Vkm::App::PlayedWorld{"play", "playing"};
    Vkm::Engine::ScriptModule module;
    Vkm::App::Host host(role, Vkm::Engine::Project{}, module);
    CHECK(!host.start());
    CHECK(countInLog("No project to play: name its folder on the command line") == 1);
    CHECK(countInLog("No gameplay module") == 0);
    Roots::setProjectRoot(was);
}
