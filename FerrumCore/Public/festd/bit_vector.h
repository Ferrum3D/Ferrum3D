#pragma once
#include <festd/Internal/BitStorage.h>

namespace FE::Internal
{
    template<class TFunctor>
    concept BitSetTraverseFunctor = requires(TFunctor functor, uint32_t bitIndex) {
        { functor(bitIndex) } -> std::same_as<void>;
    };


    template<class TFunctor>
    concept BitSetTransformFunctor = requires(TFunctor functor, uint32_t bitIndex) {
        { functor(bitIndex) } -> std::same_as<bool>;
    };


    inline void SetAllBitsInRange(const festd::span<BitSetWord> words, const uint32_t startBitIndex, const uint32_t bitCount)
    {
        if (bitCount == 0)
            return;

        const uint32_t startWordIndex = CalculateWordIndex(startBitIndex);
        const uint32_t startBitIndexInWord = startBitIndex - startWordIndex * kBitSetBitsPerWord;

        if (startBitIndexInWord + bitCount <= kBitSetBitsPerWord)
        {
            // Special case: set bits in a single word
            words[startWordIndex] |= MakeMask<BitSetWord>(bitCount, startBitIndexInWord);
        }
        else
        {
            const uint32_t endWordIndex = CalculateWordIndex(startBitIndex + bitCount - 1);
            const uint32_t endBitIndexInWord = startBitIndex + bitCount - endWordIndex * kBitSetBitsPerWord;
            words[startWordIndex] |= Constants::kMaxValue<BitSetWord> << startBitIndexInWord;
            words[endWordIndex] |= MakeMask<BitSetWord>(endBitIndexInWord, 0);

            if (endWordIndex > startWordIndex + 1)
            {
                const size_t wordCountInBetween = endWordIndex - startWordIndex - 1;
                memset(words.data() + startWordIndex + 1, 0xff, sizeof(BitSetWord) * wordCountInBetween);
            }
        }
    }


    inline void ResetAllBitsInRange(const festd::span<BitSetWord> words, const uint32_t startBitIndex, const uint32_t bitCount)
    {
        if (bitCount == 0)
            return;

        const uint32_t startWordIndex = CalculateWordIndex(startBitIndex);
        const uint32_t startBitIndexInWord = startBitIndex - startWordIndex * kBitSetBitsPerWord;

        if (startBitIndexInWord + bitCount <= kBitSetBitsPerWord)
        {
            // Special case: reset bits in a single word
            words[startWordIndex] &= ~MakeMask<BitSetWord>(bitCount, startBitIndexInWord);
        }
        else
        {
            const uint32_t endWordIndex = CalculateWordIndex(startBitIndex + bitCount - 1);
            const uint32_t endBitIndexInWord = startBitIndex + bitCount - endWordIndex * kBitSetBitsPerWord;
            words[startWordIndex] &= ~(Constants::kMaxValue<BitSetWord> << startBitIndexInWord);
            words[endWordIndex] &= ~MakeMask<BitSetWord>(endBitIndexInWord, 0);

            if (endWordIndex > startWordIndex + 1)
            {
                const size_t wordCountInBetween = endWordIndex - startWordIndex - 1;
                memset(words.data() + startWordIndex + 1, 0x0, sizeof(BitSetWord) * wordCountInBetween);
            }
        }
    }


    template<class TStorage>
    struct DefaultAllocatorBitSetStorage : public TStorage
    {
        static constexpr bool kHasAllocator = false;

        [[nodiscard]] std::pmr::memory_resource* GetAllocator() const
        {
            return std::pmr::get_default_resource();
        }

        void SetAllocator(std::pmr::memory_resource*) {}

        void MoveImpl(DefaultAllocatorBitSetStorage& other) noexcept
        {
            TStorage::MoveImpl(other);
        }
    };


    template<class TStorage>
    struct PolymorphicAllocatorBitSetStorage : public TStorage
    {
        static constexpr bool kHasAllocator = true;

        std::pmr::memory_resource* m_allocator;

        PolymorphicAllocatorBitSetStorage()
        {
            m_allocator = std::pmr::get_default_resource();
        }

        explicit PolymorphicAllocatorBitSetStorage(std::pmr::memory_resource* allocator)
            : m_allocator(allocator)
        {
            if (allocator == nullptr)
                m_allocator = std::pmr::get_default_resource();
        }

