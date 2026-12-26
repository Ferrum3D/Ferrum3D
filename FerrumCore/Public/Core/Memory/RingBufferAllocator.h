#pragma once
#include <Core/Base/BaseTypes.h>

namespace FE::Memory
{
    //! @brief Allocates ranges of a ring buffer that are freed in the order of allocation.
    //!
    //! The allocator works with offsets and never accesses the buffer, so it can manage memory of any kind, e.g. GPU upload
    //! buffers. Not thread-safe.
    struct RingBufferAllocator final
    {
        //! @brief An allocated range of the buffer. Its size includes the padding.
        struct Handle final
        {
            //! @brief Check if the handle refers to an allocated range.
            [[nodiscard]] bool IsValid() const
            {
                return m_size != 0;
            }

            explicit operator bool() const
            {
                return m_size != 0;
            }

            uint32_t m_offset = Constants::kMaxU32;
            uint32_t m_size = 0;
        };

        static_assert(sizeof(Handle) == 8);

        //! @brief Describes the free space of the buffer.
        struct Stats final
        {
            uint32_t m_freeBytes = 0;
            uint32_t m_largestFreeBlock = 0;
        };

        RingBufferAllocator() = default;
        explicit RingBufferAllocator(const uint32_t capacity)
        {
            Setup(capacity);
        }

        //! @brief Set the capacity in bytes. The buffer must not have live allocations.
        void Setup(uint32_t capacity);

        //! @brief Allocate a contiguous range.
        //!
        //! @param size      The size in bytes.
        //! @param alignment The alignment of the offset in bytes.
        //!
        //! @return The handle, invalid if there is not enough contiguous space.
        [[nodiscard]] Handle Allocate(uint32_t size, uint32_t alignment);

        //! @brief Free the oldest range.
        void Free(Handle handle);

        //! @brief Free the given number of bytes starting from the oldest range, e.g. the total size of several handles.
        void Free(uint32_t bytes);

        //! @brief Calculate the amount of free space.
        [[nodiscard]] Stats GetStats() const;

        //! @brief Get the capacity in bytes.
        [[nodiscard]] uint32_t GetArenaSize() const
        {
            return m_capacity;
        }

        //! @brief Get the number of allocated bytes including the padding.
        [[nodiscard]] uint32_t GetUsedBytes() const
        {
            return m_used;
        }

    private:
        static constexpr Handle kInvalidHandle = { Constants::kMaxU32, 0 };

        uint32_t GetTail() const;
        uint32_t CalculateWrapPadding(uint32_t tail, uint32_t size) const;

        uint32_t m_capacity = 0;
        uint32_t m_head = 0;
        uint32_t m_used = 0;
    };
} // namespace FE::Memory
