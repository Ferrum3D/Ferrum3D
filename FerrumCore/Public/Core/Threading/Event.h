#pragma once
#include <festd/base.h>

namespace FE::Threading
{
    //! @brief A signal that threads can wait for.
    //!
    //! An auto-reset event wakes up one thread and resets, a manual-reset event stays signaled until Reset is called. Blocks the
    //! whole thread, use WaitGroup in jobs.
    struct Event final
    {
        Event() = default;

        ~Event()
        {
            Close();
        }

        Event(Event&& other) noexcept
            : m_nativeEvent(other.m_nativeEvent)
        {
            other.m_nativeEvent = 0;
        }

        Event& operator=(Event&& other) noexcept
        {
            festd::swap(m_nativeEvent, other.m_nativeEvent);
            other.Close();
            return *this;
        }

        //! @brief Signal the event.
        void Send();

        //! @brief Return the event to the non-signaled state.
        void Reset();
        void Wait();

        //! @brief Wait until the event is sent or the timeout elapses; returns false on timeout.
        bool Wait(uint32_t timeoutMilliseconds);

        //! @brief Destroy the event. Does nothing if it was already closed.
        void Close();

        //! @brief Create an event that resets after waking up a single thread.
        //!
        //! @param initialState True to create the event in the signaled state.
        static Event CreateAutoReset(bool initialState = false);

        //! @brief Create an event that stays signaled until it is reset.
        //!
        //! @param initialState True to create the event in the signaled state.
        static Event CreateManualReset(bool initialState = false);

    private:
        uintptr_t m_nativeEvent = 0;

        explicit Event(const uintptr_t nativeEvent)
            : m_nativeEvent(nativeEvent)
        {
        }
    };
} // namespace FE::Threading
