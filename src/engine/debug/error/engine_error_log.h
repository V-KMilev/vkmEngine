#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace Vkm::Engine {

/// An error that the engine recovered from, with the arguments of reportError().
struct ErrorReport {
    std::string category;  ///< The subsystem, e.g. "Behavior".
    std::string source;    ///< What failed, e.g. "MyBehavior / onUpdate".
    std::string message;
};

/**
 * @brief The last errors that the engine recovered from in this session.
 *
 * The Engine owns it, and only the frame's thread may use it. Any thread may call reportError().
 */
class EngineErrorLog {
    public:
        /// A report in the list, once for all the times that it came in a row.
        struct Entry : ErrorReport {
            std::string        time;             ///< The local time of the last one, as "HH:MM:SS".
            unsigned int       repeatCount = 1;
            unsigned long long number      = 0;  ///< How many entries were ever added before this one. It does not change when older entries are dropped.
        };

        static constexpr std::size_t CAPACITY = 64;

    public:
        EngineErrorLog()  = default;
        ~EngineErrorLog() = default;

        EngineErrorLog(const EngineErrorLog& other) = delete;
        EngineErrorLog& operator=(const EngineErrorLog& other) = delete;

        EngineErrorLog(EngineErrorLog && other) = delete;
        EngineErrorLog& operator=(EngineErrorLog && other) = delete;

    public:
        /// Take all the reports from the queue, oldest first.
        void collect();

        /**
         * @brief Add a report.
         *
         * A repeat of the last entry only changes its count and time, and above CAPACITY the oldest entry is dropped.
         */
        void push(ErrorReport report);

        /// Remove all entries.
        void clearAll();

        /// The entries, oldest first.
        const std::vector<Entry>& entries() const { return m_entries; }

        /**
         * @brief The number of entries that were ever added, without repeats of the last one.
         *
         * @return The number. It never falls.
         */
        unsigned long long totalPushed() const { return m_totalPushed; }

    private:
        std::vector<Entry> m_entries;          ///< Oldest first.
        unsigned long long m_totalPushed = 0;
};

/**
 * @brief Report an error that the engine can recover from, on any thread.
 *
 * It is logged at once, and EngineErrorLog::collect() takes it into the list.
 *
 * @param category The subsystem. Null counts as an empty string.
 * @param source   What failed.
 * @param message  What went wrong.
 */
void reportError(const char* category, std::string source, std::string message);

/// Return the queued reports, oldest first, and empty the queue.
std::vector<ErrorReport> drainErrorReports();

} // namespace Vkm::Engine
