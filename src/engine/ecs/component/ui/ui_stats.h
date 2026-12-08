#pragma once

#include <cstdint>
#include <vector>

#include "base/reflect/reflect.h"
#include "base/reflect/enum_names.h"

namespace Vkm::Engine {

/**
 * @brief Makes the UIText on its entity show how the game runs, each read as its label and its value, such as "FPS 144  PING 32 MS".
 *
 * It and everything below it show only while the player shows stats (PlayerSettings::showStats).
 *
 * The text changes once a second. Each read is what the last whole second held, but the lows are what the last LOW01_PER frames held. A read that nothing measured is left out.
 */
struct UIStats {
    /// One thing the text shows.
    enum class Read : uint8_t {
        FrameRate,  ///< The frames of the second: "FPS 144".
        Low1,       ///< The frame rate of the slowest 1% of the recent frames (meanOfSlowest), which a mean hides: "1% LOW 98 FPS".
        Low01,      ///< The frame rate of the slowest 0.1% of the recent frames. They are LOW01_PER at most, so that is the slowest one: "0.1% LOW 61 FPS".
        FrameTime,  ///< The mean frame: "FRAME 6.9 MS".
        Cpu,        ///< The mean time the frame thread worked before its present (FrameTimes::worked): "CPU 4.2 MS".
        Gpu,        ///< The mean time the GPU took for a frame (FrameTimes::gpu): "GPU 5.1 MS".
        Latency,    ///< The mean time from reading a frame's input to showing its picture (FrameTimes::latency): "LATENCY 17 MS".
        Ping,       ///< The round trip to the server, while a client plays: "PING 32 MS".
        Loss,       ///< The share of the server's packets that a client missed: "LOSS 2.0%".
        Count
    };

    std::vector<Read> reads   = {Read::FrameRate, Read::Ping};
    bool              stacked = false;
};

} // namespace Vkm::Engine

VKM_ENUM_NAMES(
    ::Vkm::Engine::UIStats::Read,
    "FrameRate",
    "Low1",
    "Low01",
    "FrameTime",
    "Cpu",
    "Gpu",
    "Latency",
    "Ping",
    "Loss"
)

VKM_REFLECT_BEGIN(::Vkm::Engine::UIStats)
    VKM_F(reads, "What the text shows, in this order. Each is what the last whole second held, and the lows what the latest frames held; one that nothing measured is left out")
    VKM_F(stacked, "One read on each line, not all on one")
VKM_REFLECT_END()
