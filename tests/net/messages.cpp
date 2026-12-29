// What a player says to the server, as a struct that GameNet::send writes and PlayerMessageEvent::as reads.

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_network/link.h"
#include "vkm_platform/input/input_state.h"

#include "ecs/component/net/net_local.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "io/scene/entity_mapping.h"
#include "net/net_events.h"
#include "net/replication/silence.h"
#include "system/script/behavior.h"
#include "system/script/behaviors.h"
#include "system/script/game_handles.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/match.h"
#include "harness/scratch.h"

// Named, because Clang warns of an unused NAME in an anonymous namespace.
namespace MessagePlay {

enum class Suit : uint8_t { Sun, Moon, Count };

struct Turn {
    double seconds = 0.0;
    Suit   suit    = Suit::Sun;
};

struct PlayCard {
    int32_t               card = 0;
    Suit                  suit = Suit::Sun;
    glm::vec3             at   = {0.0f, 0.0f, 0.0f};
    std::string           words;
    std::vector<Turn>     turns;
    Vkm::Engine::EntityId on;
};

struct DrawCard {
    int32_t count = 0;
};

// Only its name tells it from a DrawCard.
struct DropCard {
    int32_t count = 0;
};

namespace OtherBuild {

struct DrawCard {
    float count = 0.0f;
};

} // namespace OtherBuild

struct Chat {
    std::string words;
};

} // namespace MessagePlay

VKM_ENUM_NAMES(::MessagePlay::Suit, "Sun", "Moon")

VKM_REFLECT_BEGIN(::MessagePlay::Turn)
    VKM_F(seconds)
    VKM_F(suit)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::MessagePlay::PlayCard)
    VKM_F(card)
    VKM_F(suit)
    VKM_F(at)
    VKM_F(words)
    VKM_F(turns)
    VKM_F(on)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::MessagePlay::DrawCard)
    VKM_F(count)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::MessagePlay::DropCard)
    VKM_F(count)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::MessagePlay::OtherBuild::DrawCard)
    VKM_F(count)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::MessagePlay::Chat)
    VKM_F(words)
VKM_REFLECT_END()

namespace MessagePlay {

// Draws a card at each press of its player's, in the tick.
class Drawer : public Vkm::Engine::Behavior<Drawer> {
    public:
        void onFixedUpdate(float) override {
            if (!pressed("Jump")) return;
            if (isReplaying()) ++replayedPresses;
            net().send(DrawCard{1});
        }

    public:
        int replayedPresses = 0;
};

} // namespace MessagePlay

VKM_BEHAVIOR(::MessagePlay::Drawer)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace MessagePlay;

namespace {

template<typename T>
std::vector<uint8_t> bytesOf(const T& message) {
    auto bySlot = [](EntityId entity) { return entity.slot(); };
    return Vkm::Engine::Detail::encodeMessage(message, EntityNamer(bySlot));
}

// Whether a server takes @p bytes for a T.
template<typename T>
bool reads(std::vector<uint8_t> bytes) {
    const Scene scene;
    const PlayerMessageEvent said{NO_PLAYER, {}, std::move(bytes), &scene};
    return said.as<T>().has_value();
}

EntityId standingAt(Scene& scene, const glm::vec3& place) {
    EntityId found;
    scene.forEach<Transform>([&](EntityId id, Transform& at) {
        if (glm::distance(at.position, place) < 0.1f) found = id;
    });
    return found;
}

} // namespace

TEST("what a player sends reaches the server as it was, with who sent it and the server's own entities") {
    Match match;
    std::vector<PlayCard> heard;
    std::vector<size_t> chatted;
    bool mistaken = false;
    match.server.events().subscribe<PlayerMessageEvent>([&](const PlayerMessageEvent& said) {
        CHECK(said.player == 1);
        CHECK(said.entity == match.walkers[0]);
        if (const auto card = said.as<PlayCard>()) heard.push_back(*card);
        if (const auto chat = said.as<Chat>()) chatted.push_back(chat->words.size());
        mistaken = mistaken || said.as<DrawCard>();
    });
    // Four bytes say a message's type, and one how long the words are.
    const size_t room = Vkm::Network::MAX_MESSAGE_BYTES - 5;
    const glm::vec3 place(5.0f, 0.5f, 5.0f);
    EntityId crate, own;
    match.play(120, [&](int frame) {
        Scene& server = match.server.scene();
        Scene& client = match.client.scene();
        if (frame == 30) {
            crate = addCrate(server, place);
            // One of the client's own stands in that slot, so the server's crate is made at another one there.
            own = client.createEntityAt(crate.slot());
        }
        if (frame != 60) return;
        const EntityId theirs = standingAt(client, place);
        const EntityId gone   = client.liveAt(match.crates[2].slot());
        REQUIRE((theirs && gone && own));
        REQUIRE(theirs.slot() != crate.slot());
        GameNet net(match.clientNet(), client);
        PlayCard card{-7, Suit::Moon, {1.0f, 2.0f, 3.0f}, "mine", {{0.5, Suit::Moon}}, {}};
        for (const EntityId on : {theirs, own, gone}) {
            card.on = on;
            CHECK(net.send(card));
        }
        server.destroyEntity(match.crates[2]);

        CHECK(net.send(Chat{std::string(room, 'a')}));
        CHECK(!net.send(Chat{std::string(room + 1, 'a')}));
        const std::vector<uint8_t> big(Vkm::Network::MAX_MESSAGE_BYTES + 1, 1);
        CHECK(!match.clientNet().sendMessage(big.data(), big.size()));
        CHECK(!match.clientNet().sendMessage(big.data(), 0));
        // Only a player says something.
        CHECK(!match.serverNet().sendMessage(big.data(), 1));
    });

    CHECK(!mistaken);
    CHECK(chatted == std::vector<size_t>{room});
    CHECK(countInLog("Cannot send a Chat") == 1);
    REQUIRE(heard.size() == 3u);
    CHECK(heard[0].card == -7);
    CHECK(heard[0].suit == Suit::Moon);
    CHECK(heard[0].at == glm::vec3(1.0f, 2.0f, 3.0f));
    CHECK(heard[0].words == "mine");
    REQUIRE(heard[0].turns.size() == 1u);
    CHECK(heard[0].turns[0].seconds == 0.5);
    CHECK(heard[0].turns[0].suit == Suit::Moon);
    CHECK(heard[0].on == crate);
    // Only the client has the second, and the third is gone at the server.
    CHECK(!heard[1].on);
    CHECK(!heard[2].on);
}

