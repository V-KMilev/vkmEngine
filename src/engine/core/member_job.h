#pragma once

#include <cstdint>
#include <optional>

#include "core/frame_work.h"

namespace Vkm::Engine {

/**
 * @brief A FrameJob whose next() and run() are two private methods of its owner.
 *
 * @tparam Owner Holds the job and outlives the lane it is added to.
 */
template <typename Owner>
class MemberJob final : public FrameJob {
    public:
        using Next = std::optional<Piece> (Owner::*)();
        using Run  = uint64_t (Owner::*)(uint64_t most);

        MemberJob(Owner& owner, Next nextOf, Run runOf) : m_owner(owner), m_next(nextOf), m_run(runOf) {}
        ~MemberJob() override = default;

        MemberJob(const MemberJob& other) = delete;
        MemberJob& operator=(const MemberJob& other) = delete;

        MemberJob(MemberJob && other) = delete;
        MemberJob& operator=(MemberJob && other) = delete;

    public:
        std::optional<Piece> next() override { return (m_owner.*m_next)(); }

        uint64_t run(uint64_t most) override { return (m_owner.*m_run)(most); }

    private:
        Owner& m_owner;
        Next   m_next;
        Run    m_run;
};

} // namespace Vkm::Engine
