#pragma once
#include <Core/Memory/RefCount.h>
#include <Core/Threading/SpinLock.h>
#include <festd/span.h>

namespace FE
{
    namespace Memory
    {
        //! @brief The properties of the virtual memory on the current platform.
        struct PlatformSpec final
        {
            size_t m_pageSize = 0;
            size_t m_granularity = 0;
        };


        //! @brief Get the page size and the allocation granularity of virtual memory.
        [[nodiscard]] PlatformSpec GetPlatformSpec();


        //! @brief Reserve and commit virtual memory.
        //!
        //! @param byteSize The size in bytes, must be a multiple of the allocation granularity.
        [[nodiscard]] void* AllocateVirtual(size_t byteSize);

        //! @brief Reserve and commit virtual memory with a custom alignment.
        //!
        //! @param byteSize      The size in bytes, must be a multiple of the allocation granularity.
        //! @param byteAlignment The alignment in bytes, must be a multiple of the allocation granularity.
        [[nodiscard]] void* AllocateVirtual(size_t byteSize, size_t byteAlignment);

        //! @brief Reserve a range of addresses without backing it with physical memory.
        //!
        //! Use CommitVirtual before accessing the memory.
        [[nodiscard]] void* ReserveVirtual(size_t byteSize);

        //! @brief Reserve a range of addresses with a custom alignment without backing it with physical memory.
        [[nodiscard]] void* ReserveVirtual(size_t byteSize, size_t byteAlignment);

        //! @brief Make a part of a reserved range accessible.
        void CommitVirtual(void* ptr, size_t byteSize);

        //! @brief Free a whole range returned by AllocateVirtual or ReserveVirtual.
        void FreeVirtual(void* ptr, size_t byteSize);


        //! @brief The allowed access to virtual memory.
        enum class ProtectFlags : uint32_t
        {
            kNone = 0,
            kReadOnly = 1,
            kReadWrite = 2,
        };

        //! @brief Change the allowed access to committed virtual memory.
        void ProtectVirtual(void* ptr, size_t byteSize, ProtectFlags protection);


        //! @brief Allocate memory from the global heap of the engine.
        //!
        //! All allocations that do not use a specialized allocator go through this function, including the ones made by `festd`
        //! containers.
        [[nodiscard]] void* DefaultAllocate(size_t byteSize);

        //! @brief Allocate memory with a custom alignment from the global heap of the engine.
        [[nodiscard]] void* DefaultAllocate(size_t byteSize, size_t byteAlignment);

        //! @brief Change the size of a block allocated from the global heap, moving it if necessary.
        //!
        //! @return The new address of the block. The old one must not be used anymore.
        [[nodiscard]] void* DefaultReallocate(void* ptr, size_t newSize);

        //! @brief Free a block allocated from the global heap.
        void DefaultFree(void* ptr);

        //! @brief Get the usable size of a block allocated from the global heap. It can be greater than the requested one.
        [[nodiscard]] size_t GetAllocatedSize(const void* ptr);

        //! @brief Check that a pointer refers to a live block of the global heap.
        //!
        //! Only works in debug builds, does nothing in the other ones.
        void AssertPointerIsValid(const void* ptr);


        //! @brief Allocate an uninitialized array using the provided allocator.
        template<class T, class TAllocator>
        [[nodiscard]] T* AllocateArray(TAllocator* allocator, size_t elementCount, size_t byteAlignment = alignof(T))
        {
            return static_cast<T*>(allocator->allocate(elementCount * sizeof(T), byteAlignment));
        }


        //! @brief Allocate an uninitialized array using the default allocator.
        template<class T>
        [[nodiscard]] T* DefaultAllocateArray(size_t elementCount, size_t byteAlignment = alignof(T))
        {
            return static_cast<T*>(DefaultAllocate(elementCount * sizeof(T), byteAlignment));
        }


