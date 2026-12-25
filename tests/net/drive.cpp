// Which entity a player drives, and what each end does when the server gives the player another (NetSession::letDrive).

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include "ecs/component/prefab/prefab_instance.h"
#include "io/project/tick_rate.h"
#include "io/scene/prefab.h"
#include "net/wire/protocol.h"
#include "net/wire/quantize.h"
#include "net/wire/schema.h"

#include "harness/check.h"
#include "harness/lockstep.h"
#include "harness/match.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "harness/world.h"

// Named, because Clang warns of an unused NAME in an anonymous namespace.
namespace DrivePlay {

// Rolls along X by the Move axis of the player who drives it.
class Kart : public Vkm::Engine::Behavior<Kart> {
    public:
        void onFixedUpdate(float) override {
            if (!isSimulated()) return;
            const float push = axis("Move/Right");
            if (pressed("Jump")) ++presses;
            if (push == 0.0f) return;
            if (!isMine() && !isAt) isAt = command().tick;
            Vkm::Engine::Rigidbody& body = get<Vkm::Engine::Rigidbody>();
            Vkm::Engine::Rigidbody::wake(body);
            body.linearVelocity.x = push * Vkm::Test::WALK_SPEED;
        }

        static inline int      presses = 0;  ///< Jump presses that any end ran on a kart.
        static inline uint32_t isAt    = 0;  ///< The server's tick at which a kart first had a player's push.
};

// Gets into a kart at a press of Jump.
class Rider : public Vkm::Engine::Behavior<Rider> {
    public:
        void onFixedUpdate(float) override {
            if (isAuthority() && pressed("Jump")) net().letDrive(1, kart);
        }

        static inline Vkm::Engine::EntityId kart;
};

// Counts up, each count being heard once at every end.
struct Steps {
    uint32_t count = 0;
};

// Shoots a round at each press of Jump.
struct Magazine {
    uint32_t rounds = 0;
};

class Shooter : public Vkm::Engine::Behavior<Shooter> {
    public:
        void onFixedUpdate(float) override {
            Magazine* magazine = tryGet<Magazine>();
            if (isSimulated() && magazine && pressed("Jump")) --magazine->rounds;
        }
};

} // namespace DrivePlay

VKM_REFLECT_BEGIN(::DrivePlay::Magazine)
    VKM_F(rounds)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::DrivePlay::Steps)
    VKM_F(count)
VKM_REFLECT_END()

VKM_BEHAVIOR(::DrivePlay::Kart)
VKM_REFLECT_END()

VKM_BEHAVIOR(::DrivePlay::Rider)
VKM_REFLECT_END()

VKM_BEHAVIOR(::DrivePlay::Shooter)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Platform;
using namespace DrivePlay;

namespace {

constexpr int SECOND = static_cast<int>(TICK_RATE);

constexpr int LAG_FRAMES = 10;  ///< Each way, through a relay.

constexpr int LAG_TURNS = 2 * 2 * LAG_FRAMES;  ///< Each of the two ends pumps the relay twice a frame.

constexpr float STEP = WALK_SPEED / static_cast<float>(TICK_RATE);  ///< What a driven thing moves in a frame.

constexpr float FLIGHT = 2.0f * static_cast<float>(LAG_FRAMES) * STEP;  ///< What it moves while a command and its answer are on their way.

constexpr float EASED = STEP + 0.2f * FLIGHT;  ///< The most that a frame draws it moved while it eases to where an answer puts it. A jump draws all of the flight at once.

const float ROUNDED = glm::root_three<float>() * Quantize::POSITION_STEP;  ///< How far apart two ends can have what stands still, each from an answer that the wire rounded.

EntityId addKart(Scene& scene, const glm::vec3& at) {
    const EntityId kart = addCrate(scene, at + glm::vec3(0.0f, 0.5f, 0.0f));
    addBehavior<Kart>(scene, kart);
    return kart;
}

// The farthest that something was drawn from where it was a frame ago.
struct Drawn {
    float at   = 0.0f;
    float most = 0.0f;
    bool  seen = false;

