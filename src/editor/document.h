#pragma once

#include <any>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

#include "audition.h"
#include "core/host_chrome.h"
#include "ecs/entity.h"
#include "selection.h"
#include "undo/command_stack.h"

namespace Vkm::Engine {

/**
 * @brief The open world as the editor holds it.
 *
 * SceneSession replaces it whole with the world; Play and Stop keep it.
 */
struct Document {
    std::string path;          ///< Empty while the world has no file.
    uint64_t    fileHash = 0;  ///< The hash of the scene's file as last read or saved. 0 while it has none.

    std::map<std::string, uint64_t> refusedFiles;  ///< By its path, the hash of each file that a save or an Apply last refused to write over. It goes once the file may be written.

    CommandStack commands;

    Selection selection;

    std::vector<EntityId> hiddenInView;  ///< Hidden with the Hierarchy's eye, each with its subtree. Never saved.
    std::vector<EntityId> lockedInView;  ///< Locked with the Hierarchy's lock, each with its subtree: a click in the view passes through. Never saved.

    std::unordered_set<uint32_t> openRows;  ///< The open rows of the Hierarchy, by the entity's slot.

    std::any componentClipboard;  ///< The component that a card's Copy took, by value.

    EntityId terrainTarget{};    ///< The terrain the brush edits.
    EntityId terrainFollowed{};  ///< The selection that followTerrainSelection() last saw.

    Audition audition;

    HostChrome::EffectPreview effects;  ///< The preview of the world's effects outside a play session. Its roots are filled in when it is published.

    std::shared_ptr<char> open = std::make_shared<char>();  ///< Alive while this world is the open one, for what ends later than it began (FileImport).
};

} // namespace Vkm::Engine