        //! @brief Allocate memory for an object of type T using the provided allocator.
        //!
        //! This function does not call the constructor of T.
        //!
        //! @param allocator    The allocator to use.
        //!
        //! @tparam T           The type of the object to allocate.
        //! @tparam TAllocator  The type of the provided allocator.
        //!
        //! @return The allocated memory.
        template<class T, class TAllocator>
        void* Allocate(TAllocator* allocator)
        {
            return allocator->allocate(sizeof(T), alignof(T));
        }


        //! @brief Create a new object of type T using the provided allocator.
        //!
        //! @param allocator    The allocator to use.
        //! @param args         The arguments to call the constructor of T with.
        //!
        //! @tparam T           The type of the object to allocate.
        //! @tparam TAllocator  The type of the provided allocator.
        //!
        //! @return The allocated object.
        template<class T, class TAllocator, class... TArgs>
            requires Constructible<T, TArgs...>
        [[nodiscard]] T* New(TAllocator* allocator, TArgs&&... args)
        {
            return new (allocator->allocate(sizeof(T), alignof(T))) T(std::forward<TArgs>(args)...);
        }


        //! @brief Create a new object of type T using the default allocator.
        //!
        //! @param args The arguments to call the constructor of T with.
        //!
        //! @tparam T   The type of the object to allocate.
        //!
        //! @return The allocated object.
        template<class T, class... TArgs>
            requires Constructible<T, TArgs...>
        [[nodiscard]] T* DefaultNew(TArgs&&... args)
        {
            return new (DefaultAllocate(sizeof(T), alignof(T))) T(std::forward<TArgs>(args)...);
        }


        //! @brief Delete an object previously created via Memory::New().
        //!
        //! @param allocator     The allocator to use.
        //! @param pointer       The pointer to the object to delete previously returned by Memory::New().
        //! @param byteSize      The size of the object to delete.
        //! @param byteAlignment The alignment that was specified when Memory::New() was called.
        //!
        //! @tparam T            The type of the object to delete.
        //! @tparam TAllocator   The type of the provided allocator.
        template<class T, class TAllocator>
        void Delete(TAllocator* allocator, T* pointer, size_t byteSize = 0, size_t byteAlignment = kDefaultAlignment)
        {
            pointer->~T();
            allocator->deallocate(pointer, byteSize, byteAlignment);
        }


        //! @brief A memory resource synchronized using a lock.
        //!
        //! @tparam TBase Base memory resource.
        //! @tparam TLock Type of the lock to use.
        template<class TBase, class TLock>
        struct LockedMemoryResource final : public TBase
        {
            using TBase::TBase;

            //! @brief Allocate memory from the base resource with the lock held.
            void* do_allocate(const size_t byteSize, const size_t byteAlignment) override
            {
                std::lock_guard lk{ m_lock };
                return TBase::do_allocate(byteSize, byteAlignment);
            }

            //! @brief Free memory of the base resource with the lock held.
            void do_deallocate(void* ptr, const size_t byteSize, const size_t byteAlignment) override
            {
                std::lock_guard lk{ m_lock };
                TBase::do_deallocate(ptr, byteSize, byteAlignment);
            }

        private:
            TLock m_lock;
        };

        template<class TBase>
        using SpinLockedMemoryResource = LockedMemoryResource<TBase, Threading::SpinLock>;


        //! @brief Allocates from a caller-provided block of memory.
        //!
        //! Returns nullptr when the block is full. Deallocation does nothing.
        struct FixedBlockAllocator : public std::pmr::memory_resource
        {
            FixedBlockAllocator(void* memory, const size_t size)
                : m_begin(static_cast<std::byte*>(memory))
                , m_end(m_begin + size)
            {
            }

        private:
            std::byte* m_begin = nullptr;
            std::byte* m_end = nullptr;

