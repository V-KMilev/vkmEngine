// Where the engine's containers keep their elements as they grow.

#include <algorithm>
#include <cstdint>
#include <utility>

#include "base/container/paged_array.h"

#include "harness/check.h"

using namespace Vkm::Engine;

TEST("a PagedArray keeps its elements and where they are as it grows and gives pages back, and copies and moves whole") {
    PagedArray<uint64_t> values;
    const size_t page = PagedArray<uint64_t>::PAGE;
    values.reserve(3 * page);
    CHECK(values.empty());
    values.extend(2 * page);
    CHECK(values.capacity() == 3 * page);
    CHECK(values[2 * page - 1] == 0u);
    for (size_t i = 0; i < values.size(); ++i) values[i] = i + 1;
    const uint64_t* first = &values[0];
    const uint64_t* next  = &values[page];
    values.resize(64 * page);
    CHECK(&values[0] == first);
    CHECK(&values[page] == next);
    CHECK(values[page] == page + 1);
    CHECK(values[2 * page] == 0u);

    // Grown again after a shrink, extend() leaves what an element held and resize() makes it new.
    values.resize(1);
    values.extend(2);
    CHECK(values[1] == 2u);
    values.resize(1);
    values.resize(3);
    CHECK(values[0] == 1u);
    CHECK(values[1] == 0u);
    size_t count = 0;
    CHECK(values.run(0, count) == first);
    CHECK(count == 3u);
    values.resize(2 * page);
    CHECK(values.run(page - 2, count) == &values[page - 2]);
    CHECK(count == 2u);

    values.trim(2 * page + 1);
    CHECK(values.capacity() == 3 * page);
    // The pages that hold elements stay.
    values.trim(0);
    CHECK(values.capacity() == 2 * page);
    CHECK(&values[page] == next);

    values[5] = 7;
    const PagedArray<uint64_t> copy = values;
    CHECK(copy.size() == values.size());
    CHECK(&copy[0] != &values[0]);
    CHECK(std::equal(copy.begin(), copy.end(), values.begin()));

    PagedArray<uint64_t>& same = values;
    values = std::move(same);
    REQUIRE(values.size() == 2 * page);
    CHECK(values[5] == 7u);
    const PagedArray<uint64_t> moved = std::move(values);
    CHECK(moved.size() == 2 * page);
    CHECK(moved[5] == 7u);
    CHECK(values.empty());
    CHECK(values.capacity() == 0u);
    values.resize(2);
    CHECK(values[1] == 0u);
}