TEST("offline a message names what a client could name to a server: the world's entities and those made since, and none that each end makes for itself") {
    Game game;
    Scene& scene = game.scene();
    const EntityId loaded = addCrate(scene, {0.0f, 0.5f, 0.0f});
    std::vector<EntityId> heard;
    game.events().subscribe<PlayerMessageEvent>([&](const PlayerMessageEvent& said) {
        if (const auto card = said.as<PlayCard>()) heard.push_back(card->on);
    });
    EntityId made;
    game.run(2, [&](int frame) {
        if (frame != 1) return;
        // A static body is off the wire, but a server tells of the root of any prefab that it shares.
        made = addBody(scene, {3.0f, 0.5f, 0.0f}, box(glm::vec3(0.5f)), Vkm::Physics::Motion::Static);
        scene.add(made, PrefabInstance{});
        const EntityId part  = scene.createEntity();
        const EntityId local = scene.createEntity();
        HierarchyOperations::setParent(scene, part, made);
        runPartsAtEachEnd(scene, made);
        scene.add(local, NetLocal{});
        for (const EntityId on : {loaded, made, part, local}) {
            PlayCard card;
            card.on = on;
            CHECK(GameNet(game.engine().net(), scene).send(card));
        }
    });

    CHECK(heard == std::vector<EntityId>{loaded, made, EntityId{}, EntityId{}});
}

TEST("a press that a corrected client runs again sends its message once") {
    Match match;
    int heard = 0;
    match.server.events().subscribe<PlayerMessageEvent>([&](const PlayerMessageEvent&) { ++heard; });
    Drawer& drawer = addBehavior<Drawer>(match.client.scene(), match.walkers[0]);
    match.play(150, [&](int frame) {
        // Each snapshot corrects the client, which then replays the ticks since, the press among them.
        Scene& server = match.server.scene();
        if (frame >= 70 && frame < 110) server.get<Transform>(match.walkers[0]).position.z += 0.02f;
        if (frame == 80) match.hold(Vkm::Platform::Key::Space);
        if (frame == 81) match.hold(Vkm::Platform::Key::Space, false);
    });

    REQUIRE(drawer.replayedPresses > 0);
    CHECK(heard == 1);
}

TEST("bytes that are not a whole message of the type, or that hold what no game sends, are read as nothing") {
    const PlayCard fair{3, Suit::Moon, {1.0f, 2.0f, 3.0f}, "mine", {{0.5, Suit::Moon}}, {}};
    const std::vector<uint8_t> whole = bytesOf(fair);
    REQUIRE(reads<PlayCard>(whole));
    for (size_t kept = 0; kept < whole.size(); ++kept) {
        CHECK(!reads<PlayCard>(std::vector<uint8_t>(whole.data(), whole.data() + kept)));
    }
    std::vector<uint8_t> longer = whole;
    longer.push_back(0);
    CHECK(!reads<PlayCard>(longer));

    const std::vector<uint8_t> drawn = bytesOf(DrawCard{2});
    CHECK(reads<DrawCard>(drawn));
    CHECK(!reads<DropCard>(drawn));
    CHECK(!reads<OtherBuild::DrawCard>(drawn));

    std::vector<PlayCard> hostile(5, fair);
    hostile[0].suit             = Suit::Count;
    hostile[1].turns[0].suit    = Suit::Count;
    hostile[2].at.y             = std::numeric_limits<float>::infinity();
    hostile[3].turns[0].seconds = std::numeric_limits<double>::quiet_NaN();
    hostile[4].words            = "\xFF";
    for (const PlayCard& each : hostile) CHECK(!reads<PlayCard>(bytesOf(each)));
}
