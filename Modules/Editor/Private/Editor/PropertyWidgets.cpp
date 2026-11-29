#include <Core/Strings/Format.h>
#include <Editor/PropertyWidgets.h>
#include <cmath>
#include <festd/unordered_map.h>
#include <imgui_internal.h>

namespace FE::Editor::Widgets
{
    namespace
    {
        constexpr double kRadiansToDegrees = 180.0 / Constants::kPI;
        constexpr ImU32 kAxisColors[] = {
            IM_COL32(220, 70, 70, 255),
            IM_COL32(90, 200, 90, 255),
            IM_COL32(80, 140, 240, 255),
            IM_COL32(170, 170, 170, 255),
        };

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
            const T converted = static_cast<T>(value);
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


        bool IsFinite(const ImGuiDataType dataType, const void* value)
        {
            return !IsFloat(dataType) || std::isfinite(ReadNumber(dataType, value));
        }


        //! Drag a number in display units; floats are scaled through a temporary, integers are never scaled.
        bool DragScaled(const char* id, const ImGuiDataType dataType, void* value, const NumberFormat& format)
        {
            const bool isScaled = IsFloat(dataType) && format.m_displayScale != 1.0;
            const ImGuiDataType displayType = isScaled ? ImGuiDataType_Double : dataType;
            const double scale = isScaled ? format.m_displayScale : 1.0;

            TypedRange range;
            if (format.m_hasRange)
            {
                StoreLimit(displayType, range.m_min, format.m_min * scale);
                StoreLimit(displayType, range.m_max, format.m_max * scale);
            }

            const void* min = format.m_hasRange ? range.m_min : nullptr;
            const void* max = format.m_hasRange ? range.m_max : nullptr;
            const ImGuiSliderFlags flags = format.m_hasRange ? ImGuiSliderFlags_AlwaysClamp : ImGuiSliderFlags_None;
            if (!isScaled)
                return ImGui::DragScalar(id, dataType, value, format.m_speed, min, max, format.m_format.c_str(), flags);

            double displayed = ReadNumber(dataType, value) * scale;
            if (!ImGui::DragScalar(id,
                                   ImGuiDataType_Double,
                                   &displayed,
                                   format.m_speed,
                                   min,
                                   max,
                                   format.m_format.c_str(),
                                   flags))
                return false;

            StoreLimit(dataType, static_cast<std::byte*>(value), displayed / scale);
            return true;
        }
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
        else if (const auto* intRange = context.FindAttribute<Rtti::IntRange>())
        {
            result.m_min = static_cast<double>(intRange->m_min);
            result.m_max = static_cast<double>(intRange->m_max);
            result.m_hasRange = true;
        }

        const char* number = isFloat ? "%.6g" : (dataType == ImGuiDataType_S64 || dataType == ImGuiDataType_U64 ? "%lld" : "%d");
        if (dataType == ImGuiDataType_U32 || dataType == ImGuiDataType_U16 || dataType == ImGuiDataType_U8)
            number = "%u";
        else if (dataType == ImGuiDataType_U64)
            number = "%llu";

        // ImGui formats the value with printf, so a unit containing '%' would be read as a conversion.
        const auto* units = context.FindAttribute<Units>();
        if (isDegrees)
            result.m_format = Fmt::FixedFormat("{}\xc2\xb0", number);
        else if (units && units->m_units.find('%') == festd::ascii_view::npos)
            result.m_format = Fmt::FixedFormat("{} {}", number, units->m_units);
        else
            result.m_format = number;

        return result;
    }


    bool DragNumber(const char* id, const ImGuiDataType dataType, void* value, const NumberFormat& format)
    {
        alignas(8) std::byte candidate[8];
        memcpy(candidate, value, GetDataTypeSize(dataType));
        if (!DragScaled(id, dataType, candidate, format) || !IsFinite(dataType, candidate))
            return false;

        memcpy(value, candidate, GetDataTypeSize(dataType));
        return true;
    }


    bool DragAxes(const char* id, const ImGuiDataType dataType, void* values, const uint32_t count, const NumberFormat& format)
    {
        FE_AssertDebug(count > 0 && count <= 4);

        const ImGuiStyle& style = ImGui::GetStyle();
        const float spacing = style.ItemInnerSpacing.x;
        const float width = ImGui::CalcItemWidth();
        const float axisWidth = Math::Max(1.0f, (width - spacing * static_cast<float>(count - 1)) / static_cast<float>(count));
        const float markerWidth = Math::Max(2.0f, 3.0f * ImGui::GetWindowDpiScale());
        const uint32_t stride = GetDataTypeSize(dataType);

        bool changed = false;
        ImGui::PushID(id);
        for (uint32_t axis = 0; axis < count; ++axis)
        {
            if (axis > 0)
                ImGui::SameLine(0.0f, spacing);

            ImGui::PushID(static_cast<int>(axis));
            ImGui::SetNextItemWidth(axisWidth);
            changed |= DragNumber("##axis", dataType, static_cast<std::byte*>(values) + axis * stride, format);

            const ImVec2 min = ImGui::GetItemRectMin();
            const ImVec2 max = ImGui::GetItemRectMax();
            ImGui::GetWindowDrawList()->AddRectFilled(min,
                                                      ImVec2(min.x + markerWidth, max.y),
                                                      kAxisColors[axis],
                                                      style.FrameRounding,
                                                      ImDrawFlags_RoundLeft);
            ImGui::PopID();
        }

        ImGui::PopID();
        return changed;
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
        format.m_format = "%.2f\xc2\xb0";

        float degrees[3] = { state.m_degrees.x, state.m_degrees.y, state.m_degrees.z };
        if (!DragAxes(id, ImGuiDataType_Float, degrees, 3, format))
            return false;

        state.m_degrees = Vector3(degrees[0], degrees[1], degrees[2]);
        rotation = Math::Normalize(Math::FromEulerYXZ(state.m_degrees * static_cast<float>(1.0 / kRadiansToDegrees)));
        state.m_source = rotation;
        return true;
    }
} // namespace FE::Editor::Widgets
