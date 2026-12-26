#pragma once
#include <Core/Base/Hash.h>
#include <Core/Math/UUID.h>
#include <concepts>
#include <festd/base.h>
#include <type_traits>


#if FE_CODEGEN
#    define FE_CODEGEN_ATTRIBUTE(value) __attribute__((annotate(value)))
#else
//! @brief Attach a string to a declaration that is only visible to the code generator.
#    define FE_CODEGEN_ATTRIBUTE(value)
#endif

#if __INTELLISENSE__ || __JETBRAINS_IDE__ || _CLANGD
#    define FE_META(...) __declspec(align(__VA_ARGS__))
#elif FE_CODEGEN
#    define FE_META(...) FE_CODEGEN_ATTRIBUTE(#__VA_ARGS__)
#else
//! @brief Attach attributes to a type or a field.
//!
//! The arguments are constant expressions of types derived from Rtti::MetaAttributeBase, combine several ones with `+`:
//! `FE_META(Rtti::DisplayName("Mass") + Editor::Tooltip("In kilograms"))`. Run `scripts/codegen.py` after changing them.
//!
//! See @guide{programming-guide/core/reflection,Reflection}.
#    define FE_META(...)
#endif

//! @brief Set the display name of an enum value.
#define FE_ENUMNAME(name) FE_CODEGEN_ATTRIBUTE("EnumName:" name)
//! @brief Exclude a field from generated serialization.
#define FE_SKIP_SERIALIZING FE_CODEGEN_ATTRIBUTE("SkipSerializing")


namespace FE::Rtti
{
    using TypeID = Uuid;


    //! @brief Base of the types used as attributes in FE_META.
    struct MetaAttributeBase
    {
#if __INTELLISENSE__ || __JETBRAINS_IDE__ || _CLANGD
        constexpr operator int32_t() const
        {
            return 1;
        }
#endif
    };


    //! @brief Attribute that sets the name shown in the editor.
    struct DisplayName final : public MetaAttributeBase
    {
        constexpr explicit DisplayName(const festd::ascii_view name)
            : m_name(name)
        {
        }

        festd::ascii_view m_name;
    };


    //! @brief Attribute that hides a type or a field in the editor.
    struct Hidden final : public MetaAttributeBase
    {
    };


    struct Attribute;
    struct FieldInfo;
    struct Type;
    struct TypeList;
    struct ReflectionContext;


    namespace Internal
    {
        template<class TLeft, class TRight>
        struct MetaAttributeList final : public MetaAttributeBase
        {
            constexpr MetaAttributeList(const TLeft& left, const TRight& right)
                : m_left(left)
                , m_right(right)
            {
            }

            TLeft m_left;
            TRight m_right;
        };


        template<class T>
        struct IsMetaAttributeList : std::false_type
        {
        };

        template<class TLeft, class TRight>
        struct IsMetaAttributeList<MetaAttributeList<TLeft, TRight>> : std::true_type
        {
        };

        template<class T>
        inline constexpr bool kIsMetaAttributeList = IsMetaAttributeList<std::remove_cv_t<T>>::value;


        template<class T>
        struct ExternalTypeReflector
        {
        };


        template<class TDst, class TSrc>
        inline constexpr bool kIsDynamicCastAllowed = (std::is_const_v<TDst> == std::is_const_v<TSrc> || !std::is_const_v<TSrc>)
            && (std::is_base_of_v<TSrc, TDst> || std::is_base_of_v<TDst, TSrc> || std::is_same_v<TDst, TSrc>);

        template<class TDstPtr, class TSrc>
        using EnableDynCast = std::enable_if_t<kIsDynamicCastAllowed<std::remove_pointer_t<TDstPtr>, TSrc>, bool>;


        template<class T>
        using RTTIDefinedType = decltype(T::TypeID);

        template<class T>
        inline constexpr bool kIsRTTIDefined = festd::detect_v<T, RTTIDefinedType>;
    } // namespace Internal


