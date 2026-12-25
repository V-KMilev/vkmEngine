// The exposure that auto-exposure reads from a frame's histogram.

#include <cmath>
#include <cstdint>
#include <vector>

#include "system/render/exposure.h"

#include "harness/check.h"

using namespace Vkm::Engine;

TEST("a frame as dark or as bright as the settings' widest range can bring to the key is read as lit, and exposed to the key") {
    RenderSettings settings;
    settings.autoExposure    = true;
    settings.exposure        = 0.0f;
    settings.exposureMinimum = -RenderSettings::MOST_EXPOSURE_STOPS;
    settings.exposureMaximum = RenderSettings::MOST_EXPOSURE_STOPS;
    for (const float stops : {RenderSettings::MOST_EXPOSURE_STOPS, -RenderSettings::MOST_EXPOSURE_STOPS}) {
        // Half a bin inside the edge, so every pixel lands in the edge's bin.
        const float lit = Exposure::KEY_LOG - stops + (stops > 0.0f ? 0.5f : -0.5f) * Exposure::BIN_STEP;
        std::vector<uint32_t> bins(Exposure::BINS, 0);
        bins[Exposure::binOf(lit)] = 1000;
        Exposure::Adaptation adaptation;
        const float exposed = adaptation.update(bins.data(), 0.0f, settings);
        CHECK(std::abs(exposed - stops) <= Exposure::BIN_STEP);
    }
}
