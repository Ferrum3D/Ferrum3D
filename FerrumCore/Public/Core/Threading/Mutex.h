#pragma once
#include <Core/Base/Base.h>

namespace FE::Threading
{
    struct ConditionVariable;

    //! @brief A mutex that spins for a short time and then blocks the thread.
    //!
    //! Works on any thread. Do not hold it while waiting for a job: the fiber may resume on another thread. Use FiberMutex for
    //! that. Compatible with `std::lock_guard` and `std::unique_lock`.
    //!
    //! See @guide{programming-guide/core/threading,Threading}.
    struct Mutex final
    {
        Mutex(const Mutex&) = delete;
        Mutex& operator=(const Mutex&) = delete;

        Mutex() noexcept
            : Mutex(500)
        {
        }

        explicit Mutex(uint32_t spinCount) noexcept;
        ~Mutex();

        //! @brief Acquire the mutex, blocking the thread if it is held by another one.
        void lock() noexcept;

        //! @brief Acquire the mutex if it is free.
        //!
        //! @return True if the mutex was acquired.
        bool try_lock();

        //! @brief Release the mutex. Must be called by the thread that acquired it.
        void unlock();

    private:
        friend ConditionVariable;

        uint64_t m_nativeMutex[5];
    };
} // namespace FE::Threading