    template<class TLeft, class TRight>
        requires std::derived_from<std::remove_cvref_t<TLeft>, MetaAttributeBase>
        && std::derived_from<std::remove_cvref_t<TRight>, MetaAttributeBase>
    constexpr auto operator+(const TLeft& left, const TRight& right)
    {
        return Internal::MetaAttributeList<std::remove_cvref_t<TLeft>, std::remove_cvref_t<TRight>>(left, right);
    }


#define FE_RTTI_IMPL_POLYMORPHIC(uuid)                                                                                           \
private:                                                                                                                         \
    template<class T_RTTI, std::enable_if_t<FE::Rtti::Internal::kIsRTTIDefined<T_RTTI>, bool>>                                   \
    friend const FE::Rtti::Type& FE::Rtti::GetType();                                                                            \
                                                                                                                                 \
    template<class TDstPtr_RTTI, class TSrc_RTTI, FE::Rtti::Internal::EnableDynCast<TDstPtr_RTTI, TSrc_RTTI>>                    \
    friend TDstPtr_RTTI FE::Rtti::Cast(TSrc_RTTI* source);                                                                       \
    template<class TDstPtr_RTTI, class TSrc_RTTI, FE::Rtti::Internal::EnableDynCast<TDstPtr_RTTI, TSrc_RTTI>>                    \
    friend TDstPtr_RTTI FE::Rtti::AssertCast(TSrc_RTTI* source);                                                                 \
    template<class T_RTTI>                                                                                                       \
    friend bool FE::Rtti::IsDerivedFrom(T_RTTI* instance, const FE::Rtti::TypeID typeID);                                        \
                                                                                                                                 \
    static const FE::Rtti::Type& RTTI_GetType();                                                                                 \
                                                                                                                                 \
    FE_PUSH_CLANG_WARNING("-Winconsistent-missing-override")                                                                     \
    virtual void* FE_VECTORCALL RTTI_TryCast(FE::Rtti::TypeID typeID);                                                           \
    virtual const void* FE_VECTORCALL RTTI_TryCast(FE::Rtti::TypeID typeID) const;                                               \
    FE_POP_CLANG_WARNING()                                                                                                       \
                                                                                                                                 \
public:                                                                                                                          \
    virtual const FE::Rtti::Type& RTTI_GetDynamicType() const                                                                    \
    {                                                                                                                            \
        return RTTI_GetType();                                                                                                   \
    }                                                                                                                            \
    virtual void* RTTI_GetDynamicObject()                                                                                        \
    {                                                                                                                            \
        return this;                                                                                                             \
    }                                                                                                                            \
    virtual const void* RTTI_GetDynamicObject() const                                                                            \
    {                                                                                                                            \
        return this;                                                                                                             \
    }                                                                                                                            \
    static const FE::Rtti::TypeID TypeID;                                                                                        \
    static FE_CODEGEN_ATTRIBUTE("ReflectBasic=" uuid) void Reflect(FE::Rtti::ReflectionContext& context)


//! @brief Register a polymorphic class for dynamic casts without reflecting its fields.
#define FE_RTTI(uuid) FE_RTTI_IMPL_POLYMORPHIC(uuid)

#define FE_RTTI_Reflect_0()                                                                                                      \
public:                                                                                                                          \
    struct FE_CODEGEN_ATTRIBUTE("ReflectFull") RTTI_ReflectionMarker                                                             \
    {                                                                                                                            \
    }

#define FE_RTTI_Reflect_1(uuid)                                                                                                  \
private:                                                                                                                         \
    template<class T_RTTI, std::enable_if_t<FE::Rtti::Internal::kIsRTTIDefined<T_RTTI>, bool>>                                   \
    friend const FE::Rtti::Type& FE::Rtti::GetType();                                                                            \
                                                                                                                                 \
    static const FE::Rtti::Type& RTTI_GetType();                                                                                 \
                                                                                                                                 \
public:                                                                                                                          \
    static const FE::Rtti::TypeID TypeID;                                                                                        \
    static void Reflect(FE::Rtti::ReflectionContext& context);                                                                   \
                                                                                                                                 \
    struct FE_CODEGEN_ATTRIBUTE("ReflectFull=" uuid) RTTI_ReflectionMarker                                                       \
    {                                                                                                                            \
    }

#define FE_RTTI_Reflect_2(typename, uuid)                                                                                        \
    template<>                                                                                                                   \
    const FE::Rtti::Type& FE::Rtti::GetType<typename>();                                                                         \
    template<>                                                                                                                   \
    FE::Rtti::TypeID FE::Rtti::GetTypeID<typename>();                                                                            \
    template<>                                                                                                                   \
    struct FE_CODEGEN_ATTRIBUTE("ReflectFull=" uuid) FE::Rtti::Internal::ExternalTypeReflector<typename>                         \
    {                                                                                                                            \
        static_assert(!std::is_polymorphic_v<typename>);                                                                         \
        static void Reflect(FE::Rtti::ReflectionContext& context);                                                               \
    }

#define FE_RTTI_REFLECT_SELECT(_0, _1, _2, name, ...) name

//! @brief Add full reflection metadata to a type.
//!
//! - `FE_RTTI_Reflect()` marks a polymorphic class already registered with `FE_RTTI` for full reflection.
//! - `FE_RTTI_Reflect(uuid)` reflects a non-polymorphic class from inside its definition.
//! - `FE_RTTI_Reflect(type, uuid)` reflects an external non-polymorphic type from global scope.
#define FE_RTTI_Reflect(...)                                                                                                     \
    FE_RTTI_REFLECT_SELECT(_0 __VA_OPT__(, ) __VA_ARGS__, FE_RTTI_Reflect_2, FE_RTTI_Reflect_1, FE_RTTI_Reflect_0)(__VA_ARGS__)

