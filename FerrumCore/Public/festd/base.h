#pragma once
#include <Core/Base/BaseTypes.h>
#include <Core/Base/wyhash.h>

#include <EASTL/array.h>
#include <EASTL/bitset.h>
#include <EASTL/bonus/adaptors.h>
#include <EASTL/finally.h>
#include <EASTL/numeric.h>
#include <EASTL/optional.h>
#include <EASTL/sort.h>
#include <bit>
#include <string_view>
#include <tl/expected.hpp>

namespace FE::festd
{
    namespace Internal
    {
        template<class TContainer>
        struct ContainerType_Impl
        {
            using Type = std::remove_cvref_t<decltype(*eastl::begin(std::declval<TContainer>()))>;
        };


        template<class T, uint32_t TSize>
        struct ContainerType_Impl<T[TSize]>
        {
            using Type = T;
        };
    } // namespace Internal


    //! @brief Checks if the expression `TOp<T>` is valid. Prefer concepts in new code.
    template<typename, template<typename> class, typename = std::void_t<>>
    struct detect : std::false_type
    {
    };

    template<typename T, template<typename> class TOp>
    struct detect<T, TOp, std::void_t<TOp<T>>> : std::true_type
    {
    };

    template<typename T, template<typename> class TOp>
    inline constexpr bool detect_v = detect<T, TOp>::value;


    template<class TContainer>
    using ContainerType = Internal::ContainerType_Impl<TContainer>::Type;

    template<class TIter>
    using IteratorType = std::remove_reference_t<decltype(*std::declval<TIter>())>;


    using ascii_view = std::string_view;

    using eastl::array;
    using eastl::bitset;

    using tl::expected;
    using tl::unexpected;

    using tl::in_place;
    using tl::unexpect;

    using eastl::nullopt;
    using eastl::optional;


    //! @brief Call a function when the returned object is destroyed.
    //!
    //! Store the result: `const auto cleanup = festd::defer([&] { ... });`.
    template<typename TFunc>
    [[nodiscard]] auto defer(TFunc&& f)
    {
        return eastl::finally<TFunc>(std::forward<TFunc>(f));
    }


    //! @brief Converts an enum value to its underlying type.
    template<class T>
    constexpr std::underlying_type_t<T> to_underlying(T value)
    {
        return static_cast<std::underlying_type_t<T>>(value);
    }


    using eastl::begin;
    using eastl::binary_search;
    using eastl::end;
    using eastl::sort;
    using eastl::swap;

    using eastl::fill;
    using eastl::fill_n;

    using eastl::find;
    using eastl::find_end;
    using eastl::find_first_not_of;
    using eastl::find_first_of;
    using eastl::find_if;
    using eastl::find_if_not;

    using eastl::copy;
    using eastl::copy_if;
    using eastl::copy_n;
    using eastl::reverse;

    using eastl::iota;

    using eastl::back_inserter;

    using eastl::uninitialized_copy;
    using eastl::uninitialized_copy_n;
    using eastl::uninitialized_fill;
    using eastl::uninitialized_fill_n;


    //! @brief Returns the size of a container.
    template<class TContainer>
    constexpr auto size(const TContainer& container) -> decltype(container.size())
    {
        return container.size();
    }


    //! @brief Returns the size of an array.
    template<class T, size_t TSize>
    constexpr std::conditional_t<TSize <= UINT32_MAX, uint32_t, size_t> size(const T (&)[TSize]) noexcept
    {
        return static_cast<std::conditional_t<TSize <= UINT32_MAX, uint32_t, size_t>>(TSize);
    }


    //! @brief Returns the size of a container in bytes.
    template<class TContainer>
    constexpr auto size_bytes(const TContainer& container) -> decltype(container.size())
    {
        return container.size() * sizeof(*festd::begin(container));
    }


    //! @brief Returns the size of an array in bytes.
    template<class T, size_t TSize>
    constexpr std::conditional_t<TSize * sizeof(T) <= UINT32_MAX, uint32_t, size_t> size_bytes(const T (&)[TSize]) noexcept
    {
        return static_cast<std::conditional_t<TSize * sizeof(T) <= UINT32_MAX, uint32_t, size_t>>(TSize * sizeof(T));
    }


    //! @brief Copy the elements of a container to an output iterator.
    template<class TContainer, class TOutputIterator>
    void copy(TContainer& container, TOutputIterator output)
    {
        eastl::copy(begin(container), end(container), output);
    }


    //! @brief Copy the elements of a container that satisfy the predicate to an output iterator.
    template<class TContainer, class TOutputIterator, class TFunctor>
    void copy_if(TContainer& container, TOutputIterator output, TFunctor predicate)
    {
        eastl::copy_if(begin(container), end(container), output, predicate);
    }


    //! @brief Assign a value to every element of a container.
    template<class TContainer>
    void fill(TContainer& container, const ContainerType<TContainer>& value)
    {
        eastl::fill(begin(container), end(container), value);
    }


    //! @brief Sorts a container using a comparison function.
    template<class TContainer, class TFunctor>
    void sort(TContainer& container, TFunctor compare)
    {
        eastl::sort(begin(container), end(container), compare);
    }


