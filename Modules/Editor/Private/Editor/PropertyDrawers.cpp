#include <Core/Math/Aabb.h>
#include <Core/Math/Color.h>
#include <Core/Math/Matrix3x4.h>
#include <Core/Math/Obb.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Sphere.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3Int.h>
#include <Core/Math/Vector3UInt.h>
#include <Core/RTTI/ReflectionContext.h>
#include <Core/Strings/Format.h>
#include <Editor/Controls.h>
#include <Editor/PropertyDrawers.h>
#include <Editor/PropertyWidgets.h>
#include <Framework/UI/Controls.h>
#include <cfloat>
#include <cmath>
#include <festd/vector.h>

namespace FE::Editor
{
    namespace
    {
        template<class T>
        double GetMagnitude(const T* values, const uint32_t count)
        {
            double magnitude = 0;
            for (uint32_t index = 0; index < count; ++index)
                magnitude = Math::Max(magnitude, std::abs(static_cast<double>(values[index])));

            return magnitude;
        }


        bool DrawColor(const PropertyContext& context, float* values, const uint32_t count)
        {
            const auto* color = context.FindAttribute<Color>();
            ImGuiColorEditFlags flags = ImGuiColorEditFlags_Float;
            if (color && color->m_hdr)
                flags |= ImGuiColorEditFlags_HDR;

            return count == 3 ? ImGui::ColorEdit3("##value", values, flags) : ImGui::ColorEdit4("##value", values, flags);
        }


        //! Vectors, packed vectors and rectangles; float vectors with the Color attribute use a color picker.
        template<class T, uint32_t TCount, ImGuiDataType TDataType>
        void DrawVector(const PropertyContext& context)
        {
            T value = *static_cast<const T*>(context.m_value);
            if constexpr (TDataType == ImGuiDataType_Float && TCount >= 3)
            {
                if (context.FindAttribute<Color>())
                {
                    if (DrawColor(context, value.m_values, TCount))
                        context.Assign(&value);

                    return;
                }
            }

            const auto format = Widgets::GetNumberFormat(context, TDataType, GetMagnitude(value.m_values, TCount));
            if (Widgets::DragAxes("##value", TDataType, value.m_values, TCount, format))
                context.Assign(&value);
        }


        void DrawColor4F(const PropertyContext& context)
        {
            Color4F value = *static_cast<const Color4F*>(context.m_value);
            if (DrawColor(context, value.m_values, 4))
                context.Assign(&value);
        }


        void DrawEulerRotation(const PropertyContext& context)
        {
            Quaternion value = *static_cast<const Quaternion*>(context.m_value);
            if (Widgets::EditEuler("##value", value))
                context.Assign(&value);
        }


        //! Raw components for rotations that need exact values; the result is renormalized.
        void DrawQuaternionComponents(const PropertyContext& context)
        {
            Quaternion value = *static_cast<const Quaternion*>(context.m_value);
            Widgets::NumberFormat format;
            format.m_speed = 0.01f;
            format.m_format = "%.6g";
            format.m_min = -1.0;
            format.m_max = 1.0;
            format.m_hasRange = true;
            if (!Widgets::DragAxes("##value", ImGuiDataType_Float, value.m_values, 4, format))
                return;

            if (Math::LengthSquared(value) < 1e-12f)
                return;

            value = Math::Normalize(value);
            context.Assign(&value);
        }


        bool DragPosition(const PropertyContext& context, const char* label, float* values, const uint32_t count)
        {
            context.m_rows->BeginRow(label, context);
            const auto format = Widgets::GetNumberFormat(context, ImGuiDataType_Float, GetMagnitude(values, count));
            const bool changed = Widgets::DragAxes("##value", ImGuiDataType_Float, values, count, format);
            context.m_rows->EndRow();
            return changed;
        }


        bool DragRotation(const PropertyContext& context, const char* label, Quaternion& rotation)
        {
            context.m_rows->BeginRow(label, context);
            const bool changed = Widgets::EditEuler("##value", rotation);
            context.m_rows->EndRow();
            return changed;
        }


        bool DragScalar(const PropertyContext& context, const char* label, float& value, const float min)
        {
            context.m_rows->BeginRow(label, context);
            Widgets::NumberFormat format = Widgets::GetNumberFormat(context, ImGuiDataType_Float, value);
            format.m_min = min;
            format.m_max = FLT_MAX;
            format.m_hasRange = true;
            const bool changed = Widgets::DragNumber("##value", ImGuiDataType_Float, &value, format);
            context.m_rows->EndRow();
            return changed;
        }


