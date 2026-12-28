// What a host does first: its name, its log and the project it plays.

#include <chrono>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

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

TEST("every host on a project logs to a file of its own, however many run, and the name of one that ended is free") {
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
    CHECK(claims[0].name == "host.log");
    CHECK(claims[1].name == "host-2.log");
    // Only the files that they name stay in the folder.
    for (const auto& entry : std::filesystem::directory_iterator(logs)) {
        CHECK(names.count(entry.path().filename().string()) == 1u);
    }

    claims[0].lock.reset();
    CHECK(claimLog(logs, "host.log").name == "host.log");
}

TEST("a host that plays a project and is given none says so, and not that a project nobody named is not built") {
    const std::filesystem::path was = Roots::projectRoot();
    Roots::setProjectRoot({});
    Vkm::App::HostRole role;
    role.plays = true;
    Vkm::Engine::ScriptModule module;
    Vkm::App::Host host(role, Vkm::Engine::Project{}, module);
    CHECK(!host.start());
    CHECK(countInLog("No project: name its folder on the command line") == 1);
    CHECK(countInLog("No gameplay module") == 0);
    Roots::setProjectRoot(was);
}

TEST("a host that plays deletes what a killed run left half written in the player's folder, and no save") {
    openProject();
    Vkm::Engine::Project project;
    project.name         = "Tower Run";
    project.playerFolder = "Tower Climb";
    const std::filesystem::path save = Roots::playerFile("Tower Climb", "progress.json");
    const std::filesystem::path left = Roots::playerFile("Tower Climb", "ghosts/hill.json.vkm-0a1b2c3d.0.tmp");
    for (const std::filesystem::path& file : {save, left}) {
        writeText(file, "{}");
        std::filesystem::last_write_time(file, std::filesystem::last_write_time(file) - std::chrono::hours(1));
    }
    Vkm::App::HostRole role;
    role.plays = true;
    Vkm::Engine::ScriptModule module;
    Vkm::App::Host host(role, project, module);
    // The project has no module, so the host goes no further.
    CHECK(!host.start());
    CHECK(!std::filesystem::exists(left));
    CHECK(std::filesystem::exists(save));
}