        void SetAllocator(std::pmr::memory_resource* allocator)
        {
            m_allocator = allocator;
            if (allocator == nullptr)
                m_allocator = std::pmr::get_default_resource();
        }

        [[nodiscard]] std::pmr::memory_resource* GetAllocator() const
        {
            return m_allocator;
        }

        void MoveImpl(PolymorphicAllocatorBitSetStorage& other) noexcept
        {
            TStorage::MoveImpl(other);
            m_allocator = other.m_allocator;
        }
    };


    template<class TView>
    struct BasicBitSetView : public TView
    {
        using TView::TView;
    };


    template<class TLeftView, class TRightView>
    struct BitSetOperatorOr
    {
        BitSetOperatorOr(const BasicBitSetView<TLeftView>& lhs, const BasicBitSetView<TRightView>& rhs)
            : m_leftView(lhs)
            , m_rightView(rhs)
        {
        }

        [[nodiscard]] BitSetWord data_at(uint32_t wordIndex) const
        {
            return m_leftView.data_at(wordIndex) | m_rightView.data_at(wordIndex);
        }

        [[nodiscard]] BitSetWord data_lookup_at(uint32_t wordIndex) const
        {
            return m_leftView.data_lookup_at(wordIndex) | m_rightView.data_lookup_at(wordIndex);
        }

        [[nodiscard]] uint32_t size() const
        {
            return m_leftView.size();
        }

        BasicBitSetView<TLeftView> m_leftView;
        BasicBitSetView<TRightView> m_rightView;
    };


    template<class TLeftView, class TRightView>
    struct BitSetOperatorAnd
    {
        BitSetOperatorAnd(const BasicBitSetView<TLeftView>& lhs, const BasicBitSetView<TRightView>& rhs)
            : m_leftView(lhs)
            , m_rightView(rhs)
        {
        }

        [[nodiscard]] BitSetWord data_at(uint32_t wordIndex) const
        {
            return m_leftView.data_at(wordIndex) & m_rightView.data_at(wordIndex);
        }

        [[nodiscard]] BitSetWord data_lookup_at(uint32_t wordIndex) const
        {
            // This can give a false-positive result, e.g.
            // if the left data word is 0x1010 and the right one is 0x0101:
            // both lookup bits are ones but the actual word calculated as a bitwise AND is zero.
            // It's okay, but we have to consider such possibility when we implement our traversal algorithms.
            return m_leftView.data_lookup_at(wordIndex) & m_rightView.data_lookup_at(wordIndex);
        }

        [[nodiscard]] uint32_t size() const
        {
            return m_leftView.size();
        }

        BasicBitSetView<TLeftView> m_leftView;
        BasicBitSetView<TRightView> m_rightView;
    };


    struct BasicBitSetViewImpl
    {
        BasicBitSetViewImpl() = default;

        BasicBitSetViewImpl(const uint64_t* words, const uint64_t* topLevelWords, const uint32_t bitCount)
            : m_words(words)
            , m_topLevel(topLevelWords)
            , m_size(bitCount)
        {
        }

        [[nodiscard]] BitSetWord data_at(const uint32_t wordIndex) const
        {
            return m_words[wordIndex];
        }

        [[nodiscard]] BitSetWord data_lookup_at(const uint32_t wordIndex) const
        {
            return m_topLevel[wordIndex];
        }

        [[nodiscard]] uint32_t size() const
        {
            return m_size;
        }

    private:
        const BitSetWord* m_words = nullptr;
        const BitSetWord* m_topLevel = nullptr;
        uint32_t m_size = 0;
    };


    template<class TStorage>
    struct BasicBitSetImpl : private TStorage
    {
        BasicBitSetImpl()
        {
            TStorage::InitializeImpl(0, TStorage::GetAllocator());
        }

        template<class T = TStorage>
            requires T::kHasAllocator
        explicit BasicBitSetImpl(std::pmr::memory_resource* allocator)
            : TStorage(allocator)
        {
        }

        ~BasicBitSetImpl()
        {
            TStorage::DestroyImpl(TStorage::GetAllocator());
        }

