#pragma once
#include <Core/RTTI/Traversal.h>
#include <Editor/AssetBrowser.h>
#include <Editor/PropertyDrawers.h>
#include <festd/string.h>
#include <imgui.h>

namespace FE::Framework
{
    struct EntityComponentInfo;
}

namespace FE::Editor
{
    //! A change made by an inspector control, applied to a copy of the drawn value.
    struct InspectorEdit final
    {
        enum class Kind : uint8_t
        {
            kNone,
            //! Replace a trivially copyable value with m_value.
            kAssign,
            kSetString,
            kSetHandle,
            //! Insert a default element at m_index of the sequence at m_path.
            kInsertElement,
            kEraseElement,
            //! Switch the variant at m_path to alternative m_index.
            kSetAlternative,
            //! Replace the dynamic value at m_path with a default instance of m_dynamicType, or clear it.
            kSetDynamicType,
            //! Copy the default of the field at m_path from a default-constructed instance of its struct; an empty path
            //! resets the whole value.
            kResetToDefault,
        };

        //! Controls exist only for trivially copyable types up to this size.
        static constexpr uint32_t kMaxSize = 64;

        Kind m_kind = Kind::kNone;
        //! Location of the edited value relative to the drawn value.
        Rtti::ValuePath m_path;
        uint32_t m_index = 0;
        uint32_t m_size = 0;
        Uuid m_handle = Uuid::kNull;
        const Rtti::Type* m_dynamicType = nullptr;
        festd::fixed_string m_text;
        alignas(16) std::byte m_value[kMaxSize];

        //! @brief Apply to a value of the drawn type; fails when it no longer has the edited structure.
        bool Apply(const Rtti::Type& type, void* value) const;

        //! @brief Apply to a valid value and keep the result valid according to the type's validation.
        //!
        //! A float edit that the validation rejects is clamped to the valid value closest to it between the previous and the
        //! edited value, so dragging past a limit, including limits that depend on other fields, stops at the limit.
        //! @return False when the result is invalid or the edit no longer applies.
        bool ApplyValid(const Rtti::Type& type, void* value) const;
    };


    struct InspectorContext final
    {
        //! Candidates for asset references, filtered by the referenced asset type.
        festd::span<const AssetEntry> m_assets;
        //! Open every nested struct, container and base.
        bool m_expandAll = false;
    };


    //! @brief Draw a reflected value without writing to it; returns true when a control requested an edit.
    //!
    //! Structs show their bases and fields, containers their elements, and variants and dynamic values their active type.
    //! Transient fields of the drawn struct are read from runtimeValue when provided and are always read-only.
    bool DrawReflectedValue(const Rtti::Type& type, const void* value, InspectorEdit& edit, const InspectorContext& context,
                            bool readOnly = false, const void* runtimeValue = nullptr);

    //! @brief A type reachable through authored fields that the inspector shows with the opaque fallback, or null.
    [[nodiscard]] const Rtti::Type* FindMissingPropertyControl(const Rtti::Type& type);

    //! @brief The type's DisplayName, otherwise its name split into words, e.g. "Local Light Parameters".
    [[nodiscard]] festd::inline_string GetDisplayName(const Rtti::Type& type);

    //! @brief An enumerator's display name, otherwise its name without the "k" prefix split into words; the number if unknown.
    [[nodiscard]] festd::inline_string GetEnumLabel(const Rtti::Type& type, int64_t value);

    //! @brief The type's Icon glyph, otherwise the generic component icon.
    [[nodiscard]] festd::ascii_view GetIcon(const Rtti::Type* type);

    //! @brief Theme color of the type's icon tint.
    [[nodiscard]] ImU32 GetIconColor(const Rtti::Type* type);

    //! @brief The component whose icon represents an entity: the first one except the transform, otherwise the transform.
    //!
    //! Transient runtime components are skipped; null when the entity has no authored component.
    [[nodiscard]] const Rtti::Type* FindEntityIconType(festd::span<const Framework::EntityComponentInfo* const> components);
} // namespace FE::Editor
