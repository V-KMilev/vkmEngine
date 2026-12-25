// A count that the server raises and every end watches.

#include "net/replication/count_watch.h"

#include "harness/check.h"

using namespace Vkm::Engine;

TEST("a watched count says how far it rose since the last look, never for the first it sees, and takes a fall as a reset") {
    CountWatch watch;
    CHECK(watch.rise(5) == 0u);
    CHECK(watch.rise(5) == 0u);
    CHECK(watch.rise(8) == 3u);
    CHECK(watch.rise(8) == 0u);
    CHECK(watch.rise(9) == 1u);
    CHECK(watch.rise(2) == 0u);
    CHECK(watch.rise(4) == 2u);
}
