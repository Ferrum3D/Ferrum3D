#pragma once
#include <Core/Memory/Memory.h>

namespace FE
{
    namespace Internal
    {
        constexpr uint32_t CalculateDefaultSegmentByteSize(const uint32_t elementSize)
        {
            const uint32_t initialGuess = Math::Max(4096u, elementSize * 16);
            const uint32_t estimate = initialGuess / elementSize;
            const uint32_t elementCount = Math::CeilPowerOfTwo(estimate);
            return elementCount * elementSize;
        }
    } // namespace Internal


    //! @brief A dynamic array stored in segments of a fixed size.
    //!
    //! Adding elements never moves the existing ones, so pointers to them stay valid until they are removed.
    //!
    //! @tparam T                The type of the elements.
    //! @tparam TSegmentByteSize The size of a segment in bytes.
    template<class T, uint32_t TSegmentByteSize = Internal::CalculateDefaultSegmentByteSize(sizeof(T))>
    struct SegmentedVector final
    {
        static constexpr uint32_t kSegmentByteSize = TSegmentByteSize;
        static constexpr uint32_t kElementsPerSegment = kSegmentByteSize / sizeof(T);

        //! @brief Random access iterator over the elements.
        template<bool TConst>
        struct Iterator final
        {
            using difference_type = int32_t;
            using value_type = T;
            using pointer = std::conditional_t<TConst, const T*, T*>;
            using reference = std::conditional_t<TConst, const T&, T&>;
            using iterator_category = eastl::random_access_iterator_tag;

            //! @brief Get the pointer to the current element. It can only be used to access this element, the next one may be in
            //! another segment.
            pointer ptr() const
            {
                return &m_segments[m_segmentIndex][m_elementIndex];
            }

            reference operator*() const
            {
                return m_segments[m_segmentIndex][m_elementIndex];
            }

            pointer operator->() const
            {
                return &m_segments[m_segmentIndex][m_elementIndex];
            }

            Iterator& operator++()
            {
                if (m_elementIndex < kElementsPerSegment - 1)
                {
                    ++m_elementIndex;
                }
                else
                {
                    ++m_segmentIndex;
                    m_elementIndex = 0;
                }

                return *this;
            }

            Iterator operator++(int)
            {
                Iterator t = *this;
                ++(*this);
                return t;
            }

            Iterator& operator--()
            {
                if (m_elementIndex > 0)
                {
                    --m_elementIndex;
                }
                else
                {
                    FE_Assert(m_segmentIndex > 0, "Iterator out of range");
                    --m_segmentIndex;
                    m_elementIndex = kElementsPerSegment - 1;
                }

                return *this;
            }

            Iterator operator--(int)
            {
                Iterator t = *this;
                --(*this);
                return t;
            }

            Iterator operator+(const int32_t rhs) const
            {
                const uint32_t initialIndex = m_segmentIndex * kElementsPerSegment + m_elementIndex;
                const uint32_t newIndex = initialIndex + rhs;
                return Iterator{ m_segments, newIndex / kElementsPerSegment, newIndex % kElementsPerSegment };
            }

            Iterator operator-(const int32_t rhs) const
            {
                const uint32_t initialIndex = m_segmentIndex * kElementsPerSegment + m_elementIndex;
                const uint32_t newIndex = initialIndex - rhs;
                return Iterator{ m_segments, newIndex / kElementsPerSegment, newIndex % kElementsPerSegment };
            }

            Iterator& operator+=(const int32_t rhs)
            {
                const uint32_t initialIndex = m_segmentIndex * kElementsPerSegment + m_elementIndex;
                const uint32_t newIndex = initialIndex + rhs;
                m_segmentIndex = newIndex / kElementsPerSegment;
                m_elementIndex = newIndex % kElementsPerSegment;
                return *this;
            }

            Iterator& operator-=(const int32_t rhs)
            {
                const uint32_t initialIndex = m_segmentIndex * kElementsPerSegment + m_elementIndex;
                const uint32_t newIndex = initialIndex - rhs;
                m_segmentIndex = newIndex / kElementsPerSegment;
                m_elementIndex = newIndex % kElementsPerSegment;
                return *this;
            }

            Iterator operator-(const Iterator& other) const
            {
                const uint32_t lhsIndex = m_segmentIndex * kElementsPerSegment + m_elementIndex;
                const uint32_t rhsIndex = other.m_segmentIndex * kElementsPerSegment + other.m_elementIndex;
                return static_cast<int32_t>(lhsIndex) - static_cast<int32_t>(rhsIndex);
            }