        void DrawTransform(const PropertyContext& context)
        {
            const Transform& transform = *static_cast<const Transform*>(context.m_value);
            Vector3 translation = transform.Translation();
            Quaternion rotation = transform.m_rotation;
            float scale = transform.m_translationScale.w;

            bool changed = DragPosition(context, "Translation", translation.m_values, 3);
            changed |= DragRotation(context, "Rotation", rotation);
            changed |= DragScalar(context, "Scale", scale, 1e-4f);
            if (!changed)
                return;

            const Transform result = Transform::Create(translation, rotation, scale);
            context.Assign(&result);
        }


        template<class T, uint32_t TRows>
        void DrawMatrix(const PropertyContext& context)
        {
            T value = *static_cast<const T*>(context.m_value);
            bool changed = false;
            for (uint32_t row = 0; row < TRows; ++row)
            {
                ImGui::PushID(static_cast<int>(row));
                changed |= DragPosition(context, Fmt::FixedFormat("Row {}", row).c_str(), value.m_rows[row].m_values, 4);
                ImGui::PopID();
            }

            if (changed)
                context.Assign(&value);
        }


        template<class T>
        void DrawBounds(const PropertyContext& context)
        {
            T value = *static_cast<const T*>(context.m_value);
            bool changed = DragPosition(context, "Min", value.min.m_values, 3);
            changed |= DragPosition(context, "Max", value.max.m_values, 3);
            if (changed)
                context.Assign(&value);
        }


        void DrawObb(const PropertyContext& context)
        {
            Obb value = *static_cast<const Obb*>(context.m_value);
            bool changed = DragPosition(context, "Center", value.center.m_values, 3);
            changed |= DragPosition(context, "Extents", value.extents.m_values, 3);
            changed |= DragRotation(context, "Rotation", value.rotation);
            if (changed)
                context.Assign(&value);
        }


        void DrawSphere(const PropertyContext& context)
        {
            Sphere value = *static_cast<const Sphere*>(context.m_value);
            bool changed = DragPosition(context, "Center", value.m_centerRadius.m_values, 3);
            changed |= DragScalar(context, "Radius", value.m_centerRadius.w, 0.0f);
            if (changed)
                context.Assign(&value);
        }


        //! A color temperature in kelvin on a track that shows the black-body color.
        void DrawTemperature(const PropertyContext& context)
        {
            FE_AssertDebug(context.m_type->m_id == Rtti::ResolveType<float>().m_id, "Temperatures are floats");

            double min = 1000.0;
            double max = 40000.0;
            if (const auto* range = context.FindAttribute<Range>())
            {
                min = range->m_min;
                max = range->m_max;
            }

            float value = *static_cast<const float*>(context.m_value);
            if (UI::TemperatureSlider("##value", &value, static_cast<float>(min), static_cast<float>(max)))
                context.Assign(&value);
        }


        //! Every option of a small enum side by side.
        void DrawSegmented(const PropertyContext& context)
        {
            constexpr uint32_t kMaxOptions = 4;

            const Rtti::Type& type = *context.m_type;
            const auto* shape = type.TryGetShape<Rtti::EnumShape>();
            FE_AssertDebug(shape && !type.m_enumValues.empty() && type.m_enumValues.size() <= kMaxOptions,
                           "Segmented fields show enums of up to four values");

            const uint32_t count = Math::Min<uint32_t>(type.m_enumValues.size(), kMaxOptions);
            const int64_t current = shape->m_get(context.m_value);
            festd::inline_string labels[kMaxOptions];
            UI::SegmentOption options[kMaxOptions];
            uint32_t selected = kInvalidIndex;
            for (uint32_t index = 0; index < count; ++index)
            {
                labels[index] = GetEnumLabel(type, type.m_enumValues[index]);
                options[index].m_label = labels[index].c_str();
                if (type.m_enumValues[index] == current)
                    selected = index;
            }

            if (!UI::SegmentedControl("##value", &selected, festd::span<const UI::SegmentOption>{ options, count }))
                return;

            alignas(16) std::byte candidate[InspectorEdit::kMaxSize];
            memcpy(candidate, context.m_value, type.m_size);
            shape->m_set(candidate, type.m_enumValues[selected]);
            context.Assign(candidate);
        }


        template<class T>
        PropertyDrawer MakeDrawer(const DrawPropertyFunc draw, const bool isMultiRow = false)
        {
            static_assert(std::is_trivially_copyable_v<T>, "Drawers assign their value as bytes");

            PropertyDrawer drawer;
            drawer.m_type = Rtti::ResolveType<T>().m_id;
            drawer.m_draw = draw;
            drawer.m_isMultiRow = isMultiRow;
            return drawer;
        }