    void see(float x) {
        if (seen) most = std::max(most, std::fabs(x - at));
        at   = x;
        seen = true;
    }
};

// A walker to be spawned, and a server's end that spawns it.
constexpr const char* SOLDIER = "prefabs/soldier.json";

void saveSoldier() {
    openProject();
    World author;
    const EntityId walker = addWalker(author.scene, glm::vec3(0.0f));
    REQUIRE(Prefab::save(author.scene, walker, SOLDIER, author.resources));
}

EntityId spawnSoldier(Game& server, float x) {
    Transform at;
    at.position = {x, 0.9f, 4.0f};
    return server.engine().net().spawn(server.scene(), server.resources(), SOLDIER, at);
}

// Until a frame, what the relay has comes in lots, after which the client shows the world later for a while than an even link needs.
void makeUneven(Relay& relay, int frame, int until) { relay.stall(frame < until && frame % 8 < 6); }

// What a client's status line says of the queue of its commands at the server.
std::string queueSaid(const NetSession& client) {
    const std::string said = client.describe();
    const size_t from = said.find("server queue low");
    REQUIRE(from != std::string::npos);
    return said.substr(from, said.find(" aiming", from) - from);
}

EntityId copyAt(Game& client, EntityId theirs) { return client.scene().liveAt(theirs.slot()); }

} // namespace

TEST("a player let drive a kart and then its character again drives each from the first input made for it, no end moves either by input for the other, and the picture does not jump") {
    for (const bool pushed : {false, true}) {
        Kart::presses = 0;
        Kart::isAt    = 0;
        EntityId kart;
        // The walker comes to stand against the kart, so that the client leases it, or passes far from it.
        Match match([&](Scene& scene) { kart = addKart(scene, pushed ? glm::vec3(0.5f, 0.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 8.0f)); });
        const EntityId walker = match.walkers[0];
        Relay relay(match.port, {}, LAG_TURNS);
        const int enters = 2 * SECOND, leaves = 4 * SECOND;
        uint32_t enteredAt = 0;
        int drives = 0;
        float walked = 0.0f, left = 0.0f, parked = 0.0f;
        Drawn drawnKart, drawnWalker;
        match.play(6 * SECOND, [&](int frame) {
            NetSession& net = match.serverNet();
            Scene& server   = match.server.scene();
            if (frame == SECOND) match.hold(Key::D);
            if (frame == enters) {
                walked = positionOf(server, walker).x;
                REQUIRE(net.letDrive(1, kart));
                CHECK(net.playerOf(kart) == 1);
                CHECK(net.playerOf(walker) == NO_PLAYER);
            }
            // Presses that are on their way as the server switches, and that the client makes before it hears.
            const int press = frame - enters;
            if (press == -LAG_FRAMES / 2 || press == 2 || press == LAG_FRAMES - 3) match.hold(Key::Space);
            if (press == -LAG_FRAMES / 2 + 1 || press == 3 || press == LAG_FRAMES - 2) match.hold(Key::Space, false);
            if (frame == leaves) {
                left = positionOf(server, walker).x;
                REQUIRE(net.letDrive(1, walker));
            }
            if (frame == leaves + SECOND) parked = positionOf(server, kart).x;

            Scene& client = match.client.scene();
            if (frame < SECOND) return;
            if (drives == 0 && match.clientNet().localEntity() == copyAt(match.client, kart)) drives = frame;
            drawnKart.see(positionOf(client, copyAt(match.client, kart)).x);
            drawnWalker.see(positionOf(client, copyAt(match.client, walker)).x);
            CHECK(match.clientNet().localPlayer() == 1);
            if (frame < 6 * SECOND) return;
            enteredAt = Kart::isAt;
            CHECK(match.clientNet().localEntity() == copyAt(match.client, walker));
            CHECK(match.clientNet().playerOf(copyAt(match.client, walker)) == 1);
            CHECK(match.clientNet().playerOf(copyAt(match.client, kart)) == NO_PLAYER);
            CHECK(positionOf(server, walker).x > left + 1.0f);
            CHECK_NEAR(positionOf(client, copyAt(match.client, kart)), positionOf(server, kart), ROUNDED);
            CHECK_NEAR(positionOf(server, kart).x, parked, ROUNDED);
        }, &relay);

        CHECK(walked > -2.0f + (pushed ? 0.5f : 2.0f));
        CHECK(drives >= enters + LAG_FRAMES);
        // The server ran nothing on the kart until what the client did after it heard had come.
        CHECK(enteredAt >= static_cast<uint32_t>(drives + LAG_FRAMES));
        CHECK(Kart::presses == 0);
        CHECK(parked > 2.0f);
        CHECK(drawnKart.most < EASED);
        CHECK(drawnWalker.most < EASED);
    }
}

