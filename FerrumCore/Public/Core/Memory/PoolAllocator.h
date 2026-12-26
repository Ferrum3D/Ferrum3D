#pragma once
#include <Core/Memory/Memory.h>

namespace FE::Memory
{
    //! @brief Allocates blocks of the same size.
    //!
    //! Free blocks are kept in a list, so allocation and deallocation are fast and do not fragment memory. Pages come from
    //! virtual memory and are only released by Deinitialize. Not thread-safe, see LockedPoolAllocator.
    struct PoolAllocator : public std::pmr::memory_resource
    {
        PoolAllocator() = default;

        PoolAllocator(const char* name, const uint32_t elementByteSize, const uint32_t elementAlignment = kDefaultAlignment,
                      const uint32_t pageByteSize = 64 * 1024)
        {
            Initialize(name, elementByteSize, elementAlignment, pageByteSize);
        }

        ~PoolAllocator() override
        {
            FreePages();
        }

        PoolAllocator(const PoolAllocator&) = delete;
        PoolAllocator& operator=(const PoolAllocator&) = delete;
        PoolAllocator(PoolAllocator&&) = delete;
        PoolAllocator& operator=(PoolAllocator&&) = delete;

        //! @brief Initialize the pool.
        //!
        //! @param name             The name of the pool for debugging.
        //! @param elementByteSize  The size of a block in bytes.
        //! @param elementAlignment The alignment of a block in bytes.
        //! @param pageByteSize     The size of a page in bytes, must be a multiple of the virtual memory granularity.
        void Initialize(const char* name, const uint32_t elementByteSize, const uint32_t elementAlignment = kDefaultAlignment,
                        const uint32_t pageByteSize = 64 * 1024)
        {
            FE_Assert(m_elementByteSize == 0, "Pool already initialized");
            FE_Assert(elementByteSize > 0);
            FE_Assert(elementAlignment > 0);
            m_name = name;

#if FE_DEBUG
            const PlatformSpec platformSpec = GetPlatformSpec();
            FE_Assert(AlignUp(pageByteSize, platformSpec.m_granularity) == pageByteSize,
                      "Page size must be aligned to virtual allocation granularity");

            FE_Assert(Math::IsPowerOfTwo(elementAlignment));
#endif

            m_elementByteSize = AlignUp(elementByteSize, elementAlignment);
            m_elementAlignment = elementAlignment;
            m_pageByteSize = pageByteSize;

            FE_Assert(pageByteSize > m_elementByteSize);
        }

        //! @brief Free all pages.
        //!
        //! @param ignoreLeaks True to skip the check that all blocks were freed in debug builds.
        void Deinitialize(const bool ignoreLeaks = false)
        {
            FreePages(ignoreLeaks);
            m_elementByteSize = 0;
            m_pageByteSize = 0;
            m_pageList = nullptr;
            m_freeList = nullptr;
        }

        //! @brief Free all pages and change the parameters of the pool.
        void Reinitialize(const uint32_t elementByteSize, const uint32_t elementAlignment, const uint32_t pageByteSize)
        {
            Deinitialize();
            Initialize(m_name, elementByteSize, elementAlignment, pageByteSize);
        }

        //! @brief Get the size of a block in bytes, rounded up to its alignment.
        [[nodiscard]] uint32_t GetElementByteSize() const
        {
            return m_elementByteSize;
        }

        //! @brief Get the alignment of a block in bytes.
        [[nodiscard]] uint32_t GetElementAlignment() const
        {
            return m_elementAlignment;
        }

        //! @brief Get the size of a page in bytes.
        [[nodiscard]] uint32_t GetPageByteSize() const
        {
            return m_pageByteSize;
        }

    private:
        struct Page final
        {
            Page* m_next;
            void* m_current;
        };

        static_assert(sizeof(Page) == kDefaultAlignment);

        const char* m_name = nullptr;
        uint32_t m_elementByteSize = 0;
        uint32_t m_elementAlignment = 0;
        uint32_t m_pageByteSize = 0;

#if FE_DEBUG
        // Used to ensure we don't destroy or reinitialize pools that are still in use.
        uint32_t m_allocationCount = 0;
#endif

        Page* m_pageList = nullptr;
        void* m_freeList = nullptr;

        inline Page* AllocatePage();

        inline void* AllocateFromPage(Page* page) const;

        void FreePages([[maybe_unused]] const bool ignoreLeaks = false)
        {
            FE_AssertDebug(m_allocationCount == 0 || ignoreLeaks, "Leak detected");

#if FE_DEBUG
            m_allocationCount = 0;
#endif

            Page* pPage = m_pageList;
            while (pPage)
            {
                Page* pNext = pPage->m_next;
                FreeVirtual(pPage, m_pageByteSize);
                pPage = pNext;
            }
        }

    protected:
        void* do_allocate(size_t byteSize, size_t byteAlignment) override;
        void do_deallocate(void* ptr, size_t byteSize, size_t byteAlignment) override;
        [[nodiscard]] bool do_is_equal(const memory_resource& other) const noexcept override
        {
            return this == &other;
        }
    };