        festd::vector<PropertyDrawer> CreateBuiltinDrawers()
        {
            festd::vector<PropertyDrawer> drawers;
            drawers.push_back(MakeDrawer<Vector2>(DrawVector<Vector2, 2, ImGuiDataType_Float>));
            drawers.push_back(MakeDrawer<Vector2Int>(DrawVector<Vector2Int, 2, ImGuiDataType_S32>));
            drawers.push_back(MakeDrawer<Vector2UInt>(DrawVector<Vector2UInt, 2, ImGuiDataType_U32>));
            drawers.push_back(MakeDrawer<Vector3>(DrawVector<Vector3, 3, ImGuiDataType_Float>));
            drawers.push_back(MakeDrawer<Vector3Int>(DrawVector<Vector3Int, 3, ImGuiDataType_S32>));
            drawers.push_back(MakeDrawer<Vector3UInt>(DrawVector<Vector3UInt, 3, ImGuiDataType_U32>));
            drawers.push_back(MakeDrawer<Vector4>(DrawVector<Vector4, 4, ImGuiDataType_Float>));
            drawers.push_back(MakeDrawer<PackedVector3F>(DrawVector<PackedVector3F, 3, ImGuiDataType_Float>));
            drawers.push_back(MakeDrawer<PackedVector3Int>(DrawVector<PackedVector3Int, 3, ImGuiDataType_S32>));
            drawers.push_back(MakeDrawer<PackedVector3UInt>(DrawVector<PackedVector3UInt, 3, ImGuiDataType_U32>));
            drawers.push_back(MakeDrawer<PackedVector4F>(DrawVector<PackedVector4F, 4, ImGuiDataType_Float>));
            drawers.push_back(MakeDrawer<RectF>(DrawVector<RectF, 4, ImGuiDataType_Float>));
            drawers.push_back(MakeDrawer<RectInt>(DrawVector<RectInt, 4, ImGuiDataType_S32>));
            drawers.push_back(MakeDrawer<RectUInt>(DrawVector<RectUInt, 4, ImGuiDataType_U32>));
            drawers.push_back(MakeDrawer<Color4F>(DrawColor4F));
            drawers.push_back(MakeDrawer<Quaternion>(DrawEulerRotation));
            drawers.push_back(MakeDrawer<Transform>(DrawTransform, true));
            drawers.push_back(MakeDrawer<Matrix4x4>(DrawMatrix<Matrix4x4, 4>, true));
            drawers.push_back(MakeDrawer<Matrix3x4>(DrawMatrix<Matrix3x4, 3>, true));
            drawers.push_back(MakeDrawer<Aabb>(DrawBounds<Aabb>, true));
            drawers.push_back(MakeDrawer<PackedAabb>(DrawBounds<PackedAabb>, true));
            drawers.push_back(MakeDrawer<Obb>(DrawObb, true));
            drawers.push_back(MakeDrawer<Sphere>(DrawSphere, true));

            drawers.push_back(PropertyDrawer::SelectedBy<QuaternionComponents>(DrawQuaternionComponents));
            drawers.push_back(PropertyDrawer::SelectedBy<Temperature>(DrawTemperature));
            drawers.push_back(PropertyDrawer::SelectedBy<Segmented>(DrawSegmented));
            return drawers;
        }


        festd::vector<PropertyDrawer>& GetDrawers()
        {
            static festd::vector<PropertyDrawer> drawers = CreateBuiltinDrawers();
            return drawers;
        }


        const PropertyDrawer* FindByAttribute(const festd::span<const Rtti::Attribute> attributes)
        {
            for (const Rtti::Attribute& attribute : attributes)
            {
                for (const PropertyDrawer& drawer : GetDrawers())
                {
                    if (drawer.m_attribute == attribute.m_typeNameHash)
                        return &drawer;
                }
            }

            return nullptr;
        }
    } // namespace


    void PropertyContext::Assign(const void* value) const
    {
        if (!m_readOnly)
            m_rows->Assign(*m_type, value);
    }


    void RegisterPropertyDrawer(const PropertyDrawer& drawer)
    {
        FE_Assert(drawer.m_draw && (drawer.m_type != Rtti::TypeID::kNull || drawer.m_attribute != 0));

        for (PropertyDrawer& existing : GetDrawers())
        {
            const bool sameAttribute = drawer.m_attribute != 0 && existing.m_attribute == drawer.m_attribute;
            const bool sameType = drawer.m_attribute == 0 && existing.m_attribute == 0 && existing.m_type == drawer.m_type;
            if (sameAttribute || sameType)
            {
                existing = drawer;
                return;
            }
        }

        GetDrawers().push_back(drawer);
    }


    const PropertyDrawer* FindPropertyDrawer(const Rtti::Type& type, const Rtti::FieldInfo* field)
    {
        if (const PropertyDrawer* drawer = field ? FindByAttribute(field->m_attributes) : nullptr)
            return drawer;

        if (const PropertyDrawer* drawer = FindByAttribute(type.m_attributes))
            return drawer;

        for (const PropertyDrawer& drawer : GetDrawers())
        {
            if (drawer.m_attribute == 0 && drawer.m_type == type.m_id)
                return &drawer;
        }

        return nullptr;
    }
} // namespace FE::Editor