TEST("nothing that a player pressed or held before its end hears of the kart it got into moves the kart, by the press that got in, on its way, or repeated by the server") {
    Kart::presses = 0;
    Kart::isAt    = 0;
    Match match([](Scene& scene) { Rider::kart = addKart(scene, {0.0f, 0.0f, 8.0f}); });
    // Its behavior runs before the kart's, in the same tick.
    addBehavior<Rider>(match.server.scene(), match.walkers[0]);
    REQUIRE(match.walkers[0].slot() < Rider::kart.slot());
    Relay relay(match.port, {}, LAG_TURNS);
    int got = 0, heard = 0;
    match.play(4 * SECOND, [&](int frame) {
        if (frame == SECOND) match.hold(Key::D);
        if (got == 0 && match.serverNet().isDriven(Rider::kart)) {
            got = frame;
            // The server repeats the last command that it has.
            relay.stall(true);
        }
        if (got != 0 && frame == got + 5) relay.stall(false);
        if (heard == 0 && match.clientNet().localEntity() == copyAt(match.client, Rider::kart)) heard = frame;
        if (frame >= 2 * SECOND) match.hold(Key::Space, heard == 0 && frame % 2 == 0);
    }, &relay);
    CHECK(got >= 2 * SECOND);
    CHECK(heard > got);
    CHECK(Kart::presses == 0);
    CHECK(Kart::isAt >= static_cast<uint32_t>(heard + LAG_FRAMES));
}

TEST("a player whose character is destroyed drives the next one at once where it is let, in the old one's slot or another, over a clean link and one that loses") {
    saveSoldier();
    for (const bool sameSlot : {false, true}) {
        for (const bool loses : {false, true}) {
            Match match;
            Relay relay(match.port, [&](size_t index, bool, std::vector<uint8_t>&) { return !loses || index % 7 % 3 != 1; }, LAG_TURNS);
            const EntityId old = match.walkers[0];
            const int dies     = 2 * SECOND;
            EntityId next;
            int heard = 0;
            Drawn drawn;
            match.play(5 * SECOND, [&](int frame) {
                NetSession& net = match.serverNet();
                Scene& server   = match.server.scene();
                if (frame == SECOND) {
                    match.hold(Key::D);
                    // Not on the wire, so the client could only have it from the one that is gone.
                    for (Game* end : {&match.server, &match.client}) end->scene().get<CharacterController>(old).wantedStance = Stance::Crouched;
                }
                if (frame == dies) {
                    if (sameSlot) server.destroyEntity(old);
                    next = spawnSoldier(match.server, 0.0f);
                    if (!sameSlot) server.destroyEntity(old);
                    REQUIRE((next.slot() == old.slot()) == sameSlot);
                    REQUIRE(net.letDrive(1, next));
                }
                const EntityId mine = match.clientNet().localEntity();
                if (frame > dies && heard == 0 && positionOf(match.client.scene(), mine).z > 3.0f) heard = frame;
                if (heard == 0) return;
                // From the frame the snapshot comes in, with its body and its behavior.
                REQUIRE(mine == copyAt(match.client, next));
                CHECK(match.client.scene().has<Collider>(mine));
                CHECK(match.client.scene().has<PrefabInstance>(mine));
                CHECK(match.client.scene().get<CharacterController>(mine).wantedStance == Stance::Standing);
                CHECK(match.clientNet().simulates(match.client.scene(), mine));
                drawn.see(positionOf(match.client.scene(), mine).x);
                if (frame == 4 * SECOND) match.hold(Key::D, false);
                if (frame < 5 * SECOND) return;
                CHECK_NEAR(positionOf(match.client.scene(), mine), positionOf(server, next), ROUNDED);
                CHECK(positionOf(server, next).x > 1.0f);
                if (!sameSlot) CHECK(!copyAt(match.client, old));
            }, &relay);
            CHECK(heard > dies);
            CHECK(drawn.most < EASED);
        }
    }
    CHECK(countInLog("drives nothing") == 0);
}

