// The engine's own folder, cooked as its build cooks it (vkm_cook --engine).

#include <cstdio>
#include <filesystem>
#include <map>

#include "io/project/roots.h"

#include "e2e/hosts.h"
#include "harness/check.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

using WriteTimes = std::map<std::filesystem::path, std::filesystem::file_time_type>;

WriteTimes writeTimes(const std::filesystem::path& folder) {
    WriteTimes times;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(folder)) {
        if (entry.is_regular_file()) times[entry.path()] = entry.last_write_time();
    }
    return times;
}

} // namespace

TEST("a cook of the engine's folder with nothing to do writes nothing: no cooked file, its table nor its package list") {
    const Ran first = runProgram(COOK, {"--engine"});
    REQUIRE(first.exit == 0);
    const WriteTimes cooked = writeTimes(Roots::engineCooked());
    REQUIRE(!cooked.empty());

    const Ran again = runProgram(COOK, {"--engine"});
    CHECK(again.exit == 0);
    const WriteTimes after = writeTimes(Roots::engineCooked());
    CHECK(after == cooked);
    for (const auto& [file, time] : after) {
        const auto before = cooked.find(file);
        if (before != cooked.end() && before->second == time) continue;
        std::printf("  written again: %s\n", file.string().c_str());
    }
}
