// Where the engine's containers keep their elements as they grow.

#include <algorithm>
#include <cstdint>
#include <memory>

#include "base/container/paged_array.h"
#include "base/container/type_values.h"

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

TEST("a TypeValues makes each type's one value on first use, keeps it at its address and destroys it at clear, and swap exchanges them") {
    TypeValues values;
    CHECK(values.find<int>() == nullptr);
    int& number = values.value<int>();
    CHECK(number == 0);
    number = 7;
    CHECK(&values.value<int>() == &number);
    CHECK(values.find<int>() == &number);
    CHECK(values.find<float>() == nullptr);

    // A value that shares the token: the token's count says whether the value lives.
    const auto token = std::make_shared<int>(3);
    values.value<std::shared_ptr<int>>() = token;
    TypeValues other;
    values.swap(other);
    CHECK(values.find<std::shared_ptr<int>>() == nullptr);
    CHECK(other.find<int>() == &number);
    CHECK(token.use_count() == 2);

    other.clear();
    CHECK(token.use_count() == 1);
    CHECK(other.find<int>() == nullptr);
}