TEST("a player let drive what the server spawned some ticks before has all of it, however much its end has heard and not shown") {
    saveSoldier();
    for (int waited = 0; waited < 6; ++waited) {
        Match match;
        Relay relay(match.port);
        EntityId next;
        match.play(2 * SECOND, [&](int frame) {
            makeUneven(relay, frame, SECOND);
            if (frame == SECOND) next = spawnSoldier(match.server, 0.0f);
            if (frame == SECOND + waited) REQUIRE(match.serverNet().letDrive(1, next));
            if (frame < 2 * SECOND) return;
            const EntityId mine = match.clientNet().localEntity();
            REQUIRE(mine == copyAt(match.client, next));
            CHECK(match.client.scene().has<PrefabInstance>(mine));
            CHECK(match.client.scene().has<Collider>(mine));
        }, &relay);
    }
}

TEST("a character in the slot of one that is gone is judged where it is, not where that one was") {
    saveSoldier();
    Match match;
    match.playTwo(2 * SECOND, [&](int frame) {
        if (frame < 2 * SECOND) return;
        Scene& server = match.server.scene();
        server.destroyEntity(match.walkers[1]);
        const EntityId next = spawnSoldier(match.server, 5.0f);
        REQUIRE(next.slot() == match.walkers[1].slot());
        REQUIRE(match.serverNet().letDrive(2, next));
        NetSession::Rewind back(match.serverNet(), server, match.walkers[0]);
        CHECK(positionOf(server, next).x == 5.0f);
    }, 1);
}

TEST_WITH_INFO_LOG("a player whose character is gone drives nothing until it is let, which is said once, and one who joins meanwhile sees the next one") {
    saveSoldier();
    Match match;
    match.serverNet().onSpawn(
        [&](Scene&, ResourceManager&, PlayerId id) { return match.walkers[id - 1u]; },
        [](Scene&, ResourceManager&, PlayerId, EntityId) {}
    );
    EntityId next;
    std::string queue;
    match.playTwo(8 * SECOND, [&](int frame) {
        NetSession& net = match.serverNet();
        Scene& server   = match.server.scene();
        if (frame == SECOND) match.hold(Key::D);
        if (frame == 2 * SECOND) server.destroyEntity(match.walkers[0]);
        if (frame == 2 * SECOND) queue = queueSaid(match.clientNet());
        if (frame == 4 * SECOND - 1) {
            CHECK(net.playerCount() == 2);
            // Its commands go on, so that the queue is as long as it should be once there is something to drive.
            CHECK(queueSaid(match.clientNet()) == queue);
            CHECK(!match.clientNet().localEntity());
            CHECK(match.clientNet().localPlayer() == 1);
            CHECK(match.clientNet().isPlaying());
            CHECK(!match.clientNet().isMine({}));
            // No entity is the player's, so none has its input, and nobody shoots in its name.
            CHECK(!net.isDriven({}));
            CHECK(net.commandFor({}).axis == InputCommand{}.axis);
            CHECK(match.second.engine().net().localEntity() == copyAt(match.second, match.walkers[1]));
            CHECK(!copyAt(match.second, match.walkers[0]));
        }
        if (frame == 4 * SECOND) {
            next = spawnSoldier(match.server, 0.0f);
            REQUIRE(net.letDrive(1, next));
        }
        if (frame == 6 * SECOND) {
            CHECK(positionOf(server, next).x > 1.0f);
            for (Game* end : {&match.client, &match.second}) {
                Scene& scene = end->scene();
                REQUIRE(copyAt(*end, next));
                CHECK(scene.has<Collider>(copyAt(*end, next)));
                CHECK(end->engine().net().isMine(copyAt(*end, next)) == (end == &match.client));
                CHECK(std::fabs(positionOf(scene, copyAt(*end, next)).x - positionOf(server, next).x) < FLIGHT);
            }
            server.destroyEntity(next);
        }
    }, 3 * SECOND);
    CHECK(countInLog("Player 1's entity is gone") == 1);
    CHECK(countInLog("drives nothing") == 1);
}

