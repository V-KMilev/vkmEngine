#include "menus.h"

#include <string>

#include "ecs/component/ui/ui_button.h"
#include "ecs/component/ui/ui_text.h"
#include "net/wire/protocol.h"

#include "hud.h"
#include "marker.h"
#include "match.h"
#include "paint.h"
#include "range.h"

using namespace Vkm::Engine;

namespace Paintball {

namespace {

constexpr std::string_view MAIN     = "Main Menu";
constexpr std::string_view PLAY     = "Play";
constexpr std::string_view PAUSE    = "Pause Menu";
constexpr std::string_view SETTINGS = "Settings Screen";
constexpr std::string_view LOST     = "Lost Screen";

constexpr std::string_view SCREENS[] = {MAIN, PLAY, SETTINGS, LOST};

constexpr float WORN = 0.35f;  ///< How opaque the name of a paint another player wears is.

constexpr const char* UNSET = "\u2013";  ///< A best not yet set, a number not yet known

std::string whyGone(GameNet net) {
    const NetEnd end = net.ending();
    if (end == NetEnd::Refused && net.refusal() == NetRefusal::Full) return "THE YARD IS FULL";
    if (end == NetEnd::Refused && net.refusal() == NetRefusal::Mismatch) return "ANOTHER VERSION";
    if (end == NetEnd::Refused) return toString(net.refusal());
    const bool gone = end == NetEnd::ServerClosed || end == NetEnd::ServerSilent
        || end == NetEnd::ServerEnded;
    return gone ? "THE SERVER IS GONE" : toString(end);
}

} // namespace

void Menus::onStart() {
    subscribe([this](const UIClickEvent&) { playFlatSound(click); });

    const EntityId home     = findPart(MAIN);
    const EntityId pause    = findPart(PAUSE);
    const EntityId settings = findPart(SETTINGS);
    onClick(findPart(home, "Practice"), [this, home] {
        // A game still being joined would take the targets into its yard.
        if (net().role() != NetRole::Client || net().isPlaying()) {
            practise();
            return;
        }
        setText(findPart(home, "Host Note"), "STILL JOINING");
        setText(findPart(home, "Join Note"), "STILL JOINING");
    });
    onClick(findPart(home, "Host"), [this, home] {
        const bool hosting = net().host(project().netPort);
        setText(findPart(home, "Host Note"), hosting ? "STARTING THE SERVER" : whyGone(net()));
    });
    onClick(findPart(home, "Join"), [this, home] {
        setHidden(findPart(home, "Join Row"), false);
        focusField(findPart(home, "Address"));
    });
    onSubmit(findPart(home, "Address"), [this, home](const std::string& address) {
        const bool joining = net().connect(address, project().netPort);
        setText(findPart(home, "Join Note"), joining ? "JOINING " + address : whyGone(net()));
    });

    onClick(findPart(pause, "Resume"), [this, pause] { closeMenu(pause); });
    for (const PaintColor paint : PAINTS) {
        onClick(findPart(pause, Reflect::enumName(paint)), [this, paint] { net().send(AskPaint{paint}); });
    }
    onClick(findPart(pause, "Restart"), [this] { practise(); });
    onClick(findPart(pause, "Leave"), [this] { loadScene(project().entryScene); });

    for (const EntityId from : {home, pause}) {
        onClick(findPart(from, "Settings"), [this, settings] { openMenu(settings); });
        onClick(findPart(from, "Quit"), [this] { quit(); });
    }
    // Back to the menu it was opened over, as Menu goes (UICanvas::backAction).
    onClick(findPart(settings, "Back"), [this, settings] { closeMenu(settings); });
    onClick(findPart(findPart(LOST), "Main Menu"), [this] {
        net().isDisconnected() ? loadScene(project().entryScene) : open(MAIN);
    });
}

void Menus::onUpdate(float) {
    // A practice run that ends shows its count over the pause menu, with RESTART.
    Range* range = findInScene<Range>();
    if (!range) return;
    if (m_practising && !range->running()) {
        const EntityId pause = findPart(PAUSE);
        setText(findPart(pause, "Title"), "TARGETS " + outOf(range->hits(), range->targets()));
        setHidden(pause, false);
    }
    m_practising = range->running();
}

void Menus::onRealtimeUpdate(float) {
    // Online the yard is the server's: there is no menu to wait in. A join to the yard loaded here keeps this world.
    if (net().isPlaying() && !isHidden(findPart(MAIN))) open(PLAY);
    if (net().isDisconnected() && isHidden(findPart(LOST))) {
        setText(findPart(findPart(LOST), "Words"), whyGone(net()));
        open(LOST);
    }
    if (!isHidden(findPart(PAUSE))) showPause();
    const Range* range = findInScene<Range>();
    if (!range) return;
    const EntityId best = findPart(findPart(MAIN), "Best");
    setHidden(best, range->best() == 0);
    setText(findPart(best, "Value"), outOf(range->best(), range->targets()));
}

void Menus::open(std::string_view screen) {
    for (const std::string_view each : SCREENS) setHidden(findPart(each), each != screen);
}

void Menus::practise() {
    if (Range* range = findInScene<Range>()) range->start();
    const EntityId pause = findPart(PAUSE);
    setText(findPart(pause, "Title"), "PAUSED");
    setHidden(pause, true);
    open(PLAY);
}

void Menus::showPause() {
    const EntityId pause = findPart(PAUSE);
    setHidden(findPart(pause, "Restart"), !net().isOffline());
    setHidden(findPart(pause, "Leave"), net().isOffline());
    showStatus();
    // A paint another player wears is dimmed and takes no click.
    const EntityId me     = net().localEntity();
    const Player*  mine   = tryGet<Player>(me);
    const Marker*  marker = findBehavior<Marker>(me);
    if (!mine || !marker) return;
    for (const PaintColor paint : PAINTS) {
        const EntityId button = findPart(pause, Reflect::enumName(paint));
        const bool free = paint == mine->paint || !isWorn(scene(), paint);
        get<UIButton>(button).interactable = free;
        get<UIText>(button).color          = shownColor(marker->palette, paint, free ? 1.0f : WORN);
    }
}

void Menus::showStatus() {
    // The card holds practice's group and a match's; the one that fits shows, and its values are written.
    const EntityId status   = findPart(findPart(PAUSE), "Status");
    const EntityId practice = findPart(status, "Practice");
    const EntityId round    = findPart(status, "Round");
    const bool offline = net().isOffline();
    setHidden(practice, !offline);
    setHidden(round, offline);
    const auto value = [&](EntityId group, std::string_view row, const std::string& words) {
        setText(findPart(findPart(group, row), "Value"), words);
    };
    if (offline) {
        Range* range = findInScene<Range>();
        if (!range) return;
        value(practice, "Targets", outOf(range->hits(), range->targets()));
        value(practice, "Time Left", clockText(range->secondsLeft()));
        value(practice, "Best", range->best() > 0 ? outOf(range->best(), range->targets()) : UNSET);
        return;
    }
    const Player* mine = tryGet<Player>(net().localEntity());
    const Match* match = findInScene<Match>();
    int players = 0;
    scene().forEach<Player>([&](EntityId, Player&) { ++players; });
    value(round, "Your Points", mine ? std::to_string(mine->points) : UNSET);
    value(round, "Time Left", match && match->live() ? clockText(match->secondsLeft()) : UNSET);
    value(round, "Players", std::to_string(players));
}

} // namespace Paintball
