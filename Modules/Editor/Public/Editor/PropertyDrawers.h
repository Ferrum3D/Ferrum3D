#pragma once
#include <Core/RTTI/EditorAttributes.h>
#include <Core/RTTI/Traversal.h>

namespace FE::Editor
{
    struct PropertyRows;


    //! @brief A value a property drawer draws, and the inspector that records its edits.
    struct PropertyContext final
    {
        const char* m_label = nullptr;
        const Rtti::Type* m_type = nullptr;
        const void* m_value = nullptr;
        //! Field that holds the value; null for roots, elements and variant alternatives.
        const Rtti::FieldInfo* m_field = nullptr;
        bool m_readOnly = false;
        PropertyRows* m_rows = nullptr;

        //! @brief Attribute of the field, otherwise of the value's type.
        template<class T>
        [[nodiscard]] const T* FindAttribute() const
        {
            if (m_field)
            {
                if (const T* attribute = m_field->TryGetAttribute<T>())
                    return attribute;
            }

            return m_type->TryGetAttribute<T>();
        }

        //! @brief Replace the drawn value; its type must be trivially copyable and fit an inspector edit.
        void Assign(const void* value) const;
    };


    //! @brief Rows of the inspector's two-column table: a label column and a value column.
    struct PropertyRows
    {
        //! @brief Start a row: draw the label with its tooltip and context menu, then leave the cursor in the value column.
        //!
        //! The next item takes the full column width. Controls use hidden labels such as "##value".
        virtual void BeginRow(const char* label, const PropertyContext& context) = 0;
        virtual void EndRow() = 0;
        virtual void Assign(const Rtti::Type& type, const void* value) = 0;

    protected:
        ~PropertyRows() = default;
    };


    using DrawPropertyFunc = void (*)(const PropertyContext& context);


    struct PropertyDrawer final
    {
        //! Type drawn with this drawer by default; null for drawers chosen only by attribute.
        Rtti::TypeID m_type = Rtti::TypeID::kNull;
        //! TypeNameHash of the attribute that selects this drawer, e.g. Editor::Temperature; zero for drawers chosen only by
        //! type. See SelectedBy.
        uint64_t m_attribute = 0;
        DrawPropertyFunc m_draw = nullptr;
        //! The drawer draws its own rows; otherwise the inspector creates a row and the drawer fills its value column.
        //! Multi-row values are nested under a tree node unless they are inlined.
        bool m_isMultiRow = false;

        //! @brief A drawer for values whose field or type has the attribute TAttribute.
        template<class TAttribute>
        [[nodiscard]] static PropertyDrawer SelectedBy(const DrawPropertyFunc draw, const bool isMultiRow = false)
        {
            static_assert(std::derived_from<TAttribute, Rtti::MetaAttributeBase>);

            PropertyDrawer drawer;
            drawer.m_attribute = TypeNameHash<TAttribute>;
            drawer.m_draw = draw;
            drawer.m_isMultiRow = isMultiRow;
            return drawer;
        }
    };


    //! @brief Add a drawer, replacing one for the same type or attribute; call on the main thread, e.g. from a game's editor
    //! library.
    void RegisterPropertyDrawer(const PropertyDrawer& drawer);

    //! @brief The drawer selected by an attribute of the field, then of the type, then the drawer of the type; null when the
    //! type's shape decides.
    [[nodiscard]] const PropertyDrawer* FindPropertyDrawer(const Rtti::Type& type, const Rtti::FieldInfo* field = nullptr);
} // namespace FE::Editor
