// DbgHelp is not thread-safe. Tracy takes this lock around its DbgHelp calls, see TRACY_DBGHELP_LOCK, and so must every other
// user in the process. It lives in the Tracy library because a shared library cannot import it from the executable.
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

namespace
{
    SRWLOCK GDbgHelpLock = SRWLOCK_INIT;
} // namespace


extern "C"
{
    // The lock is initialized statically, since it is taken before Tracy starts.
    void FeDbgHelpInit() {}


    __declspec(dllexport) void FeDbgHelpLock()
    {
        AcquireSRWLockExclusive(&GDbgHelpLock);
    }


    __declspec(dllexport) void FeDbgHelpUnlock()
    {
        ReleaseSRWLockExclusive(&GDbgHelpLock);
    }
}
