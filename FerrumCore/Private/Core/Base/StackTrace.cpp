#include <Core/Base/PlatformInclude.h>
#include <Core/Base/StackTrace.h>
#include <Core/Base/StackTracePrivate.h>
#include <Core/Containers/SegmentedVector.h>
#include <Core/Env/Environment.h>
#include <Core/Memory/LinearAllocator.h>
#include <Core/Memory/Memory.h>
#include <festd/unordered_map.h>

#if FE_DEVELOPMENT
#    include <Core/Base/Base.h>
#    include <DbgHelp.h>
#    include <xxhash.h>
#    pragma comment(lib, "dbghelp.lib")

// Exported by the Tracy library, see cmake/ThirdParty/tracy/DbgHelpLock.cpp.
extern "C" __declspec(dllimport) void FeDbgHelpLock();
extern "C" __declspec(dllimport) void FeDbgHelpUnlock();

namespace FE::Trace
{
    namespace
    {
        //! DbgHelp is not thread-safe, and the symbol worker of Tracy uses it concurrently.
        struct DbgHelpLockGuard final
        {
            DbgHelpLockGuard()
            {
                FeDbgHelpLock();
            }

            ~DbgHelpLockGuard()
            {
                FeDbgHelpUnlock();
            }

            DbgHelpLockGuard(const DbgHelpLockGuard&) = delete;
            DbgHelpLockGuard& operator=(const DbgHelpLockGuard&) = delete;
        };


        //
        // We cannot use the default allocator here since the primary usage of stack traces is to
        // track down memory leaks. So we might end up with a recursive allocation.
        //
        // Instead, we allocate virtual memory directly to avoid this issue.
        // The purpose of this proxy allocator is to align allocation size to the page size,
        // so we don't trigger assertions in our AllocateVirtual() function.
        //
        struct StackCacheAllocator final : public std::pmr::memory_resource
        {
        private:
            void* do_allocate(const size_t byteSize, const size_t byteAlignment) override
            {
                const size_t granularity = Memory::GetPlatformSpec().m_granularity;
                return Memory::AllocateVirtual(AlignUp(byteSize, granularity), AlignUp(byteAlignment, granularity));
            }

            void do_deallocate(void* ptr, const size_t byteSize, const size_t byteAlignment) override
            {
                FE_Unused(byteAlignment);
                const size_t granularity = Memory::GetPlatformSpec().m_granularity;
                Memory::FreeVirtual(ptr, AlignUp(byteSize, granularity));
            }

            [[nodiscard]] bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override
            {
                return this == &other;
            }
        };


        void** AllocateFrames(const uint32_t frameCount)
        {
            // We want stack frames to always be available, so we can use linear allocator
            std::pmr::memory_resource* allocator = Env::GetStaticAllocator(Memory::StaticAllocatorType::kLinear);
            void* memory = allocator->allocate(sizeof(void*) * frameCount);
            return static_cast<void**>(memory);
        }


        struct StackTraceStorage final
        {
            Threading::SpinLock m_lock;
            StackCacheAllocator m_cacheAllocator;
            festd::pmr::segmented_unordered_dense_map<uint64_t, CallStack> m_callstackMap{ &m_cacheAllocator };
            SegmentedVector<void**, 64 * 1024> m_callstacks{ &m_cacheAllocator };
        };

        StackTraceStorage* GStorage = nullptr;
    } // namespace


    void StackTrace::Internal::InitSymbols()
    {
        const DbgHelpLockGuard lock;
        SymSetOptions(SYMOPT_ALLOW_ABSOLUTE_SYMBOLS | SYMOPT_ALLOW_ZERO_ADDRESS | SYMOPT_AUTO_PUBLICS | SYMOPT_DEBUG
                      | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES | SYMOPT_NO_PROMPTS);

        SymInitialize(GetCurrentProcess(), nullptr, TRUE);
    }


    void StackTrace::Internal::Init(std::pmr::memory_resource* allocator)
    {
        FE_Assert(GStorage == nullptr, "Stack trace already initialized");
        GStorage = Memory::New<StackTraceStorage>(allocator);

        // Due to the way we allocate memory for this map, it's better to reserve and reduce the number of reallocations
        // as much as possible.
        GStorage->m_callstackMap.reserve(64 * 1024);
    }


    void StackTrace::Internal::Shutdown()
    {
        FE_Assert(GStorage != nullptr, "Stack trace not initialized");
        GStorage->~StackTraceStorage();
        GStorage = nullptr;

        // Tracy's symbol worker shares this process session and outlives stack trace storage.
#    if !defined(TRACY_ENABLE)
        const DbgHelpLockGuard lock;
        FE_Verify(SymCleanup(GetCurrentProcess()));
#    endif
    }


