#pragma once

#include <cstring>
#include <optional>
#include <string>

#include <imgui.h>

#include "base/container/storage_index.h"
#include "resource/asset_type.h"

namespace Vkm::Engine {

inline constexpr const char* ASSET_DRAG = "VKM_ASSET";  ///< The ImGui payload type of an AssetDrag.

/**
 * @brief An asset that is being dragged.
 *
 * Plain data, because ImGui copies a payload byte by byte.
 */
struct AssetDrag {
    AssetType    type = AssetType::Count;
    StorageIndex key;
};

/**
 * @brief Look at the asset that is being dragged, without accepting the drop.
 *
 * A drop target that accepted ASSET_DRAG first would also light up for asset types it does not take.
 *
 * @return The asset, or none when no asset is dragged.
 */
inline std::optional<AssetDrag> peekAssetDrag() {
    const ImGuiPayload* peek = ImGui::GetDragDropPayload();
    if (!peek || !peek->IsDataType(ASSET_DRAG) || peek->DataSize != sizeof(AssetDrag)) return std::nullopt;
    AssetDrag drag{};
    std::memcpy(&drag, peek->Data, sizeof(drag));
    return drag;
}

inline constexpr const char* PREFAB_DRAG = "VKM_PREFAB";  ///< The ImGui payload type of a prefab: its path from the project's root, with a zero at its end.

/**
 * @brief Look at the prefab that is being dragged, without accepting the drop.
 *
 * @return The prefab's path from the project's root, or none when no prefab is dragged.
 */
inline std::optional<std::string> peekPrefabDrag() {
    const ImGuiPayload* peek = ImGui::GetDragDropPayload();
    if (!peek || !peek->IsDataType(PREFAB_DRAG) || peek->DataSize < 1) return std::nullopt;
    const char* path = static_cast<const char*>(peek->Data);
    if (path[peek->DataSize - 1] != '\0') return std::nullopt;
    return std::string(path);
}

} // namespace Vkm::Engine