            void* do_allocate(const size_t byteSize, const size_t byteAlignment) override
            {
                std::byte* alignedBegin = AlignUpPtr(m_begin, byteAlignment);
                if (byteSize > static_cast<size_t>(m_end - alignedBegin))
                    return nullptr;

                void* ptr = alignedBegin;
                m_begin = alignedBegin + byteSize;
                return ptr;
            }

            void do_deallocate(void*, size_t, size_t) override {}

            [[nodiscard]] bool do_is_equal(const memory_resource& other) const noexcept override
            {
                return this == &other;
            }
        };


        //! @brief A FixedBlockAllocator with its own buffer, meant to be placed on the stack.
        //!
        //! @tparam TBufferSize The size of the buffer in bytes.
        template<uint32_t TBufferSize>
        struct StackTempAllocator : public FixedBlockAllocator
        {
            StackTempAllocator()
                : FixedBlockAllocator(m_buffer, TBufferSize)
            {
                memset(m_buffer, 0xdf, TBufferSize);
            }

            //! @brief Get the size of the buffer in bytes.
            [[nodiscard]] constexpr uint32_t Size() const
            {
                return TBufferSize;
            }

        private:
            std::byte m_buffer[TBufferSize];
        };


        //! @brief A general purpose allocator over a caller-provided block of memory.
        //!
        //! Uses the two-level segregated fit algorithm: allocation and deallocation take constant time. Not thread-safe.
        struct TLSFAllocator final : public std::pmr::memory_resource
        {
            TLSFAllocator() = default;
            TLSFAllocator(void* memory, size_t size);
            ~TLSFAllocator() override;

            //! @brief Start allocating from a block of memory. The block must outlive the allocator.
            void Initialize(void* memory, size_t size);

            //! @brief Stop using the block of memory. All allocations must be freed before that.
            void Shutdown();

        private:
            void* do_allocate(size_t byteSize, size_t byteAlignment) override;
            void do_deallocate(void* ptr, size_t byteSize, size_t byteAlignment) override;

            [[nodiscard]] bool do_is_equal(const memory_resource& other) const noexcept override
            {
                return this == &other;
            }

            void* m_impl = nullptr;
            size_t m_size = 0;
        };


        //! @brief Delete an object previously created via Memory::DefaultNew().
        //!
        //! @param pointer The pointer to the object to delete previously returned by Memory::DefaultNew().
        //!
        //! @tparam T  The type of the object to delete.
        template<class T>
        void DefaultDelete(T* pointer)
        {
            if (pointer)
            {
                pointer->~T();
                DefaultFree(pointer);
            }
        }


        //! @brief Deleter of `festd::unique_ptr`. Destroys the object and returns its memory to the global heap.
        template<class T>
        struct DefaultDeleter
        {
            constexpr DefaultDeleter() noexcept = default;

            template<class T2>
            DefaultDeleter(const DefaultDeleter<T2>&) noexcept
            {
            }

            void operator()(T* ptr) const noexcept
            {
                ptr->~T();
                DefaultFree(ptr);
            }
        };


        template<class T>
        struct DefaultDeleter<T[]>
        {
            constexpr DefaultDeleter() noexcept = default;

            template<class T2>
            DefaultDeleter(const DefaultDeleter<T2[]>&) noexcept
            {
            }

            template<class T2>
            std::enable_if_t<std::is_trivially_destructible_v<T>> operator()(T2* ptr) const noexcept
            {
                DefaultFree(ptr);
            }
        };


        //! @brief Standard allocator that uses the global heap of the engine.
        template<class T, class TSizeType = size_t>
        struct StdDefaultAllocator final
        {
            using value_type = T;
            using size_type = TSizeType;

            constexpr StdDefaultAllocator() noexcept {}
            constexpr StdDefaultAllocator(const StdDefaultAllocator&) noexcept {}

            template<class U>
            constexpr StdDefaultAllocator(const StdDefaultAllocator<U, TSizeType>&) noexcept
            {
            }

