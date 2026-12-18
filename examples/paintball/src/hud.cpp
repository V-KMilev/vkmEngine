#include "hud.h"

#include <cctype>
#include <string>

#include "marker.h"
#include "match.h"
#include "paint.h"

using namespace Vkm::Engine;

namespace Paintball {

namespace {

std::string nameOf(PaintColor color) {
    std::string name = Reflect::enumName(color);
    for (char& c : name) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return name;
}

void show(UIText* line, std::string words, const glm::vec4& color) {
    if (!line) return;
    line->text  = std::move(words);
    line->color = color;
}

} // namespace

void Hud::onStart() {
    // The menu shows and pauses by itself (UICanvas::toggleAction).
    const EntityId menu = findNamed("Pause Menu");
    onClick(findNamed("Resume"), [this, menu] { setHidden(scene(), menu, true); });
    onClick(findNamed("Quit"), [this] { quit(); });
}

void Hud::onUpdate(float) {
    const EntityId me = net().localEntity();
    Marker* marker = findBehavior<Marker>(me);
    Match* match = findInScene<Match>();
    const Score* score = scene().tryGet<Score>(me);
    const Paint* paint = scene().tryGet<Paint>(me);
    if (!marker || !match || !score || !paint) return;

    const glm::vec4 own = marker->colorOf(paint->color);
    if (UIText* cross = line("Crosshair")) cross->color = own;
    if (UIText* goal = line("Goal")) goal->text = "FIRST TO " + std::to_string(match->hitsToWin);
    show(line("Own Score"), "YOU " + std::to_string(score->hits), own);

    const EntityId leader = match->leader();
    const Paint*   lead   = scene().tryGet<Paint>(leader);
    if (!lead) {
        show(line("Leader"), "", own);
        show(line("Banner"), "", own);
        return;
    }
    const glm::vec4 theirs = marker->colorOf(lead->color);
    show(line("Leader"), nameOf(lead->color) + " " + std::to_string(scene().get<Score>(leader).hits), theirs);
    show(line("Banner"), match->winner() ? nameOf(lead->color) + " WINS" : "", theirs);
}

UIText* Hud::line(std::string_view part) {
    return scene().tryGet<UIText>(findPart(part));
}

} // namespace Paintball
