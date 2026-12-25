#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "vkm_platform/process/file_lock.h"

#include "ecs/entity.h"
#include "selection.h"
#include "session/scene_recovery.h"
#include "world_stamp.h"

namespace Vkm::Engine {

class Scene;
struct Document;
struct EditorState;
struct FrameContext;
class BehaviorSystem;
class CameraControllerSystem;
class CommandStack;
class PlaySnapshot;
class ScriptModule;

/// What the editor has marked in a world, by entity id.
struct EditorMarks {
    Selection             selection;
    std::vector<EntityId> hidden;   ///< As Document::hiddenInView.
    std::vector<EntityId> locked;   ///< As Document::lockedInView.
    EntityId              through;  ///< The camera that the view looks through, or null.
};

/**
 * @brief Opens and saves the world on the screen, and keeps its crash copy.
 *
 * It knows nothing of play sessions: what needs one stopped goes through WorldChanges.
 */
class SceneSession {
    public:
        SceneSession(CameraControllerSystem& cameraController, BehaviorSystem& behaviors);
        ~SceneSession();

        SceneSession(const SceneSession& other) = delete;
        SceneSession& operator=(const SceneSession& other) = delete;

        SceneSession(SceneSession && other) = delete;
        SceneSession& operator=(SceneSession && other) = delete;

        /**
         * @brief Save the scene, and the project's settings if they have edits.
         *
         * A scene without a file asks for one. Of a file that was changed outside the editor only the second save writes over it.
         *
         * @param ctx   The frame.
         * @param state Records the save and shows the toasts.
         */
        void save(FrameContext& ctx, EditorState& state);

        /**
         * @brief Replace the world by the engine's default scene, without a file.
         *
         * The current world stays when it cannot be opened.
         *
         * @param ctx   The frame.
         * @param state Gets the new Document.
         */
        void newScene(FrameContext& ctx, EditorState& state);

        /**
         * @brief Clear the world and drop its assets, to make room for another project's.
         *
         * Call it while the gameplay module is loaded, because the behaviors end here.
         *
         * @param ctx   The frame.
         * @param state Gets the new Document.
         */
        void clearWorld(FrameContext& ctx, EditorState& state);

        /// Ask the user for the scene's file.
        void requestSaveAs(EditorState& state);

        /**
         * @brief Save the scene to @p path and make that its file, and save the project's settings.
         *
         * A project without an entry scene takes this one.
         *
         * @param ctx   The frame.
         * @param state Records the save and shows the toasts.
         * @param path  Absolute, inside the project.
         */
        void saveAs(FrameContext& ctx, EditorState& state, const std::string& path);

        /**
         * @brief Open the scene at @p path under the loading screen.
         *
         * An entity with the name of the active one is selected again.
         *
         * @param ctx   The frame.
         * @param state Gets the new Document. It keeps its own when the scene cannot be read.
         * @param path  Absolute.
         */
        void loadPath(FrameContext& ctx, EditorState& state, const std::string& path);

        /**
         * @brief Open the first world of a project.
         *
         * The default scene stands in, without a file, when there is no entry scene or it does not open.
         *
         * @param ctx        The frame.
         * @param state      Gets the new Document.
         * @param entryScene Relative to the project's root. Empty for none.
         */
        void openEntryScene(FrameContext& ctx, EditorState& state, const std::string& entryScene);

        /**
         * @brief Write the crash copy every SceneRecovery::INTERVAL of unsaved changes.
         *
         * While a game plays the time stands still, and only an edit of the project's settings is copied, as soon as it is over. Stop drops every other one.
         *
         * Call it every frame.
         *
         * @param ctx     The frame.
         * @param state   Holds the document.
         * @param playing Whether a play session runs.
         */
        void updateRecoveryCopy(const FrameContext& ctx, const EditorState& state, bool playing);

        /**
         * @brief Leave a copy of what is unsaved, as Play begins and as the editor ends without asking, for example after an interrupt.
         *
         * Without unsaved changes this session's copy is deleted.
         *
         * @param ctx     The frame.
         * @param state   Holds the document.
         * @param playing Whether a play session runs. The copy from its start then gets the project's settings alone.
         */
        void leaveCopy(const FrameContext& ctx, const EditorState& state, bool playing);

