#pragma once
#include <Core/Base/BaseMath.h>
#include <Core/Base/BaseTypes.h>
#include <Core/Base/Hash.h>
#include <Core/RTTI/RTTI.h>
#include <atomic>
#include <cassert>
#include <festd/base.h>
#include <festd/span.h>
#include <intrin.h>
#include <mutex>
#include <tracy/Tracy.hpp>

//! @brief Profile the enclosing scope as a Tracy zone named after the function.
#define FE_PROFILER_ZONE() ZoneScoped
//! @brief Profile the enclosing scope as a Tracy zone with the given name, which must be a string literal.
#define FE_PROFILER_ZONE_NAMED(name) ZoneScopedN(name)

//! @brief Declare a lock whose contention is shown in Tracy.
//!
//! @param type The type of the lock, e.g. `Threading::Mutex`.
//! @param name The name of the declared variable.
#define FE_PROFILER_LOCK(type, name) TracyLockable(type, name)

//! @brief Attach printf-style formatted text to the zone declared in the same scope.
#define FE_PROFILER_ZONE_TEXT(...)                                                                                               \
    ZoneScoped;                                                                                                                  \
    ZoneTextF(__VA_ARGS__)


namespace FE
{
    namespace Memory
    {
        //! @brief Copy the elements of a span to another span of the same size with `memcpy`.
        template<class T, class = std::enable_if_t<std::is_trivially_copyable_v<T>>>
        void Copy(festd::span<T> destination, festd::span<const T> source)
        {
            FE_Assert(source.size() == destination.size(), "Size mismatch");
            memcpy(destination.data(), source.data(), source.size_bytes());
        }


        template<class T, class = std::enable_if_t<std::is_trivially_copyable_v<T>>>
        void Copy(festd::span<T> destination, festd::span<T> source)
        {
            FE_Assert(source.size() == destination.size(), "Size mismatch");
            memcpy(destination.data(), source.data(), source.size_bytes());
        }


        //! @brief Fill a block of memory with zeros.
        inline void Zero(void* memory, const size_t size)
        {
            memset(memory, 0, size);
        }


        //! @brief View the characters of a string as bytes.
        //!
        //! @param str    The string to view.
        //! @param length The length of the string or zero to use the position of the null terminator.
        inline festd::span<const std::byte> MakeByteSpan(const char* str, uint32_t length = 0)
        {
            return { reinterpret_cast<const std::byte*>(str), length ? length : static_cast<uint32_t>(__builtin_strlen(str)) };
        }
    } // namespace Memory


//! @brief Typed alloca() wrapper.
#define FE_StackAlloc(type, arraySize) festd::span<type>(static_cast<type*>(alloca(sizeof(type) * (arraySize))), arraySize)

//! @brief Allocate uninitialized memory on the stack of the current function and cast it to `type*`.
//!
//! The memory is released when the function returns, not at the end of the scope. Fiber stacks are small, keep the size bounded.
#define FE_StackAllocBytes(type, byteSize) static_cast<type*>(alloca(byteSize))
} // namespace FE