            //! @brief Allocate memory for `n` elements.
            [[nodiscard]] T* allocate(const size_t n) const
            {
                return static_cast<T*>(DefaultAllocate(n * sizeof(T)));
            }

            //! @brief Free memory returned by allocate.
            void deallocate(T* ptr, size_t) const
            {
                DefaultFree(ptr);
            }

            template<class U>
            bool operator==(const StdDefaultAllocator<U, TSizeType>&) noexcept
            {
                return true;
            }

            template<class U>
            bool operator!=(const StdDefaultAllocator<U, TSizeType>&) noexcept
            {
                return false;
            }
        };


        //! @brief Writes values to a caller-provided block of memory one after another. Does not add padding for alignment.
        struct BlockWriter final
        {
            BlockWriter(void* ptr, const size_t size)
                : m_ptr(static_cast<std::byte*>(ptr))
                , m_end(m_ptr + size)
            {
            }

            explicit BlockWriter(const festd::span<std::byte> bytes)
                : m_ptr(bytes.data())
                , m_end(m_ptr + bytes.size())
            {
            }

            //! @brief Start writing to another block.
            void Reset(void* ptr, const size_t size)
            {
                m_ptr = static_cast<std::byte*>(ptr);
                m_end = m_ptr + size;
            }

            void Reset(const festd::span<std::byte> bytes)
            {
                m_ptr = bytes.data();
                m_end = m_ptr + bytes.size();
            }

            //! @brief Copy bytes to the block.
            //!
            //! @return False if there is not enough space.
            [[nodiscard]] bool WriteBytes(const void* data, const size_t size)
            {
                if (m_ptr + size > m_end)
                    return false;

                memcpy(m_ptr, data, size);
                m_ptr += size;
                return true;
            }

            //! @brief Copy a value to the block. There must be enough space.
            //!
            //! @return The reference to the copy.
            template<class T>
            T& Write(const T& value)
            {
                FE_Assert(m_ptr + sizeof(T) <= m_end, "Insufficient space");

                T* p = new (m_ptr) T(value);
                m_ptr += sizeof(T);
                return *p;
            }

            //! @brief Construct a default value in the block. There must be enough space.
            template<class T>
            T& Write()
            {
                FE_Assert(m_ptr + sizeof(T) <= m_end, "Insufficient space");

                T* p = new (m_ptr) T();
                m_ptr += sizeof(T);
                return *p;
            }

            //! @brief Skip a range of uninitialized bytes and return it. There must be enough space.
            festd::span<std::byte> AllocateSpan(const size_t size)
            {
                FE_Assert(m_ptr + size <= m_end, "Insufficient space");
                FE_Assert(size <= Constants::kMaxU32);

                std::byte* p = m_ptr;
                m_ptr += size;
                return { p, static_cast<uint32_t>(size) };
            }

            //! @brief Get the number of bytes left.
            [[nodiscard]] size_t AvailableSpace() const
            {
                return static_cast<size_t>(m_end - m_ptr);
            }

            std::byte* m_ptr = nullptr;
            std::byte* m_end = nullptr;
        };


        //! @brief Reads values from a block of memory one after another. The opposite of BlockWriter.
        struct BlockReader final
        {
            BlockReader(const void* ptr, const size_t size)
                : m_ptr(static_cast<const std::byte*>(ptr))
                , m_end(m_ptr + size)
            {
            }

            BlockReader(const festd::span<const std::byte> bytes)
                : m_ptr(bytes.data())
                , m_end(m_ptr + bytes.size())
            {
            }

            //! @brief Start reading from another block.
            void Reset(const void* ptr, const size_t size)
            {
                m_ptr = static_cast<const std::byte*>(ptr);
                m_end = m_ptr + size;
            }

            void Reset(const festd::span<const std::byte> bytes)
            {
                m_ptr = bytes.data();
                m_end = m_ptr + bytes.size();
            }