            friend bool operator==(const Iterator& lhs, const Iterator& rhs)
            {
                return lhs.m_segmentIndex == rhs.m_segmentIndex && lhs.m_elementIndex == rhs.m_elementIndex;
            }

            friend bool operator!=(const Iterator& lhs, const Iterator& rhs)
            {
                return !(lhs == rhs);
            }

        private:
            friend struct SegmentedVector;

            T** m_segments = nullptr;
            uint32_t m_segmentIndex = 0;
            uint32_t m_elementIndex = 0;

            Iterator(T** segments, const uint32_t segmentIndex, const uint32_t elementIndex)
                : m_segments(segments)
                , m_segmentIndex(segmentIndex)
                , m_elementIndex(elementIndex)
            {
            }
        };

        SegmentedVector(std::pmr::memory_resource* pAllocator = nullptr)
            : m_allocator(pAllocator)
        {
            if (m_allocator == nullptr)
                m_allocator = std::pmr::get_default_resource();
        }

        ~SegmentedVector()
        {
            ResetImpl();
        }

        SegmentedVector(const SegmentedVector& other)
            : m_allocator(other.m_allocator)
        {
            const uint32_t segmentCount = Math::CeilDivide(other.m_size, kElementsPerSegment);
            m_segmentTableSize = segmentCount;
            if (segmentCount == 0)
                return;

            m_segments = Memory::AllocateArray<T*>(m_allocator, segmentCount);
            memset(static_cast<void*>(m_segments), 0, sizeof(T*) * segmentCount);
            for (const T& element : other)
            {
                push_back(element);
            }
        }

        template<size_t TSizeOther>
        SegmentedVector(const SegmentedVector<T, TSizeOther>& other)
            : m_allocator(other.m_allocator)
        {
            const uint32_t segmentCount = Math::CeilDivide(other.m_size, kElementsPerSegment);
            m_segmentTableSize = segmentCount;
            if (segmentCount == 0)
                return;

            m_segments = Memory::AllocateArray<T*>(m_allocator, segmentCount);
            memset(static_cast<void*>(m_segments), 0, sizeof(T*) * segmentCount);
            for (const T& element : other)
            {
                push_back(element);
            }
        }

        SegmentedVector& operator=(const SegmentedVector& other)
        {
            if (this == &other)
                return *this;

            ResetImpl();
            new (this) SegmentedVector(other);
            return *this;
        }

        template<size_t TSizeOther>
        SegmentedVector& operator=(const SegmentedVector<T, TSizeOther>& other)
        {
            if (this == &other)
                return *this;

            ResetImpl();
            new (this) SegmentedVector(other);
            return *this;
        }

        SegmentedVector(SegmentedVector&& other) noexcept
            : m_allocator(other.m_allocator)
            , m_segments(other.m_segments)
            , m_segmentTableSize(other.m_segmentTableSize)
            , m_size(other.m_size)
        {
            other.m_segments = nullptr;
            other.m_size = 0;
            other.m_segmentTableSize = 0;
        }

        SegmentedVector& operator=(SegmentedVector&& other) noexcept
        {
            if (this == &other)
                return *this;

            ResetImpl();
            new (this) SegmentedVector(std::move(other));
            return *this;
        }

        [[nodiscard]] T& operator[](const uint32_t index)
        {
            FE_Assert(index < m_size, "Index out of range");

            const uint32_t segmentIndex = index / kElementsPerSegment;
            const uint32_t elementIndex = index % kElementsPerSegment;
            return m_segments[segmentIndex][elementIndex];
        }

        [[nodiscard]] const T& operator[](const uint32_t index) const
        {
            FE_Assert(index < m_size, "Index out of range");

            const uint32_t segmentIndex = index / kElementsPerSegment;
            const uint32_t elementIndex = index % kElementsPerSegment;
            return m_segments[segmentIndex][elementIndex];
        }

        //! @brief Add an element without calling its constructor.
        //!
        //! @return The memory to construct the element in.
        void* push_back_uninitialized()
        {
            const uint32_t segmentIndex = m_size / kElementsPerSegment;
            const uint32_t elementIndex = m_size % kElementsPerSegment;

            if (m_segmentTableSize <= segmentIndex)
                GrowSegmentTable(segmentIndex + 1);

            if (elementIndex == 0)
            {
                if (m_segments[segmentIndex] == nullptr)
                    m_segments[segmentIndex] = static_cast<T*>(m_allocator->allocate(kSegmentByteSize, alignof(T)));
            }
            else
            {
                FE_Assert(m_segments[segmentIndex]);
            }

            ++m_size;
            return &m_segments[segmentIndex][elementIndex];
        }

