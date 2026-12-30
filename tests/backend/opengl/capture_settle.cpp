// When a capture is made and made again (CaptureSettle).

#include <cmath>
#include <cstdint>
#include <optional>

#include "offline/gl_capture_settle.h"

#include "harness/check.h"

using namespace Vkm::Engine;

TEST("a capture never made is due at once, and one made before once what it is made from has changed and then rested for CAPTURE_REST, whatever the frame rate") {
    for (const int rate : {30, 240}) {
        const float frame = 1.0f / static_cast<float>(rate);
        CaptureSettle<uint32_t> settle;
        uint32_t source = 1;
        settle.see(source, frame);
        CHECK(settle.isDue(std::nullopt));
        for (int change = 0; change < 3; ++change) {
            const std::optional<uint32_t> made = source;
            settle.see(++source, frame);
            int frames = 0;
            while (!settle.isDue(made) && frames < 2 * rate) {
                settle.see(source, frame);
                ++frames;
            }
            // Within a frame, as the frames' seconds add up rounded.
            CHECK(std::abs(static_cast<float>(frames) * frame - CAPTURE_REST) <= 1.5f * frame);
            CHECK(!settle.isDue(source));
        }
        // What changes short of its rest each time makes nothing due.
        const std::optional<uint32_t> made = source;
        for (int change = 0; change < 3; ++change) {
            settle.see(++source, frame);
            for (int still = 2; still < rate; ++still) settle.see(source, frame);
            CHECK(!settle.isDue(made));
        }
    }
}