    //! @brief Returns the only element of a container. Fails if the container is empty or has more than one element.
    template<class TContainer>
    auto single(TContainer& container) -> decltype(*begin(container))
    {
        FE_AssertDebug(festd::size(container) == 1);
        return *begin(container);
    }


    //! @brief Find the first element of a sorted container that is not less than the value.
    template<class TContainer, class T>
    auto lower_bound(TContainer& container, const T& value) -> decltype(begin(container))
    {
        return std::lower_bound(begin(container), end(container), value);
    }

    template<class TContainer, class T, class TFunctor>
    auto lower_bound(TContainer& container, const T& value, TFunctor compare) -> decltype(begin(container))
    {
        return std::lower_bound(begin(container), end(container), value, compare);
    }

    //! @brief Get the index of the first element of a sorted container that is not less than the value.
    //!
    //! @return The index or the size of the container if there is no such element.
    template<class TContainer, class T>
    uint32_t lower_bound_index(TContainer& container, const T& value)
    {
        const auto iter = std::lower_bound(begin(container), end(container), value);
        return static_cast<uint32_t>(iter - begin(container));
    }

    template<class TContainer, class T, class TFunctor>
    uint32_t lower_bound_index(TContainer& container, const T& value, TFunctor compare)
    {
        const auto iter = std::lower_bound(begin(container), end(container), value, compare);
        return static_cast<uint32_t>(iter - begin(container));
    }


    //! @brief Find the first element of a sorted container that is greater than the value.
    template<class TContainer, class T>
    auto upper_bound(TContainer& container, const T& value) -> decltype(begin(container))
    {
        return std::upper_bound(begin(container), end(container), value);
    }

    template<class TContainer, class T, class TFunctor>
    auto upper_bound(TContainer& container, const T& value, TFunctor compare) -> decltype(begin(container))
    {
        return std::upper_bound(begin(container), end(container), value, compare);
    }

    //! @brief Get the index of the first element of a sorted container that is greater than the value.
    //!
    //! @return The index or the size of the container if there is no such element.
    template<class TContainer, class T>
    uint32_t upper_bound_index(TContainer& container, const T& value)
    {
        const auto iter = std::upper_bound(begin(container), end(container), value);
        return static_cast<uint32_t>(iter - begin(container));
    }

    template<class TContainer, class T, class TFunctor>
    uint32_t upper_bound_index(TContainer& container, const T& value, TFunctor compare)
    {
        const auto iter = std::upper_bound(begin(container), end(container), value, compare);
        return static_cast<uint32_t>(iter - begin(container));
    }


    //! @brief Find the first element equal to the value.
    template<class TContainer>
    auto find(TContainer& container, const ContainerType<TContainer>& value) -> decltype(begin(container))
    {
        return eastl::find(begin(container), end(container), value);
    }


    //! @brief Find the first element that satisfies the predicate.
    template<class TContainer, class TFunctor>
    auto find_if(TContainer& container, TFunctor predicate) -> decltype(begin(container))
    {
        return eastl::find_if(begin(container), end(container), predicate);
    }


    //! @brief Find the first element that does not satisfy the predicate.
    template<class TContainer, class TFunctor>
    auto find_if_not(TContainer& container, TFunctor predicate) -> decltype(begin(container))
    {
        return eastl::find_if_not(begin(container), end(container), predicate);
    }


    //! @brief Get the index of the first element of a range that satisfies the predicate or `kInvalidIndex`.
    template<class TIter, class TFunctor>
    uint32_t find_index_if(const TIter& begin, const TIter& end, TFunctor predicate)
    {
        auto iter = eastl::find_if(begin, end, predicate);
        return iter == end ? kInvalidIndex : static_cast<uint32_t>(iter - begin);
    }


    //! @brief Get the index of the first element of a container that satisfies the predicate or `kInvalidIndex`.
    template<class TContainer, class TFunctor>
    uint32_t find_index_if(const TContainer& container, TFunctor predicate)
    {
        return find_index_if(begin(container), end(container), predicate);
    }


    //! @brief Get the index of the first element of a range equal to the value or `kInvalidIndex`.
    template<class TIter>
    uint32_t find_index(const TIter& begin, const TIter& end, const IteratorType<TIter>& value)
    {
        auto iter = eastl::find(begin, end, value);
        return iter == end ? kInvalidIndex : static_cast<uint32_t>(iter - begin);
    }


    //! @brief Get the index of the first element of a container equal to the value or `kInvalidIndex`.
    template<class TContainer>
    uint32_t find_index(const TContainer& container, const ContainerType<TContainer>& value)
    {
        return find_index(begin(container), end(container), value);
    }


    //! @brief Fill a container with sequentially increasing values starting with `value`.
    template<class TContainer, class T>
    void iota(TContainer& container, const T& value)
    {
        festd::iota(begin(container), end(container), value);
    }
} // namespace FE::festd

template<>
struct eastl::hash<FE::festd::ascii_view>
{
    size_t operator()(const FE::festd::ascii_view view) const
    {
        return wyhash(view.data(), view.size(), _wyp[0], _wyp);
    }
};
