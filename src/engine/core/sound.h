#pragma once

#include <filesystem>

namespace Vkm::Engine {

/**
 * @brief The player's master volume over every sound.
 *
 * Held as a slider shows it, 0 silent to 1 full; the mix takes gain(). A scene's AudioListener::volume multiplies with it.
 */
class Sound {
    public:
        Sound()  = default;
        ~Sound() = default;

        Sound(const Sound& other) = default;
        Sound& operator=(const Sound& other) = default;

        Sound(Sound && other) = default;
        Sound& operator=(Sound && other) = default;

    public:
        /**
         * @brief Play every sound at @p volume from this frame, kept as the player's choice.
         *
         * @param volume Clamped to 0 silent .. 1 full; one not finite changes nothing.
         */
        void setVolume(float volume);

        /// As a slider shows it, 0 silent to 1 full.
        float volume() const { return m_volume; }

        /// The gain the mix takes: the volume squared, so the slider's middle sounds about half as loud.
        float gain() const { return m_volume * m_volume; }

        /// Play at full again, dropping what a game set; the player's file stays as it is. For the host.
        void reset() { m_volume = 1.0f; }

        /**
         * @brief Keep the player's volume in @p file: read and played at now, written whenever setVolume() changes it.
         *
         * One that cannot be read keeps full, with a warning.
         *
         * @param file The player's file, in Roots::playerRoot.
         */
        void persistChoicesIn(std::filesystem::path file);

    private:
        float                 m_volume = 1.0f;
        std::filesystem::path m_choicesFile;  ///< Empty for none.
};

} // namespace Vkm::Engine
