#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "base/reflect/reflect.h"
#include "system/script/behavior_base.h"

namespace Vkm::Engine {

/**
 * @brief The behaviors that a scene can use, by name.
 *
 * The gameplay module fills it in vkmRegisterBehaviors.
 *
 * It is in vkm_core, so that the module and its host use the same one.
 */
namespace BehaviorRegistry {

/// Makes a new instance of one behavior.
using Factory = std::function<std::unique_ptr<BehaviorBase>()>;

/**
 * @brief Register @p factory under @p name.
 *
 * @param name    The name that the behavior is saved and created under.
 * @param factory Makes a new instance.
 * @return False when the name is taken, which is logged.
 */
bool add(std::string name, Factory factory);

/**
 * @brief Register T under the name in its reflect block.
 *
 * @tparam T A behavior with a VKM_BEHAVIOR block and a default constructor.
 * @return False when the name is taken, which is logged.
 */
template<typename T>
bool add() {
    return add(Reflect::Traits<T>::NAME, [] { return std::make_unique<T>(); });
}

/**
 * @brief Make a new behavior from its name.
 *
 * @param name The registered name.
 * @return The new instance, or nullptr when no such name is registered, which is logged.
 */
std::unique_ptr<BehaviorBase> create(const std::string& name);

/**
 * @brief Whether @p name is registered.
 *
 * @param name The behavior's name.
 * @return True when a factory is registered for it.
 */
bool contains(const std::string& name);

/**
 * @brief Every registered name, sorted.
 *
 * @return A new list with the names.
 */
std::vector<std::string> names();

/**
 * @brief Remove every factory.
 *
 * Call it before the module is unloaded, because the factories are its code.
 */
void clear();

} // namespace BehaviorRegistry

} // namespace Vkm::Engine
