// A low: the mean of the slowest frames, one for each share of a run, as the stats and the bench both count it.

#include <vector>

#include "core/frame/frame_lows.h"

#include "harness/check.h"

using namespace Vkm::Engine;

namespace {

double lowOf(std::vector<float> frames, size_t per) {
    return meanOfSlowest(frames.data(), frames.data() + frames.size(), per);
}

} // namespace

TEST("a low is the mean of the slowest frame in each share of a run, and the slowest frame of a run shorter than one share") {
    std::vector<float> frames(2000, 4.0f);
    frames[7]    = 20.0f;
    frames[1500] = 12.0f;
    for (size_t i = 100; i < 118; ++i) frames[i] = 8.0f;
    CHECK_NEAR(lowOf(frames, LOW1_PER), (20.0 + 12.0 + 18 * 8.0) / 20.0, 1e-9);
    CHECK_NEAR(lowOf(frames, LOW01_PER), (20.0 + 12.0) / 2.0, 1e-9);

    const std::vector<float> fifty(frames.begin(), frames.begin() + 50);
    CHECK_NEAR(lowOf(fifty, LOW1_PER), 20.0, 1e-9);
    CHECK_NEAR(lowOf(fifty, LOW01_PER), 20.0, 1e-9);
    CHECK_NEAR(lowOf({4.0f}, LOW01_PER), 4.0, 1e-9);
}
