#pragma once

// vkmTest's check.h with the engine's own parts. Every test file includes this header and never vkmTest's alone, so each prints an entity the same way.

#include <ostream>
#include <string>

#include "vkm_test/check.h"

#include "ecs/entity.h"

namespace Vkm::Engine {

/// Writes an entity the way a failed check prints it.
inline std::ostream& operator<<(std::ostream& out, EntityId entity) {
    return out << "entity " << entity.slot() << "." << entity.generation();
}

} // namespace Vkm::Engine

namespace Vkm::Test {

/// Marks a test whose log keeps Info lines too.
struct InfoLog {
    /**
     * @brief Mark a test.
     *
     * @param file The test's file, as __FILE__ gives it.
     * @param name The test's name in that file.
     */
    InfoLog(const char* file, const char* name);
};

/// The running test's whole name, `<area>: <what works>`, which its binary takes to run it alone.
const std::string& runningTest();

} // namespace Vkm::Test

// A TEST whose log keeps Info lines too.
#define TEST_WITH_INFO_LOG(name)                                                                 \
    static const ::Vkm::Test::InfoLog VKM_TEST_JOIN(vkmTestInfoLogAt, __LINE__)(__FILE__, name); \
    TEST(name)
