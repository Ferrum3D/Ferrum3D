#include <Core/Strings/Format.h>
#include <Editor/PropertyWidgets.h>
#include <Framework/UI/Controls.h>
#include <cfloat>
#include <cmath>
#include <festd/unordered_map.h>
#include <imgui_internal.h>

namespace FE::Editor::Widgets
{
    namespace
    {
        constexpr double kRadiansToDegrees = 180.0 / Constants::kPI;
        constexpr const char* kDegreeSign = "\xc2\xb0";
        constexpr uint32_t kMaxAxes = 4;


        //! Euler angles of rotations that were not drawn for this many frames are forgotten.
        constexpr int32_t kEulerStateLifetimeFrames = 600;


        struct EulerState final
        {
            Quaternion m_source = Quaternion::kIdentity;
            Vector3 m_degrees;
            int32_t m_lastFrame = 0;
        };


        festd::unordered_dense_map<ImGuiID, EulerState>& GetEulerStates()
        {
            static festd::unordered_dense_map<ImGuiID, EulerState> states;
            return states;
        }


        void ForgetStaleEulerStates()
        {
            const int32_t frame = ImGui::GetFrameCount();
            if (frame % kEulerStateLifetimeFrames != 0)
                return;

            auto& states = GetEulerStates();
            for (auto it = states.begin(); it != states.end();)
            {
                if (frame - it->second.m_lastFrame > kEulerStateLifetimeFrames)
                    it = states.erase(it);
                else
                    ++it;
            }
        }


        //! q and -q are the same rotation.
        bool IsSameRotation(const Quaternion lhs, const Quaternion rhs)
        {
            const float dot = lhs.x * rhs.x + lhs.y * rhs.y + lhs.z * rhs.z + lhs.w * rhs.w;
            return Math::Abs(dot) > 1.0f - 1e-6f;
        }


        bool IsFloat(const ImGuiDataType dataType)
        {
            return dataType == ImGuiDataType_Float || dataType == ImGuiDataType_Double;
        }


        double ReadNumber(const ImGuiDataType dataType, const void* value)
        {
            switch (dataType)
            {
            case ImGuiDataType_S8:
                return *static_cast<const int8_t*>(value);
            case ImGuiDataType_U8:
                return *static_cast<const uint8_t*>(value);
            case ImGuiDataType_S16:
                return *static_cast<const int16_t*>(value);
            case ImGuiDataType_U16:
                return *static_cast<const uint16_t*>(value);
            case ImGuiDataType_S32:
                return *static_cast<const int32_t*>(value);
            case ImGuiDataType_U32:
                return *static_cast<const uint32_t*>(value);
            case ImGuiDataType_S64:
                return static_cast<double>(*static_cast<const int64_t*>(value));
            case ImGuiDataType_U64:
                return static_cast<double>(*static_cast<const uint64_t*>(value));
            case ImGuiDataType_Float:
                return *static_cast<const float*>(value);
            case ImGuiDataType_Double:
                return *static_cast<const double*>(value);
            default:
                return 0;
            }
        }


        //! Range limits converted to the number's data type, for ImGui's typed min and max pointers.
        struct TypedRange final
        {
            alignas(8) std::byte m_min[8]{};
            alignas(8) std::byte m_max[8]{};
        };


        template<class T>
        void StoreLimit(std::byte* storage, const double value)
        {
            // A double in display units can exceed the range of a float; overflowing it would store infinity.
            T converted;
            if constexpr (std::is_same_v<T, float>)
                converted = static_cast<float>(Math::Clamp(value, -static_cast<double>(FLT_MAX), static_cast<double>(FLT_MAX)));
            else
                converted = static_cast<T>(value);

            memcpy(storage, &converted, sizeof(T));
        }


        void StoreLimit(const ImGuiDataType dataType, std::byte* storage, const double value)
        {
            switch (dataType)
            {
            case ImGuiDataType_S8:
                return StoreLimit<int8_t>(storage, value);
            case ImGuiDataType_U8:
                return StoreLimit<uint8_t>(storage, value);
            case ImGuiDataType_S16:
                return StoreLimit<int16_t>(storage, value);
            case ImGuiDataType_U16:
                return StoreLimit<uint16_t>(storage, value);
            case ImGuiDataType_S32:
                return StoreLimit<int32_t>(storage, value);
            case ImGuiDataType_U32:
                return StoreLimit<uint32_t>(storage, value);
            case ImGuiDataType_S64:
                return StoreLimit<int64_t>(storage, value);
            case ImGuiDataType_U64:
                return StoreLimit<uint64_t>(storage, value);
            case ImGuiDataType_Float:
                return StoreLimit<float>(storage, value);
            case ImGuiDataType_Double:
                return StoreLimit<double>(storage, value);
            default:
                return;
            }
        }


        //! Range limits and settings of a number in display units, in the form the UI controls take.
        struct DisplayNumber final
        {
            TypedRange m_range;
            UI::NumberDesc m_desc;
            ImGuiDataType m_dataType = ImGuiDataType_COUNT;
            double m_scale = 1.0;