        /**
         * @brief Give up the unsaved changes and their copy, as the editor quits.
         *
         * @param ctx   Gives the project's settings.
         * @param state Counts as saved from now on.
         */
        void giveUpChanges(const FrameContext& ctx, EditorState& state);

        /// Delete the copy that was offered (ProjectView::recoveryOffer), unless another editor has taken it since.
        void discardRecovery() const;

        /**
         * @brief Open the copy that was offered (ProjectView::recoveryOffer), with its changes unsaved, unless another editor has taken it since.
         *
         * An asset that has no file in the project yet gets one. The settings that were edited are one undo step. The copy stays when an asset could not be brought back.
         *
         * @param ctx   The frame.
         * @param state Gets the new Document.
         * @param path  The file of the scene that was offered. Empty for a scene without one.
         */
        void recover(FrameContext& ctx, EditorState& state, const std::string& path);

        /**
         * @brief Replace the gameplay module by its new build, and carry over the behaviors in the world and in its undo history.
         *
         * @param ctx     The frame.
         * @param history The world's undo history, whose steps hold behaviors too.
         * @param module  Its new build is on disk.
         * @return False when the new build could not be loaded. The old one then stays.
         */
        bool reloadCode(FrameContext& ctx, CommandStack& history, ScriptModule& module);

        /// What the editor has marked in the open world, which @p document describes.
        EditorMarks marks(const Document& document) const;

        /**
         * @brief Put back the world of @p snapshot with the same entity ids, its undo history and its marks.
         *
         * What the game carries from world to world stays.
         *
         * @param ctx      The frame.
         * @param state    Gets the history and the marks.
         * @param snapshot Its world is moved out. PlaySnapshot::hasWorld() stays true until release().
         * @param marks    What the editor had marked. Entities that are gone are left out.
         */
        void restore(FrameContext& ctx, EditorState& state, PlaySnapshot& snapshot, const EditorMarks& marks);

        /**
         * @brief Write the editor's settings: the person's and, while a project is open, the project's with where its scene is seen from.
         *
         * Call it before anything that may end the editor or the project.
         *
         * @param state What is written. It stores the viewpoint first.
         */
        void saveEditorSettings(EditorState& state) const;

        /**
         * @brief The path of the scene that is opening, or of the open one when none is.
         *
         * @param document Gives the open scene's path.
         */
        const std::string& opening(const Document& document) const;

    private:
        /// Why the engine's default scene is opened.
        enum class DefaultFor {
            NewScene,  ///< File > New.
            StandIn,   ///< The first world of a project whose entry scene is missing or did not load.
        };

        /**
         * @brief This session's copy of the open scene.
         *
         * Any other copy on the disk was left by a crash, or another editor holds its claim.
         */
        struct Copy {
            std::filesystem::path             file;    ///< Empty for none.
            std::optional<Platform::FileLock> claim;   ///< SceneRecovery::claim() of the file.
            std::optional<WorldStamp>         holds;   ///< The world in it. None while a gesture was open, when not all of it was kept, and for one that writeSettingsCopy() made.
            SceneRecovery::Source             source;  ///< As it is written beside the copy.
        };

        /// What loadPath() remembers until the new world is there.
        struct Opening {
            std::string path;
            std::string selected;  ///< The name of the active entity.
        };

    private:
        /**
         * @brief Write a copy of what is unsaved, in the scene and in the project's settings, into EditorSettings::recoveryFolder, unless the last one has it all.
         *
         * A copy that a crash left is not written over.
         *
         * @param ctx   The frame. Its world is the authored one, not a play session's.
         * @param state Holds the document.
         */
        void writeRecoveryCopy(const FrameContext& ctx, const EditorState& state);

        /**
         * @brief Write the project's settings into the copy while a game plays, unless it has them.
         *
         * Without a copy nothing was unsaved as Play began, so a new one takes the scene from its file. The world is the game's.
         *
         * @param ctx   Gives the project's settings.
         * @param state Holds the document.
         */
        void writeSettingsCopy(const FrameContext& ctx, const EditorState& state);

