#pragma once
#include <memory_resource>

namespace FE::Trace::StackTrace::Internal
{
    //! Open the symbol session of the process. Must precede the start of the profiler: its worker holds the DbgHelp lock
    //! while it loads the symbols of all modules and drivers.
    void InitSymbols();

    void Init(std::pmr::memory_resource* allocator);
    void Shutdown();
} // namespace FE::Trace::StackTrace::Internal
