// The worker that writes screenshots, and who waits for it (ScreenshotWriter).

#include <atomic>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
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
    WAIT_FOR(countInLog("Waiting until the last screenshots are written") == 1);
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

TEST_WITH_INFO_LOG("a frame given while more than MOST_WAITING of pixels wait to be written waits too, saying so once, and none is lost") {
#if defined(_WIN32)
    skip("a writer held at a named pipe is POSIX's");
#else
    const std::filesystem::path pipe    = scratch() / "first.rgb";
    const std::filesystem::path nowhere = scratch() / "rest.rgb";
    REQUIRE(mkfifo(pipe.c_str(), 0600) == 0);
    std::filesystem::create_symlink("/dev/null", nowhere);
    FramePixels frame;
    frame.width  = 4096;
    frame.height = 4096;
    frame.rgb.assign(size_t{3} * frame.width * frame.height, 200);

    ScreenshotWriter writer;
    writer.write(pipe.string(), frame);
    // Open once the worker has taken the first, which it stays at until the pipe is read.
    std::ifstream reader(pipe, std::ios::binary);
    const size_t behind = ScreenshotWriter::MOST_WAITING / frame.rgb.size() + 1;
    for (size_t i = 0; i < behind; ++i) writer.write(nowhere.string(), frame);
    std::atomic<bool> given{false};
    std::thread giving([&] {
        for (int i = 0; i < 2; ++i) writer.write(nowhere.string(), frame);
        given = true;
    });
    WAIT_FOR(countInLog("faster than they are written") == 1);
    // Time for a writer that takes every frame at once; one that waits cannot, however long this is.
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK(!given);

    reader.ignore(std::numeric_limits<std::streamsize>::max());
    giving.join();
    writer.finish();
    CHECK(countInLog("Screenshot written to") == static_cast<int>(behind) + 3);
    CHECK(countInLog("faster than they are written") == 1);
#endif
}
