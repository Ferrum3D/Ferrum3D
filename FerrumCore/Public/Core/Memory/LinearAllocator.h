#pragma once
#include <Core/Memory/Memory.h>
#include <Core/Threading/SpinLock.h>

namespace FE::Memory
{
    //! @brief A fast allocator that frees memory all at once.
    //!
    //! Allocation advances an offset in the current page. Deallocation does nothing: the memory is reused after Clear or after
    //! restoring a marker. Allocations that do not fit in a page fail and return nullptr. Not thread-safe, see
    //! SpinLockedLinearAllocator.
    //!
    //! See @guide{programming-guide/core/memory,Memory}.
    class LinearAllocator : public std::pmr::memory_resource
    {
        struct Page final
        {
            Page* m_next = nullptr;
        };

    public:
        //! @brief A saved position of the allocator.
        struct Marker final
        {
            friend class LinearAllocator;

        private:
            Page* m_page = nullptr;
            size_t m_offset = sizeof(Page);
        };

        //! @brief Frees everything that was allocated during its lifetime when destroyed.
        struct Scope final
        {
            explicit Scope(LinearAllocator& allocator)
                : m_allocator(&allocator)
            {
                m_marker = allocator.GetMarker();
            }

            ~Scope()
            {
                m_allocator->Restore(m_marker);
            }

            Scope(const Scope&) = delete;
            Scope(Scope&&) = delete;
            Scope& operator=(const Scope&) = delete;
            Scope& operator=(Scope&&) = delete;

        private:
            LinearAllocator* m_allocator;
            Marker m_marker;
        };

    private:
        size_t m_pageByteSize = 0;
        std::pmr::memory_resource* m_pageAllocator = nullptr;
        Page* m_firstPage = nullptr;
        Marker m_currentMarker;

        void NewPage();
        void Invalidate();
        void Destroy();

    protected:
        void do_deallocate(void*, size_t, size_t) override {}
        bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override
        {
            return this == &other;
        }

    public:
        LinearAllocator(size_t pageByteSize = 64 * 1024, std::pmr::memory_resource* pageAllocator = nullptr);
        ~LinearAllocator() override;

        LinearAllocator(const LinearAllocator&) = delete;
        LinearAllocator& operator=(const LinearAllocator&) = delete;

        LinearAllocator(LinearAllocator&& other) noexcept;
        LinearAllocator& operator=(LinearAllocator&& other) noexcept;

        //! @brief Free the pages that do not contain live allocations.
        void FreeUnusedMemory();

        //! @brief Allocate memory from the current page.
        //!
        //! @return The allocated memory or nullptr if it does not fit in an empty page.
        void* do_allocate(size_t byteSize, size_t byteAlignment) override;

        //! @brief Check if there are no live allocations.
        [[nodiscard]] bool IsEmpty() const
        {
            return m_currentMarker.m_page == nullptr
                || m_currentMarker.m_offset == sizeof(Page) && m_currentMarker.m_page == m_firstPage;
        }

        //! @brief Save the current position to pass it to Restore later.
        [[nodiscard]] Marker GetMarker() const
        {
            return m_currentMarker;
        }

        //! @brief Free everything that was allocated after the marker was saved. Keeps the pages.
        void Restore(const Marker& marker)
        {
            m_currentMarker = marker;
        }

        //! @brief Free all allocations and keep the pages for reuse.
        void Clear()
        {
            m_currentMarker = {};
        }

        //! @brief Free all allocations and pages.
        void FreeMemory()
        {
            Clear();
            FreeUnusedMemory();
        }

        friend void swap(LinearAllocator& lhs, LinearAllocator& rhs) noexcept;
    };


    inline void* LinearAllocator::do_allocate(const size_t byteSize, const size_t byteAlignment)
    {
        if (AlignUp(sizeof(Page), byteAlignment) + byteSize > m_pageByteSize)
            return nullptr;

        if (!m_currentMarker.m_page)
            NewPage();

        size_t newOffset = AlignUp(m_currentMarker.m_offset, byteAlignment) + byteSize;
        if (newOffset > m_pageByteSize)
        {
            NewPage();
            newOffset = AlignUp(m_currentMarker.m_offset, byteAlignment) + byteSize;
        }

        m_currentMarker.m_offset = newOffset;
        return reinterpret_cast<uint8_t*>(m_currentMarker.m_page) + newOffset - byteSize;
    }

    using SpinLockedLinearAllocator = LockedMemoryResource<LinearAllocator, Threading::SpinLock>;
} // namespace FE::Memory
