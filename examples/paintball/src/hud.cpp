#include "hud.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string_view>

#include "base/math/axes.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/component/ui/ui_image.h"
#include "ecs/component/ui/ui_text.h"
#include "resource/resource_manager.h"
#include "system/ui/text_layout.h"
#include "system/ui/ui_fonts.h"

#include "marker.h"
#include "match.h"
#include "range.h"

using namespace Vkm::Engine;

namespace Paintball {

namespace {

constexpr float HIT_SECONDS = 0.5f;   ///< How long the hit mark, and the paint over the eye, take to fade.
constexpr float GO_SECONDS  = 1.0f;   ///< How long GO shows once the countdown ends.
constexpr float ROW_MARK    = 0.12f;  ///< How opaque the bar under this end's row on the scoreboard is.
constexpr float LOW         = 0.25f;  ///< The share of the hopper, or of the hits, left at which its count turns red.

constexpr std::string_view FEED_LINES[] = {"Line 1", "Line 2", "Line 3"};
constexpr std::string_view TICKS[]      = {"Tick 1", "Tick 2", "Tick 3", "Tick 4"};
constexpr std::string_view ROWS[]       = {"Row 1", "Row 2", "Row 3", "Row 4"};

// The name of the player who shoots @p paint: YOU for @p mine, this end's.
std::string nameOf(PaintColor paint, PaintColor mine) {
    return paint == mine ? "YOU" : std::string(Reflect::enumName(paint));
}

void write(Scene& scene, EntityId part, std::string_view words, const glm::vec4& color) {
    setText(scene, part, words);
    if (UIText* text = scene.tryGet<UIText>(part)) text->color = color;
}

// How wide the words of @p text are drawn, in the canvas's reference pixels.
float widthOf(const ResourceManager& resources, const UIText& text) {
    const FontAsset* font = resources.tryGet(uiFont(resources, text.font));
    return font ? measureText(*font, text.text, text.pixelSize, text.capitals) : 0.0f;
}

// A player's name and points, as YOU 4.
std::string tally(const Player& player, PaintColor mine) {
    return nameOf(player.paint, mine) + " " + std::to_string(player.points);
}

// The color of a count with @p share of its whole left.
glm::vec4 countColor(const Palette& palette, float share) {
    return share <= LOW ? shownColor(palette, PaintColor::Red) : glm::vec4(1.0f);
}

void fill(Scene& scene, EntityId bar, float share, const glm::vec4& color) {
    const EntityId part = HierarchyOperations::findNamed(scene, bar, "Fill");
    if (UIElement* element = scene.tryGet<UIElement>(part)) element->relativeSize.x = std::clamp(share, 0.0f, 1.0f);
    if (UIImage* image = scene.tryGet<UIImage>(part)) image->color = color;
}

} // namespace

void Hud::onUpdate(float dt) {
    m_hit    = std::max(0.0f, m_hit - dt / HIT_SECONDS);
    m_struck = std::max(0.0f, m_struck - dt / HIT_SECONDS);
    const EntityId me = net().localEntity();
    const Player* mine = tryGet<Player>(me);
    const Ammo* ammo = tryGet<Ammo>(me);
    const Marker* marker = findBehavior<Marker>(me);
    const Match* match = findInScene<Match>();
    const Round* round = match ? tryGet<Round>(match->entity()) : nullptr;
    const bool won    = round && round->phase == Phase::Won;
    const bool scores = round && mine && marker && !net().isOffline() && (won || held("Scores"));
    setHidden(findPart("Scores"), !scores);
    setHidden(findPart("Game"), scores);
    // A lost game leaves its round as it was, won or not.
    setHidden(findPart("Music"), !won || !mine);
    if (!mine || !ammo || !marker) return;

    const Palette& palette = marker->palette;
    showPaint(*mine, *marker, *ammo);
    showFeed(mine->paint, palette);
    showPainted(*mine, palette);
    setText(findPart("Protected"), mine->state == PlayerState::Protected ? "PROTECTED" : "");
    if (scores) showScores(*mine, palette, *match, *round);
    setHidden(findPart("Best"), !net().isOffline());
    setHidden(findPart("Hits Left"), net().isOffline());
    if (net().isOffline()) {
        Range* range = findInScene<Range>();
        if (!range) return;
        const glm::vec4 own = shownColor(palette, mine->paint);
        write(scene(), findPart("Own Score"), "TARGETS " + outOf(range->hits(), range->targets()), own);
        setText(findPart("Clock"), clockText(range->secondsLeft()));
        setText(findPart("Best"), range->best() > 0 ? "BEST " + std::to_string(range->best()) : "");
    } else if (round) {
        showRound(*mine, palette, *match, *round);
    }
}

void Hud::showPaint(const Player& mine, const Marker& marker, const Ammo& ammo) {
    // The server's word that a ball counted, once it got there. The Marker plays its sound.
    if (m_hits.rise(mine.hits) > 0) m_hit = 1.0f;
    if (UIElement* hit = tryGet<UIElement>(findPart("Hit"))) hit->opacity = m_hit;
    showAim(shownColor(marker.palette, mine.paint));

    const float share     = static_cast<float>(ammo.hopper) / static_cast<float>(marker.hopperHolds);
    const glm::vec4 color = countColor(marker.palette, share);
    const bool reloading  = ammo.reloadEnds > 0.0;
    write(scene(), findPart("Ammo"), std::to_string(ammo.hopper), color);
    setText(findPart("Spare"), "/ " + std::to_string(ammo.pods));
    std::string prompt = ammo.hopper == 0 && ammo.pods == 0 ? "OUT OF PAINT" : "";
    if (share <= LOW && ammo.pods > 0) prompt = input().keyName("Reload") + "  RELOAD";
    setText(findPart("Prompt"), reloading ? "RELOADING" : prompt);

    // The bar under the count: the hopper's fill, and while a reload runs, how far it has come.
    const float left   = static_cast<float>(ammo.reloadEnds - worldTime());
    const bool pouring = reloading && marker.reloadTime > 0.0f;
    fill(scene(), findPart("Hopper"), pouring ? 1.0f - left / marker.reloadTime : share, reloading ? glm::vec4(1.0f) : color);
}

void Hud::showAim(const glm::vec4& own) {
    const EntityId  aim   = findPart("Crosshair");
    const Crosshair style = static_cast<Crosshair>(std::lround(choice("Crosshair")));
    const auto part = [&](std::string_view name, bool shown) {
        const EntityId found = findPart(aim, name);
        setHidden(found, !shown);
        return tryGet<UIImage>(found);
    };
    const bool ticks  = style == Crosshair::Ticks || style == Crosshair::TicksAndDot;
    const bool dotted = style == Crosshair::Dot || style == Crosshair::TicksAndDot;
    for (const std::string_view tick : TICKS) {
        if (UIImage* image = part(tick, ticks)) image->color = own;
    }
    if (UIImage* dot = part("Dot", dotted)) dot->color = own;
    // The ring is its edge alone: its paint is the edge's, and its shadow stays dark.
    if (UIImage* ring = part("Ring", style == Crosshair::Ring)) ring->shape.borderColor = own;
    part("Ring Shadow", style == Crosshair::Ring);
}

void Hud::showRound(const Player& mine, const Palette& palette, const Match& match, const Round& round) {
    // The best of the others: the one to catch, or the one catching up; nobody at no points.
    const Player* rival = nullptr;
    scene().forEach<Player>([&](EntityId, Player& player) {
        if (&player != &mine && player.points > (rival ? rival->points : 0)) rival = &player;
    });
    write(scene(), findPart("Own Score"), tally(mine, mine.paint), shownColor(palette, mine.paint));
    setText(findPart("Clock"), round.phase == Phase::Play ? clockText(match.secondsLeft()) : "");
    const PaintColor leader = rival ? rival->paint : mine.paint;
    write(scene(), findPart("Leader"), rival ? tally(*rival, mine.paint) : "", shownColor(palette, leader));

    const EntityId hits = findPart("Hits Left");
    const int left = std::max(0, match.hitsToOut - static_cast<int>(mine.taken));
    const float share = static_cast<float>(left) / static_cast<float>(match.hitsToOut);
    const glm::vec4 color = countColor(palette, share);
    write(scene(), findPart(hits, "Count"), std::to_string(left), color);
    fill(scene(), findPart(hits, "Bar"), share, color);

    // 3, 2, 1, then GO: nobody moves until GO (Match::live).
    const bool counting = round.phase == Phase::Countdown;
    const bool go       = round.phase == Phase::Play && match.secondsLeft() > match.roundLength - GO_SECONDS;
    const std::string banner = counting ? std::to_string(wholeSeconds(match.secondsLeft())) : go ? "GO" : "";
    setText(findPart("Banner"), banner);
}

void Hud::showScores(const Player& mine, const Palette& palette, const Match& match, const Round& round) {
    const EntityId board = findPart("Scores");
    const bool won = round.phase == Phase::Won;
    const char* wins = !round.tied && round.winner == mine.paint ? " WIN THE ROUND" : " WINS THE ROUND";
    const int next = wholeSeconds(match.secondsLeft());
    const std::string named = round.tied ? "NOBODY" : nameOf(round.winner, mine.paint);
    const glm::vec4 titleColor = won && !round.tied ? shownColor(palette, round.winner) : glm::vec4(1.0f);
    write(scene(), findPart(board, "Title"), won ? named + wins : "SCORES", titleColor);
    setText(findPart(board, "Next"), won ? "NEXT ROUND IN " + std::to_string(next) : "");
    setText(findPart(board, "Hint"), input().keyName("Scores") + "  SCORES");

    std::array<const Player*, std::size(ROWS)> players{};
    size_t seated = 0;
    scene().forEach<Player>([&](EntityId, Player& player) {
        if (seated < players.size()) players[seated++] = &player;
    });
    // Most points first, the empty rows last.
    std::sort(players.begin(), players.end(), [](const Player* a, const Player* b) {
        return a && (!b || a->points > b->points);
    });
    for (size_t n = 0; n < players.size(); ++n) {
        const EntityId row = findPart(ROWS[n]);
        setHidden(row, !players[n]);
        if (!players[n]) continue;
        const Player& player = *players[n];
        if (UIImage* bar = tryGet<UIImage>(row)) bar->color.w = &player == &mine ? ROW_MARK : 0.0f;
        const PaintColor paint = player.paint;
        write(scene(), findPart(row, "Name"), nameOf(paint, mine.paint), shownColor(palette, paint));
        setText(findPart(row, "Points"), std::to_string(player.points));
        setText(findPart(row, "Outs"), std::to_string(player.outs));
        setText(findPart(row, "Rounds"), std::to_string(player.roundWins));
    }
}

void Hud::showFeed(PaintColor own, const Palette& palette) {
    const double now = worldTime();
    scene().forEach<Player>([&](EntityId id, Player& player) {
        if (m_outs[id.slot()].rise(player.outs) == 0) return;
        std::copy_backward(m_feed.begin(), std::prev(m_feed.end()), m_feed.end());
        m_feed.front() = {player.paintedBy, player.paint, own, now + feedSeconds};
    });
    // Newer lines end later, so the lines shown are always the first.
    for (size_t n = 0; n < m_feed.size(); ++n) {
        const EntityId line  = findPart(FEED_LINES[n]);
        const FeedLine& said = m_feed[n];
        setHidden(line, said.until <= now);
        const EntityId last = findPart(line, "Victim");
        write(scene(), findPart(line, "Shooter"), nameOf(said.shooter, said.own), shownColor(palette, said.shooter));
        write(scene(), last, nameOf(said.victim, said.own), shownColor(palette, said.victim));
        // PAINTED, and the shooter's name on it, ends where the victim's name starts, so each line ends at the edge.
        const UIText* words = tryGet<UIText>(last);
        UIElement* before   = tryGet<UIElement>(findPart(line, "Painted"));
        if (words && before) before->position.x = -widthOf(resources(), *words);
    }
}

void Hud::showPainted(const Player& mine, const Palette& palette) {
    const bool out = mine.state == PlayerState::Out;
    const glm::vec4 by = shownColor(palette, mine.paintedBy);
    const EntityId paint = findPart("Paint");
    if (m_taken.rise(mine.taken) > 0) {
        m_struck = 1.0f;
        // On the side the ball came from: where the shooter stands now.
        const glm::vec3 eye = worldPosition(camera());
        glm::vec3 from = eye;
        scene().forEach<Player>([&](EntityId id, Player& player) {
            if (player.paint == mine.paintedBy) from = worldPosition(id);
        });
        const bool left = glm::dot(worldRotation(camera()) * Math::WORLD_RIGHT, from - eye) < 0.0f;
        if (UIElement* side = tryGet<UIElement>(paint)) side->anchor.x = left ? 0.0f : 1.0f;
        if (UIImage* splat = tryGet<UIImage>(paint)) splat->color = by;
    }
    // The paint fades, but stays while the player is out.
    if (UIElement* over = tryGet<UIElement>(paint)) over->opacity = out ? 1.0f : m_struck;
    setHidden(findPart("Out"), !out);
    if (!out) return;
    const float back = static_cast<float>(mine.stateEnds - worldTime());
    write(scene(), findPart("By"), "PAINTED BY " + nameOf(mine.paintedBy, mine.paint), by);
    setText(findPart("Back In"), "BACK IN " + std::to_string(wholeSeconds(back)));
}

} // namespace Paintball