        BasicBitSetImpl(const BasicBitSetImpl& other)
        {
            const uint32_t size = other.SizeImpl();
            if constexpr (TStorage::kHasAllocator)
                TStorage::SetAllocator(other.GetAllocator());
            TStorage::InitializeImpl(size, TStorage::GetAllocator());
            const BitSetWord* words = other.WordsDataImpl();
            const BitSetWord* topLevelWords = other.TopLevelDataImpl();

            const uint32_t wordCount = CalculateNextLevelWordCount(size);
            const uint32_t topLevelWordCount = CalculateNextLevelWordCount(wordCount);

            memcpy(TStorage::WordsDataImpl(), words, wordCount * sizeof(BitSetWord));
            memcpy(TStorage::TopLevelDataImpl(), topLevelWords, topLevelWordCount * sizeof(BitSetWord));
        }

        BasicBitSetImpl(BasicBitSetImpl&& other) noexcept
        {
            TStorage::MoveImpl(other);
        }

        BasicBitSetImpl& operator=(const BasicBitSetImpl& other) noexcept
        {
            if (this == &other)
                return *this;

            const uint32_t size = other.SizeImpl();

            if constexpr (TStorage::kHasAllocator)
            {
                if (other.GetAllocator() != TStorage::GetAllocator())
                {
                    TStorage::DestroyImpl(TStorage::GetAllocator());
                    TStorage::SetAllocator(other.GetAllocator());
                    TStorage::InitializeImpl(size, TStorage::GetAllocator());
                }
                else
                {
                    TStorage::ReinitializeImpl(size, TStorage::GetAllocator());
                }
            }
            else
            {
                TStorage::ReinitializeImpl(size, TStorage::GetAllocator());
            }

            const BitSetWord* words = other.WordsDataImpl();
            const BitSetWord* topLevelWords = other.TopLevelDataImpl();

            const uint32_t wordCount = CalculateNextLevelWordCount(size);
            const uint32_t topLevelWordCount = CalculateNextLevelWordCount(wordCount);

            memcpy(TStorage::WordsDataImpl(), words, wordCount * sizeof(BitSetWord));
            memcpy(TStorage::TopLevelDataImpl(), topLevelWords, topLevelWordCount * sizeof(BitSetWord));
            return *this;
        }

        BasicBitSetImpl& operator=(BasicBitSetImpl&& other) noexcept
        {
            if (this == &other)
                return *this;

            TStorage::DestroyImpl(TStorage::GetAllocator());
            TStorage::MoveImpl(other);
            return *this;
        }

        void set()
        {
            BitSetWord* words = TStorage::WordsDataImpl();
            BitSetWord* topLevelWords = TStorage::TopLevelDataImpl();

            const uint32_t wordCount = CalculateNextLevelWordCount(TStorage::SizeImpl());
            const uint32_t topLevelWordCount = CalculateNextLevelWordCount(wordCount);

            SetAllBitsInRange({ words, wordCount }, 0, TStorage::SizeImpl());
            SetAllBitsInRange({ topLevelWords, topLevelWordCount }, 0, wordCount);
        }

        void reset()
        {
            BitSetWord* words = TStorage::WordsDataImpl();
            BitSetWord* topLevelWords = TStorage::TopLevelDataImpl();

            const uint32_t wordCount = CalculateNextLevelWordCount(TStorage::SizeImpl());
            const uint32_t topLevelWordCount = CalculateNextLevelWordCount(wordCount);

            ResetAllBitsInRange({ words, wordCount }, 0, TStorage::SizeImpl());
            ResetAllBitsInRange({ topLevelWords, topLevelWordCount }, 0, wordCount);
        }

        void set(const uint32_t bitIndex)
        {
            FE_AssertDebug(bitIndex < TStorage::SizeImpl());

            BitSetWord* words = TStorage::WordsDataImpl();
            const uint32_t wordIndex = CalculateWordIndex(bitIndex);

            words[wordIndex] |= UINT64_C(1) << (bitIndex - wordIndex * kBitSetBitsPerWord);
            SetTopLevel(wordIndex);
        }

        void reset(const uint32_t bitIndex)
        {
            FE_AssertDebug(bitIndex < TStorage::SizeImpl());

            BitSetWord* words = TStorage::WordsDataImpl();
            const uint32_t wordIndex = CalculateWordIndex(bitIndex);

            words[wordIndex] &= ~(UINT64_C(1) << (bitIndex - wordIndex * kBitSetBitsPerWord));
            if (words[wordIndex] == 0)
                ResetTopLevel(wordIndex);
        }


