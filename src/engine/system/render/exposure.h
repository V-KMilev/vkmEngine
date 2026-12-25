#pragma once

#include <cmath>
#include <cstdint>
#include <optional>

#include "io/project/render_settings.h"

namespace Vkm::Engine {

/**
 * @brief How auto-exposure (RenderSettings::autoExposure) measures a frame and adapts to it.
 *
 * A backend counts the frame's pixels into a histogram of log2 luminance and hands the counts here, so every backend adapts alike.
 */
namespace Exposure {

constexpr float KEY    = 0.09f;  ///< The luminance the average lands at before RenderSettings::exposure is added.
constexpr int   BINS   = 128;    ///< Histogram bins, as binOf lays them out. A backend's counting mirrors it.
constexpr int   STRIDE = 2;      ///< A backend counts a pixel every STRIDE each way.

inline const float KEY_LOG  = std::log2(KEY);
inline const float MIN_LOG  = KEY_LOG - RenderSettings::MOST_EXPOSURE_STOPS;  ///< log2 luminance at the floor of the second bin: the darkest average the settings' range can bring to the key.
inline const float MAX_LOG  = KEY_LOG + RenderSettings::MOST_EXPOSURE_STOPS;  ///< log2 luminance at the ceiling of the last bin: the brightest, likewise.
inline const float BIN_STEP = (MAX_LOG - MIN_LOG) / (BINS - 1);               ///< The log2 luminance one bin spans.

/**
 * @brief The bin a pixel of log2 luminance @p log2Luminance counts in.
 *
 * Bin 0 is darker than MIN_LOG and sets no exposure; the rest split MIN_LOG..MAX_LOG evenly, the last also counting what is brighter.
 */
inline int binOf(float log2Luminance) {
    if (!(log2Luminance > MIN_LOG)) return 0;
    if (!(log2Luminance < MAX_LOG)) return BINS - 1;
    const int bin = 1 + static_cast<int>((log2Luminance - MIN_LOG) / BIN_STEP);
    return bin < BINS - 1 ? bin : BINS - 1;
}

/// The log2 luminance at the middle of @p bin, which is 1 or more.
inline float binCenter(int bin) {
    return MIN_LOG + (static_cast<float>(bin) - 0.5f) * BIN_STEP;
}

/**
 * @brief The exposure stops adapted across frames, from each histogram a backend reads back.
 *
 * Each read asks for the stops that bring the lit average, its darkest and brightest shares left out, to KEY within the settings' range. The first read is taken whole, so a view does not fade in from the authored exposure. A read with nothing lit keeps the last target.
 */
class Adaptation {
    public:
        Adaptation() = default;
        ~Adaptation() = default;

        Adaptation(const Adaptation& other) = default;
        Adaptation& operator=(const Adaptation& other) = default;

        Adaptation(Adaptation && other) = default;
        Adaptation& operator=(Adaptation && other) = default;

    public:
        /**
         * @brief The stops this frame is exposed by, RenderSettings::exposure included.
         *
         * With autoExposure off, RenderSettings::exposure alone, and the next read is taken whole.
         *
         * @param newest   The newest histogram read back since the last frame; none if none was.
         * @param seconds  Wall-clock time since the last frame.
         * @param settings The frame's.
         */
        float update(const uint32_t* newest, float seconds, const RenderSettings& settings);

        /**
         * @brief Takes the next read whole, as for a replaced world.
         *
         * The stops hold until it comes.
         */
        void forget() {
            if (m_state == State::Adapting) m_state = State::Held;
        }

    private:
        /// Where the stops stand between reads.
        enum class State {
            Unread,    ///< No read taken: the authored exposure alone; the next read is taken whole.
            Adapting,  ///< Moving toward the newest lit read.
            Held,      ///< Held where they stood until the next read, which is taken whole.
        };

    private:
        float m_target = 0.0f;           ///< What the newest lit read asks for.
        float m_stops  = 0.0f;           ///< Adapted toward m_target, RenderSettings::exposure aside.
        State m_state  = State::Unread;
};

} // namespace Exposure

} // namespace Vkm::Engine