            DisplayNumber(const ImGuiDataType dataType, const NumberFormat& format)
            {
                // Floats are shown through a double in display units; integers are never scaled.
                const bool isScaled = IsFloat(dataType) && format.m_displayScale != 1.0;
                m_dataType = isScaled ? ImGuiDataType_Double : dataType;
                m_scale = isScaled ? format.m_displayScale : 1.0;
                if (format.m_hasRange)
                {
                    StoreLimit(m_dataType, m_range.m_min, format.m_min * m_scale);
                    StoreLimit(m_dataType, m_range.m_max, format.m_max * m_scale);
                    m_desc.m_min = m_range.m_min;
                    m_desc.m_max = m_range.m_max;
                    m_desc.m_flags = ImGuiSliderFlags_AlwaysClamp;
                }

                m_desc.m_speed = format.m_speed;
                m_desc.m_format = format.m_format.c_str();
                m_desc.m_units = format.m_units.empty() ? nullptr : format.m_units.c_str();
            }

            DisplayNumber(const DisplayNumber&) = delete;
            DisplayNumber& operator=(const DisplayNumber&) = delete;

            [[nodiscard]] bool IsScaled() const
            {
                return m_scale != 1.0;
            }
        };
    } // namespace


    uint32_t GetDataTypeSize(const ImGuiDataType dataType)
    {
        return static_cast<uint32_t>(ImGui::DataTypeGetInfo(dataType)->Size);
    }


    NumberFormat GetNumberFormat(const PropertyContext& context, const ImGuiDataType dataType, const double magnitude)
    {
        NumberFormat result;
        const bool isFloat = IsFloat(dataType);
        const bool isDegrees = isFloat && context.FindAttribute<Degrees>() != nullptr;
        result.m_displayScale = isDegrees ? kRadiansToDegrees : 1.0;

        if (const auto* speed = context.FindAttribute<Speed>())
            result.m_speed = speed->m_speed;
        else if (isDegrees)
            result.m_speed = 0.25f;
        else if (isFloat)
            result.m_speed = static_cast<float>(Math::Max(std::abs(magnitude) * 0.01, 0.000001));

        if (const auto* range = context.FindAttribute<Range>())
        {
            result.m_min = range->m_min;
            result.m_max = range->m_max;
            result.m_hasRange = true;
        }

        const char* number = isFloat ? "%.6g" : (dataType == ImGuiDataType_S64 || dataType == ImGuiDataType_U64 ? "%lld" : "%d");
        if (dataType == ImGuiDataType_U32 || dataType == ImGuiDataType_U16 || dataType == ImGuiDataType_U8)
            number = "%u";
        else if (dataType == ImGuiDataType_U64)
            number = "%llu";

        result.m_format = number;
        if (isDegrees)
            result.m_units = kDegreeSign;
        else if (const auto* units = context.FindAttribute<Units>())
            result.m_units = units->m_units;

        return result;
    }


    bool DragNumber(const char* id, const ImGuiDataType dataType, void* value, const NumberFormat& format)
    {
        const DisplayNumber display(dataType, format);
        if (!display.IsScaled())
            return UI::DragNumber(id, dataType, value, display.m_desc);

        double displayed = ReadNumber(dataType, value) * display.m_scale;
        if (!UI::DragNumber(id, ImGuiDataType_Double, &displayed, display.m_desc))
            return false;

        StoreLimit(dataType, static_cast<std::byte*>(value), displayed / display.m_scale);
        return true;
    }


    bool DragAxes(const char* id, const ImGuiDataType dataType, void* values, const uint32_t count, const NumberFormat& format)
    {
        FE_AssertDebug(count > 0 && count <= kMaxAxes);

        const DisplayNumber display(dataType, format);
        if (!display.IsScaled())
            return UI::DragAxes(id, dataType, values, count, display.m_desc);

        const uint32_t stride = GetDataTypeSize(dataType);
        double displayed[kMaxAxes];
        for (uint32_t axis = 0; axis < count; ++axis)
            displayed[axis] = ReadNumber(dataType, static_cast<const std::byte*>(values) + axis * stride) * display.m_scale;

        if (!UI::DragAxes(id, ImGuiDataType_Double, displayed, count, display.m_desc))
            return false;

        for (uint32_t axis = 0; axis < count; ++axis)
            StoreLimit(dataType, static_cast<std::byte*>(values) + axis * stride, displayed[axis] / display.m_scale);

        return true;
    }


    bool EditEuler(const char* id, Quaternion& rotation)
    {
        ForgetStaleEulerStates();

        // The typed angles stay as long as they produce the authored rotation; undo or a gizmo re-derives them.
        EulerState& state = GetEulerStates()[ImGui::GetID(id)];
        state.m_lastFrame = ImGui::GetFrameCount();
        if (!IsSameRotation(state.m_source, rotation))
        {
            state.m_degrees = Math::ToEulerYXZ(rotation) * static_cast<float>(kRadiansToDegrees);
            state.m_source = rotation;
        }

        NumberFormat format;
        format.m_speed = 0.25f;
        format.m_format = "%.2f";
        format.m_units = kDegreeSign;

        float degrees[3] = { state.m_degrees.x, state.m_degrees.y, state.m_degrees.z };
        if (!DragAxes(id, ImGuiDataType_Float, degrees, 3, format))
            return false;

        state.m_degrees = Vector3(degrees[0], degrees[1], degrees[2]);
        rotation = Math::Normalize(Math::FromEulerYXZ(state.m_degrees * static_cast<float>(1.0 / kRadiansToDegrees)));
        state.m_source = rotation;
        return true;
    }
} // namespace FE::Editor::Widgets
