#include "hud.h"

#include <string>

#include "round.h"
#include "town.h"
#include "walker.h"

using namespace Vkm::Engine;

namespace Town {

void Hud::onStart() {
    subscribe([this](const LampLit&) {
        Round* round = findInScene<Round>();
        if (!round || round->banner.empty() || round->lit() < round->lamps()) return;
        if (UIText* banner = line("Banner")) banner->text = round->banner;
        show("Banner", true);
        after(bannerSeconds, [this] { show("Banner", false); });
    });
}

void Hud::onUpdate(float) {
    Round* round = findInScene<Round>();
    if (!round) return;
    const std::string lamps = std::to_string(round->lit()) + " / " + std::to_string(round->lamps());
    if (UIText* count = line("Lamps")) count->text = "LAMPS " + lamps;
    if (UIText* clock = line("Clock")) clock->text = clockText(round->seconds());
    Walker* walker = findInScene<Walker>();
    show("Prompt", walker && walker->lampInReach());
}

UIText* Hud::line(std::string_view part) {
    return scene().tryGet<UIText>(findPart(part));
}

void Hud::show(std::string_view part, bool shown) {
    setHidden(scene(), findPart(part), !shown);
}

} // namespace Town
