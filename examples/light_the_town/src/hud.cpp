#include "hud.h"

#include <cmath>
#include <optional>
#include <string>

#include "ecs/component/light/light.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/component/ui/ui_image.h"
#include "ecs/component/ui/ui_text.h"

#include "flame.h"
#include "lamp.h"
#include "round.h"
#include "town.h"
#include "walker.h"
#include "wind.h"

using namespace Vkm::Engine;

namespace Town {

namespace {

constexpr float PULSES  = 2.0f;  ///< Times a second the flame meter pulses while it warns
constexpr float DIMMEST = 0.4f;  ///< The flame meter's opacity at the low of a pulse

} // namespace

void Hud::onStart() {
    input().setCursorMode(Vkm::Platform::CursorMode::Disabled);
    if (const UIText* label = tryGet<UIText>(findPart("Flame Label"))) m_burning = label->color;
    const EntityId marks = findPart("Marks");
    forEachBehavior<Lamp>([&](EntityId lamp, Lamp& found) {
        if (found.kind != LampKind::Lamp) return;
        const EntityId light = findPartWith<Light>(lamp);
        m_marks.push_back(Mark{lamp, light ? light : lamp, instantiate(mark, Transform{}, marks)});
    });
    subscribe([this](const Split& split) {
        setText(findPart("Split"), gapText(split.seconds));
        UIText* text = tryGet<UIText>(findPart("Split"));
        if (text) text->color = split.seconds < 0.0f ? ahead : warning;
        m_splitLeft = splitSeconds;
    });
    subscribe([this](const LevelLit& lit) {
        const Round* round = findInScene<Round>();
        setText(findPart("Banner"), litText(round ? round->title : std::string()));
        setText(findPart("Result"), joined({clockText(lit.seconds), medalText(lit.medal)}));
        m_bannerLeft = bannerSeconds;
    });
}

void Hud::onUpdate(float dt) {
    m_splitLeft  -= dt;
    m_bannerLeft -= dt;
}

void Hud::onRealtimeUpdate(float) {
    // Written behind a menu too, so the frame that closes it shows the level's own numbers.
    const Round* round = findInScene<Round>();
    if (!round) return;
    setText(findPart("Lamps"), "LAMPS " + outOf(round->lit(), round->lamps()));
    setText(findPart("Lanterns"), "LANTERNS " + outOf(round->lanternsLit(), round->lanterns()));
    show("Lanterns", round->lanterns() > 0);
    setText(findPart("Clock"), clockText(round->seconds()));
    show("Split", m_splitLeft > 0.0f);
    show("Banner", m_bannerLeft > 0.0f);
    // The time to beat, under the clock while no split shows.
    const Result best = round->best();
    setText(findPart("Best"), "BEST " + clockText(best.seconds));
    show("Best", best.seconds > 0.0f && m_splitLeft <= 0.0f);

    const Wind* wind = findInScene<Wind>();
    show("Wind", wind && wind->warned() && m_bannerLeft <= 0.0f);
    Walker* walker     = findInScene<Walker>();
    const Flame* flame = findInScene<Flame>();
    show("Prompt", walker && walker->lampInReach());
    const bool burning = flame && flame->left() > 0.0f;
    setText(findPart("Prompt"), burning ? input().keyName("Use") + "  LIGHT" : "NO FLAME");

    // The flame meter shows what is left, and pulses in the warning's color when it runs low.
    if (flame) {
        const bool warns   = flame->left() < lowSeconds;
        const glm::vec4 is = warns ? warning : m_burning;
        setText(findPart("Flame Left"), std::to_string(static_cast<int>(std::ceil(flame->left()))));
        for (const std::string_view part : {"Flame Label", "Flame Left"}) {
            if (UIText* label = tryGet<UIText>(findPart(part))) label->color = is;
        }
        const EntityId fill = findPart("Fill");
        if (UIImage* image = tryGet<UIImage>(fill)) image->color = is;
        const float left = flame->left() / flame->seconds;
        if (UIElement* bar = tryGet<UIElement>(fill)) bar->relativeSize.x = left;
        const float turn = static_cast<float>(worldTime()) * PULSES * glm::two_pi<float>();
        const float wave = 0.5f + 0.5f * std::cos(turn);
        if (UIElement* meter = tryGet<UIElement>(findPart("Flame"))) {
            meter->opacity = warns ? glm::mix(DIMMEST, 1.0f, wave) : 1.0f;
        }
    }

    // A mark over each lamp still to light, where it stands on the screen.
    const UICanvas*  canvas = tryGet<UICanvas>();
    const ScreenView view   = screen();
    for (const Mark& one : m_marks) {
        const Lamp* lamp = findBehavior<Lamp>(one.lamp);
        std::optional<glm::vec2> at;
        if (canvas && lamp && !lamp->lit()) at = view.toCanvas(worldPosition(one.light), *canvas);
        setHidden(one.mark, !at);
        UIElement* element = tryGet<UIElement>(one.mark);
        if (element && at) element->position = *at;
    }
}

void Hud::show(std::string_view part, bool shown) {
    setHidden(findPart(part), !shown);
}

} // namespace Town
