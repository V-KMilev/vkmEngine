#pragma once

namespace Vkm::Engine {

/**
 * @brief The signature a cached bake was made from, and whether one was made.
 *
 * differs() compares the whole signature and adopt() records the whole, so no field can be left out of the comparison.
 *
 * @tparam Signature Everything the bake depends on, comparable for equality.
 */
template <typename Signature>
class BakedFrom {
    public:
        BakedFrom()  = default;
        ~BakedFrom() = default;

        BakedFrom(const BakedFrom& other) = default;
        BakedFrom& operator=(const BakedFrom& other) = default;

        BakedFrom(BakedFrom && other) = default;
        BakedFrom& operator=(BakedFrom && other) = default;

    public:
        /// Whether a bake of @p now has to run: none has, or the last was of another.
        bool differs(const Signature& now) const { return !m_baked || !(m_last == now); }

        /// Records that a bake of @p now runs.
        void adopt(const Signature& now) {
            m_last  = now;
            m_baked = true;
        }

        /// Forgets what was baked, so differs() answers true.
        void invalidate() { m_baked = false; }

        /// Whether a bake has run since construction or the last invalidate().
        bool baked() const { return m_baked; }

        /// What the last adopt() was given.
        const Signature& last() const { return m_last; }

    private:
        Signature m_last{};
        bool      m_baked = false;
};

} // namespace Vkm::Engine