    SymbolInfo SymbolInfo::Resolve(void* ptr)
    {
        SymbolInfo symbolInfo;
        symbolInfo.m_address = reinterpret_cast<uintptr_t>(ptr);

        // Also guards the strings returned by DbgHelp, which later calls may invalidate.
        const DbgHelpLockGuard lock;

        auto* winSymbolInfo = FE_StackAllocBytes(SYMBOL_INFO, sizeof(SYMBOL_INFO) + sizeof(symbolInfo.m_symbolName));
        winSymbolInfo->MaxNameLen = sizeof(symbolInfo.m_symbolName) - 1;
        winSymbolInfo->SizeOfStruct = sizeof(SYMBOL_INFO);
        if (SymFromAddr(GetCurrentProcess(), reinterpret_cast<ULONGLONG>(ptr), nullptr, winSymbolInfo))
        {
            memcpy(symbolInfo.m_symbolName, winSymbolInfo->Name, winSymbolInfo->NameLen);
            symbolInfo.m_symbolName[winSymbolInfo->NameLen] = '\0';
        }

        IMAGEHLP_MODULE64 moduleInfo;
        moduleInfo.SizeOfStruct = sizeof(moduleInfo);
        if (SymGetModuleInfo64(GetCurrentProcess(), reinterpret_cast<ULONGLONG>(ptr), &moduleInfo))
            memcpy(symbolInfo.m_moduleName, moduleInfo.ModuleName, sizeof(moduleInfo.ModuleName));

        IMAGEHLP_LINE64 lineInfo;
        lineInfo.SizeOfStruct = sizeof(lineInfo);

        DWORD lineDisplacement = 0;
        if (SymGetLineFromAddr64(GetCurrentProcess(), reinterpret_cast<ULONGLONG>(ptr), &lineDisplacement, &lineInfo))
        {
            symbolInfo.m_lineNumber = lineInfo.LineNumber;

            const size_t fileNameLength = Math::Min(strlen(lineInfo.FileName), sizeof(symbolInfo.m_fileName) - 1);
            memcpy(symbolInfo.m_fileName, lineInfo.FileName, fileNameLength);
            symbolInfo.m_fileName[fileNameLength] = '\0';
        }

        return symbolInfo;
    }


    CallStack CallStack::Capture(const uint32_t maxFrames, const uint32_t skipFrames)
    {
        const festd::span<void*> tempFrames = FE_StackAlloc(void*, maxFrames);

        const WORD frameCount = RtlCaptureStackBackTrace(skipFrames, maxFrames, tempFrames.data(), nullptr);
        const uint64_t hash = XXH3_64bits(tempFrames.data(), festd::size_bytes(tempFrames));

        {
            std::lock_guard lock{ GStorage->m_lock };

            const auto it = GStorage->m_callstackMap.find(hash);
            if (it != GStorage->m_callstackMap.end())
                return it->second;

            void** frames = AllocateFrames(frameCount + 1);
            festd::copy(tempFrames.begin(), tempFrames.end(), frames);
            frames[frameCount] = nullptr;

            CallStack callStack;
            callStack.m_value = GStorage->m_callstacks.size();
            GStorage->m_callstacks.push_back(frames);
            GStorage->m_callstackMap[hash] = callStack;
            return callStack;
        }
    }


    void** CallStack::GetFrames() const
    {
        std::lock_guard lock{ GStorage->m_lock };
        FE_Assert(m_value < GStorage->m_callstacks.size());
        return GStorage->m_callstacks[m_value];
    }
} // namespace FE::Trace

#else

namespace FE::Trace
{
    void StackTrace::Internal::InitSymbols() {}
    void StackTrace::Internal::Init(std::pmr::memory_resource*) {}
    void StackTrace::Internal::Shutdown() {}

    CallStack CallStack::Capture(const uint32_t, const uint32_t)
    {
        return CallStack();
    }


    SymbolInfo SymbolInfo::Resolve(void* ptr)
    {
        SymbolInfo result;
        result.m_address = reinterpret_cast<uintptr_t>(ptr);
        return result;
    }


    void** CallStack::GetFrames() const
    {
        // Shipping builds capture no frames; callers stop at the first null frame.
        static void* kNoFrames[] = { nullptr };
        return kNoFrames;
    }
} // namespace FE::Trace

#endif
