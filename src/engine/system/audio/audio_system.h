#pragma once

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "vkm_audio/acoustics.h"
#include "vkm_audio/device.h"

#include "base/event/event_bus.h"
#include "core/system.h"
#include "ecs/entity.h"
#include "resource/asset/audio_clip_asset.h"
#include "system/audio/audio_events.h"
#include "system/audio/weather_sounds.h"
#include "system/physics/query.h"

namespace Vkm::Engine {

class EventBus;
class HiddenSet;
struct AudioSource;
struct Project;

/**
 * @brief Plays the AudioSource components and the scene's weather as the AudioListener hears them.
 *
 * A hidden source is silent.
 *
 * The voices are kept here and not in the component, so a copied entity never shares one.
 */
class AudioSystem : public System {
    public:
        AudioSystem() = default;
        ~AudioSystem() override = default;

        AudioSystem(const AudioSystem& other) = delete;
        AudioSystem& operator=(const AudioSystem& other) = delete;

        AudioSystem(AudioSystem && other) = delete;
        AudioSystem& operator=(AudioSystem && other) = delete;

    public:
        void init(FrameContext& ctx) override;
        void update(FrameContext& ctx) override;
        void shutdown(FrameContext& ctx) override;

        /**
         * @brief The audio device, for tools.
         *
         * A game does not use it.
         *
         * @return The device that this system plays through.
         */
        Audio::Device& device() { return m_device; }

        /**
         * @brief Run without opening a device.
         *
         * Call it before init().
         *
         * @param silent True to keep the device closed.
         */
        void setSilent(bool silent = true) { m_silent = silent; }

        /**
         * @brief The voice that plays the AudioSource of @p entity.
         *
         * Only ask the device about it. A voice that other code stops looks finished to this system, which then sets `playing` to false.
         *
         * @param entity A destroyed entity has no voice.
         * @return The voice, or 0 when nothing plays.
         */
        Audio::VoiceId voiceOf(EntityId entity) const;

        /**
         * @brief Stop every voice, and drop the requests that have not started.
         */
        void stopEverything();

    private:
        /**
         * @brief The voice of one AudioSource.
         */
        struct ActiveVoice {
            EntityId        entity;
            AudioClipHandle clip;
            Audio::VoiceId  voice       = 0;
            uint64_t        seenOnFrame = 0;
            float           blocked     = 0.0f;  ///< The share of the rays that were blocked when last measured.
            float           occlusion   = 0.0f;  ///< What is heard, easing toward `blocked`.
            Audio::BusId    bus         = 0;     ///< The device's bus it plays on, found when it started.
        };

        /**
         * @brief A request that waits to start.
         */
        struct Asked {
            PlaySoundEvent request;
            uint64_t       world = 0;  ///< The Scene::epoch when it arrived.
        };

        /**
         * @brief The acoustics of this frame.
         */
        struct Listen {
            bool on       = false;
            bool rings    = false;  ///< Whether sounds get the room's reverb: the acoustics are on and AcousticsSettings::reverb is above 0.
            bool gathered = false;  ///< Whether m_world holds the colliders of this frame. Only world() sets it.
        };

        /**
         * @brief One AudioSource in this frame.
         */
        struct Heard {
            EntityId     entity;
            AudioSource& source;            ///< `playing` and `started` are written back to it.
            glm::vec3    position;          ///< In world space. The origin when it has no Transform.
            bool         acoustic = false;  ///< Whether the colliders shape the sound.
        };

        using Voices = std::unordered_map<uint32_t, ActiveVoice>;

    private:
        /**
         * @brief Set the master gain, and place the ear at the listener, or else at the active camera.
         *
         * Without either, sounds with a position are silent.
         *
         * @param ctx Gives the scene and the player's volume.
         */
        void updateListener(FrameContext& ctx);

        /**
         * @brief Start, update or stop the voice of one source.
         *
         * @param ctx    Gives the scene and the assets.
         * @param listen The acoustics of this frame.
         * @param heard  The source to bring up to date.
         */
        void reconcileSource(FrameContext& ctx, Listen& listen, const Heard& heard);

        /**
         * @brief The voice that belongs to @p heard.
         *
         * One whose entity or clip has changed is stopped first.
         *
         * @param heard The source and its entity.
         * @return The end of m_voices when there is none.
         */
        Voices::iterator currentVoice(const Heard& heard);

        /**
         * @brief Give a playing voice the values its source has now.
         *
         * @param ctx    Gives the scene.
         * @param listen The acoustics of this frame.
         * @param active Receives the occlusion.
         * @param heard  The source of the voice.
         * @param params The values from the source.
         */
        void followVoice(
            FrameContext& ctx,
            Listen& listen,
            ActiveVoice& active,
            const Heard& heard,
            Audio::VoiceParams params
        );

        /**
         * @brief Start to play a source.
         *
         * When the clip is missing or the device gives no voice, `playing` becomes false.
         *
         * @param ctx    Gives the scene and the assets.
         * @param listen The acoustics of this frame.
         * @param heard  The source to start.
         * @param params The values from the source.
         */
        void startVoice(FrameContext& ctx, Listen& listen, const Heard& heard, Audio::VoiceParams params);

