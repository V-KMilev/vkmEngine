#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "resource/asset/texture_asset.h"
#include "resource/asset_type.h"

namespace Vkm::Engine {

class AssetFolder;
class ResourceManager;
struct EditorCoreContext;

/**
 * @brief Cooks the project's files for the editor, on a thread of its own.
 *
 * It runs the jobs given to it in order. In Edit mode it also looks for files that have changed, cooks them, and reloads their assets in place.
 *
 * A second thread unwraps the meshes that the open world wants for baked light (meshesToUnwrap), and a later look reloads them. It leaves a mesh that the world no longer wants.
 *
 * It belongs to the open project and ends with it (ProjectView::cook).
 */
class EditorCook {
    public:
        /// What a job leaves for the main thread.
        using Completion = std::function<void(EditorCoreContext&)>;

        /// Runs on the cook's thread.
        using Job = std::function<Completion()>;

        /// A loaded asset whose files a look checks.
        struct Watched {
            AssetType   type   = AssetType::Count;
            std::string name;
            TextureUse  use;         ///< From useOf().
            uint64_t    cooked = 0;  ///< Its Resource::cooked when the look was asked for.
        };

        static constexpr double LOOK_INTERVAL = 1.0;  ///< From the end of one look at the project's files to the next, in seconds.

    public:
        EditorCook() = default;

        /**
         * @brief Waits for the job that is running, ends a look and an unwrap early, and saves the table of the assets.
         *
         * The jobs behind it are given up, and the log names them.
         */
        ~EditorCook();

        EditorCook(const EditorCook& other) = delete;
        EditorCook& operator=(const EditorCook& other) = delete;

        EditorCook(EditorCook && other) = delete;
        EditorCook& operator=(EditorCook && other) = delete;

    public:
        /**
         * @brief Add @p job to the end of the queue.
         *
         * @param what What the job does, for the log: "bringing in crate.glb".
         * @param job  The job.
         */
        void post(std::string what, Job job);

        /**
         * @brief Run what the finished jobs left for the main thread, and look at the project's files when it is time.
         *
         * Call it every frame.
         *
         * @param ec The frame.
         */
        void update(EditorCoreContext& ec);

        /**
         * @brief Queue a look at the project's files now.
         *
         * @param ec The frame.
         */
        void look(EditorCoreContext& ec);

        /// The meshes left to unwrap for baked light.
        uint32_t unwrapsLeft() const;

        /// The files under `assets/` that the last look found, sorted and relative to the project's root.
        const std::vector<std::string>& files() const { return m_files; }

        /// The names of the loaded assets that do not cook as the last look found their files.
        const std::vector<std::string>& failing() const { return m_failing; }

        /// A counter that changes when files() does.
        uint64_t filesRevision() const { return m_filesRevision; }

        /**
         * @brief The name of every asset of the project, loaded or not.
         *
         * An asset of a file that is gone is left out, once a look has listed the files.
         *
         * @param type The kind of the assets.
         * @return The names, sorted.
         */
        std::vector<std::string> namesOf(AssetType type) const;

    private:
        /// A job that waits for its turn.
        struct Queued {
            std::string what;  ///< As given to post().
            Job         job;
        };

        /// The meshes that the second thread unwraps, one after another.
        struct Unwraps {
            std::vector<std::string> meshes;  ///< Their names, sorted.
            std::atomic<size_t>      at{0};   ///< The mesh that it is at. Their number at the end.
            std::atomic<bool>        ended{false};
        };

        /// What one look found.
        struct Found {
            std::optional<std::vector<std::string>> files;           ///< Those under its assets/, sorted. None when the folder could not be read.
            std::vector<Watched>                    changed;         ///< Loaded assets to reload, because their rows now name another cooked file.
            std::vector<std::string>                failing;         ///< As EditorCook::failing().
            bool                                    failed = false;  ///< Whether one of them failed in this look, and not in one before.
        };

    private:
        /**
         * @brief The loop of the thread.
         *
         * First it deletes what a killed program left half written among the project's files and the editor's own (WholeFileWrite::removeLeftovers).
         */
        void run();

        /// Run what the finished jobs left for the main thread, in order.
        void runCompletions(EditorCoreContext& ec);

        /**
         * @brief Cook what has changed or is new, and remove the rows of files that are gone.
         *
         * Runs on the cook's thread.
         */
        Found lookAt(const std::vector<Watched>& loaded);

        /**
         * @brief Cook each asset of @p loaded whose row is missing or not up to date, and add to @p found each one whose row names another cooked file than the one it holds.
         *
         * Runs on the cook's thread.
         */
        void cookChanged(AssetFolder& folder, const std::vector<Watched>& loaded, Found& found);

        /**
         * @brief Cook each file of @p files that is not in @p served, except an image, which waits until something uses it.
         *
         * Runs on the cook's thread.
         */
        void cookUnserved(
            AssetFolder& folder,
            const std::vector<std::string>& files,
            const std::set<std::string>& served
        );

        /**
         * @brief Take over what a look found.
         *
         * Runs on the main thread.
         */
        void applyLook(EditorCoreContext& ec, Found found);

        /**
         * @brief Read again what the last look found changed.
         *
         * A material or a terrain that has an unsaved edit, or a step in the history, is read as a step of undo, and a warning names the file. So every step finds the asset as it left it.
         */
        void reloadChanged(EditorCoreContext& ec);

        /// Begin to unwrap the meshes that the open world wants, or end the one under way that it does not want any more.
        void unwrapWanted(const EditorCoreContext& ec);

    private:
        std::mutex              m_lock;
        std::condition_variable m_wake;           ///< A job was added, or the object is being destroyed.
        std::deque<Queued>      m_jobs;           ///< Oldest first.
        std::vector<Completion> m_completions;    ///< Oldest first.
        std::atomic<bool>       m_ending{false};  ///< Written under m_lock. A look that is running stops at its next file.
        std::thread             m_thread;

        // Only for the main thread.
        double                   m_sinceLook     = 0.0;  ///< Seconds since the last look was asked for and, once it has ended, since its end.
        std::weak_ptr<void>      m_look;                 ///< Alive while a look is queued, running, or waiting for the frame to take its result.
        std::vector<Watched>     m_toReload;             ///< What the last look found changed. It waits while a play session runs or a gesture is open.
        std::vector<std::string> m_files;
        uint64_t                 m_filesRevision = 0;
        std::vector<std::string> m_failing;
        std::string              m_failingSays;          ///< The message on them, which goes once it is no longer true.
        std::unique_ptr<Unwraps> m_unwraps;              ///< Null before the first.
        std::future<void>        m_unwrapping;           ///< Its thread. After m_unwraps, which it reads.
};

/**
 * @brief Cook a `.material` or `.terrain` file that was just written, and give its loaded asset the file's key (Resource::cooked).
 *
 * The asset gets the key even when the cook fails.
 *
 * @param resources The assets. The file's asset need not be loaded.
 * @param name      The file, relative to the project's root.
 */
void cookWritten(ResourceManager& resources, const std::string& name);

} // namespace Vkm::Engine
