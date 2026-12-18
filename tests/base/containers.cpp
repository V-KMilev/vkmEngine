// Where the engine's containers keep their elements as they grow.

#include <algorithm>
#include <cstdint>

#include "base/container/paged_array.h"

#include "harness/check.h"

using namespace Vkm::Engine;

TEST("a PagedArray grown by many pages keeps every element where it was, one grown again after a shrink is new, and a page's run is contiguous") {
    PagedArray<uint64_t> values;
    const size_t page = PagedArray<uint64_t>::PAGE;
    values.resize(page + 1);
    for (size_t i = 0; i < values.size(); ++i) values[i] = i;
    const uint64_t* first = &values[0];
    const uint64_t* next  = &values[page];
    values.resize(64 * page);
    CHECK(&values[0] == first);
    CHECK(&values[page] == next);
    CHECK(values[page] == page);
    CHECK(values[page + 1] == 0u);

    values.resize(1);
    values.resize(3);
    CHECK(values[0] == 0u);
    CHECK(values[1] == 0u);
    size_t count = 0;
    CHECK(values.run(0, count) == first);
    CHECK(count == 3u);
    values.resize(2 * page);
    CHECK(values.run(page - 2, count) == &values[page - 2]);
    CHECK(count == 2u);

    values[5] = 7;
    const PagedArray<uint64_t> copy = values;
    CHECK(copy.size() == values.size());
    CHECK(&copy[0] != &values[0]);
    CHECK(std::equal(copy.begin(), copy.end(), values.begin()));
}

TEST("a PagedArray extended writes no element: into pages it reserved each is new, after a shrink each holds what it held, and a moved-from one is empty") {
    PagedArray<uint64_t> values;
    const size_t page = PagedArray<uint64_t>::PAGE;
    values.reserve(3 * page);
    CHECK(values.empty());
    CHECK(values.capacity() == 3 * page);
    values.extend(2 * page);
    CHECK(values.capacity() == 3 * page);
    CHECK(values[2 * page - 1] == 0u);

    // extend() writes nothing, so a slot still holds its old value.
    for (size_t i = 0; i < values.size(); ++i) values[i] = i + 1;
    values.resize(page);
    values.extend(2 * page);
    CHECK(values[page] == page + 1);
    values.resize(2 * page + 1);
    CHECK(values[2 * page] == 0u);

    PagedArray<uint64_t> moved = std::move(values);
    CHECK(moved.size() == 2 * page + 1);
    CHECK(values.size() == 0u);
    CHECK(values.capacity() == 0u);
    values.resize(2);
    CHECK(values[1] == 0u);
}

TEST("a PagedArray trimmed gives back the pages past what it is asked to keep, never one it holds, and one moved into itself is as it was") {
    PagedArray<uint64_t> values;
    const size_t page = PagedArray<uint64_t>::PAGE;
    values.reserve(4 * page);
    values.resize(page + 1);
    values[page] = 7;
    values.trim(2 * page + 1);
    CHECK(values.capacity() == 3 * page);
    // The pages that hold elements stay.
    values.trim(0);
    CHECK(values.capacity() == 2 * page);
    CHECK(values[page] == 7u);

    PagedArray<uint64_t>& same = values;
    values = std::move(same);
    REQUIRE(values.size() == page + 1);
    CHECK(values.capacity() == 2 * page);
    CHECK(values[page] == 7u);
}
