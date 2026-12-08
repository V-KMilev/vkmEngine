#include "menus.h"

#include <cctype>
#include <cmath>
#include <string>

#include "round.h"
#include "town.h"

using namespace Vkm::Engine;

namespace Town {

namespace {

constexpr std::string_view MAIN  = "Main Menu";
constexpr std::string_view PAUSE = "Pause Menu";
constexpr std::string_view END   = "End Screen";

constexpr GraphicsPreset TIERS[] = {
    GraphicsPreset::Performance,
    GraphicsPreset::Low,
    GraphicsPreset::Medium,
    GraphicsPreset::High,
    GraphicsPreset::Max,
};  ///< The tiers of the quality choice, in its order. Its options are written from this list.

std::string tierName(GraphicsPreset tier) {
    std::string name = Reflect::enumName(tier);
    for (char& c : name) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return name;
}

} // namespace

void Menus::onStart() {
    onClick(part(MAIN, "Play"), [this] { show(MAIN, false); });
    onClick(part(PAUSE, "Resume"), [this] { show(PAUSE, false); });
    onClick(part(END, "Play Again"), [this] { loadScene(project().entryScene); });
    for (const std::string_view menu : {MAIN, PAUSE, END}) onClick(part(menu, "Quit"), [this] { quit(); });

    if (UISlider* slider = scene().tryGet<UISlider>(part(PAUSE, "Volume"))) slider->value = sound().volume();
    onChange(part(PAUSE, "Volume"), [this](float position) { sound().setVolume(position); });

    const EntityId quality = part(PAUSE, "Quality");
    if (UIChoice* choice = scene().tryGet<UIChoice>(quality)) {
        choice->options.clear();
        for (const GraphicsPreset tier : TIERS) {
            if (graphics().quality() == tier) choice->index = static_cast<int>(choice->options.size());
            choice->options.push_back(tierName(tier));
        }
    }
    onChange(quality, [this](float option) { graphics().setQuality(TIERS[std::lround(option)]); });
}

void Menus::onUpdate(float) {
    Round* round = findInScene<Round>();
    if (!round || !round->ended()) return;
    if (UIText* time = scene().tryGet<UIText>(part(END, "Time"))) time->text = clockText(round->seconds());
    const std::string best = "BEST " + clockText(round->best());
    if (UIText* text = scene().tryGet<UIText>(part(END, "Best"))) text->text = best;
    show(END, true);
}

EntityId Menus::part(std::string_view menu, std::string_view name) {
    const EntityId canvas = findNamed(menu);
    return canvas ? HierarchyOperations::findNamed(scene(), canvas, name) : EntityId{};
}

void Menus::show(std::string_view menu, bool shown) {
    setHidden(scene(), findNamed(menu), !shown);
}

} // namespace Town