        void set(const uint32_t bitIndex, const bool value)
        {
            if (value)
                set(bitIndex);
            else
                reset(bitIndex);
        }

        void reserve(const uint32_t bitCount)
        {
            TStorage::ReserveImpl(bitCount, TStorage::GetAllocator());
        }

        void resize(const uint32_t bitCount, const bool bitValue)
        {
            const uint32_t prevSize = TStorage::SizeImpl();
            if (bitCount == prevSize)
                return;

            TStorage::ResizeImpl(bitCount, TStorage::GetAllocator());

            const uint32_t wordCount = CalculateNextLevelWordCount(TStorage::SizeImpl());
            const uint32_t prevWordCount = CalculateNextLevelWordCount(prevSize);

            BitSetWord* words = TStorage::WordsDataImpl();

            if (bitCount < prevSize)
            {
                ResetAllBitsInRange({ words, CalculateNextLevelWordCount(TStorage::CapacityImpl()) },
                                    bitCount,
                                    prevSize - bitCount);

                for (uint32_t wordIndex = CalculateWordIndex(bitCount); wordIndex < prevWordCount; ++wordIndex)
                {
                    if (wordIndex < wordCount && words[wordIndex] != 0)
                        SetTopLevel(wordIndex);
                    else
                        ResetTopLevel(wordIndex);
                }

                return;
            }

            if (bitValue)
            {
                SetAllBitsInRange({ words, wordCount }, prevSize, bitCount - prevSize);
            }
            else
            {
                ResetAllBitsInRange({ words, wordCount }, prevSize, bitCount - prevSize);
            }

            // TODO: optimize this loop: calculate the values of the first and the last top-level words
            //       and use memset in between.
            for (uint32_t wordIndex = CalculateWordIndex(prevSize); wordIndex < wordCount; ++wordIndex)
            {
                if (words[wordIndex] == 0)
                    ResetTopLevel(wordIndex);
                else
                    SetTopLevel(wordIndex);
            }
        }

        void shrink_to_fit()
        {
            TStorage::ShrinkImpl(TStorage::GetAllocator());
        }

        [[nodiscard]] std::pmr::memory_resource* get_allocator() const
        {
            return TStorage::GetAllocator();
        }

        void set_allocator(std::pmr::memory_resource* allocator)
            requires TStorage::kHasAllocator
        {
            FE_AssertDebug(TStorage::SizeImpl() == 0);
            TStorage::SetAllocator(allocator);
        }

        [[nodiscard]] uint32_t size() const
        {
            return TStorage::SizeImpl();
        }

        [[nodiscard]] bool empty() const
        {
            return TStorage::SizeImpl() == 0;
        }

        [[nodiscard]] uint32_t capacity() const
        {
            return TStorage::CapacityImpl();
        }

        [[nodiscard]] BitSetWord* data()
        {
            return TStorage::WordsDataImpl();
        }

        [[nodiscard]] const BitSetWord* data() const
        {
            return TStorage::WordsDataImpl();
        }

        [[nodiscard]] BitSetWord* data_lookup()
        {
            return TStorage::TopLevelDataImpl();
        }

        [[nodiscard]] const BitSetWord* data_lookup() const
        {
            return TStorage::TopLevelDataImpl();
        }

    private:
        FE_FORCE_INLINE void SetTopLevel(const uint32_t bitIndex)
        {
            BitSetWord* topLevelWords = TStorage::TopLevelDataImpl();
            const uint32_t wordIndex = CalculateWordIndex(bitIndex);

            topLevelWords[wordIndex] |= UINT64_C(1) << (bitIndex - wordIndex * kBitSetBitsPerWord);
        }

        FE_FORCE_INLINE void ResetTopLevel(const uint32_t bitIndex)
        {
            BitSetWord* topLevelWords = TStorage::TopLevelDataImpl();
            const uint32_t wordIndex = CalculateWordIndex(bitIndex);

            topLevelWords[wordIndex] &= ~(UINT64_C(1) << (bitIndex - wordIndex * kBitSetBitsPerWord));
        }
    };


    template<class TBase>
    struct BitSetImpl final : public TBase
    {
        using TBase::TBase;

