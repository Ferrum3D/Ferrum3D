#pragma once
#include <Core/Math/Quaternion.h>
#include <Editor/PropertyDrawers.h>
#include <festd/string.h>
#include <imgui.h>

namespace FE::Editor::Widgets
{
    //! @brief How a number is dragged and shown, derived from field attributes.
    struct NumberFormat final
    {
        float m_speed = 0.05f;
        //! Multiplies stored values for display, e.g. radians to degrees.
        double m_displayScale = 1.0;
        double m_min = 0.0;
        double m_max = 0.0;
        bool m_hasRange = false;
        //! printf format of the number alone.
        festd::fixed_string m_format;
        //! Units shown after the number, e.g. "m" or a degree sign.
        festd::fixed_string m_units;
    };


    //! @brief Format of a number of the given data type; magnitude sizes the default drag speed of floats.
    NumberFormat GetNumberFormat(const PropertyContext& context, ImGuiDataType dataType, double magnitude);

    //! @brief Drag one number, applying the display scale and the range; false when nothing changed.
    bool DragNumber(const char* id, ImGuiDataType dataType, void* value, const NumberFormat& format);

    //! @brief Drag the components of a vector side by side, each marked with its axis color.
    bool DragAxes(const char* id, ImGuiDataType dataType, void* values, uint32_t count, const NumberFormat& format);

    //! @brief Edit a rotation as Euler angles in degrees, keeping the typed angles while they still produce the rotation.
    bool EditEuler(const char* id, Quaternion& rotation);

    //! @brief Bytes of one value of an ImGui data type.
    uint32_t GetDataTypeSize(ImGuiDataType dataType);
} // namespace FE::Editor::Widgets
