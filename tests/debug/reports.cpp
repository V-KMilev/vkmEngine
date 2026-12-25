// How a host shows a recoverable error.

#include <string>
#include <thread>
#include <vector>

#include "debug/error/engine_error_log.h"

#include "harness/check.h"
#include "harness/scratch.h"

using namespace Vkm::Test;
using namespace Vkm::Engine;

TEST("reportError reaches the session's error list once and the log once, a repeat counted, the oldest let go") {
    EngineErrorLog errors;
    reportError("Scene", "level.json", "a mesh is missing");
    CHECK(countInLog("a mesh is missing") == 1);
    errors.collect();
    REQUIRE(errors.entries().size() == 1u);
    CHECK(errors.entries()[0].category == "Scene");
    CHECK(errors.entries()[0].source == "level.json");
    CHECK(errors.entries()[0].message == "a mesh is missing");
    CHECK(errors.entries()[0].time.size() == 8u);  // HH:MM:SS

    reportError("Scene", "level.json", "a mesh is missing");
    errors.collect();
    CHECK(errors.entries().size() == 1u);
    CHECK(errors.entries()[0].repeatCount == 2u);
    CHECK(errors.totalPushed() == 1u);
    CHECK(countInLog("a mesh is missing") == 2);

    for (size_t i = 0; i < EngineErrorLog::CAPACITY + 5; ++i) {
        reportError("Load", "file " + std::to_string(i), "unreadable");
        errors.collect();
    }
    CHECK(errors.entries().size() == EngineErrorLog::CAPACITY);
    CHECK(errors.entries().front().source == "file 5");
    CHECK(errors.entries().back().source == "file " + std::to_string(EngineErrorLog::CAPACITY + 4));
    CHECK(errors.totalPushed() == 1u + EngineErrorLog::CAPACITY + 5);
}

TEST("reports no one takes wait, the newest of them, and each is taken once") {
    for (size_t i = 0; i < EngineErrorLog::CAPACITY + 5; ++i) {
        reportError("Load", "file " + std::to_string(i), "unreadable");
    }
    const std::vector<ErrorReport> waiting = drainErrorReports();
    REQUIRE(waiting.size() == EngineErrorLog::CAPACITY);
    CHECK(waiting.front().source == "file 5");
    CHECK(countInLog("unreadable") == static_cast<int>(EngineErrorLog::CAPACITY + 5));
    CHECK(drainErrorReports().empty());
}

TEST("reports made on many threads at once while the list takes them each reach it once, whole") {
    constexpr int THREADS = 8;
    constexpr int EACH    = static_cast<int>(EngineErrorLog::CAPACITY) / THREADS;
    EngineErrorLog errors;
    std::vector<std::thread> reporters;
    for (int t = 0; t < THREADS; ++t) {
        reporters.emplace_back([t] {
            const std::string source = "worker " + std::to_string(t);
            for (int i = 0; i < EACH; ++i) reportError("Asset", source, "report " + std::to_string(i));
        });
    }
    for (int taken = 0; taken < 100; ++taken) errors.collect();
    for (std::thread& reporter : reporters) reporter.join();
    errors.collect();

    REQUIRE(errors.entries().size() == static_cast<size_t>(THREADS * EACH));
    for (int t = 0; t < THREADS; ++t) {
        int next = 0;
        for (const EngineErrorLog::Entry& entry : errors.entries()) {
            if (entry.source != "worker " + std::to_string(t)) continue;
            CHECK(entry.message == "report " + std::to_string(next));
            ++next;
        }
        CHECK(next == EACH);
    }
}
