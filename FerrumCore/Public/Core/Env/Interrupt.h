#pragma once
#include <Core/Base/Base.h>

namespace FE::Env
{
    //! @brief While any scope is alive, a console interrupt asks the process to stop instead of ending it.
    //!
    //! Interrupts are Ctrl+C, Ctrl+Break and closing the console on Windows, and SIGINT, SIGTERM and SIGHUP on POSIX
    //! systems. The process polls IsRequested and stops on its own. Windows ends a process shortly after its console
    //! closes regardless. Creating the first scope clears an earlier request.
    struct InterruptScope final
    {
        InterruptScope();
        ~InterruptScope();

        InterruptScope(const InterruptScope&) = delete;
        InterruptScope& operator=(const InterruptScope&) = delete;

        //! @brief Test whether an interrupt has arrived since the first scope was created.
        [[nodiscard]] static bool IsRequested();
    };
} // namespace FE::Env
