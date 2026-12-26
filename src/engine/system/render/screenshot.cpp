#define VKM_LOG_CATEGORY "RENDER"

#include "system/render/screenshot.h"

#include <filesystem>
#include <fstream>
#include <utility>

// A private copy of the writer, so its settings are this file's alone.
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include "vkm_log/logger.h"
#include "vkm_platform/threading/thread_pool.h"

#include "base/profiler.h"
#include "io/whole_file_write.h"

namespace Vkm::Engine {

bool writeScreenshotFile(
    const std::string& path,
    uint32_t width,
    uint32_t height,
    const std::vector<uint8_t>& rgb
) {
    const size_t bytes = static_cast<size_t>(width) * height * 3;
    if (width == 0 || height == 0 || rgb.size() < bytes) {
        LOG_ERROR("Screenshot '%s': its %ux%u pixels are not all there", path.c_str(), width, height);
        return false;
    }

    const std::string extension = std::filesystem::path(path).extension().string();
    if (extension == ".rgb") {
        std::ofstream out(path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(rgb.data()), static_cast<std::streamsize>(bytes));
        if (!out) LOG_ERROR("Screenshot '%s': cannot write it, in a folder that has to exist", path.c_str());
        return static_cast<bool>(out);
    }
    if (extension != ".png") {
        LOG_ERROR("Screenshot '%s': name a .png or a .rgb", path.c_str());
        return false;
    }

    WholeFileWrite file(path, std::ios::binary, "Screenshot");
    if (!file) return false;
    const auto append = [](void* stream, void* png, int size) {
        static_cast<std::ofstream*>(stream)->write(static_cast<const char*>(png), size);
    };
    const int stride = static_cast<int>(width) * 3;

    stbi_write_png_compression_level = 1;
    stbi_write_force_png_filter      = 0;
    const int written = stbi_write_png_to_func(
        append,
        &file.stream(),
        static_cast<int>(width),
        static_cast<int>(height),
        3,
        rgb.data(),
        stride
    );
    if (!written) {
        LOG_ERROR("Screenshot '%s': no memory to make the PNG in", path.c_str());
        return false;
    }
    return file.commit();
}

void ScreenshotWriter::write(std::string path, FramePixels frame) {
    {
        std::unique_lock<std::mutex> lock(m_queue->mutex);
        const auto fits = [&] { return m_queue->bytes <= MOST_WAITING; };
        if (!fits() && !std::exchange(m_toldFull, true)) {
            LOG_WARNING("Screenshots are taken faster than they are written, so the frames wait for the writer");
        }
        m_queue->taken.wait(lock, fits);
        m_queue->bytes += frame.rgb.size();
        m_queue->shots.push_back({std::move(path), std::move(frame)});
        if (m_queue->draining) return;
        m_queue->draining = true;
    }
    // One task at a time, so the writes keep their order; it holds the queue, not this.
    Platform::addTask([queue = m_queue] { drain(*queue); });
}

void ScreenshotWriter::finish() {
    bool writing = false;
    {
        const std::lock_guard<std::mutex> lock(m_queue->mutex);
        writing = m_queue->draining;
    }
    // Logged first, as a pipe nobody reads blocks the write, and so the host's exit.
    if (writing) LOG_INFO("Waiting until the last screenshots are written");
    drain(*m_queue);
}

void ScreenshotWriter::drain(Queue& queue) {
    const std::lock_guard<std::mutex> writing(queue.writing);
    for (;;) {
        Shot shot;
        {
            const std::lock_guard<std::mutex> lock(queue.mutex);
            if (queue.shots.empty()) {
                queue.draining = false;
                return;
            }
            shot = std::move(queue.shots.front());
            queue.shots.pop_front();
            queue.bytes -= shot.frame.rgb.size();
        }
        queue.taken.notify_one();
        PROFILE_SCOPE("Screenshot/Write");
        const FramePixels& frame = shot.frame;
        if (writeScreenshotFile(shot.path, frame.width, frame.height, frame.rgb)) {
            LOG_INFO("Screenshot written to %s", shot.path.c_str());
        }
    }
}

} // namespace Vkm::Engine
