#include "harness/check.h"

#include <cstdlib>
#include <filesystem>
#include <set>
#include <string>
#include <utility>

#include "vkm_log/log_file.h"

#include "vkm_platform/threading/thread_pool.h"

#include "vkm_test/hooks.h"
#include "vkm_test/scratch.h"

#include "system/script/behavior.h"

// Registers the tests' own behaviors, as a game module's are.
VKM_GAME_MODULE()

namespace Vkm::Test {

namespace {

std::set<std::pair<std::string, std::string>>& infoLogs() {
    static std::set<std::pair<std::string, std::string>> s_infoLogs;
    return s_infoLogs;
}

std::string environment(const char* key) {
    const char* value = std::getenv(key);
    return value ? value : "";
}

std::string g_running;

const std::string g_userLocalAppData = environment("LOCALAPPDATA");  ///< Read before the runner sets the variable to the test's folder.

void setEnvironment(const char* key, const std::filesystem::path& value) {
#if defined(_WIN32)
    _putenv_s(key, value.string().c_str());
#else
    setenv(key, value.c_str(), 1);
#endif
}

void setUp(const Case& test) {
    g_running = test.area + ": " + test.name;
    // On Windows, vkm keeps its tools under LOCALAPPDATA, which the runner has moved. Without this, a test that runs vkm would download them again.
    if (!g_userLocalAppData.empty() && !std::getenv("VKM_TOOLS_DIR")) {
        setEnvironment("VKM_TOOLS_DIR", std::filesystem::path(g_userLocalAppData) / "vkm" / "tools");
    }
    const bool info = infoLogs().count({test.file, test.name}) > 0;
    Log::open(logPath(), "VKM-TESTS", info ? Log::Level::Info : Log::Level::Warning);
    vkmRegisterBehaviors();
}

void tearDown(const Case&) {
    // The pool must end before static objects are destroyed (Platform::shutdownPool).
    Platform::shutdownPool();
    // Last, because the pool's threads may still write to it. Windows does not delete a folder that holds an open file.
    Log::close();
}

const Hooks g_hooks(setUp, Log::flush, tearDown);

} // namespace

InfoLog::InfoLog(const char* file, const char* name) { infoLogs().insert({file, name}); }

const std::string& runningTest() { return g_running; }

} // namespace Vkm::Test
