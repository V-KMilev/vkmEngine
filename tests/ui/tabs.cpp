// Tabs: a settings screen's pages, one shown at a time, chosen without code.

#include <algorithm>

#include <glm/glm.hpp>

#include "ecs/component/scene/hidden.h"
#include "ecs/component/ui/ui_button.h"
#include "ecs/component/ui/ui_tab.h"

#include "harness/check.h"
#include "harness/screen.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

const glm::vec4 ON(0.9f, 0.7f, 0.3f, 0.5f);

// The fill of the solid drawn over @p rect, or clear when none is.
glm::vec4 fillOver(const UIDrawData& draw, const UIRect& rect) {
    const glm::vec4 corners(rect.pos, rect.pos + rect.size);
    const auto over = std::find_if(draw.quads.begin(), draw.quads.end(), [&](const UIQuad& q) {
        return q.style.x != UI_TEXT_MARK && q.rect == corners;
    });
    return over != draw.quads.end() ? over->top : glm::vec4(0.0f);
}

} // namespace

TEST("a click on a tab shows its page and hides the pages of the tabs beside it, and the chosen tab rests in its color") {
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId canvas = UI::canvas(scene, "Settings");
    const EntityId bar    = screen.box(canvas, topLeft({100.0f, 100.0f}, {900.0f, 60.0f}));
    EntityId tabs[3];
    EntityId pages[3];
    for (int at = 0; at < 3; ++at) {
        pages[at] = screen.box(canvas, topLeft({100.0f, 200.0f}, {900.0f, 600.0f}));
        tabs[at]  = UI::button(scene, bar, topLeft({300.0f * static_cast<float>(at), 0.0f}, {280.0f, 60.0f}), "");
        scene.add(tabs[at], UITab{pages[at], ON});
        setHidden(scene, pages[at], at > 0);
    }
    // A tab of another bar leaves this bar's pages alone, and they leave its page alone.
    const EntityId elsewhere = screen.box(canvas, topLeft({100.0f, 900.0f}, {900.0f, 60.0f}));
    const EntityId ownPage   = screen.box(canvas, topLeft({1100.0f, 200.0f}, {300.0f, 300.0f}));
    const EntityId lone      = UI::button(scene, elsewhere, topLeft({0.0f, 0.0f}, {280.0f, 60.0f}), "");
    scene.add(lone, UITab{ownPage, ON});

    const UIButton normal = scene.get<UIButton>(tabs[1]);
    screen.pointAt({1800.0f, 1000.0f});
    const UIDrawData& first = screen.show();
    CHECK(fillOver(first, screen.rectOf(tabs[0])) == ON);
    CHECK(fillOver(first, screen.rectOf(tabs[1])) == normal.normalColor);

    const size_t clicks = screen.clicks.size();
    screen.click(screen.middleOf(tabs[1]));
    CHECK(isHidden(scene, pages[0]));
    CHECK(!isHidden(scene, pages[1]));
    CHECK(isHidden(scene, pages[2]));
    CHECK(!isHidden(scene, ownPage));
    CHECK(screen.clicks.size() == clicks + 1);

    // Under the pointer it is a button like any other; at rest again, the chosen one.
    const UIDrawData& hovered = screen.show();
    CHECK(fillOver(hovered, screen.rectOf(tabs[1])) == normal.hoverColor);
    screen.pointAt({1800.0f, 1000.0f});
    const UIDrawData& resting = screen.show();
    CHECK(fillOver(resting, screen.rectOf(tabs[1])) == ON);
    CHECK(fillOver(resting, screen.rectOf(tabs[0])) == normal.normalColor);

    // Choosing the chosen tab changes nothing.
    screen.click(screen.middleOf(tabs[1]));
    CHECK(!isHidden(scene, pages[1]));
    CHECK(isHidden(scene, pages[0]));

    setHidden(scene, ownPage, true);
    screen.click(screen.middleOf(lone));
    CHECK(!isHidden(scene, ownPage));
    CHECK(!isHidden(scene, pages[1]));
}
