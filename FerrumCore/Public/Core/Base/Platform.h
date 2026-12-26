#pragma once
#include <Core/Base/CompilerTraits.h>
#include <Core/Base/PlatformTraits.h>

namespace FE::Platform
{
    //! @brief Describes the processor and the instruction sets it supports.
    struct CpuInfo final
    {
        uint32_t m_processorGroups = 0;
        uint32_t m_numaNodes = 0;
        uint32_t m_physicalCores = 0;
        uint32_t m_logicalCores = 0;

        char m_vendorId[13] = {};
        char m_cpuName[49] = {};

        struct
        {
            bool m_sse41 : 1;
            bool m_sse42 : 1;
            bool m_avx : 1;
            bool m_avx2 : 1;
            bool m_f16c : 1;
        } m_flags = {};

        //! @brief Check if the processor supports the instruction sets required by the engine: AVX2 and F16C.
        [[nodiscard]] bool MeetsMinimalRequirements() const
        {
            return m_flags.m_avx2 && m_flags.m_f16c;
        }
    };

    //! @brief Get the information about the processor of the current machine.
    CpuInfo GetCpuInfo();

    //! @brief Check if a debugger is attached to the process.
    bool IsDebuggerPresent();

    //! @brief Show an error that prevents the application from starting in a message box and break into the debugger.
    void FatalInitError(const char* message);
} // namespace FE::Platform