            //! @brief Copy bytes from the block.
            //!
            //! @return False if there are not enough bytes left.
            [[nodiscard]] bool ReadBytes(void* data, const size_t size)
            {
                if (m_ptr + size > m_end)
                    return false;

                memcpy(data, m_ptr, size);
                m_ptr += size;
                return true;
            }

            //! @brief Get a reference to the next value in the block. There must be enough bytes left.
            template<class T>
            [[nodiscard]] const T& Read()
            {
                FE_Assert(m_ptr + sizeof(T) <= m_end, "Insufficient space");

                const T* p = reinterpret_cast<const T*>(m_ptr);
                m_ptr += sizeof(T);
                return *p;
            }

            //! @brief Get the number of bytes left.
            [[nodiscard]] size_t AvailableSpace() const
            {
                return static_cast<size_t>(m_end - m_ptr);
            }

            const std::byte* m_ptr = nullptr;
            const std::byte* m_end = nullptr;
        };


        //! @brief A pointer stored in 6 bytes with no alignment requirements.
        //!
        //! Relies on user-space addresses having the upper 16 bits set to zero.
        template<class T>
        struct ShortPtr final
        {
            ShortPtr() = default;

            FE_FORCE_INLINE ShortPtr(const T* ptr)
            {
                Set(ptr);
            }

            FE_FORCE_INLINE operator T*()
            {
                return Get();
            }

            FE_FORCE_INLINE operator const T*() const
            {
                return Get();
            }

            FE_FORCE_INLINE T& operator*()
            {
                return *Get();
            }

            FE_FORCE_INLINE const T& operator*() const
            {
                return *Get();
            }

            FE_FORCE_INLINE T* operator->()
            {
                return Get();
            }

            FE_FORCE_INLINE const T* operator->() const
            {
                return Get();
            }

            //! @brief Store a pointer.
            FE_FORCE_INLINE void Set(const T* ptr)
            {
                FE_Assert((reinterpret_cast<uint64_t>(ptr) & 0xffff000000000000) == 0);
                memcpy(m_ptr, &ptr, 4);
                memcpy(m_ptr + 4, reinterpret_cast<char*>(&ptr) + 4, 2);
            }

            //! @brief Get the stored pointer.
            FE_FORCE_INLINE T* Get()
            {
                uint32_t lo;
                uint16_t hi;
                memcpy(&lo, m_ptr, 4);
                memcpy(&hi, m_ptr + 4, 2);
                return reinterpret_cast<T*>(static_cast<uint64_t>(lo) | ((static_cast<uint64_t>(hi) << 32)));
            }

            FE_FORCE_INLINE const T* Get() const
            {
                uint32_t lo;
                uint16_t hi;
                memcpy(&lo, m_ptr, 4);
                memcpy(&hi, m_ptr + 4, 2);
                return reinterpret_cast<T*>(static_cast<uint64_t>(lo) | ((static_cast<uint64_t>(hi) << 32)));
            }

            //! @brief Set the pointer to null.
            FE_FORCE_INLINE void Reset()
            {
                memset(m_ptr, 0, sizeof(m_ptr));
            }

            FE_FORCE_INLINE T& operator[](const size_t index)
            {
                return Get()[index];
            }

            FE_FORCE_INLINE const T& operator[](const size_t index) const
            {
                return Get()[index];
            }

        private:
            uint8_t m_ptr[6];
        };
    } // namespace Memory


    namespace festd
    {
        template<class T>
        using unique_ptr = std::unique_ptr<T, Memory::DefaultDeleter<T>>;

        //! @brief Create an object in the global heap of the engine and wrap it in `festd::unique_ptr`.
        template<class T, class... TArgs>
        [[nodiscard]] unique_ptr<T> make_unique(TArgs&&... args)
        {
            return unique_ptr<T>(Memory::DefaultNew<T>(std::forward<TArgs>(args)...));
        }
    } // namespace festd
} // namespace FE