        [[nodiscard]] bool test(const uint32_t bitIndex) const
        {
            FE_Assert(bitIndex < TBase::size());

            const BitSetWord* words = TBase::data();
            const uint32_t wordIndex = CalculateWordIndex(bitIndex);
            return words[wordIndex] & (UINT64_C(1) << (bitIndex - wordIndex * kBitSetBitsPerWord));
        }

        [[nodiscard]] uint32_t find_first() const
        {
            const BitSetWord* words = TBase::data();
            const BitSetWord* topLevelWords = TBase::data_lookup();

            const uint32_t wordCount = CalculateNextLevelWordCount(TBase::size());
            const uint32_t topLevelWordCount = CalculateNextLevelWordCount(wordCount);

            for (uint32_t topLevelIndex = 0; topLevelIndex < topLevelWordCount; ++topLevelIndex)
            {
                uint32_t nonEmptyWordIndex;
                if (Bit::ScanForward(nonEmptyWordIndex, topLevelWords[topLevelIndex]))
                {
                    const uint32_t wordIndex = topLevelIndex * kBitSetBitsPerWord + nonEmptyWordIndex;

                    uint32_t result;
                    Bit::ScanForward(result, words[wordIndex]);
                    return result + wordIndex * kBitSetBitsPerWord;
                }
            }

            return kInvalidIndex;
        }

        BitSetImpl<BasicBitSetView<BasicBitSetViewImpl>> view() const
        {
            const BitSetWord* words = TBase::data();
            const BitSetWord* topLevelWords = TBase::data_lookup();
            const uint32_t bitCount = TBase::size();
            return BitSetImpl<BasicBitSetView<BasicBitSetViewImpl>>(words, topLevelWords, bitCount);
        }
    };


    template<class TLeftView, class TRightView>
    auto operator&(const BasicBitSetView<TLeftView>& lhs, const BasicBitSetView<TRightView>& rhs)
    {
        FE_AssertDebug(lhs.size() == rhs.size());
        return BitSetImpl<BasicBitSetView<BitSetOperatorAnd<TLeftView, TRightView>>>{ lhs, rhs };
    }

    template<class TLeftView, class TRightView>
    auto operator|(const BasicBitSetView<TLeftView>& lhs, const BasicBitSetView<TRightView>& rhs)
    {
        FE_AssertDebug(lhs.size() == rhs.size());
        return BitSetImpl<BasicBitSetView<BitSetOperatorOr<TLeftView, TRightView>>>{ lhs, rhs };
    }
} // namespace FE::Internal


namespace FE
{
    namespace festd
    {
        namespace pmr
        {
            //! @brief A bit vector using a polymorphic allocator.
            using bit_vector = FE::Internal::BitSetImpl<FE::Internal::BasicBitSetImpl<
                FE::Internal::PolymorphicAllocatorBitSetStorage<FE::Internal::DynamicBitSetStorage>>>;
        } // namespace pmr

        //! @brief A bit vector using the default allocator.
        using bit_vector = FE::Internal::BitSetImpl<
            FE::Internal::BasicBitSetImpl<FE::Internal::DefaultAllocatorBitSetStorage<FE::Internal::DynamicBitSetStorage>>>;

        //! @brief A fixed-size bit vector that never allocates memory.
        template<uint32_t TMinCapacity>
        using fixed_bit_vector = FE::Internal::BitSetImpl<FE::Internal::BasicBitSetImpl<
            FE::Internal::DefaultAllocatorBitSetStorage<FE::Internal::FixedBitSetStorage<TMinCapacity>>>>;

        //! @brief A view of a bit vector.
        using bit_vector_view = FE::Internal::BitSetImpl<FE::Internal::BasicBitSetView<FE::Internal::BasicBitSetViewImpl>>;
    } // namespace festd


