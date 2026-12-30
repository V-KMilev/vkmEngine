#pragma once

#include <bitset>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/container/storage_index.h"
#include "console_view.h"
#include "preferences_page.h"
#include "resource/asset_type.h"
#include "window_names.h"

namespace Vkm::Engine {

/**
 * @brief What a click or a key asks of the editor's UI, which carries it out later in this frame or in the next one.
 */
enum class Request : uint8_t {
    ImportModel,
    PlacePrefab,
    OpenScene,
    SaveSceneAs,
    OpenProject,
    PackageGame,
    ResetLayout,
    ToggleEditor,       ///< Hide the editor's UI, or show it again.
    About,
    Count
};

/// Asks for an asset's tab in the asset window.
struct AssetToEdit {
    AssetType    type;
    StorageIndex key;
};

/// Asks for NewProjectDialog.
struct NewProject {
    std::string from;  ///< The project to copy. Empty for vkm's template.
};

/// Asks BuildController to run `vkm`.
struct VkmRun {
    std::vector<std::string> words;          ///< What follows `vkm` on its command line.
    std::string              opens;          ///< A project to open once the run succeeds, or empty.
    std::string              done;           ///< What a toast says once the run succeeds, before the run's own answer. Empty for no toast.
    bool                     quiet = false;  ///< Whether the Console stays behind and a failure goes by itself, as when an agent asked for the run and the person is at something else.
};

/// Asks for UpdateProjectDialog, for a project of another engine release.
struct ProjectToUpdate {
    std::string root;           ///< Its folder.
    std::string name;
    std::string engineVersion;  ///< The release that the project names.
};

/**
 * @brief The requests posted and not yet consumed.
 *
 * A second post of the same kind replaces the first, and all of them are dropped when the project closes.
 */
class Requests {
    public:
        Requests() = default;
        ~Requests() = default;

        Requests(const Requests& other) = default;
        Requests& operator=(const Requests& other) = default;

        Requests(Requests && other) = default;
        Requests& operator=(Requests && other) = default;

    public:
        void post(Request what) { m_posted.set(bit(what)); }

        /// Post a request that carries data.
        template<typename Carried>
        void post(Carried what) { std::get<std::optional<Carried>>(m_carried) = std::move(what); }

        /**
         * @brief Whether @p what was posted.
         *
         * This clears it.
         */
        bool consume(Request what) {
            const bool posted = m_posted.test(bit(what));
            m_posted.reset(bit(what));
            return posted;
        }

        /**
         * @brief The posted request of type @p Carried, or nothing.
         *
         * This clears it.
         */
        template<typename Carried>
        std::optional<Carried> consume() {
            return std::exchange(std::get<std::optional<Carried>>(m_carried), std::nullopt);
        }

    private:
        static size_t bit(Request what) { return static_cast<size_t>(what); }

    private:
        std::bitset<static_cast<size_t>(Request::Count)> m_posted;
        std::tuple<
            std::optional<AssetToEdit>,
            std::optional<EditorWindow>,
            std::optional<NewProject>,
            std::optional<VkmRun>,
            std::optional<ProjectToUpdate>,
            std::optional<ConsoleView>,
            std::optional<PreferencesPage>
        > m_carried;
};

} // namespace Vkm::Engine
