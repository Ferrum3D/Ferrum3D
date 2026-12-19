#include <Core/Base/PlatformInclude.h>
#include <Core/Env/Interrupt.h>
#include <Core/Threading/SpinLock.h>
#include <mutex>

namespace FE::Env
{
    namespace
    {
        Threading::SpinLock GScopeLock;
        uint32_t GScopeCount = 0;
        std::atomic<bool> GIsInterruptRequested = false;


        BOOL WINAPI HandleConsoleControl(const DWORD controlType)
        {
            switch (controlType)
            {
            case CTRL_C_EVENT:
            case CTRL_BREAK_EVENT:
            case CTRL_CLOSE_EVENT:
                GIsInterruptRequested.store(true);
                return TRUE;
            default:
                return FALSE;
            }
        }
    } // namespace


    InterruptScope::InterruptScope()
    {
        std::lock_guard lock{ GScopeLock };
        if (GScopeCount++ != 0)
            return;

        GIsInterruptRequested.store(false);
        SetConsoleCtrlHandler(&HandleConsoleControl, TRUE);
    }


    InterruptScope::~InterruptScope()
    {
        std::lock_guard lock{ GScopeLock };
        if (--GScopeCount == 0)
            SetConsoleCtrlHandler(&HandleConsoleControl, FALSE);
    }


    bool InterruptScope::IsRequested()
    {
        return GIsInterruptRequested.load();
    }
} // namespace FE::Env
