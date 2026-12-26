#pragma once
#include <Core/Base/Base.h>

namespace FE::Threading
{
    //! @brief A counting semaphore that blocks the thread.
    struct Semaphore final
    {
        explicit Semaphore(uint32_t initialValue = 0);
        ~Semaphore();

        Semaphore(const Semaphore&) = delete;
        Semaphore(Semaphore&&) = delete;
        Semaphore& operator=(const Semaphore&) = delete;
        Semaphore& operator=(Semaphore&&) = delete;

        //! @brief Decrement the counter, blocking the thread while it is zero.
        void Acquire();

        //! @brief Increment the counter and wake up a waiting thread.
        void Release();

        //! @brief Increase the counter by `count` and wake up waiting threads.
        void Release(uint32_t count);

    private:
        intptr_t m_semaphore;
    };
} // namespace FE::Threading