        /**
         * @brief Measure the room around the ear while the scene has a reverb and a sound that uses the acoustics plays or starts.
         *
         * @param ctx Gives the scene and the clock.
         * @return The acoustics of this frame.
         */
        Listen updateAcoustics(FrameContext& ctx);

        /**
         * @brief Draw the acoustic rays while DebugCategory::Acoustics is shown: the room's, and those from the ear to each source.
         *
         * @param ctx    Gives the scene and the host's DebugDraw.
         * @param listen Nothing is drawn while they are off.
         */
        void drawAcoustics(FrameContext& ctx, Listen& listen);

        /**
         * @brief Whether a sound that uses the acoustics plays or starts in this frame.
         *
         * @param scene  Its AudioSources are checked, and the requests that start in this frame.
         * @param hidden Its sources are silent; null for none.
         * @return True when there is such a sound.
         */
        bool hearsShaped(Scene& scene, const HiddenSet* hidden) const;

        /**
         * @brief The colliders that sound can hit, around the ear and the sounds of this frame.
         *
         * The first call of a frame gathers them.
         *
         * @param ctx    Gives the scene.
         * @param listen Marked as gathered.
         * @return Valid until update() returns, because a tick can replace the collision meshes it points into.
         */
        const QueryParts& world(FrameContext& ctx, Listen& listen);

        /**
         * @brief The share of the rays from the ear to @p position that the colliders block.
         *
         * @param ctx         Gives the scene.
         * @param listen      The acoustics of this frame.
         * @param position    In world space.
         * @param minDistance The source's near distance. It sets how far around the sound the side rays aim.
         * @param body        Does not block the sound. May be null.
         * @return 0 when the sound is heard directly, 1 when everything is blocked.
         */
        float blockedShare(
            FrameContext& ctx,
            Listen& listen,
            const glm::vec3& position,
            float minDistance,
            EntityId body
        );

        /**
         * @brief Play the scene's weather while the world is played.
         *
         * @param ctx    Gives the scene and the clock.
         * @param listen The acoustics of this frame.
         */
        void playWeather(FrameContext& ctx, Listen& listen);

        /**
         * @brief The device's bus for a sound that names @p bus.
         *
         * @param project Its soundBuses and defaultSoundBus.
         * @param bus     Empty for the default bus.
         * @return The bus of the master alone when the project has no default, or does not list the name, which warns once for each name.
         */
        Audio::BusId busOf(const Project& project, const std::string& bus);

        /**
         * @brief Stop every voice, and forget the room and the requests of a world that was replaced.
         */
        void endWorld();

        /**
         * @brief Start every PlaySoundEvent that arrived before this update.
         *
         * One that is too far away to hear is dropped.
         *
         * @param ctx    Gives the assets.
         * @param listen The acoustics of this frame.
         */
        void startPendingRequests(FrameContext& ctx, Listen& listen);

        /**
         * @brief Log, once in each world, that a sound with a position has nothing to hear it.
         *
         * Not where the device stays closed (setSilent), as on a server: no sound is heard there.
         *
         * @param spatial Whether the voice has a position. For one without, nothing is logged.
         */
        void warnIfNoListener(bool spatial);

        /**
         * @brief Log, once for each clip in each world, that a sound with a position has more than one channel (docs/audio/using.md, "Where it is heard from").
         *
         * @param asset   The clip.
         * @param spatial Whether the voice has a position. For one without, nothing is logged.
         */
        void warnIfStereoSpatial(const AudioClipAsset& asset, bool spatial);

    private:
        Audio::Device           m_device;
        bool                    m_silent = false;
        std::optional<uint32_t> m_voiceLimit;  ///< The project's Project::voiceLimit, as the device was last given it. None before the first update().

        Voices m_voices;  ///< By the slot of the source's entity.

        std::set<std::string> m_unlistedBuses;  ///< The names warned of as none of the project's soundBuses.

        std::vector<Asked> m_pending;

        std::vector<Asked> m_starting;  ///< Those that this update starts. A member so that it keeps its memory.

        ListenerId m_playListener = 0;  ///< 0 when there is none.

        uint64_t m_worldEpoch = 0;  ///< The Scene::epoch of the last frame.

        uint64_t m_frame = 0;

        bool      m_hasListener = false;
        glm::vec3 m_listenerPosition{0.0f};

        bool m_warnedNoListener = false;

        std::unordered_set<std::string> m_warnedStereoClips;  ///< By name, because another asset can take over a handle's slot.

        WeatherSounds m_weather;
        float         m_covered   = 0.0f;  ///< The share of the sky over the ear that the colliders hid when last measured.
        float         m_sheltered = 0.0f;  ///< How dull the weather is heard, easing toward what that asks for.
        float         m_roof      = 0.0f;  ///< How close a roof was over the ear when last measured, as roofOver() says it.
        float         m_roofed    = 0.0f;  ///< How loud the rain is heard on that roof, easing toward it.

        Audio::Acoustics::Ear m_ear;    ///< Measures the room around the ear.
        QueryParts            m_world;  ///< Read it only through world(), because it is out of date in the next frame. A member so that it keeps its memory.
};

} // namespace Vkm::Engine
