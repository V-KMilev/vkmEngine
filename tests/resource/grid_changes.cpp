// Which regions of an asset's grid changed since a version that its reader saw.

#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"

#include "harness/check.h"

using namespace Vkm::Engine;

namespace {

bool isEach(const std::optional<std::vector<GridRegion>>& said, const std::vector<GridRegion>& regions) {
    const auto same = [](const GridRegion& a, const GridRegion& b) {
        return a.i0 == b.i0 && a.j0 == b.j0 && a.i1 == b.i1 && a.j1 == b.j1;
    };
    return said && std::is_permutation(said->begin(), said->end(), regions.begin(), regions.end(), same);
}

// None of the cells touch.
GridRegion cell(int i) {
    return {2 * i, 0, 2 * i, 0};
}

} // namespace

TEST("a reader learns which parts of an asset's grid changed since it last looked, or that all of it may have") {
    ResourceManager resources;
    const TextureHandle map = resources.add(TextureAsset{}, "map");
    const auto version = [&] { return resources.get(map).version(); };
    const auto since   = [&](uint64_t at) { return resources.get(map).changedSince(at); };
    uint64_t was = version();
    CHECK(isEach(since(was), {}));

    // Two regions far apart, the first one again moved over by a cell, and a commit that changes nothing.
    const GridRegion first{0, 0, 9, 9};
    const GridRegion away{1000, 1000, 1009, 1009};
    resources.commit(map, first);
    resources.commit(map, away);
    CHECK(isEach(since(was), {first, away}));
    CHECK(isEach(since(was + 1), {away}));
    resources.commit(map, GridRegion{1, 0, 10, 9});
    resources.commit(map, GridRegion{});
    CHECK(isEach(since(was), {GridRegion{0, 0, 10, 9}, away}));
    CHECK(isEach(since(was + 3), {}));
    CHECK(isEach(since(was + 4), {}));
    // They meet only at a corner, so one box around both would hold cells that did not change.
    resources.commit(map, GridRegion{10, 9, 20, 20});
    CHECK(isEach(since(was + 2), {GridRegion{1, 0, 10, 9}, GridRegion{10, 9, 20, 20}}));
    resources.commit(map, GridRegion{30, 0, 39, 9});
    resources.commit(map, GridRegion{50, 0, 59, 9});
    resources.commit(map, GridRegion{40, 0, 49, 9});
    CHECK(isEach(since(was + 5), {GridRegion{30, 0, 59, 9}}));
    CHECK(!since(version() + 1));

    // Many regions in one commit are one change, and as many commits are more than an asset keeps.
    std::vector<GridRegion> cells;
    while (cells.size() <= Resource::KEPT_CHANGES) cells.push_back(cell(static_cast<int>(cells.size())));
    was = version();
    resources.commit(map, cells);
    CHECK(isEach(since(was), cells));
    resources.commit(map, {GridRegion{}, cell(0), GridRegion{}});
    CHECK(isEach(since(was + 1), {cell(0)}));

    was = version();
    for (const GridRegion& region : cells) resources.commit(map, region);
    CHECK(!since(was));
    CHECK(isEach(since(was + 1), {cells.begin() + 1, cells.end()}));

    // Any change that does not say where it was.
    TextureAsset other;
    const auto silent = [&](const auto& act) {
        const uint64_t before = version();
        resources.commit(map, cell(0));
        const uint64_t between = version();
        act();
        const uint64_t after = version();
        resources.commit(map, cell(1));
        return !since(before) && !since(between) && isEach(since(after), {cell(1)});
    };
    CHECK(silent([&] { resources.commit(map); }));
    CHECK(silent([&] { resources.swapValue(map, other); }));
    CHECK(silent([&] { resources.add(TextureAsset{}, "map"); }));
    CHECK(silent([&] { resources.add(std::move(resources.edit(map)), "map"); }));

    // A copy, and what a swap gives out, know of no change.
    const TextureAsset copied = resources.get(map);
    CHECK(isEach(copied.changedSince(copied.version()), {}));
    CHECK(!copied.changedSince(0));
    TextureAsset out;
    resources.swapValue(map, out);
    CHECK(isEach(out.changedSince(out.version()), {}));
    CHECK(!out.changedSince(0));
}
