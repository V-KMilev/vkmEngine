#pragma once

#include <initializer_list>
#include <set>
#include <string>

#include <nlohmann/json_fwd.hpp>

namespace Vkm::Engine::SceneSerializer {

/// The keys of one file that a load does not read, each once, for the warnings.
struct UnreadKeys {
    std::set<std::string> blocks;      ///< Top-level keys that the format does not have.
    std::set<std::string> components;  ///< Keys of no component.
    std::set<std::string> behaviors;   ///< Types of behaviors that the loaded module does not have.
    std::set<std::string> fields;      ///< Keys inside a component that a save never writes, as "Key.field".
};

/**
 * @brief What this build saves for a component at its defaults, with one element in every list.
 *
 * @param component The component's key in a scene file.
 * @return The component's block, with every key that a save can write, or null when the key is of no component.
 */
const nlohmann::json* componentShape(const std::string& component);

/**
 * @brief Add the keys in the components of one entity that a load does not read.
 *
 * @param components As saveComponents() filled it. Any other JSON adds nothing.
 * @param unread     Receives the keys.
 */
void collectUnread(const nlohmann::json& components, UnreadKeys& unread);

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
 * @brief Log one warning for each key, and one error for each missing behavior.
 *
 * @param unread The unread keys of one file, or of the running scene.
 * @param source The name of the file, for the warnings.
 */
void warnUnread(const UnreadKeys& unread, const char* source);

} // namespace Vkm::Engine::SceneSerializer
