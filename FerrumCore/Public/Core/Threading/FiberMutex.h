#pragma once
#include <Core/Jobs/WaitGroup.h>
#include <Core/Threading/SpinLock.h>

namespace FE::Threading
{
    // Non-recursive mutex. Contended acquisition suspends the current job fiber.
    //! @brief A mutex for jobs that suspends the fiber instead of blocking the thread.
    //!
    //! While a job waits for the mutex, its worker thread executes other jobs. It can be held across WaitGroup::Wait. The mutex
    //! is not recursive and is passed to the waiting fibers in the order of arrival. Only jobs can use it.
    //!
    //! See @guide{programming-guide/core/threading,Threading}.
    struct FiberMutex final
    {
        FiberMutex() = default;
        ~FiberMutex();
        FiberMutex(const FiberMutex&) = delete;
        FiberMutex& operator=(const FiberMutex&) = delete;

        //! @brief Acquire the mutex, suspending the current fiber if it is held by another one.
        void lock();

        //! @brief Acquire the mutex if it is free.
        //!
        //! @return True if the mutex was acquired.
        bool try_lock();

        //! @brief Release the mutex or pass it to the first waiting fiber.
        void unlock();

        //! @brief Get the number of fibers waiting for the mutex.
        [[nodiscard]] uint32_t GetWaiterCount();

    private:
        struct Waiter;

        SpinLock m_lock;
        Waiter* m_first = nullptr;
        Waiter* m_last = nullptr;
        uint32_t m_waiters = 0;
        bool m_held = false;
    };
} // namespace FE::Threading
