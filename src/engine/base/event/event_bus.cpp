#include "base/event/event_bus.h"

#include <algorithm>

#include "base/profiler.h"

namespace Vkm::Engine {

void EventBus::flush() {
    PROFILE_SCOPE("EventBus::flush");
    assertOffPool("EventBus");

    // Called from a listener. The outer flush still delivers from the batch that setQueueAside() would clear.
    if (m_flushing) return;
    m_flushing = true;

    // Cleared even when a listener throws.
    class FlushingScope {
        public:
            explicit FlushingScope(bool& flushing) : m_flushing(flushing) {}
            ~FlushingScope() { m_flushing = false; }

            FlushingScope(const FlushingScope& other) = delete;
            FlushingScope& operator=(const FlushingScope& other) = delete;

            FlushingScope(FlushingScope && other) = delete;
            FlushingScope& operator=(FlushingScope && other) = delete;

        private:
            bool& m_flushing;
    } scope(m_flushing);

    // Every queue is set aside before any listener runs, so an event that a listener queues waits for the next flush.
    m_delivering.clear();
    m_delivering.swap(m_queued);
    m_buses.forEach([](IBus& bus) { bus.setQueueAside(); });
    for (IBus* bus : m_delivering) bus->deliverNext();
}

void EventBus::dropIdleBuses() {
    const auto idle = [](const IBus& bus) { return !bus.hasListeners(); };
    const auto gone = [&](const IBus* bus) { return idle(*bus); };
    m_queued.erase(std::remove_if(m_queued.begin(), m_queued.end(), gone), m_queued.end());
    m_buses.removeIf(idle);
}

} // namespace Vkm::Engine