    namespace Bit
    {
        //! @brief Traverses a bit vector and calls a functor for each set bit.
        //!
        //! @param bits    The bit vector to traverse.
        //! @param functor The functor to call for each set bit.
        template<class TBase, Internal::BitSetTraverseFunctor TFunctor>
        void Traverse(const Internal::BitSetImpl<Internal::BasicBitSetView<TBase>>& bits, TFunctor functor)
        {
            const uint32_t bitCount = bits.size();
            const uint32_t wordCount = Internal::CalculateNextLevelWordCount(bitCount);
            const uint32_t topLevelWordCount = Internal::CalculateNextLevelWordCount(wordCount);
            for (uint32_t topLevelIndex = 0; topLevelIndex < topLevelWordCount; ++topLevelIndex)
            {
                uint32_t nonEmptyWordIndex;
                uint64_t currentLookupWord = bits.data_lookup_at(topLevelIndex);
                while (ScanForward(nonEmptyWordIndex, currentLookupWord))
                {
                    const uint32_t wordIndex = topLevelIndex * Internal::kBitSetBitsPerWord + nonEmptyWordIndex;

                    uint32_t currentIndex;
                    uint64_t currentWord = bits.data_at(wordIndex);
                    while (ScanForward(currentIndex, currentWord))
                    {
                        functor(currentIndex + wordIndex * Internal::kBitSetBitsPerWord);
                        currentWord &= ~(UINT64_C(1) << currentIndex);
                    }

                    currentLookupWord &= ~(UINT64_C(1) << nonEmptyWordIndex);
                }
            }
        }


        //! @brief Traverses a bit vector and assigns each processed bit to the value returned by a functor.
        //!
        //! @param bits    The bit vector to transform.
        //! @param functor The functor to call for each set bit.
        template<class TBase, Internal::BitSetTransformFunctor TFunctor>
        void Transform(Internal::BitSetImpl<Internal::BasicBitSetImpl<TBase>>& bits, TFunctor functor)
        {
            const uint32_t bitCount = bits.size();
            const uint32_t wordCount = Internal::CalculateNextLevelWordCount(bitCount);
            const uint32_t topLevelWordCount = Internal::CalculateNextLevelWordCount(wordCount);

            BitSetWord* words = bits.data();
            BitSetWord* topLevelWords = bits.data_lookup();

            for (uint32_t topLevelIndex = 0; topLevelIndex < topLevelWordCount; ++topLevelIndex)
            {
                uint32_t nonEmptyWordIndex;
                uint64_t currentLookupWord = topLevelWords[topLevelIndex];
                while (ScanForward(nonEmptyWordIndex, currentLookupWord))
                {
                    const uint32_t wordIndex = topLevelIndex * Internal::kBitSetBitsPerWord + nonEmptyWordIndex;

                    uint32_t currentIndex;
                    BitSetWord currentWord = words[wordIndex];
                    BitSetWord transformedWord = 0;
                    while (ScanForward(currentIndex, currentWord))
                    {
                        const BitSetWord mask = UINT64_C(1) << currentIndex;
                        if (functor(currentIndex + wordIndex * Internal::kBitSetBitsPerWord))
                            transformedWord |= mask;
                        currentWord &= ~mask;
                    }

                    words[wordIndex] = transformedWord;

                    const BitSetWord topLevelMask = UINT64_C(1) << nonEmptyWordIndex;
                    if (transformedWord == 0)
                        topLevelWords[topLevelIndex] &= ~topLevelMask;
                    else
                        topLevelWords[topLevelIndex] |= topLevelMask;

                    currentLookupWord &= ~topLevelMask;
                }
            }
        }


        //! @brief Count the set bits of a bit set or its view.
        template<class TBase>
        uint32_t PopCount(const Internal::BitSetImpl<Internal::BasicBitSetView<TBase>>& bits)
        {
            uint32_t popCount = 0;
            const uint32_t bitCount = bits.size();
            const uint32_t wordCount = Internal::CalculateNextLevelWordCount(bitCount);
            const uint32_t topLevelWordCount = Internal::CalculateNextLevelWordCount(wordCount);
            for (uint32_t topLevelIndex = 0; topLevelIndex < topLevelWordCount; ++topLevelIndex)
            {
                uint32_t nonEmptyWordIndex;
                uint64_t currentLookupWord = bits.data_lookup_at(topLevelIndex);
                while (ScanForward(nonEmptyWordIndex, currentLookupWord))
                {
                    const uint32_t wordIndex = topLevelIndex * Internal::kBitSetBitsPerWord + nonEmptyWordIndex;
                    const uint64_t currentWord = bits.data_at(wordIndex);
                    popCount += PopCount(currentWord);

                    currentLookupWord &= ~(UINT64_C(1) << nonEmptyWordIndex);
                }
            }

            return popCount;
        }
    } // namespace Bit
} // namespace FE