    //! @brief Get the reflected type of `T`.
    //!
    //! The type must have generated reflection, use Rtti::ResolveType for other types.
    template<class T, std::enable_if_t<Internal::kIsRTTIDefined<T>, bool> = true>
    const Type& GetType()
    {
        return T::RTTI_GetType();
    }

    template<class T, std::enable_if_t<!Internal::kIsRTTIDefined<T>, bool> = true>
    const Type& GetType() = delete;


    //! @brief Get the identifier of a reflected type or TypeID::kNull if the type is not reflected.
    template<class T>
    FE_FORCE_INLINE TypeID GetTypeID()
    {
        if constexpr (Internal::kIsRTTIDefined<T>)
            return T::TypeID;

        else
            return TypeID::kNull;
    }


    //! @brief Constant reference to a type, for attributes that name another type.
    //!
    //! Resolved when read, because type IDs are initialized with their modules and the type may be incomplete where the
    //! reference is created.
    struct TypeReference final
    {
        //! @brief Create a reference to the type `T`.
        template<class T>
        [[nodiscard]] static constexpr TypeReference Of()
        {
            TypeReference result;
            result.m_getTypeID = &GetTypeID<T>;
            return result;
        }

        //! @brief Get the identifier of the type.
        [[nodiscard]] TypeID Get() const
        {
            return m_getTypeID ? m_getTypeID() : TypeID::kNull;
        }

        //! @brief Check if the reference is set.
        [[nodiscard]] constexpr bool IsValid() const
        {
            return m_getTypeID != nullptr;
        }

        TypeID (*m_getTypeID)() = nullptr;
    };


    //! @brief Check if source is derived from or is an instance of given type, i.e. `Rtti::Cast` would succeed.
    template<class T>
    bool IsDerivedFrom(T* source, const TypeID typeID)
    {
        return source->RTTI_TryCast(typeID) != nullptr;
    }


    //! @brief Perform a dynamic cast between pointers to classes up or down the inheritance chain.
    template<class TDstPtr, class TSrc, Internal::EnableDynCast<TDstPtr, TSrc> = true>
    TDstPtr Cast(TSrc* source)
    {
        if (source == nullptr)
            return nullptr;

        using DestinationClass = std::remove_const_t<std::remove_pointer_t<TDstPtr>>;
        if (auto* dest = source->RTTI_TryCast(DestinationClass::TypeID))
            return static_cast<TDstPtr>(dest);

        return nullptr;
    }


