#pragma once

namespace Vkm::Engine {

/**
 * @brief The name of a reflected field, and what its VKM_F row says about it.
 */
struct FieldInfo {
    const char* name = "";       ///< Also its key in a file.
    const char* tip  = nullptr;  ///< The text that explains the field, or null.
    float       min  = 0.0f;     ///< Dragging in the inspector stays between this and max. When the two are equal, it has no limits.
    float       max  = 0.0f;
};

} // namespace Vkm::Engine
