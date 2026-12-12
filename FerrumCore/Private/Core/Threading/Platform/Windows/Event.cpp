#include <Core/Base/PlatformInclude.h>
#include <Core/Logging/Trace.h>
#include <Core/Threading/Event.h>

namespace FE::Threading
{
    void Event::Send()
    {
        FE_Verify(SetEvent(reinterpret_cast<HANDLE>(m_nativeEvent)));
    }


    void Event::Reset()
    {
        FE_Verify(ResetEvent(reinterpret_cast<HANDLE>(m_nativeEvent)));
    }


    void Event::Wait()
    {
        FE_Verify(WaitForSingleObject(reinterpret_cast<HANDLE>(m_nativeEvent), INFINITE) == WAIT_OBJECT_0);
    }


    bool Event::Wait(const uint32_t timeoutMilliseconds)
    {
        const DWORD result = WaitForSingleObject(reinterpret_cast<HANDLE>(m_nativeEvent), timeoutMilliseconds);
        FE_Assert(result == WAIT_OBJECT_0 || result == WAIT_TIMEOUT);
        return result == WAIT_OBJECT_0;
    }


    void Event::Close()
    {
        if (m_nativeEvent == 0)
            return;

        CloseHandle(reinterpret_cast<HANDLE>(m_nativeEvent));
        m_nativeEvent = 0;
    }


    Event Event::CreateAutoReset(const bool initialState)
    {
        return Event{ reinterpret_cast<uintptr_t>(CreateEventW(nullptr, FALSE, initialState, nullptr)) };
    }


    Event Event::CreateManualReset(const bool initialState)
    {
        return Event{ reinterpret_cast<uintptr_t>(CreateEventW(nullptr, TRUE, initialState, nullptr)) };
    }
} // namespace FE::Threading