    //! @brief Perform a static cast between pointers checking its safety in debug builds.
    //!
    //! Works just like `Rtti::Cast`, except it will assert that dynamic cast is possible and will not return `nullptr`
    //! unless `source` is `nullptr`. Use this when you're certainly sure that you can use `static_cast` here, but want to check it
    //! in debug builds. In release builds, the behavior of invalid cast is undefined.
    template<class TDstPtr, class TSrc, Internal::EnableDynCast<TDstPtr, TSrc> = true>
    TDstPtr AssertCast(TSrc* source)
    {
        if (source == nullptr)
            return nullptr;

        if (Build::IsDebug())
        {
            using DestinationClass = std::remove_const_t<std::remove_pointer_t<TDstPtr>>;

            auto* dest = source->RTTI_TryCast(DestinationClass::TypeID);
            FE_Assert(static_cast<TDstPtr>(dest) == static_cast<TDstPtr>(source), "AssertCast failed");
        }

        return static_cast<TDstPtr>(source);
    }
} // namespace FE::Rtti


namespace FE::Serialization
{
    enum class ResultCode : int32_t;
    struct SerializationContext;
    struct DeserializationContext;
} // namespace FE::Serialization


//! @brief Generate serialization functions, the schema hash and the version for the reflected fields of a type.
//!
//! Place it in the type next to the reflection macro and run `scripts/codegen.py`. Fields marked with FE_SKIP_SERIALIZING are
//! skipped.
#define FE_RTTI_Serialize()                                                                                                      \
public:                                                                                                                          \
    FE::Serialization::ResultCode Serialize(FE::Serialization::SerializationContext& context) const;                             \
    FE::Serialization::ResultCode Deserialize(FE::Serialization::DeserializationContext& context);                               \
    static uint64_t RTTI_GetSerializationSchemaHash();                                                                           \
    static uint32_t RTTI_GetSerializationVersion();                                                                              \
                                                                                                                                 \
    struct FE_CODEGEN_ATTRIBUTE("SerializeGenerated") RTTI_SerializationMarker                                                   \
    {                                                                                                                            \
    }


//! Generate field I/O and schema metadata for an explicit manual serialization wrapper.
#define FE_RTTI_SerializeFields()                                                                                                \
public:                                                                                                                          \
    FE::Serialization::ResultCode RTTI_SerializeFields(FE::Serialization::SerializationContext& context) const;                  \
    FE::Serialization::ResultCode RTTI_DeserializeFields(FE::Serialization::DeserializationContext& context);                    \
    static uint64_t RTTI_GetSerializationSchemaHash();                                                                           \
    static uint32_t RTTI_GetSerializationVersion();                                                                              \
    struct FE_CODEGEN_ATTRIBUTE("SerializeFieldsGenerated") RTTI_SerializationMarker                                             \
    {                                                                                                                            \
    };


FE_RTTI_Reflect(uint8_t, "80E074D8-C4C0-4190-B716-701DBA47F9F7");
FE_RTTI_Reflect(uint16_t, "DA7E1828-9EC2-408B-A93B-50F254939992");
FE_RTTI_Reflect(uint32_t, "334F0750-1B4E-4F4C-AC6F-985382D4BD11");
FE_RTTI_Reflect(uint64_t, "76E0D616-A646-422A-B506-07ADBE41756B");
FE_RTTI_Reflect(int8_t, "B9AE58D6-7AA1-4179-9F4B-03A57872BBD0");
FE_RTTI_Reflect(int16_t, "99CD9FE5-B954-41DD-BF51-1F2DB4E6D433");
FE_RTTI_Reflect(int32_t, "174196BD-8BFE-4049-B72E-8A07AD372659");
FE_RTTI_Reflect(int64_t, "8B225D72-D811-437E-BC70-955533A9B84E");
FE_RTTI_Reflect(float, "66D8930B-3458-4847-B6F1-002C70DC1ED2");
FE_RTTI_Reflect(double, "37BB8848-1962-4773-93DF-9E7DCD06668E");
FE_RTTI_Reflect(bool, "DD3BA9BB-E7D2-4217-A797-F7C81EF351A2");
FE_RTTI_Reflect(FE::EmptyStruct, "4C263FFA-6BFD-4F3D-84FD-E5AB7CD634A9");