        /**
         * @brief Delete this session's copy.
         *
         * One that a crash left stays.
         */
        void dropCopy();

        /**
         * @brief Write the scene to @p path, and the changed terrains and materials to their files.
         *
         * @param ctx   The frame.
         * @param state Records the save and shows the toasts.
         * @param path  Absolute.
         * @return False when anything failed. The scene then still counts as unsaved.
         */
        bool writeScene(FrameContext& ctx, EditorState& state, const std::string& path);

        /**
         * @brief Finish an open: update the editor for the new world, or report that it could not be loaded.
         *
         * @param ctx     The frame in which the open ended.
         * @param state   Gets the new Document.
         * @param opening What was remembered from before.
         * @param loaded  When false, the current world and its Document stay.
         */
        void finishOpen(FrameContext& ctx, EditorState& state, const Opening& opening, bool loaded);

        /**
         * @brief Open the engine's default scene without a file.
         *
         * @param ctx    The frame.
         * @param state  Gets the new Document.
         * @param why    Why it is opened.
         * @param failed The entry scene that did not load, whose copy is offered. Empty for none.
         */
        void openDefaultScene(
            FrameContext& ctx,
            EditorState& state,
            DefaultFor why,
            const std::string& failed = {}
        );

        /**
         * @brief Make a new Document for the world that has replaced the old one, and delete the old one's crash copy.
         *
         * The view stops looking through a camera of the old world.
         *
         * @param ctx   Gives the new world.
         * @param state Gets the new Document.
         * @param path  The world's file. Empty for none.
         */
        void resetDocument(FrameContext& ctx, EditorState& state, const std::string& path);

        /**
         * @brief Store where the open scene is seen from (ProjectView::sceneViews).
         *
         * Call it before another scene is opened and before the settings are written.
         *
         * @param state Gives the scene's path, and stores the viewpoint.
         */
        void rememberView(EditorState& state) const;

        /**
         * @brief Set the viewpoint stored for the open scene.
         *
         * Without one, the view starts from the scene's active camera.
         *
         * @param scene The open scene.
         * @param state Gives the scene's path and the stored viewpoints.
         */
        void restoreView(const Scene& scene, const EditorState& state);

        /**
         * @brief The newest copy that a crash left of a scene with unsaved changes in it.
         *
         * A copy that holds nothing unsaved is deleted.
         *
         * @param state     Gives the project's settings.
         * @param scenePath The scene's file. Empty for a scene without one.
         * @return The copy, or empty when there is none.
         */
        std::filesystem::path unsavedCopy(const EditorState& state, const std::string& scenePath) const;

        /**
         * @brief Offer the unsavedCopy() of a scene (ProjectView::recoveryOffer), if it has one.
         *
         * @param state     Gets the offer.
         * @param scenePath The scene's file. Empty for a scene without one.
         * @return Whether a copy is offered.
         */
        bool offerRecovery(EditorState& state, const std::string& scenePath);

        /**
         * @brief Offer the copy of a scene that was never saved or, when there is none, of a scene whose file is gone.
         *
         * @param state Gets the offer.
         */
        void offerSceneWithoutFile(EditorState& state);

        /**
         * @brief Name each scene that has an unsavedCopy() and is not offered now, in a toast and in the log.
         *
         * Its copy is offered only once that scene opens. Call this as a project opens, after the offer.
         *
         * @param state Gets the toasts, and knows which scene is offered.
         */
        void warnOfOtherCopies(EditorState& state) const;

    private:
        CameraControllerSystem& m_cameraController;
        BehaviorSystem&         m_behaviors;

        std::optional<std::string> m_arriving;  ///< The path of the scene that is opening: empty for one without a file, none while nothing is opening.

        Copy m_copy;

        std::filesystem::path m_offered;  ///< The copy that was offered last. Recover and Discard touch no other.

        float m_recoveryTimer = 0.0f;  ///< Seconds of unsaved changes since the last copy.
};

} // namespace Vkm::Engine
