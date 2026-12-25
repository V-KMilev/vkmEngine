#pragma once

#include <vector>

#include "asset_editors/asset_editor.h"
#include "asset_editors/preview_viewport.h"
#include "core/frame/pose_buffer.h"

namespace Vkm::Engine {

struct AnimationClipAsset;
struct SkeletonAsset;

/**
 * @brief The editor of an animation clip.
 *
 * The clip plays on the meshes that are rigged to its skeleton.
 */
class ClipViewer : public AssetEditor {
    public:
        /**
         * @brief A viewer of a clip.
         *
         * @param key The clip handle's key.
         */
        explicit ClipViewer(StorageIndex key);
        ~ClipViewer() override = default;

        ClipViewer(const ClipViewer& other) = delete;
        ClipViewer& operator=(const ClipViewer& other) = delete;

        ClipViewer(ClipViewer && other) = delete;
        ClipViewer& operator=(ClipViewer && other) = delete;

    public:
        const Resource* asset(const ResourceManager& resources) const override;
        void            draw(EditorContext& ec) override;

    private:
        /// Where the clip plays.
        struct Head {
            float time    = 0.0f;  ///< In seconds.
            float speed   = 1.0f;  ///< A factor of the clip's own speed.
            bool  playing = true;
            bool  looping = true;
        };

    private:
        /**
         * @brief Draw the play controls and the clip's facts.
         *
         * @param clip     The clip.
         * @param skeleton The clip's skeleton, or null while it is not loaded.
         */
        void drawDetails(const AnimationClipAsset& clip, const SkeletonAsset* skeleton);

    private:
        PreviewViewport m_viewport;
        PoseBuffer      m_pose;        ///< The pose at m_head's time.
        Head            m_head;
        size_t          m_meshes = 0;  ///< The number of meshes that the view drew.
};

} // namespace Vkm::Engine