TEST("what a player had predicted of its character is as the server has it once it drives another, and nothing else of it goes back") {
    NetSchema::replicate<Magazine>(NetSchema::Predicted);
    NetSchema::replicate<Steps>();
    EntityId kart;
    Match match([&](Scene& scene) { kart = addKart(scene, {0.0f, 0.0f, 8.0f}); });
    for (Game* game : {&match.server, &match.client}) {
        game->scene().add(match.walkers[0], Magazine{9});
        game->scene().add(match.walkers[0], Steps{});
        addBehavior<Shooter>(game->scene(), match.walkers[0]);
    }
    Relay relay(match.port, {}, LAG_TURNS);
    uint32_t predicted = 0, steps = 0;
    match.play(3 * SECOND, [&](int frame) {
        makeUneven(relay, frame, 2 * SECOND - LAG_FRAMES);
        ++match.server.scene().get<Steps>(match.walkers[0]).count;
        const uint32_t now = match.client.scene().get<Steps>(copyAt(match.client, match.walkers[0])).count;
        CHECK(now >= steps);
        steps = now;
        if (frame == 2 * SECOND) REQUIRE(match.serverNet().letDrive(1, kart));
        if (frame == 2 * SECOND + 1) match.hold(Key::Space);
        const uint32_t rounds = match.client.scene().get<Magazine>(copyAt(match.client, match.walkers[0])).rounds;
        if (frame == 2 * SECOND + 4) predicted = rounds;
        if (frame == 3 * SECOND) CHECK(rounds == 9);
    }, &relay);
    CHECK(predicted == 8);
    CHECK(steps > 0);
    CHECK(match.server.scene().get<Magazine>(match.walkers[0]).rounds == 9);
}

TEST("a player let drive another and back within a round trip goes on with the one it has, without the input of the time between") {
    EntityId kart;
    Match match([&](Scene& scene) { kart = addKart(scene, {0.0f, 0.0f, 8.0f}); });
    Relay relay(match.port, {}, LAG_TURNS);
    std::set<uint32_t> driven;
    Drawn drawn;
    match.play(4 * SECOND, [&](int frame) {
        NetSession& net = match.serverNet();
        if (frame == SECOND) match.hold(Key::D);
        if (frame == 2 * SECOND)     REQUIRE(net.letDrive(1, kart));
        if (frame == 2 * SECOND + 1) REQUIRE(net.letDrive(1, match.walkers[0]));
        driven.insert(match.clientNet().localEntity().slot());
        if (frame >= SECOND) drawn.see(positionOf(match.client.scene(), copyAt(match.client, match.walkers[0])).x);
        if (frame == 3 * SECOND) match.hold(Key::D, false);
        if (frame < 4 * SECOND) return;
        const glm::vec3 there = positionOf(match.server.scene(), match.walkers[0]);
        CHECK_NEAR(positionOf(match.client.scene(), match.clientNet().localEntity()), there, ROUNDED);
    }, &relay);
    CHECK(driven.count(kart.slot()) <= 1);
    CHECK(drawn.most < EASED);
}

TEST_WITH_INFO_LOG("only the server lets a player drive, one entity has one driver, and letting a player drive what it drives changes nothing") {
    Match match;
    const EntityId first = match.walkers[0], second = match.walkers[1];
    match.playTwo(4 * SECOND, [&](int frame) {
        NetSession& net = match.serverNet();
        if (frame == SECOND) {
            CHECK(!net.letDrive(7, second));
            CHECK(!match.clientNet().letDrive(1, copyAt(match.client, second)));
            CHECK(net.isDriven(first));
            match.hold(Key::D);
        }
        // In every frame, as a behavior may.
        if (frame > SECOND && frame < 2 * SECOND) CHECK(net.letDrive(1, first));
        if (frame == 2 * SECOND) {
            CHECK(positionOf(match.server.scene(), first).x > 0.0f);
            // The first player takes the second's character, who then drives nothing, and gives it up.
            CHECK(net.letDrive(1, second));
            CHECK(!net.isDriven(first));
            CHECK(net.isDriven(second));
        }
        if (frame == 3 * SECOND) {
            CHECK(match.clientNet().localEntity() == copyAt(match.client, second));
            CHECK(!match.second.engine().net().localEntity());
            CHECK(net.letDrive(1, {}));
            CHECK(!net.isDriven(second));
            CHECK(net.letDrive(2, first));
        }
        if (frame < 4 * SECOND) return;
        CHECK(!match.clientNet().localEntity());
        CHECK(match.second.engine().net().localEntity() == copyAt(match.second, first));
    }, 1);
    CHECK(countInLog("the server's to decide") == 1);
    CHECK(countInLog("drives nothing") == 0);
}

