#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

#include "base/container/type_registry.h"
#include "base/pool_thread.h"

namespace Vkm::Engine {

/**
 * @brief The id of a registered listener.
 */
using ListenerId = uint32_t;

/**
 * @brief A Bus without its event type.
 */
class IBus {
    public:
        IBus() = default;
        virtual ~IBus() = default;

        IBus(const IBus& other) = delete;
        IBus& operator=(const IBus& other) = delete;

        IBus(IBus && other) = delete;
        IBus& operator=(IBus && other) = delete;

    public:
        /**
         * @brief Make the queued events the batch that deliverNext() delivers.
         */
        virtual void setQueueAside() = 0;

        /**
         * @brief Deliver the next event of the batch to this bus's listeners.
         */
        virtual void deliverNext() = 0;

        /**
         * @brief Whether this bus has a listener.
         *
         * @return True while one is subscribed.
         */
        virtual bool hasListeners() const = 0;
};

/**
 * @brief The listeners and the queued events of one event type.
 */
template<typename EventT>
class Bus : public IBus {
    public:
        Bus() = default;
        ~Bus() override = default;

        Bus(const Bus& other) = delete;
        Bus& operator=(const Bus& other) = delete;

        Bus(Bus && other) = delete;
        Bus& operator=(Bus && other) = delete;

    public:
        /**
         * @brief Add a listener.
         *
         * One added during a delivery joins once that ends.
         *
         * @param cb Called with each event delivered from then on.
         * @return The id that remove() takes.
         */
        ListenerId subscribe(std::function<void(const EventT&)> cb) {
            const ListenerId id = m_nextId++;

            if (m_flushDepth > 0) m_pending.push_back({id, std::move(cb)});
            else                  m_listeners.push_back({id, std::move(cb)});
            return id;
        }

        /**
         * @brief Remove a listener.
         *
         * During a delivery it is only marked dead, as its callback may be the one that runs.
         *
         * @param id The id that subscribe() returned.
         * @return True when the id was found.
         */
        bool remove(ListenerId id) {
            for (auto it = m_listeners.begin(); it != m_listeners.end(); ++it) {
                if (it->id != id) continue;

                if (m_flushDepth != 0) it->alive = false;
                else                   m_listeners.erase(it);
                return true;
            }
            for (auto it = m_pending.begin(); it != m_pending.end(); ++it) {
                if (it->id != id) continue;

                m_pending.erase(it);
                return true;
            }
            return false;
        }

        /**
         * @brief Pass an event to every listener before this returns.
         *
         * @param event Passed to each listener.
         */
        void emit(const EventT& event) {
            DispatchScope scope(*this);
            const size_t n = m_listeners.size();
            for (size_t i = 0; i < n; ++i) {
                if (m_listeners[i].alive) m_listeners[i].cb(event);
            }
        }

        /**
         * @brief Queue an event for the next flush.
         *
         * @param event Moved into the queue.
         */
        void enqueue(EventT event) {
            m_queue.push_back(std::move(event));
        }

        /**
         * @brief Make the queued events the batch that deliverNext() delivers.
         */
        void setQueueAside() override {
            m_dispatch.clear();
            m_dispatch.swap(m_queue);
            m_next = 0;
        }

        /**
         * @brief Pass the next event of the batch to every listener.
         */
        void deliverNext() override {
            if (m_next >= m_dispatch.size()) return;

            DispatchScope scope(*this);
            const EventT& event = m_dispatch[m_next++];
            const size_t n = m_listeners.size();
            for (size_t i = 0; i < n; ++i) {
                if (m_listeners[i].alive) m_listeners[i].cb(event);
            }
        }

        /**
         * @brief Whether this bus has a listener.
         *
         * @return True while one is subscribed.
         */
        bool hasListeners() const override {
            for (const Entry& e : m_listeners) {
                if (e.alive) return true;
            }
            return !m_pending.empty();
        }

    private:
        struct Entry {
            ListenerId                         id;
            std::function<void(const EventT&)> cb;
            bool                               alive = true;  ///< remove() clears this during a delivery.
        };

        /**
         * @brief Counts one delivery in progress for as long as it lives, also when a listener throws.
         */
        class DispatchScope {
            public:
                explicit DispatchScope(Bus& bus) : m_bus(bus) { ++m_bus.m_flushDepth; }
                ~DispatchScope() {
                    --m_bus.m_flushDepth;
                    m_bus.admitPending();
                }

                DispatchScope(const DispatchScope& other) = delete;
                DispatchScope& operator=(const DispatchScope& other) = delete;

                DispatchScope(DispatchScope && other) = delete;
                DispatchScope& operator=(DispatchScope && other) = delete;

            private:
                Bus& m_bus;
        };

        /**
         * @brief Erase the dead listeners and add the pending ones, once the outermost delivery has ended.
         */
        void admitPending() {
            if (m_flushDepth != 0) return;

            const auto dead = [](const Entry& e) { return !e.alive; };
            m_listeners.erase(
                std::remove_if(m_listeners.begin(), m_listeners.end(), dead),
                m_listeners.end()
            );

            if (m_pending.empty()) return;
            for (Entry& entry : m_pending) m_listeners.push_back(std::move(entry));
            m_pending.clear();
        }

