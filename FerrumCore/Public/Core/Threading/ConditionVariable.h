#pragma once
#include <Core/Base/Base.h>
#include <Core/Threading/Mutex.h>

namespace FE::Threading
{
    //! @brief Blocks threads until another thread changes a condition protected by a Mutex.
    //!
    //! Wakeups can be spurious: always check the condition in a loop or use the overloads with a predicate. Blocks the whole
    //! thread, use WaitGroup in jobs.
    struct ConditionVariable final
    {
        ConditionVariable() noexcept;
        ~ConditionVariable() = default;

        ConditionVariable(const ConditionVariable&) = delete;
        ConditionVariable& operator=(const ConditionVariable&) = delete;

        //! @brief Wake up one of the waiting threads.
        void NotifyOne() noexcept;

        //! @brief Wake up all waiting threads.
        void NotifyAll() noexcept;

        //! @brief Release the lock, wait for a notification and acquire the lock again.
        void Wait(std::unique_lock<Mutex>& lock);

        //! @brief Wait for a notification for a limited time.
        //!
        //! @return False if the timeout expired.
        bool WaitFor(std::unique_lock<Mutex>& lock, uint32_t milliseconds);

        //! @brief Wait until the predicate returns true. The predicate is called with the lock held.
        template<class TPredicate>
        void Wait(std::unique_lock<Mutex>& lock, TPredicate&& predicate)
        {
            while (!predicate())
                Wait(lock);
        }

        //! @brief Wait until the predicate returns true for a limited time.
        //!
        //! @return The last value returned by the predicate.
        template<class TPredicate>
        bool WaitFor(std::unique_lock<Mutex>& lock, const uint32_t milliseconds, TPredicate&& predicate)
        {
            while (!predicate())
            {
                if (!WaitFor(lock, milliseconds))
                    return predicate();
            }
            return true;
        }

    private:
        uintptr_t m_nativeConditionVariable = 0;
    };
} // namespace FE::Threading
