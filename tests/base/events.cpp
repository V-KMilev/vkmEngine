// When a listener of the event bus hears an event, and which listeners do.

#include <stdexcept>
#include <string>
#include <vector>

#include "base/event/event_bus.h"

#include "harness/check.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

struct Ping {
    int value = 0;
};

} // namespace

TEST("an event emitted is heard at once, and one enqueued waits for the flush, in the order they were queued") {
    struct Shot { int value; };
    struct Hit { int value; };
    // A server and a client can number two event types in opposite order, because a type gets its number on first use.
    static_cast<void>(typeId<Hit>());

    EventBus bus;
    std::vector<int> heard;
    bus.subscribe<Shot>([&](const Shot& shot) {
        heard.push_back(shot.value);
        // Delivered by the next flush, not by this one.
        if (shot.value == 2) bus.enqueue(Shot{9});
    });
    bus.subscribe<Hit>([&](const Hit& hit) { heard.push_back(hit.value); });

    bus.emit(Shot{1});
    CHECK(heard == std::vector<int>{1});

    bus.enqueue(Shot{2});
    bus.enqueue(Hit{3});
    bus.enqueue(Shot{4});
    CHECK(heard.size() == 1u);
    bus.flush();
    CHECK(heard == std::vector<int>{1, 2, 3, 4});
    bus.flush();
    CHECK(heard == std::vector<int>{1, 2, 3, 4, 9});
    bus.flush();
    CHECK(heard.size() == 5u);
}

TEST("listeners may come, go or throw while an event is delivered, and the next event finds those that are left") {
    EventBus bus;
    std::vector<std::string> heard;
    ListenerId second = 0;
    ListenerId late   = 0;
    bus.subscribe<Ping>([&](const Ping&) {
        heard.push_back("first");
        bus.unsubscribe<Ping>(second);
        if (!late) late = bus.subscribe<Ping>([&](const Ping&) { heard.push_back("late"); });
    });
    second = bus.subscribe<Ping>([&](const Ping&) { heard.push_back("second"); });

    bus.emit(Ping{});
    CHECK(heard == std::vector<std::string>{"first"});
    bus.emit(Ping{});
    CHECK(heard == std::vector<std::string>{"first", "first", "late"});

    CHECK(!bus.unsubscribe<Ping>(second));
    CHECK(bus.unsubscribe<Ping>(late));
    heard.clear();

    bus.subscribe<Ping>([](const Ping& ping) {
        if (ping.value < 0) throw std::runtime_error("bad ping");
    });
    bool threw = false;
    try {
        bus.emit(Ping{-1});
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw);
    bus.subscribe<Ping>([&](const Ping&) { heard.push_back("after"); });
    bus.enqueue(Ping{});
    bus.flush();
    CHECK(heard == std::vector<std::string>{"first", "first", "after"});
}