    template<class TLock>
    using LockedPoolAllocator = LockedMemoryResource<PoolAllocator, TLock>;

    using SpinLockedPoolAllocator = SpinLockedMemoryResource<PoolAllocator>;


    //! @brief A pool of objects of type T. Not thread-safe, see LockedPool.
    template<class T>
    struct Pool final : private PoolAllocator
    {
        Pool() = default;

        explicit Pool(const char* name, const uint32_t pageByteSize = 64 * 1024)
            : PoolAllocator(name, sizeof(T), alignof(T), pageByteSize)
        {
        }

        //! @brief Initialize a default-constructed pool.
        //!
        //! @param name         The name of the pool for debugging.
        //! @param pageByteSize The size of a page in bytes.
        void Initialize(const char* name, const uint32_t pageByteSize = 64 * 1024)
        {
            PoolAllocator::Initialize(name, sizeof(T), alignof(T), pageByteSize);
        }

        using PoolAllocator::Deinitialize;

        //! @brief Get the underlying allocator.
        [[nodiscard]] PoolAllocator* GetAllocator()
        {
            return this;
        }

        //! @brief Free all pages and change the size of a page. There must be no live objects.
        void Reinitialize(const uint32_t pageByteSize = 64 * 1024)
        {
            PoolAllocator::Reinitialize(sizeof(T), alignof(T), pageByteSize);
        }

        //! @brief Create an object.
        template<class... TArgs>
            requires Constructible<T, TArgs...>
        T* New(TArgs&&... args)
        {
            return Memory::New<T>(GetAllocator(), std::forward<TArgs>(args)...);
        }

        //! @brief Create an object that takes the reference to this pool as the first constructor argument.
        template<class... TArgs>
            requires Constructible<T, Pool&, TArgs...>
        T* New(TArgs&&... args)
        {
            return Memory::New<T>(GetAllocator(), *this, std::forward<TArgs>(args)...);
        }

        //! @brief Destroy an object and return its memory to the pool.
        void Delete(const T* ptr)
        {
            Memory::Delete<T>(GetAllocator(), const_cast<T*>(ptr), sizeof(T));
        }

        //! @brief Allocate memory for an object without calling its constructor.
        void* AllocateMemory()
        {
            return GetAllocator()->allocate(sizeof(T), alignof(T));
        }
    };


    //! @brief A pool of objects of type T synchronized with a lock.
    //!
    //! The lock is only held during allocation and deallocation, not while constructors and destructors run.
    //!
    //! @tparam T     The type of the objects.
    //! @tparam TLock The type of the lock.
    template<class T, class TLock>
    struct LockedPool final
    {
        LockedPool() = default;

        explicit LockedPool(const char* name, const uint32_t pageByteSize = 64 * 1024)
            : m_allocator(name, sizeof(T), alignof(T), pageByteSize)
        {
        }

        //! @brief Initialize a default-constructed pool.
        //!
        //! @param name         The name of the pool for debugging.
        //! @param pageByteSize The size of a page in bytes.
        void Initialize(const char* name, const uint32_t pageByteSize = 64 * 1024)
        {
            m_allocator.Initialize(name, sizeof(T), alignof(T), pageByteSize);
        }

        //! @brief Free all pages. There must be no live objects.
        void Deinitialize()
        {
            m_allocator.Deinitialize();
        }

        //! @brief Get the underlying allocator.
        [[nodiscard]] PoolAllocator* GetAllocator()
        {
            return &m_allocator;
        }

        //! @brief Free all pages and change the size of a page. There must be no live objects.
        void Reinitialize(const uint32_t pageByteSize = 64 * 1024)
        {
            m_allocator.Reinitialize(sizeof(T), alignof(T), pageByteSize);
        }

        //! @brief Create an object.
        template<class... TArgs>
            requires Constructible<T, TArgs...>
        T* New(TArgs&&... args)
        {
            return Memory::New<T>(GetAllocator(), std::forward<TArgs>(args)...);
        }

        //! @brief Create an object that takes the reference to this pool as the first constructor argument.
        template<class... TArgs>
            requires Constructible<T, LockedPool&, TArgs...>
        T* New(TArgs&&... args)
        {
            return Memory::New<T>(GetAllocator(), *this, std::forward<TArgs>(args)...);
        }

        //! @brief Destroy an object and return its memory to the pool.
        void Delete(const T* ptr)
        {
            Memory::Delete<T>(GetAllocator(), const_cast<T*>(ptr), sizeof(T));
        }

        //! @brief Allocate memory for an object without calling its constructor.
        void* AllocateMemory()
        {
            return GetAllocator()->allocate(sizeof(T), alignof(T));
        }

    private:
        LockedMemoryResource<PoolAllocator, TLock> m_allocator;
    };


    template<class T>
    using SpinLockedPool = LockedPool<T, Threading::SpinLock>;
} // namespace FE::Memory
