#pragma once

#include <cstdint>
#include <typeinfo>

namespace Vkm::Engine {

/**
 * @brief A small number that names a C++ type, the same in every module for one run, but not from one run to the next.
 *
 * It outlives the module that asked for it first.
 */
using TypeId = uint32_t;

namespace Detail {
    /**
     * @brief The number of a type, from the one table of the process.
     *
     * @param info The type.
     * @return Its number, the same in every module.
     */
    TypeId typeIdFromInfo(const std::type_info& info);
}

template<typename T>
TypeId typeId() {
    // Cached in each module. The table behind it is in vkm_core.
    static const TypeId s_id = Detail::typeIdFromInfo(typeid(T));
    return s_id;
}

} // namespace Vkm::Engine
