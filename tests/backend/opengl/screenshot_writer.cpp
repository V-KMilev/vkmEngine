// The worker that writes screenshots, and the wait at the end for those it still holds (ScreenshotWriter).

#include <atomic>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>

#if !defined(_WIN32)
    #include <sys/stat.h>
#endif

#include "system/render/screenshot.h"

#include "harness/check.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

TEST_WITH_INFO_LOG("a writer asked to finish says it waits, and returns once every screenshot given it is written, the one on a worker and the one queued behind it") {
#if defined(_WIN32)
    skip("a writer held at a named pipe is POSIX's");
#else
    // A pipe holds less than this picture, so the worker stays at it until it is read.
    const std::filesystem::path pipe  = scratch() / "first.rgb";
    const std::filesystem::path after = scratch() / "after.rgb";
    REQUIRE(mkfifo(pipe.c_str(), 0600) == 0);
    FramePixels frame;
    frame.width  = 1024;
    frame.height = 1024;
    frame.rgb.assign(size_t{3} * frame.width * frame.height, 200);

    ScreenshotWriter writer;
    writer.write(pipe.string(), frame);
    writer.write(after.string(), frame);
    // Open once the worker opens it to write.
    std::ifstream reader(pipe, std::ios::binary);
    std::atomic<bool> finished{false};
    std::thread finishing([&] {
        writer.finish();
        finished = true;
    });
    // Time for a finish that does not wait to return; one that waits cannot, however long this is.
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK(!finished);
    CHECK(!std::filesystem::exists(after));

    const std::string first{std::istreambuf_iterator<char>(reader), std::istreambuf_iterator<char>()};
    finishing.join();
    CHECK(first.size() == frame.rgb.size());
    CHECK(readText(after).size() == frame.rgb.size());
    // With none left to write there is nothing to wait for, or to say.
    writer.finish();
    CHECK(countInLog("Waiting until the last screenshots are written") == 1);
#endif
}
