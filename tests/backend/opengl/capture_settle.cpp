// When what a capture is made from has settled, so the capture is made again (CaptureSettle).

#include <cmath>
#include <cstdint>

#include "offline/gl_capture_settle.h"

#include "harness/check.h"

using namespace Vkm::Engine;

TEST("what a capture is made from has settled CAPTURE_REST after its last change, whatever the frame rate, and each change begins the rest again") {
    for (const int rate : {30, 240}) {
        const float frame = 1.0f / static_cast<float>(rate);
        CaptureSettle<uint32_t> settle;
        uint32_t source = 0;
        for (int change = 0; change < 3; ++change) {
            settle.see(++source, frame);
            int frames = 0;
            while (!settle.settled() && frames < 2 * rate) {
                settle.see(source, frame);
                ++frames;
            }
            // Within a frame, as the frames' seconds add up rounded.
            CHECK(std::abs(static_cast<float>(frames) * frame - CAPTURE_REST) <= 1.5f * frame);
            CHECK(settle.last() == source);
        }
        // One changed short of its rest each time never settles.
        for (int change = 0; change < 3; ++change) {
            settle.see(++source, frame);
            for (int still = 2; still < rate; ++still) settle.see(source, frame);
            CHECK(!settle.settled());
        }
    }
}
