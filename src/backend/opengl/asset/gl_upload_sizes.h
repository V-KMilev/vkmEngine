#pragma once

#include <cstdint>

#include "vkm_opengl/buffer/stream_ring.h"

namespace Vkm::Engine {

/**
 * @brief The most one piece of an upload ahead of need carries, so a piece runs past its frame's allowance by this at the most.
 *
 * It holds four rows of the widest texture.
 */
inline constexpr uint32_t BAND_BYTES = 1u << 20;

/// The bands a region of an upload stream holds: the most a frame's uploads ahead of need write through it, so the stream turns only at a frame's end.
inline constexpr uint32_t REGION_BANDS = 4;

/// The largest offset alignment GL lets a driver ask of a uniform or storage block.
inline constexpr uint32_t MOST_OFFSET_ALIGNMENT = 256;

/// How full a pool of GPU copies gets before its next page is made ahead of need.
inline constexpr double FILL_MARK = 0.75;

/// Whether a pool that holds @p held of something, @p taken of them in use, is past FILL_MARK.
constexpr bool pastFillMark(uint64_t taken, uint64_t held) {
    return static_cast<double>(taken) > FILL_MARK * static_cast<double>(held);
}

/// The most a page of a pool holds, but for a page made for a single mesh or layer larger than this.
inline constexpr uint64_t PAGE_BYTES = uint64_t(64) << 20;

/**
 * @brief How many frame ends pass before what was let go of is free again: that frame's end and Vkm::OpenGL::StreamRing::FRAMES_IN_FLIGHT more.
 *
 * Correctness never rests on it, as GL runs its commands in order; it keeps a write or a delete from making the driver wait.
 */
inline constexpr uint32_t RETIRE_FRAMES = Vkm::OpenGL::StreamRing::FRAMES_IN_FLIGHT + 1;

} // namespace Vkm::Engine
