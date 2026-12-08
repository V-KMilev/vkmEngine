#pragma once

#include <string>
#include <vector>

#include "core/system.h"
#include "core/frame/splash_frame.h"

namespace Vkm::Engine {

/**
 * @brief Shows the engine's ident at startup, then the game's logos (Project::splash), over black.
 *
 * It plays once per process.
 */
class SplashSystem : public System {
    public:
        static constexpr float FADE_SECONDS = 1.0f;  ///< How long each entry fades in, and how long it fades out.

    public:
        SplashSystem() = default;
        ~SplashSystem() override = default;

        SplashSystem(const SplashSystem& other) = delete;
        SplashSystem& operator=(const SplashSystem& other) = delete;

        SplashSystem(SplashSystem && other) = delete;
        SplashSystem& operator=(SplashSystem && other) = delete;

    public:
        /// Add the engine's ident and then the logos of the project that is open.
        void init(FrameContext& ctx) override;

        void update(FrameContext& ctx) override;

    private:
        struct Entry {
            NamedImage logo;
            NamedImage shape;           ///< Only for the ident.
            NamedImage glow;            ///< Only for the ident.
            NamedImage caption;
            float      hold   = 0.0f;   ///< How long it shows between its fades, in seconds. Unused for the ident.
            bool       reveal = false;  ///< Only for the ident (SplashFrame::reveal).
        };

    private:
        /// How many seconds @p entry shows, with its fades.
        static float spanOf(const Entry& entry);

        /**
         * @brief Add @p entry to the end of the sequence.
         *
         * One whose logo is missing is skipped with a warning.
         *
         * @param entry What to show, and for how long.
         */
        void addEntry(Entry entry);

    private:
        std::vector<Entry> m_entries;
        size_t             m_current = 0;     ///< m_entries.size() when all are done.
        float              m_elapsed = 0.0f;  ///< How many seconds the current entry has shown.
        SplashFrame        m_frame;           ///< What ctx.splash points to.
};

} // namespace Vkm::Engine
