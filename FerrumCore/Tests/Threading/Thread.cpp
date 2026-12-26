#include <Core/Threading/Fiber.h>
#include <Core/Threading/Thread.h>
#include <gtest/gtest.h>

using namespace FE;

namespace
{
    //! Counts the destruction of the functor that owns it, but not of the functors it was moved from.
    struct DestructionCounter final
    {
        explicit DestructionCounter(std::atomic<uint32_t>& count)
            : m_count(&count)
        {
        }

        DestructionCounter(DestructionCounter&& other) noexcept
            : m_count(other.m_count)
        {
            other.m_count = nullptr;
        }

        ~DestructionCounter()
        {
            if (m_count)
                m_count->fetch_add(1);
        }

        std::atomic<uint32_t>* m_count = nullptr;
    };


    void ReportFiberHandle(const FE::Context::TransferParams params)
    {
        *reinterpret_cast<Threading::FiberHandle*>(params.m_userData) = Threading::FiberRuntimeInfo::Get().m_handle;
        FE::Context::Switch(params.m_contextHandle, 0);
    }
} // namespace


TEST(Thread, FunctorSurvivesMoveOfRunningThread)
{
    std::atomic<bool> isStarted = false;
    std::atomic<bool> canFinish = false;
    std::atomic<uint32_t> runCount = 0;
    std::atomic<uint32_t> destructionCount = 0;

    Threading::Thread source{ "MovedThread", [&, counter = DestructionCounter{ destructionCount }] {
                                 isStarted = true;
                                 while (!canFinish)
                                     _mm_pause();

                                 runCount.fetch_add(1);
                             } };
    while (!isStarted)
        _mm_pause();

    Threading::Thread moved = std::move(source);
    EXPECT_FALSE(source.Joinable());
    EXPECT_TRUE(moved.Joinable());

    Threading::Thread assigned;
    assigned = std::move(moved);
    EXPECT_FALSE(moved.Joinable());
    EXPECT_TRUE(assigned.Joinable());

    canFinish = true;
    assigned.Join();
    EXPECT_FALSE(assigned.Joinable());
    EXPECT_EQ(runCount.load(), 1u);
    EXPECT_EQ(destructionCount.load(), 1u);
}


TEST(FiberPool, FibersKnowTheirHandles)
{
    Threading::FiberPool pool{ &ReportFiberHandle };
    for (const bool isExtended : { false, true })
    {
        const Threading::FiberHandle fiber = pool.Rent(isExtended);

        Threading::FiberHandle reportedHandle;
        pool.Switch(fiber, reinterpret_cast<uintptr_t>(&reportedHandle));
        TracyFiberLeave;

        EXPECT_EQ(reportedHandle.m_value, fiber.m_value);
    }
}
