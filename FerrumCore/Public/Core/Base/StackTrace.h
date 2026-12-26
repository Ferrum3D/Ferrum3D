#pragma once
#include <Core/Base/BaseTypes.h>

namespace FE::Trace
{
    //! @brief Describes the source location of an address in the code.
    struct SymbolInfo final
    {
        uintptr_t m_address = 0;
        uint32_t m_lineNumber = 0;
        char m_moduleName[32] = {};
        char m_fileName[260] = {};
        char m_symbolName[256] = {};

        //! @brief Find the symbol that contains an address. This is slow, resolve symbols only when they are displayed.
        [[nodiscard]] static SymbolInfo Resolve(void* ptr);
    };


    //! @brief A handle to a captured call stack.
    //!
    //! Equal call stacks are stored once and never freed, so the handle is cheap to copy and to keep.
    struct CallStack final : public TypedHandle<CallStack, uint32_t>
    {
        static constexpr uint32_t kDefaultMaxFrames = 64;
        static constexpr uint32_t kDefaultSkipFrames = 2;

        //! @brief Capture the call stack of the current thread.
        //!
        //! @param maxFrames  The maximum number of frames to capture.
        //! @param skipFrames The number of innermost frames to skip.
        [[nodiscard]] static FE_FORCE_NOINLINE CallStack Capture(uint32_t maxFrames = kDefaultMaxFrames,
                                                                 uint32_t skipFrames = kDefaultSkipFrames);

        //! @brief Get a null-terminated array of return addresses. Pass them to SymbolInfo::Resolve to get the names.
        [[nodiscard]] void** GetFrames() const;
    };
} // namespace FE::Trace