        //! @brief Add a default-constructed element to the end of the vector.
        T& push_back()
        {
            T* result = new (push_back_uninitialized()) T{};
            return *result;
        }

        //! @brief Add an element to the end of the vector.
        void push_back(const T& value)
        {
            new (push_back_uninitialized()) T(value);
        }

        void push_back(T&& value)
        {
            new (push_back_uninitialized()) T(std::move(value));
        }

        //! @brief Remove the last element.
        void pop_back()
        {
            FE_Assert(m_size > 0, "Vector is empty");

            --m_size;
            if constexpr (!std::is_trivially_destructible_v<T>)
                m_segments[m_size / kElementsPerSegment][m_size % kElementsPerSegment].~T();
        }

        //! @brief Construct an element at the end of the vector.
        template<class... TArgs>
        T& emplace_back(TArgs&&... args)
        {
            T* result = new (push_back_uninitialized()) T(std::forward<TArgs>(args)...);
            return *result;
        }

        //! @brief Change the number of elements. New elements are copies of `value`.
        void resize(const uint32_t newSize, const T& value = T{})
        {
            if (newSize > m_size)
            {
                const uint32_t newSegmentCount = Math::CeilDivide(newSize, kElementsPerSegment);
                if (m_segmentTableSize < newSegmentCount)
                    GrowSegmentTable(newSegmentCount);

                for (uint32_t segmentIndex = 0; segmentIndex < newSegmentCount; ++segmentIndex)
                {
                    if (m_segments[segmentIndex] == nullptr)
                        m_segments[segmentIndex] = static_cast<T*>(m_allocator->allocate(kSegmentByteSize, alignof(T)));
                }

                const uint32_t oldSize = m_size;
                m_size = newSize;

                for (auto iter = begin() + oldSize; iter != end(); ++iter)
                    new (iter.ptr()) T(value);
            }
            else
            {
                m_size = newSize;
                if constexpr (!std::is_trivially_destructible_v<T>)
                {
                    for (auto iter = begin() + newSize; iter != end(); ++iter)
                        iter->~T();
                }
            }
        }

        //! @brief Destroy all elements and keep the memory.
        void clear()
        {
            if constexpr (!std::is_trivially_destructible_v<T>)
            {
                if (m_size == 0)
                    return;

                const uint32_t lastSegmentIndex = m_size / kElementsPerSegment;
                const uint32_t lastSegmentSize = m_size % kElementsPerSegment;
                for (uint32_t segmentIndex = 0;; ++segmentIndex)
                {
                    T* segment = m_segments[segmentIndex];
                    const uint32_t segmentSize = segmentIndex < lastSegmentIndex ? kElementsPerSegment : lastSegmentSize;
                    for (uint32_t elementIndex = 0; elementIndex < segmentSize; ++elementIndex)
                        segment[elementIndex].~T();

                    if (segmentIndex == lastSegmentIndex)
                        break;
                }
            }

            m_size = 0;
        }

        //! @brief Destroy all elements and free the memory.
        void clear_and_shrink()
        {
            ResetImpl();
        }

        //! @brief Make the vector empty without destroying the elements or freeing the memory.
        //!
        //! Only use it when the memory is released together with the allocator, e.g. with a linear one.
        void reset_lose_memory()
        {
            m_segments = nullptr;
            m_segmentTableSize = 0;
            m_size = 0;
        }

        //! @brief Copy all elements to a contiguous array that has space for size() elements.
        void copy_to(T* destination)
        {
            if (m_size == 0)
                return;

            const uint32_t lastSegmentIndex = m_size / kElementsPerSegment;
            const uint32_t lastSegmentSize = m_size % kElementsPerSegment;
            for (uint32_t segmentIndex = 0;; ++segmentIndex)
            {
                const uint32_t segmentSize = segmentIndex < lastSegmentIndex ? kElementsPerSegment : lastSegmentSize;
                festd::copy(m_segments[segmentIndex], m_segments[segmentIndex] + segmentSize, destination);
                destination += segmentSize;

                if (segmentIndex == lastSegmentIndex)
                    break;
            }
        }

        //! @brief Get the table of pointers to the segments.
        [[nodiscard]] T** segments() const
        {
            return m_segments;
        }

        //! @brief Get the number of segments that contain elements.
        [[nodiscard]] uint32_t segment_count() const
        {
            return Math::CeilDivide(m_size, kElementsPerSegment);
        }

