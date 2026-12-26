#pragma once
#include <Core/Base/BaseTypes.h>
#include <festd/bit_vector.h>
#include <festd/vector.h>

namespace FE::Memory
{
    //! @brief Allocates ranges of an arena using the buddy algorithm.
    //!
    //! The allocator works with offsets and never accesses the arena, so it can manage memory of any kind, e.g. GPU buffers.
    //! Sizes are rounded up to a power of two multiple of the minimum block size. Ranges can be freed in any order. Not
    //! thread-safe.
    struct BuddyAllocator final
    {
        //! @brief An allocated range of the arena.
        struct Handle final
        {
            //! @brief Check if the handle refers to an allocated range.
            [[nodiscard]] bool IsValid() const
            {
                return m_offset != Constants::kMaxU32;
            }

            //! @brief Make the handle invalid. Does not free the range.
            void Invalidate()
            {
                m_offset = Constants::kMaxU32;
                m_level = 0;
            }

            explicit operator bool() const
            {
                return m_offset != Constants::kMaxU32;
            }

            uint32_t m_offset = Constants::kMaxU32;
            uint32_t m_level = 0;
        };

        static_assert(sizeof(Handle) <= 8);

        //! @brief Describes the free space of the arena.
        struct Stats final
        {
            uint32_t m_freeBytes = 0;
            uint32_t m_freeBlocks = 0;
            uint32_t m_largestFreeBlock = 0;
        };

        BuddyAllocator() = default;
        explicit BuddyAllocator(const uint32_t arenaByteSize, const uint32_t minBlockSize = 1)
        {
            Setup(arenaByteSize, minBlockSize);
        }

        //! @brief Initialize the allocator.
        //!
        //! @param arenaByteSize The size of the arena in bytes, must be a multiple of the minimum block size.
        //! @param minBlockSize  The size of the smallest block in bytes, must be a power of two.
        void Setup(uint32_t arenaByteSize, uint32_t minBlockSize = 1);

        //! @brief Release the internal data of the allocator.
        void Shutdown();

        //! @brief Allocate a range.
        //!
        //! @param size      The size in bytes.
        //! @param alignment The alignment of the offset in bytes or zero to use the minimum block size.
        //!
        //! @return The handle, invalid if there is not enough contiguous space.
        [[nodiscard]] Handle Allocate(uint32_t size, uint32_t alignment = 0);

        //! @brief Free a range and merge it with free neighbors. Ignores invalid handles.
        void Free(Handle handle);

        //! @brief Get the actual size of an allocated range, which can be greater than the requested one.
        [[nodiscard]] uint32_t GetUsableSize(Handle handle) const;

        //! @brief Get the size of the block that would be used for an allocation of the given size.
        [[nodiscard]] uint32_t QuantizeAllocationSize(uint32_t size) const;

        //! @brief Calculate the amount of free space.
        [[nodiscard]] Stats GetStats() const;

        //! @brief Get the size of the arena in bytes.
        [[nodiscard]] uint32_t GetArenaSize() const
        {
            return m_arenaSize;
        }

        //! @brief Get the size of the blocks of a level in bytes.
        [[nodiscard]] uint32_t BlockSizeForLevel(uint32_t level) const;

        //! @brief Get the level that contains blocks of the given size.
        [[nodiscard]] uint32_t LevelForBlockSize(uint32_t blockSize) const;

    private:
        uint32_t m_arenaSize = 0;
        uint32_t m_minBlockSize = 0;
        uint32_t m_minBlockLog2 = 0;
        uint32_t m_maxLevel = 0;
        festd::vector<festd::bit_vector> m_freeBits;
    };
} // namespace FE::Memory