    private:
        std::vector<Entry>  m_listeners;
        std::vector<Entry>  m_pending;         ///< Added during a delivery.
        std::vector<EventT> m_queue;
        std::vector<EventT> m_dispatch;        ///< The batch being delivered.
        size_t              m_next       = 0;  ///< The index in m_dispatch of the next event.
        ListenerId          m_nextId     = 1;
        int                 m_flushDepth = 0;  ///< How many deliveries are in progress, one inside the other.
};

/**
 * @brief Passes events of any type to the listeners of that type.
 *
 * Main thread only: a call on a thread of the pool asserts. docs/core/events.md has the rules of delivery.
 */
class EventBus {
    public:
        EventBus() = default;
        ~EventBus() = default;

        EventBus(const EventBus& other) = delete;
        EventBus& operator=(const EventBus& other) = delete;

        EventBus(EventBus && other) = delete;
        EventBus& operator=(EventBus && other) = delete;

    public:
        /**
         * @brief Call a listener with every event of type EventT from now on.
         *
         * @tparam EventT The event's type.
         * @param callback Called with each event.
         * @return The id that unsubscribe() takes.
         */
        template<typename EventT>
        ListenerId subscribe(std::function<void(const EventT&)> callback) {
            return bus<EventT>().subscribe(std::move(callback));
        }

        /**
         * @brief Remove a listener.
         *
         * @tparam EventT The type it was subscribed to.
         * @param id The id that subscribe() returned.
         * @return True when the id was found.
         */
        template<typename EventT>
        bool unsubscribe(ListenerId id) {
            auto* b = findBus<EventT>();
            return b ? b->remove(id) : false;
        }

        /**
         * @brief Pass an event to every listener before this returns.
         *
         * @tparam EventT The event's type. Without a listener nothing is created.
         * @param event Passed to each listener.
         */
        template<typename EventT>
        void emit(const EventT& event) {
            if (auto* b = findBus<EventT>()) b->emit(event);
        }

        /**
         * @brief Queue an event for the next flush().
         *
         * @tparam EventT The event's type.
         * @param event Moved into the queue.
         */
        template<typename EventT>
        void enqueue(EventT event) {
            Bus<EventT>& queue = bus<EventT>();
            queue.enqueue(std::move(event));
            m_queued.push_back(&queue);
        }

        /**
         * @brief Deliver every queued event in the order they were queued, whatever their types.
         *
         * A call from a listener does nothing.
         */
        void flush();

        /**
         * @brief Destroy every bus that has no listener, with the events queued on it.
         *
         * Call it before a gameplay module is unloaded, once its listeners are removed, because a bus holds the code of its event.
         */
        void dropIdleBuses();

    private:
        /**
         * @brief The bus of EventT, created on first use.
         *
         * @tparam EventT The event's type.
         * @return The bus.
         */
        template<typename EventT>
        Bus<EventT>& bus() {
            assertOffPool("EventBus");
            IBus& base = m_buses.ensure<EventT>([] { return std::make_unique<Bus<EventT>>(); });
            return static_cast<Bus<EventT>&>(base);
        }

        /**
         * @brief The bus of EventT, if there is one.
         *
         * @tparam EventT The event's type.
         * @return The bus, or null.
         */
        template<typename EventT>
        Bus<EventT>* findBus() {
            assertOffPool("EventBus");
            return static_cast<Bus<EventT>*>(m_buses.find<EventT>());
        }

    private:
        TypeRegistry<IBus> m_buses;

        std::vector<IBus*> m_queued;      ///< The bus of each queued event, in the order of the queue.
        std::vector<IBus*> m_delivering;  ///< The buses that flush() delivers from. A member only to keep its memory.

        bool m_flushing = false;
};

/**
 * @brief An EventBus that can only send, valid as long as that bus.
 *
 * A behavior listens through BehaviorBase::subscribe, which ends with the behavior.
 */
class EventSender {
    public:
        explicit EventSender(EventBus& bus) : m_bus(&bus) {}
        ~EventSender() = default;

        EventSender(const EventSender& other) = default;
        EventSender& operator=(const EventSender& other) = default;

        EventSender(EventSender && other) = default;
        EventSender& operator=(EventSender && other) = default;

        /**
         * @brief Pass an event to every listener before this returns.
         *
         * @tparam EventT The event's type.
         * @param event Passed to each listener.
         */
        template<typename EventT>
        void emit(const EventT& event) { m_bus->emit(event); }

        /**
         * @brief Queue an event for the next flush.
         *
         * @tparam EventT The event's type.
         * @param event Moved into the queue.
         */
        template<typename EventT>
        void enqueue(EventT event) { m_bus->enqueue(std::move(event)); }

    private:
        EventBus* m_bus;
};

} // namespace Vkm::Engine
