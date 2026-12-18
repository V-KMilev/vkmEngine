// How often a pass laid out in the eye's view is worked out while the eye holds still (GLRateCap).

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "pass/light/gl_rate_cap.h"

#include "harness/check.h"

using namespace Vkm::Engine;

TEST("a pass laid out in the eye's view is worked out at most MAX_RATE times a second while the eye holds still") {
    const glm::mat4 eye   = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -2.0f, -5.0f));
    constexpr float FRAME = 1.0f / 1000.0f;
    constexpr bool HELD   = true;
    constexpr int FRAMES  = 1000;

    // A second of still frames: the first is due as the eye moved to it, then as many as the cap allows.
    GLRateCap cap(0.0f);
    int worked = 0;
    for (int frame = 0; frame < FRAMES; ++frame) worked += cap.due(eye, FRAME, HELD) ? 1 : 0;
    CHECK(worked >= static_cast<int>(GLRateCap::MAX_RATE * 0.9f));
    CHECK(worked <= static_cast<int>(GLRateCap::MAX_RATE) + 1);

    // A frame of no time, and a pass holding nothing to read again, each work it out.
    CHECK(cap.due(eye, 0.0f, HELD));
    CHECK(cap.due(eye, FRAME, false));

    int moving = 0;
    for (int frame = 1; frame <= 10; ++frame) {
        const float turn = 0.01f * static_cast<float>(frame);
        moving += cap.due(glm::rotate(eye, turn, glm::vec3(0.0f, 1.0f, 0.0f)), FRAME, HELD) ? 1 : 0;
    }
    CHECK(moving == 10);
}

TEST("a rate cap half a draw out of step with another is worked out on other frames") {
    const glm::mat4 moved = glm::translate(glm::mat4(1.0f), glm::vec3(1.0f, 0.0f, 0.0f));
    const glm::mat4 eye   = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, -5.0f));
    constexpr float FRAME = 0.3f / GLRateCap::MAX_RATE;  // three tenths of a draw a frame
    constexpr bool  HELD  = true;

    // After a move, one owing nothing is due on the fourth still frame, one owing half a draw on the second.
    GLRateCap gtao(0.0f);
    GLRateCap fog(0.5f);
    gtao.due(moved, FRAME, HELD);
    fog.due(moved, FRAME, HELD);
    CHECK(gtao.due(eye, FRAME, HELD));
    CHECK(fog.due(eye, FRAME, HELD));
    int gtaoDue = 0;
    int fogDue  = 0;
    for (int frame = 1; frame <= 4; ++frame) {
        if (gtao.due(eye, FRAME, HELD) && gtaoDue == 0) gtaoDue = frame;
        if (fog.due(eye, FRAME, HELD) && fogDue == 0) fogDue = frame;
    }
    CHECK(gtaoDue == 4);
    CHECK(fogDue == 2);
}