TEST("a player who leaves is taken out by the game's despawn with what it drives by then, or with nothing") {
    constexpr int LEAVES = SECOND + 10;
    // The frame its character is destroyed in, or zero for a player who drives a kart. In the last one the server hears that it leaves before it next sends, which is not in every frame at this rate.
    for (const int gone : {0, SECOND, LEAVES}) {
        EntityId kart;
        const auto furnish = [&](Scene& scene) { kart = addKart(scene, {0.0f, 0.0f, 8.0f}); };
        Match match(1, Config::MAX_TICK_RATE, Config::MAX_TICK_RATE, furnish);
        std::vector<EntityId> left;
        const EntityId walker = match.walkers[0];
        match.serverNet().onSpawn(
            [&](Scene&, ResourceManager&, PlayerId) { return walker; },
            [&](Scene&, ResourceManager&, PlayerId id, EntityId entity) {
                CHECK(id == 1);
                left.push_back(entity);
            }
        );
        match.play(2 * SECOND, [&](int frame) {
            if (frame == SECOND && gone == 0) CHECK(match.serverNet().letDrive(1, kart));
            if (frame == gone) match.server.scene().destroyEntity(walker);
            if (frame == LEAVES) match.clientNet().close();
        });
        CHECK(left == std::vector<EntityId>{gone == 0 ? kart : EntityId{}});
    }
}

TEST("without a despawn of the game's, what a player who leaves drives is destroyed, and one who drives nothing leaves the world as it is") {
    for (const bool drives : {true, false}) {
        Match match;
        const EntityId walker = match.walkers[0];
        match.serverNet().onSpawn([&](Scene&, ResourceManager&, PlayerId) { return walker; });
        match.play(2 * SECOND, [&](int frame) {
            if (frame == SECOND && !drives) CHECK(match.serverNet().letDrive(1, {}));
            if (frame == SECOND + 10) match.clientNet().close();
            if (frame < 2 * SECOND) return;
            CHECK(match.serverNet().playerCount() == 0u);
            CHECK(match.server.scene().isAlive(walker) == !drives);
        });
    }
}

TEST("a player let drive what no snapshot has is warned of once, however often, and one who drives a character or a kart never") {
    EntityId kart, post;
    Match match([&](Scene& scene) {
        kart = addKart(scene, {0.0f, 0.0f, 8.0f});
        post = addBody(scene, {0.0f, 0.5f, -8.0f}, box(glm::vec3(0.5f)), Vkm::Physics::Motion::Static);
    });
    match.play(5 * SECOND, [&](int frame) {
        if (frame % SECOND != 0) return;
        CHECK(countInLog("off the wire") == (frame > 2 * SECOND ? 1 : 0));
        CHECK(match.serverNet().letDrive(1, frame % (2 * SECOND) == 0 ? post : kart));
    });
    CHECK(countInLog("off the wire (it cannot move)") == 1);
}

TEST("a player whom the game gives what another drives gets no seat, and the other plays on") {
    Match match;
    const EntityId walker = match.walkers[0];
    match.serverNet().onSpawn([&](Scene&, ResourceManager&, PlayerId) { return walker; });
    match.playTwo(2 * SECOND, [&](int frame) {
        if (frame < 2 * SECOND) return;
        CHECK(match.serverNet().playerCount() == 1u);
        CHECK(match.serverNet().isDriven(walker));
        CHECK(match.clientNet().localEntity() == copyAt(match.client, walker));
        CHECK(match.second.engine().net().refusal() == NetRefusal::Declined);
    }, SECOND);
    CHECK(countInLog("an entity has one driver") == 1);
}
