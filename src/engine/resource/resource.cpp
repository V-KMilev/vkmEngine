#include "resource/resource.h"

#include <cstddef>
#include <utility>

namespace Vkm::Engine {

void addApart(std::vector<GridRegion>& apart, GridRegion region) {
    if (region.empty()) return;
    for (size_t i = 0; i < apart.size();) {
        GridRegion both = apart[i];
        both.add(region);
        if (both.cells() > apart[i].cells() + region.cells()) {
            ++i;
            continue;
        }
        // The joined region is larger, so it may now join one already passed.
        region = both;
        apart.erase(apart.begin() + static_cast<std::ptrdiff_t>(i));
        i = 0;
    }
    apart.push_back(region);
}

Resource::Resource(const Resource& other)
    : m_name(other.m_name)
    , m_hidden(other.m_hidden)
{}

std::optional<std::vector<GridRegion>> Resource::changedSince(uint64_t since) const {
    if (since > m_version || m_version - since > m_changes.size()) return std::nullopt;
    std::vector<GridRegion> apart;
    for (size_t at = m_changes.size() - static_cast<size_t>(m_version - since); at < m_changes.size(); ++at) {
        for (const GridRegion& region : m_changes[at]) addApart(apart, region);
    }
    return apart;
}

void Resource::change() {
    ++m_version;
    m_changes.clear();
}

void Resource::change(std::vector<GridRegion> regions) {
    ++m_version;
    if (m_changes.size() == KEPT_CHANGES) m_changes.erase(m_changes.begin());
    m_changes.push_back(std::move(regions));
}

} // namespace Vkm::Engine
