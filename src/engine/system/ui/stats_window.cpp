#include "system/ui/stats_window.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Vkm::Engine {

namespace {

using Read = UIStats::Read;

struct Look {
    const char* label;
    const char* unit;   ///< After the value, with any space before it.
    bool        whole;  ///< A whole number always, not a tenth under ten.
};

// By read, in the order of UIStats::Read.
constexpr std::array LOOKS = {
    Look{"FPS",      "",     true},
    Look{"1% LOW",   " FPS", true},
    Look{"0.1% LOW", " FPS", true},
    Look{"FRAME",    " MS",  false},
    Look{"CPU",      " MS",  false},
    Look{"GPU",      " MS",  false},
    Look{"LATENCY",  " MS",  false},
    Look{"PING",     " MS",  false},
    Look{"LOSS",     "%",    false},
};
static_assert(LOOKS.size() == static_cast<size_t>(Read::Count), "a look for each read");

// A tenth under ten, where a whole would hide much of the value, and wholes from ten on. The length never runs past the room.
size_t written(Read read, double value, char* out, size_t room) {
    const Look&  look   = LOOKS[static_cast<size_t>(read)];
    const double tenths = std::round(value * 10.0) / 10.0;
    const bool   whole  = look.whole || tenths >= 10.0;
    const double shown  = whole ? std::round(value) : tenths;
    const int    length = std::snprintf(out, room, "%s %.*f%s", look.label, whole ? 0 : 1, shown, look.unit);
    return std::min(static_cast<size_t>(std::max(length, 0)), room - 1);
}

std::optional<double> millisecondsOf(double seconds) {
    return 1000.0 * seconds;
}

// A mean of none is no read.
std::optional<double> meanOf(double sum, uint32_t count) {
    return count > 0 ? millisecondsOf(sum / count) : std::nullopt;
}

} // namespace

void StatsWindow::add(const Frame& frame) {
    m_link = frame.link;
    if (frame.seconds <= 0.0) return;

    if (frame.covered) m_counted = 0;
    else               m_latest[m_counted++ % LOW_FRAMES] = static_cast<float>(frame.seconds);
    ++m_open.frames;
    m_open.seconds += frame.seconds;
    if (frame.times.worked > 0.0) {
        m_open.worked += frame.times.worked;
        ++m_open.workedTimes;
    }
    if (frame.times.gpu) {
        m_open.gpu += *frame.times.gpu;
        ++m_open.gpuTimes;
    }
    if (frame.times.latency) {
        m_open.latency += *frame.times.latency;
        ++m_open.latencyTimes;
    }
    if (m_open.seconds >= SECONDS) close();
}

void StatsWindow::write(const std::vector<UIStats::Read>& reads, bool stacked, std::string& text) const {
    text.clear();
    for (const Read read : reads) {
        const size_t index = static_cast<size_t>(read);
        if (index >= READS || !m_closed[index]) continue;
        if (!text.empty()) text += stacked ? "\n" : "  ";
        char shown[64];
        text.append(shown, written(read, *m_closed[index], shown, sizeof(shown)));
    }
}

void StatsWindow::close() {
    const Sums& sums = m_open;
    const auto  closed = [&](Read read) -> std::optional<double>& { return m_closed[static_cast<size_t>(read)]; };
    // A copy, as the lows reorder the frames they are of.
    std::array<float, LOW_FRAMES> latest = m_latest;
    float* const first = latest.data();
    float* const last  = first + static_cast<size_t>(std::min<uint64_t>(m_counted, LOW_FRAMES));
    const auto lowOf = [&](size_t per) -> std::optional<double> {
        if (first == last) return std::nullopt;
        return 1.0 / meanOfSlowest(first, last, per);
    };

    closed(Read::FrameRate) = sums.frames / sums.seconds;
    closed(Read::Low1)      = lowOf(LOW1_PER);
    closed(Read::Low01)     = lowOf(LOW01_PER);
    closed(Read::FrameTime) = millisecondsOf(sums.seconds / sums.frames);
    closed(Read::Cpu)       = meanOf(sums.worked, sums.workedTimes);
    closed(Read::Gpu)       = meanOf(sums.gpu, sums.gpuTimes);
    closed(Read::Latency)   = meanOf(sums.latency, sums.latencyTimes);
    closed(Read::Ping)      = m_link.roundTrip > 0.0f ? millisecondsOf(m_link.roundTrip) : std::nullopt;

    // A new connection counts from zero again.
    const bool anew = m_link.packetsTaken < m_taken || m_link.packetsMissed < m_missed;
    const uint64_t taken  = m_link.packetsTaken - (anew ? 0 : m_taken);
    const uint64_t missed = m_link.packetsMissed - (anew ? 0 : m_missed);
    const uint64_t sent   = taken + missed;
    const double share = sent > 0 ? static_cast<double>(missed) / static_cast<double>(sent) : 0.0;
    closed(Read::Loss) = sent > 0 ? std::optional<double>(100.0 * share) : std::nullopt;
    m_taken  = m_link.packetsTaken;
    m_missed = m_link.packetsMissed;
    m_open   = {};
}

} // namespace Vkm::Engine
