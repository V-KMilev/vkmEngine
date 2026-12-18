#define VKM_LOG_CATEGORY "ENGINE"

#include "debug/error/engine_error_log.h"

#include <ctime>
#include <mutex>
#include <utility>

#include "vkm_log/logger.h"

namespace Vkm::Engine {

namespace {

struct ReportQueue {
    std::mutex               mutex;
    std::vector<ErrorReport> reports;  ///< Oldest first, EngineErrorLog::CAPACITY at most.
};

ReportQueue& reportQueue() {
    static ReportQueue s_queue;
    return s_queue;
}

std::string timeOfDay() {
    const std::time_t now = std::time(nullptr);
    const std::tm* local = std::localtime(&now);
    char text[16] = "--:--:--";
    if (local) std::strftime(text, sizeof(text), "%H:%M:%S", local);
    return text;
}

bool sameReport(const ErrorReport& a, const ErrorReport& b) {
    return a.category == b.category && a.source == b.source && a.message == b.message;
}

} // namespace

void reportError(const char* category, std::string source, std::string message) {
    const char* cat = category ? category : "";
    LOG_ERROR("[%s] %s: %s", cat, source.c_str(), message.c_str());

    ReportQueue& queue = reportQueue();
    const std::lock_guard<std::mutex> lock(queue.mutex);
    queue.reports.push_back({cat, std::move(source), std::move(message)});
    if (queue.reports.size() > EngineErrorLog::CAPACITY) queue.reports.erase(queue.reports.begin());
}

std::vector<ErrorReport> drainErrorReports() {
    ReportQueue& queue = reportQueue();
    const std::lock_guard<std::mutex> lock(queue.mutex);
    return std::exchange(queue.reports, {});
}

void EngineErrorLog::collect() {
    for (ErrorReport& report : drainErrorReports()) push(std::move(report));
}

void EngineErrorLog::push(ErrorReport report) {
    if (!m_entries.empty() && sameReport(m_entries.back(), report)) {
        Entry& last = m_entries.back();
        last.repeatCount += 1;
        last.time = timeOfDay();
        return;  // A repeat. totalPushed counts only new errors.
    }

    m_entries.push_back({std::move(report), timeOfDay(), 1, m_totalPushed});
    ++m_totalPushed;

    if (m_entries.size() > CAPACITY) m_entries.erase(m_entries.begin());
}

void EngineErrorLog::clearAll() {
    m_entries.clear();
}

} // namespace Vkm::Engine
