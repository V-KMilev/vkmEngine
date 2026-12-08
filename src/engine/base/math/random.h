#pragma once

#include <cstdint>

namespace Vkm::Engine::Math {

/**
 * @brief PCG32 pseudo-random generator (O'Neill, 2014).
 *
 * The same seed gives the same numbers.
 */
class Rng {
    public:
        Rng() = default;

        /**
         * @brief Make a generator.
         *
         * @param seed   Any value.
         * @param stream The same seed gives unrelated numbers on different streams.
         */
        explicit Rng(uint64_t seed, uint64_t stream = DEFAULT_STREAM) {
            this->seed(seed, stream);
        }

        ~Rng() = default;

        Rng(const Rng& other) = default;
        Rng& operator=(const Rng& other) = default;

        Rng(Rng && other) noexcept = default;
        Rng& operator=(Rng && other) noexcept = default;

    public:
        /**
         * @brief Start again from a seed, as a new generator would.
         *
         * @param seed   Any value.
         * @param stream The same seed gives unrelated numbers on different streams.
         */
        void seed(uint64_t seed, uint64_t stream = DEFAULT_STREAM) {
            m_state = 0u;
            m_inc   = (stream << 1u) | 1u;   // must be odd
            nextU32();
            m_state += seed;
            nextU32();
        }

        /**
         * @brief Draw the next 32 bits.
         *
         * @return Any 32-bit value, each as likely as another.
         */
        uint32_t nextU32() {
            const uint64_t old = m_state;
            m_state = old * 6364136223846793005ULL + m_inc;
            const uint32_t xorshifted = static_cast<uint32_t>(((old >> 18u) ^ old) >> 27u);
            const uint32_t rot        = static_cast<uint32_t>(old >> 59u);
            return (xorshifted >> rot) | (xorshifted << ((0u - rot) & 31u));
        }

        float nextFloat()                     { return (nextU32() >> 8) * (1.0f / 16777216.0f); }
        float nextFloat(float min, float max) { return min + (max - min) * nextFloat(); }

        /**
         * @brief Draw a whole number in a range, each exactly as likely as another.
         *
         * @param min The least, at most @p max.
         * @param max The most; the whole range of int is allowed.
         * @return A value in [min, max].
         */
        int nextInt(int min, int max) {
            const uint32_t span = static_cast<uint32_t>(static_cast<int64_t>(max) - min);
            const uint32_t step = span == UINT32_MAX ? nextU32() : boundedU32(span + 1u);
            return static_cast<int>(min + static_cast<int64_t>(step));
        }

        bool nextBool() { return (nextU32() >> 31u) != 0u; }

    private:
        static constexpr uint64_t DEFAULT_STREAM = 0xda3e39cb94b95bdbULL;  ///< The default increment of PCG's own implementation.

    private:
        /**
         * @brief Draw a value in [0, range), each exactly as likely as another, by Lemire's method (2019).
         *
         * @param range Not zero.
         * @return A value in [0, range).
         */
        uint32_t boundedU32(uint32_t range) {
            uint32_t x   = nextU32();
            uint64_t m   = static_cast<uint64_t>(x) * static_cast<uint64_t>(range);
            uint32_t low = static_cast<uint32_t>(m);
            if (low < range) {
                const uint32_t threshold = (0u - range) % range;
                while (low < threshold) {
                    x   = nextU32();
                    m   = static_cast<uint64_t>(x) * static_cast<uint64_t>(range);
                    low = static_cast<uint32_t>(m);
                }
            }
            return static_cast<uint32_t>(m >> 32u);
        }

    private:
        uint64_t m_state = 0x853c49e6748fea9bULL;  ///< The default state of PCG's own implementation.
        uint64_t m_inc   = DEFAULT_STREAM;         ///< Selects the stream. It must be odd.
};

/**
 * @brief Draws from a generator that each thread has for itself.
 *
 * The numbers cannot be repeated: for that, own an Rng and seed it.
 */
namespace Random {

/**
 * @brief The calling thread's generator, seeded from the clock and a counter.
 *
 * Not inline, because no engine header may hold a thread_local (docs/core/threading.md, "The rules").
 *
 * @return The generator.
 */
Rng& rng();

/**
 * @brief Draw a float in [0, 1).
 *
 * @return The draw.
 */
inline float value() { return rng().nextFloat(); }

/**
 * @brief Draw a float between two others.
 *
 * @param min The lowest value.
 * @param max The upper bound, which rounding can reach.
 * @return The draw.
 */
inline float range(float min, float max) { return rng().nextFloat(min, max); }

/**
 * @brief Draw an integer in [min, max].
 *
 * @param min The lowest value.
 * @param max The highest value, not below @p min.
 * @return The draw.
 */
inline int range(int min, int max) { return rng().nextInt(min, max); }

} // namespace Random

} // namespace Vkm::Engine::Math
