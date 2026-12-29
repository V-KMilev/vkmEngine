#include "menus.h"

#include <vector>

#include "ecs/component/scene/hidden.h"
#include "ecs/component/ui/ui_button.h"
#include "ecs/component/ui/ui_text.h"

#include "round.h"
#include "town.h"

using namespace Vkm::Engine;

namespace Town {

namespace {

constexpr std::string_view MAIN     = "Main Menu";
constexpr std::string_view LEVELS   = "Levels";
constexpr std::string_view SETTINGS = "Settings";
constexpr std::string_view PAUSE    = "Pause Menu";
constexpr std::string_view END      = "End Screen";

constexpr const char* UNSET      = "\u2013";                                          ///< A best not yet set
constexpr const char* TOWN_MEDAL = "The town takes the lowest of its levels' medals";  ///< What LEVELS says of the town, which has no times of its own.

// A level's row in the bests, on LEVELS and on the end screen: Level 1 for the town's first.
std::string levelRow(size_t at) {
    return "Level " + std::to_string(at + 1);
}

} // namespace

void Menus::onStart() {
    subscribe([this](const UIClickEvent&) { playFlatSound(click); });

    const EntityId home      = findPart(MAIN);
    const EntityId levelMenu = findPart(LEVELS);
    const EntityId settings  = findPart(SETTINGS);
    const EntityId pause     = findPart(PAUSE);
    const EntityId endScreen = findPart(END);
    onClick(findPart(home, "Play"), [this] { play(0, false); });
    onClick(findPart(home, "Levels"), [this] { openOver(LEVELS); });
    onClick(findPart(home, "Settings"), [this] { openOver(SETTINGS); });
    for (size_t at = 0; at < levels.size(); ++at) {
        onClick(findPart(levelMenu, levelRow(at)), [this, at] { play(at, true); });
    }
    onClick(findPart(levelMenu, "Town"), [this] { play(0, false); });
    onClick(findPart(pause, "Resume"), [this, pause] { closeMenu(pause); });
    onClick(findPart(pause, "Restart Level"), [this] {
        if (Round* round = findInScene<Round>()) round->restart();
    });
    onClick(findPart(pause, "Settings"), [this] { openOver(SETTINGS); });
    onClick(findPart(endScreen, "Play Again"), [this] {
        if (Round* round = findInScene<Round>()) round->again();
    });
    for (const EntityId menu : {pause, endScreen}) {
        onClick(findPart(menu, "Main Menu"), [this] { loadScene(project().entryScene); });
    }
    for (const EntityId menu : {home, pause}) onClick(findPart(menu, "Quit"), [this] { quit(); });
    for (const EntityId menu : {levelMenu, settings}) {
        onClick(findPart(menu, "Back"), [this, menu] { closeMenu(menu); });
    }
    subscribe([this](const LevelLit&) {
        after(endAfter, [this] {
            const Round* round = findInScene<Round>();
            if (!round || !round->ended()) return;
            if (EndView* view = findInScene<EndView>()) view->show();
            openOver(END);
        });
    });
}

void Menus::onRealtimeUpdate(float) {
    const Round* round = findInScene<Round>();
    if (!round) return;
    // A level opens under the main menu, still from its first frame; a run carried into it closes it.
    if (shown(MAIN) && !round->fresh()) setHidden(findPart(MAIN), true);
    // Written while they show: the main menu and the pause show without the game's call, from the start, on Back and on the toggleAction, and LEVELS follows the pointer.
    for (const std::string_view menu : {MAIN, LEVELS, PAUSE}) {
        if (shown(menu)) fill(menu);
    }
}

void Menus::openOver(std::string_view menu) {
    openMenu(findPart(menu));
    fill(menu);
}

void Menus::fill(std::string_view menu) {
    const Round* round = findInScene<Round>();
    if (!round) return;
    const EntityId canvas = findPart(menu);
    if (menu == MAIN || menu == LEVELS) {
        for (size_t at = 0; at < levels.size(); ++at) {
            const EntityId row = findPart(canvas, levelRow(at));
            setText(findPart(row, "Label"), levels[at].title);
            showResult(row, round->best(levels[at].title));
        }
        showResult(findPart(canvas, "Town"), round->best());
    }
    if (menu == LEVELS) {
        const auto pointedAt = [&](std::string_view row) {
            const UIButton* button = tryGet<UIButton>(findPart(canvas, row));
            return button && (button->state == UIButton::State::Hover || button->state == UIButton::State::Pressed);
        };
        // Of the level under the pointer, else of the one that is open.
        const Level* level = &round->level();
        for (size_t at = 0; at < levels.size(); ++at) {
            if (pointedAt(levelRow(at))) level = &levels[at];
        }
        const std::string times = joined({level->title, medalTimes(*level)});
        setText(findPart(canvas, "Medal Times"), pointedAt("Town") ? TOWN_MEDAL : times);
    }
    if (menu == PAUSE) {
        const Result best = round->best(round->title);
        const auto value = [&](std::string_view row, const std::string& words) {
            setText(findPart(findPart(canvas, row), "Value"), words);
        };
        setText(findPart(canvas, "Head"), round->title);
        value("Time", clockText(round->levelSeconds()));
        value("Lamps", outOf(round->lit(), round->lamps()));
        value("Lanterns", outOf(round->lanternsLit(), round->lanterns()));
        value("Best", best.seconds > 0.0f ? clockText(best.seconds) : UNSET);
        setText(findPart(canvas, "Medal Times"), medalTimes(round->level()));
    }
    if (menu == END) {
        const Result run    = round->total();
        const Result best   = round->best();
        const bool   beaten = best.seconds <= 0.0f || run.seconds < best.seconds;
        if (round->alone()) setText(findPart(canvas, "Title"), litText(round->title));
        setText(findPart(canvas, "Time"), clockText(run.seconds));
        const std::string gap = best.seconds > 0.0f ? "  " + gapText(run.seconds - best.seconds) : "";
        setText(findPart(canvas, "New Best"), "NEW BEST" + gap);
        setText(findPart(canvas, "Best"), "BEST " + clockText(best.seconds));
        setHidden(findPart(canvas, "New Best"), !beaten);
        setHidden(findPart(canvas, "Best"), beaten);
        const std::vector<Result>& played = round->levels();
        for (size_t at = 0; at < levels.size(); ++at) {
            const EntityId row = findPart(canvas, levelRow(at));
            setHidden(row, at >= played.size());
            if (at >= played.size()) continue;
            setText(findPart(row, "Name"), played[at].title);
            showResult(row, played[at]);
        }
    }
}

void Menus::play(size_t at, bool alone) {
    Round* round = findInScene<Round>();
    if (!round || at >= levels.size()) return;
    round->play(round->title == levels[at].title ? std::string() : levels[at].scene, alone);
    setHidden(topMenu(), true);
}

void Menus::showResult(EntityId row, const Result& result) {
    const bool set = result.seconds > 0.0f;
    setText(findPart(row, "Time"), set ? clockText(result.seconds) : UNSET);
    const EntityId medal = findPart(row, "Medal");
    setText(medal, medalText(result.medal));
    glm::vec4 color = result.medal == Medal::Gold ? gold : bronze;
    if (result.medal == Medal::Silver) color = silver;
    if (UIText* text = tryGet<UIText>(medal)) text->color = color;
    setText(findPart(row, "Lanterns"), set ? outOf(result.lanterns, result.of) : "");
}

std::string Menus::medalTimes(const Level& level) {
    return joined({
        medalText(Medal::Gold) + " " + clockText(level.gold),
        medalText(Medal::Silver) + " " + clockText(level.silver),
        medalText(Medal::Bronze) + " " + clockText(level.bronze),
    });
}

bool Menus::shown(std::string_view menu) {
    const EntityId canvas = findPart(menu);
    return canvas && !has<Hidden>(canvas);
}

void EndView::show() {
    setCamera(entity());
}

} // namespace Town
