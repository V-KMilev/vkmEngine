#pragma once

#include <cstdint>
#include <initializer_list>
#include <map>
#include <set>
#include <string>
#include <utility>

#include <nlohmann/json_fwd.hpp>

namespace Vkm::Engine::SceneSerializer {

/// The keys and the names of one file that a load does not read, each once, for the warnings.
struct UnreadKeys {
    std::set<std::string> blocks;      ///< Top-level keys that the format does not have.
    std::set<std::string> components;  ///< Keys of no component.
    std::set<std::string> behaviors;   ///< Types of behaviors that the loaded module does not have.
    std::set<std::string> fields;      ///< Keys inside a component that a save never writes, as "Key.field".

    std::map<std::pair<std::string, std::string>, uint32_t> names;  ///< Names that an enum of a component does not have, each after its "Key.field", with the number in the file of the first entity that holds it.
};

/**
 * @brief Every key that this build can save for a component (ComponentSerializer::shape).
 *
 * @param component The component's key in a scene file.
 * @return The component's shape, or null when the key is of no component.
 */
const nlohmann::json* componentShape(const std::string& component);

/**
 * @brief Add the keys and the names in the components of one entity that a load does not read.
 *
 * @param components As saveComponents() filled it. Any other JSON adds nothing.
 * @param entity     The entity's number in the file.
 * @param unread     Receives the keys and the names.
 */
void collectUnread(const nlohmann::json& components, uint32_t entity, UnreadKeys& unread);

/**
 * @brief Add the keys in a block of scene settings that a save never writes, as "<name>.field".
 *
 * Instantiated for Environment and PhysicsSettings.
 *
 * @param block  The block, as it was read.
 * @param name   The key of the block in the document.
 * @param unread Receives the keys.
 */
template<typename Settings>
void collectUnreadSettings(const nlohmann::json& block, const char* name, UnreadKeys& unread);

/**
 * @brief Add the top-level keys of a document that its format does not have.
 *
 * @param doc    The document of a scene or of a prefab.
 * @param layout All the top-level keys of the format.
 * @param unread Receives the keys.
 */
void collectUnreadBlocks(
    const nlohmann::json& doc,
    std::initializer_list<const char*> layout,
    UnreadKeys& unread
);

/**
 * @brief Log one warning for each key and name, and one error for each missing behavior.
 *
 * @param unread What one file, or the running scene, has that is not read.
 * @param source The name of the file, for the warnings.
 */
void warnUnread(const UnreadKeys& unread, const char* source);

} // namespace Vkm::Engine::SceneSerializer