        //! @brief Get the last element. The vector must not be empty.
        [[nodiscard]] T& back()
        {
            FE_Assert(m_size > 0, "Vector is empty");

            const uint32_t index = m_size - 1;
            const uint32_t segmentIndex = index / kElementsPerSegment;
            const uint32_t elementIndex = index % kElementsPerSegment;
            return m_segments[segmentIndex][elementIndex];
        }

        [[nodiscard]] const T& back() const
        {
            FE_Assert(m_size > 0, "Vector is empty");

            const uint32_t index = m_size - 1;
            const uint32_t segmentIndex = index / kElementsPerSegment;
            const uint32_t elementIndex = index % kElementsPerSegment;
            return m_segments[segmentIndex][elementIndex];
        }

        //! @brief Get the first element. The vector must not be empty.
        [[nodiscard]] T& front()
        {
            FE_Assert(m_size > 0, "Vector is empty");
            return m_segments[0][0];
        }

        [[nodiscard]] const T& front() const
        {
            FE_Assert(m_size > 0, "Vector is empty");
            return m_segments[0][0];
        }

        //! @brief Get the number of elements.
        [[nodiscard]] uint32_t size() const
        {
            return m_size;
        }

        //! @brief Check if there are no elements.
        [[nodiscard]] bool empty() const
        {
            return m_size == 0;
        }

        //! @brief Get the iterator to the first element.
        [[nodiscard]] Iterator<false> begin()
        {
            return { m_segments, 0, 0 };
        }

        //! @brief Get the iterator to the element following the last one.
        [[nodiscard]] Iterator<false> end()
        {
            return { m_segments, m_size / kElementsPerSegment, m_size % kElementsPerSegment };
        }

        [[nodiscard]] Iterator<true> begin() const
        {
            return { m_segments, 0, 0 };
        }

        [[nodiscard]] Iterator<true> end() const
        {
            return { m_segments, m_size / kElementsPerSegment, m_size % kElementsPerSegment };
        }

        //! @brief Get the reverse iterator to the last element.
        [[nodiscard]] auto rbegin()
        {
            return eastl::reverse_iterator{ end() };
        }

        //! @brief Get the reverse iterator to the element preceding the first one.
        [[nodiscard]] auto rend()
        {
            return eastl::reverse_iterator{ begin() };
        }

        [[nodiscard]] auto rbegin() const
        {
            return eastl::reverse_iterator{ end() };
        }

        [[nodiscard]] auto rend() const
        {
            return eastl::reverse_iterator{ begin() };
        }

    private:
        template<class TOther, uint32_t TSizeOther>
        friend struct SegmentedVector;

        static constexpr uint32_t kSegmentTableGranularity = 4;
        static_assert(sizeof(T) <= kSegmentByteSize);

        std::pmr::memory_resource* m_allocator = nullptr;
        T** m_segments = nullptr;
        uint32_t m_segmentTableSize = 0;
        uint32_t m_size = 0;

        void GrowSegmentTable(const uint32_t minSize)
        {
            const uint32_t newSize = m_segmentTableSize == 0 ? kSegmentTableGranularity
                                                             : Math::Max(m_segmentTableSize * 2, Math::CeilPowerOfTwo(minSize));

            T** newTable = Memory::AllocateArray<T*>(m_allocator, newSize);
            memset(static_cast<void*>(&newTable[m_segmentTableSize]), 0, (newSize - m_segmentTableSize) * sizeof(T*));

            if (m_segments)
            {
                memcpy(static_cast<void*>(newTable), static_cast<void*>(m_segments), m_segmentTableSize * sizeof(T*));
                m_allocator->deallocate(static_cast<void*>(m_segments), sizeof(T*) * m_segmentTableSize);
            }

            m_segmentTableSize = newSize;
            m_segments = newTable;
        }

        void ResetImpl()
        {
            if (!m_segments)
                return;

            clear();

            for (uint32_t segmentIndex = 0; segmentIndex < m_segmentTableSize; ++segmentIndex)
            {
                if (m_segments[segmentIndex] == nullptr)
                    break;

                m_allocator->deallocate(static_cast<void*>(m_segments[segmentIndex]), kSegmentByteSize, alignof(T));
            }

            m_allocator->deallocate(static_cast<void*>(m_segments), sizeof(T*) * m_segmentTableSize, alignof(T*));
            m_segmentTableSize = 0;
            m_segments = nullptr;
        }
    };
} // namespace FE
