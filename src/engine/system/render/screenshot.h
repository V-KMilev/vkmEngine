#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "system/render/render_backend.h"

namespace Vkm::Engine {

/**
 * @brief Write an 8-bit RGB image to @p path, in the form its extension names.
 *
 * A `.png` takes the encoder's lowest compression, and is there as a whole or not at all (WholeFileWrite). A `.rgb` is the bare rows, so images written one after another into one pipe are raw video.
 *
 * @param path   Where it goes, a `.png` or a `.rgb`; the directory of a `.rgb` must exist.
 * @param width  Image width in texels.
 * @param height Image height in texels.
 * @param rgb    width * height * 3 bytes, top row first, rows unpadded.
 * @return Whether the file was written. False, after logging why, for any other extension too.
 */
bool writeScreenshotFile(
    const std::string& path,
    uint32_t width,
    uint32_t height,
    const std::vector<uint8_t>& rgb
);

/// Writes screenshots on the thread pool, one at a time in the order given, so no frame waits on an encode and frames streamed into one pipe keep their order.
class ScreenshotWriter {
    public:
        static constexpr size_t MOST_WAITING = size_t(256) << 20;  ///< How many bytes of pixels may wait to be written before write() waits.

        ScreenshotWriter() = default;
        ~ScreenshotWriter() = default;

        ScreenshotWriter(const ScreenshotWriter& other) = delete;
        ScreenshotWriter& operator=(const ScreenshotWriter& other) = delete;

        ScreenshotWriter(ScreenshotWriter && other) = delete;
        ScreenshotWriter& operator=(ScreenshotWriter && other) = delete;

    public:
        /**
         * @brief Writes @p frame to @p path (writeScreenshotFile) on a worker, after every frame given before it, and logs that it is there.
         *
         * It waits while more than MOST_WAITING wait already, and the log says so once. So a film that is taken faster than it is written loses no frame and does not fill the memory.
         *
         * @param path  From the game's request.
         * @param frame The pixels as read back, taken.
         */
        void write(std::string path, FramePixels frame);

        /**
         * @brief Waits until every frame given is written, logging first if any is not.
         *
         * Those no worker has begun are written here, in order.
         */
        void finish();

    private:
        struct Shot {
            std::string path;
            FramePixels frame;
        };

        /// The writes not yet made, shared with the task making them.
        struct Queue {
            std::mutex              writing;           ///< Held by the one thread making them, so they keep their order.
            std::mutex              mutex;             ///< Guards what follows.
            std::condition_variable taken;             ///< Told each time a shot leaves `shots`.
            std::deque<Shot>        shots;
            size_t                  bytes    = 0;      ///< How many the pixels of `shots` are.
            bool                    draining = false;  ///< Whether a task is queued or running to make them.
        };

        /// Makes @p queue's writes in order until none is left.
        static void drain(Queue& queue);

    private:
        std::shared_ptr<Queue> m_queue    = std::make_shared<Queue>();
        bool                   m_toldFull = false;  ///< Whether the log has said that write() waits.
};

} // namespace Vkm::Engine
