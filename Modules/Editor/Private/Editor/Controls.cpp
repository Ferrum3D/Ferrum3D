#include <Core/Logging/Logger.h>
#include <Core/Utils/Icons.h>
#include <Editor/Controls.h>
#include <Editor/PropertyWidgets.h>
#include <Framework/Entities/EntityComponentRegistry.h>
#include <Framework/UI/Controls.h>
#include <GameFramework/Components/TransformComponents.h>
#include <cfloat>
#include <festd/string.h>
#include <festd/unordered_map.h>
#include <imgui.h>

namespace FE::Editor
{
    namespace
    {
        //! Values nested deeper than this are not checked for controls; reflected types can refer to themselves.
        constexpr uint32_t kMaxControlCheckDepth = 16;

        //! Bisection steps that clamp a rejected float edit; enough to reach float precision over the typical ranges.
        constexpr uint32_t kClampIterations = 40;


        bool ReadFloat(const Rtti::ValueRef value, double& result)
        {
            const auto* shape = value ? value.m_type->TryGetShape<Rtti::ScalarShape>() : nullptr;
            if (shape == nullptr || shape->m_kind != Rtti::ScalarKind::kFloat)
                return false;

            if (value.m_type->m_size == sizeof(float))
                result = *static_cast<const float*>(value.m_value);
            else
                result = *static_cast<const double*>(value.m_value);

            return true;
        }


        void WriteFloat(const Rtti::ValueRef value, const double number)
        {
            if (value.m_type->m_size == sizeof(float))
                *static_cast<float*>(value.m_value) = static_cast<float>(number);
            else
                *static_cast<double*>(value.m_value) = number;
        }


        bool IsUpper(const char c)
        {
            return c >= 'A' && c <= 'Z';
        }


        bool IsLower(const char c)
        {
            return c >= 'a' && c <= 'z';
        }


        bool IsDigit(const char c)
        {
            return c >= '0' && c <= '9';
        }


        //! A word starts at an uppercase letter after a lowercase letter or a digit, or at the last capital of an acronym.
        bool StartsWord(const festd::ascii_view name, const uint32_t index)
        {
            if (index == 0 || !IsUpper(name[index]))
                return false;

            const char previous = name[index - 1];
            if (IsLower(previous) || IsDigit(previous))
                return true;

            const bool endsAcronym = IsUpper(previous) && index + 1 < name.size() && IsLower(name[index + 1]);
            return endsAcronym;
        }


        //! Words of an identifier: "castShadows" is "Cast Shadows", "RGBColor" is "RGB Color", "Vector3Int" is "Vector3 Int".
        void FormatIdentifier(const festd::ascii_view name, festd::inline_string& result)
        {
            result.clear();
            for (uint32_t index = 0; index < name.size(); ++index)
            {
                if (StartsWord(name, index))
                    result.append(" ");

                const char c = name[index];
                const bool capitalize = index == 0 && IsLower(c);
                result.append(1, capitalize ? static_cast<char>(c - 'a' + 'A') : c);
            }
        }


        //! "m_castShadows" is shown as "Cast Shadows" unless the field has a DisplayName.
        void FormatFieldLabel(const Rtti::FieldInfo& field, festd::inline_string& result)
        {
            if (const auto* display = field.TryGetAttribute<Rtti::DisplayName>())
            {
                result = festd::inline_string(display->m_name);
                return;
            }

            festd::ascii_view name = field.m_name;
            if (name.starts_with("m_"))
                name.remove_prefix(2);

            FormatIdentifier(name, result);
        }


        //! "kHostRandomAccess" is shown as "Host Random Access" unless the value has a display name; false for unknown values.
        bool FormatEnumLabel(const Rtti::Type& type, const int64_t value, festd::inline_string& result)
        {
            for (uint32_t index = 0; index < type.m_enumValues.size(); ++index)
            {
                if (type.m_enumValues[index] != value)
                    continue;

                const bool hasDisplayName = index < type.m_enumDisplayNames.size() && !type.m_enumDisplayNames[index].empty();
                if (hasDisplayName)
                {
                    result = festd::inline_string(type.m_enumDisplayNames[index]);
                    return true;
                }

                festd::ascii_view name = type.m_enumNames[index];
                if (name.size() > 1 && name.front() == 'k' && IsUpper(name[1]))
                    name.remove_prefix(1);

                FormatIdentifier(name, result);
                return true;
            }

            return false;
        }


        //! Types a dynamic value can hold: registered default-constructible classes derived from its base, or serializable ones.
        bool IsDynamicCandidate(const Rtti::Type& candidate, const Rtti::Type* base)
        {
            if (candidate.TryGetAttribute<Rtti::Hidden>())
                return false;

            if (!candidate.m_defaultConstructor || !candidate.m_destructor || candidate.m_shape != Rtti::TypeShape::kStruct)
                return false;

            if (base == nullptr)
                return candidate.m_serialize != nullptr;

            if (&candidate == base)
                return true;

            return festd::find(candidate.m_baseTypes, base->m_id) != candidate.m_baseTypes.end();
        }


        bool IsVisibleField(const Rtti::FieldInfo& field)
        {
            return !field.TryGetAttribute<Rtti::Hidden>() && Bit::AnySet(field.m_flags, Rtti::FieldFlags::kInstance);
        }


        ImGuiDataType GetScalarDataType(const Rtti::Type& type)
        {
            const auto* shape = type.TryGetShape<Rtti::ScalarShape>();
            if (shape == nullptr)
                return ImGuiDataType_COUNT;

            if (shape->m_kind == Rtti::ScalarKind::kBool)
                return ImGuiDataType_Bool;

            if (shape->m_kind == Rtti::ScalarKind::kFloat)
                return type.m_size == 4 ? ImGuiDataType_Float : (type.m_size == 8 ? ImGuiDataType_Double : ImGuiDataType_COUNT);

            const bool isSigned = shape->m_kind == Rtti::ScalarKind::kSigned;
            switch (type.m_size)
            {
            case 1:
                return isSigned ? ImGuiDataType_S8 : ImGuiDataType_U8;
            case 2:
                return isSigned ? ImGuiDataType_S16 : ImGuiDataType_U16;
            case 4:
                return isSigned ? ImGuiDataType_S32 : ImGuiDataType_U32;
            case 8:
                return isSigned ? ImGuiDataType_S64 : ImGuiDataType_U64;
            default:
                return ImGuiDataType_COUNT;
            }
        }


        //! Default-constructed instances of structs, compared with drawn fields to mark modified values.
        const void* GetDefaultInstance(const Rtti::Type& type)
        {
            static festd::unordered_dense_map<Rtti::TypeID, Rtti::Any> instances;
            if (!type.m_defaultConstructor || !type.m_destructor)
                return nullptr;

            Rtti::Any& instance = instances[type.m_id];
            if (!instance.HasValue())
                instance.Emplace(type);

            return instance.GetValue();
        }


        void ReportMissingControl(const Rtti::Type& type)
        {
            static festd::unordered_dense_map<Rtti::TypeID, bool> reported;
            if (!std::exchange(reported[type.m_id], true))
            {
                Logger::LogWarning("The inspector has no control for {}; register a property drawer for it",
                                   type.m_qualifiedName);
            }
        }


        //! Values compared with their defaults; struct bytes can differ in padding, e.g. the unused lane of a SIMD vector.
        bool IsSameValue(const Rtti::Type& type, const void* lhs, const void* rhs)
        {
            switch (type.m_shape)
            {
            case Rtti::TypeShape::kScalar:
            case Rtti::TypeShape::kEnum:
                return memcmp(lhs, rhs, type.m_size) == 0;

            case Rtti::TypeShape::kHandle:
                {
                    const auto* shape = type.TryGetShape<Rtti::HandleShape>();
                    return shape->m_get(lhs) == shape->m_get(rhs);
                }

            case Rtti::TypeShape::kString:
                {
                    const auto* shape = type.TryGetShape<Rtti::StringShape>();
                    return shape->m_get(lhs) == shape->m_get(rhs);
                }

            default:
                return true;
            }
        }


        bool IsInline(const Rtti::FieldInfo* field, const Rtti::Type& type, const bool isOnlyField)
        {
            const bool fieldNoInline = field && field->TryGetAttribute<NoInline>();
            if (fieldNoInline || type.TryGetAttribute<NoInline>())
                return false;

            const bool fieldInline = field && field->TryGetAttribute<Inline>();
            if (fieldInline || type.TryGetAttribute<Inline>())
                return true;

            if (!isOnlyField)
                return false;

            const PropertyDrawer* drawer = FindPropertyDrawer(type, field);
            return drawer ? drawer->m_isMultiRow : type.m_shape == Rtti::TypeShape::kStruct;
        }


        const Rtti::Type* FindMissingControl(const Rtti::Type& type, const uint32_t depth)
        {
            if (depth > kMaxControlCheckDepth || FindPropertyDrawer(type))
                return nullptr;

            switch (type.m_shape)
            {
            case Rtti::TypeShape::kOpaque:
                return &type;

            case Rtti::TypeShape::kScalar:
                return GetScalarDataType(type) != ImGuiDataType_COUNT ? nullptr : &type;

            case Rtti::TypeShape::kStruct:
                for (const Rtti::TypeID baseID : type.m_baseTypes)
                {
                    const Rtti::Type* base = Rtti::TypeRegistry::FindType(baseID);
                    const Rtti::Type* missing = base && base != &type ? FindMissingControl(*base, depth + 1) : nullptr;
                    if (missing)
                        return missing;
                }

                // Runtime state is shown read-only, so only authored fields need controls.
                for (const Rtti::FieldInfo& field : type.m_fields)
                {
                    const bool isRuntime = Bit::AnySet(field.m_flags, Rtti::FieldFlags::kPointer | Rtti::FieldFlags::kTransient);
                    if (!IsVisibleField(field) || isRuntime)
                        continue;

                    if (const Rtti::Type* missing = FindMissingControl(*field.m_type, depth + 1))
                        return missing;
                }

                return nullptr;

            case Rtti::TypeShape::kFixedArray:
            case Rtti::TypeShape::kSequence:
                return FindMissingControl(*Rtti::GetElementType(type), depth + 1);

            case Rtti::TypeShape::kVariant:
                for (const Rtti::Type* alternative : type.TryGetShape<Rtti::VariantShape>()->m_alternatives)
                {
                    if (const Rtti::Type* missing = FindMissingControl(*alternative, depth + 1))
                        return missing;
                }

                return nullptr;

            default:
                return nullptr;
            }
        }


        //! Draws values as rows of a two-column table and records the first edit with the path to the value it changes.
        struct Inspector final : public PropertyRows
        {
            Inspector(InspectorEdit& edit, const InspectorContext& context)
                : m_edit(edit)
                , m_context(context)
            {
            }

            [[nodiscard]] bool HasEdit() const
            {
                return m_edit.m_kind != InspectorEdit::Kind::kNone;
            }

            void DrawRoot(const Rtti::Type& type, const void* value, const void* runtimeValue)
            {
                if (!UI::BeginPropertyGrid("##Properties"))
                    return;

                const bool isPlainStruct = type.m_shape == Rtti::TypeShape::kStruct && FindPropertyDrawer(type) == nullptr;
                if (isPlainStruct)
                    DrawFields(type, value, runtimeValue, true);
                else
                    DrawValue("Value", nullptr, type, value, false, true);

                UI::EndPropertyGrid();
            }

            void BeginRow(const char* label, const PropertyContext& context) override
            {
                UI::PropertyRowDesc desc;
                desc.m_isModified = IsModified(context);
                desc.m_canReset = CanReset(context);
                if (UI::PropertyRow(label, desc))
                    BeginEdit(InspectorEdit::Kind::kResetToDefault);

                // The label is the last item, so the row menu opens from it.
                DrawRowMenu(context);
                ImGui::SetNextItemWidth(-FLT_MIN);
                ImGui::BeginDisabled(context.m_readOnly);

                // Rows of one multi-row drawer share the drawer's path, so each row needs its own ID scope.
                ImGui::PushID(label);
            }

            void EndRow() override
            {
                ImGui::PopID();
                ImGui::EndDisabled();
            }

            void Assign(const Rtti::Type& type, const void* value) override
            {
                const bool fits = type.m_size <= InspectorEdit::kMaxSize && type.m_alignment <= 16;
                FE_AssertDebug(fits && Bit::AnySet(type.m_flags, Rtti::TypeFlags::kTrivial),
                               "Drawers assign small trivial values");
                if (!fits || !BeginEdit(InspectorEdit::Kind::kAssign))
                    return;

                m_edit.m_size = type.m_size;
                memcpy(m_edit.m_value, value, type.m_size);
            }

        private:
            InspectorEdit& m_edit;
            const InspectorContext& m_context;
            Rtti::ValuePath m_path;
            //! Default of the field drawn by the next row; consumed by that row.
            const void* m_rowDefault = nullptr;
            //! The next row is an element of a resizable sequence, so its menu can insert and remove elements.
            bool m_isNextRowErasable = false;

            //! Begin an edit of the value at a prefix of the current path; later edits in the same frame are dropped.
            bool BeginEdit(const InspectorEdit::Kind kind, const uint32_t pathLength)
            {
                if (HasEdit())
                    return false;

                m_edit.m_kind = kind;
                m_edit.m_path.assign(m_path.begin(), m_path.begin() + pathLength);
                return true;
            }

            bool BeginEdit(const InspectorEdit::Kind kind)
            {
                return BeginEdit(kind, m_path.size());
            }

            void PushStep(const Rtti::PathStep::Kind kind, const uint32_t index)
            {
                m_path.push_back({ kind, index });
                ImGui::PushID(static_cast<int>(festd::to_underlying(kind) << 24 | index));
            }

            void PopStep()
            {
                ImGui::PopID();
                m_path.pop_back();
            }

            bool IsModified(const PropertyContext& context)
            {
                const void* defaults = std::exchange(m_rowDefault, nullptr);
                return defaults && !IsSameValue(*context.m_type, context.m_value, defaults);
            }

            static bool CanReset(const PropertyContext& context)
            {
                return context.m_field != nullptr && !context.m_readOnly;
            }

            void DrawRowMenu(const PropertyContext& context)
            {
                const bool isErasable = std::exchange(m_isNextRowErasable, false);
                if (const auto* tooltip = context.FindAttribute<Tooltip>())
                    ImGui::SetItemTooltip("%.*s", static_cast<int32_t>(tooltip->m_text.size()), tooltip->m_text.data());

                const bool canReset = context.m_field != nullptr;
                if (context.m_readOnly || (!canReset && !isErasable))
                    return;

                if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
                    ImGui::OpenPopup("##RowMenu");

                if (!ImGui::BeginPopup("##RowMenu"))
                    return;

                if (canReset && ImGui::MenuItem("Reset to Default"))
                    BeginEdit(InspectorEdit::Kind::kResetToDefault);

                if (isErasable)
                    DrawElementMenu();

                ImGui::EndPopup();
            }

            //! Element rows are drawn after pushing their element step, so the sequence is one step up.
            void DrawElementMenu()
            {
                const uint32_t index = m_path.back().m_index;
                const uint32_t sequenceLength = m_path.size() - 1;
                const bool isInsertPressed = ImGui::MenuItem(FE_ICON_COD_ADD " Insert Above");
                if (isInsertPressed && BeginEdit(InspectorEdit::Kind::kInsertElement, sequenceLength))
                    m_edit.m_index = index;

                const bool isRemovePressed = ImGui::MenuItem(FE_ICON_COD_TRASH " Remove");
                if (isRemovePressed && BeginEdit(InspectorEdit::Kind::kEraseElement, sequenceLength))
                    m_edit.m_index = index;
            }

            //! Start a row that holds a tree node in the label column; the cursor stays in the label column.
            bool BeginTreeRow(const char* label, const PropertyContext& context)
            {
                if (m_context.m_expandAll)
                    ImGui::SetNextItemOpen(true);

                UI::PropertyRowDesc desc;
                desc.m_isModified = IsModified(context);
                const bool open = UI::PropertyTreeRow(label, desc);
                DrawRowMenu(context);
                return open;
            }

            void DrawValue(const char* label, const Rtti::FieldInfo* field, const Rtti::Type& type, const void* value,
                           const bool readOnly, const bool isInline)
            {
                PropertyContext context;
                context.m_label = label;
                context.m_type = &type;
                context.m_value = value;
                context.m_field = field;
                context.m_readOnly = readOnly || context.FindAttribute<ReadOnly>() != nullptr;
                context.m_rows = this;

                const PropertyDrawer* drawer = FindPropertyDrawer(type, field);
                if (drawer == nullptr)
                {
                    DrawShape(context, isInline);
                    return;
                }

                if (!drawer->m_isMultiRow)
                {
                    BeginRow(label, context);
                    drawer->m_draw(context);
                    EndRow();
                    return;
                }

                // Inlined rows share the parent level, where a modified marker on every row would be misleading.
                if (isInline)
                {
                    m_rowDefault = nullptr;
                    drawer->m_draw(context);
                    return;
                }

                const bool open = BeginTreeRow(label, context);
                ImGui::TableNextColumn();
                if (open)
                {
                    drawer->m_draw(context);
                    ImGui::TreePop();
                }
            }

            void DrawShape(const PropertyContext& context, const bool isInline)
            {
                switch (context.m_type->m_shape)
                {
                case Rtti::TypeShape::kStruct:
                    DrawStructValue(context, isInline);
                    break;

                case Rtti::TypeShape::kScalar:
                    DrawScalar(context);
                    break;

                case Rtti::TypeShape::kEnum:
                    DrawEnum(context);
                    break;

                case Rtti::TypeShape::kString:
                    DrawString(context);
                    break;

                case Rtti::TypeShape::kHandle:
                    DrawHandle(context);
                    break;

                case Rtti::TypeShape::kFixedArray:
                case Rtti::TypeShape::kSequence:
                    DrawElements(context);
                    break;

                case Rtti::TypeShape::kVariant:
                    DrawVariant(context);
                    break;

                case Rtti::TypeShape::kDynamic:
                    DrawDynamic(context);
                    break;

                case Rtti::TypeShape::kOpaque:
                    DrawOpaque(context);
                    break;
                }
            }

            void DrawStructValue(const PropertyContext& context, const bool isInline)
            {
                if (isInline)
                {
                    m_rowDefault = nullptr;
                    DrawFields(*context.m_type, context.m_value, nullptr, true, context.m_readOnly);
                    return;
                }

                const bool open = BeginTreeRow(context.m_label, context);
                ImGui::TableNextColumn();
                ImGui::TextDisabled("%s", GetDisplayName(*context.m_type).c_str());
                if (!open)
                    return;

                DrawFields(*context.m_type, context.m_value, nullptr, true, context.m_readOnly);
                ImGui::TreePop();
            }

            //! Bases are flattened into the most derived type, so a base is drawn with its own fields only.
            void DrawFields(const Rtti::Type& type, const void* value, const void* runtimeValue, const bool includeBases,
                            const bool readOnly = false)
            {
                if (includeBases)
                {
                    for (uint32_t baseIndex = 0; baseIndex < type.m_baseTypes.size(); ++baseIndex)
                        DrawBase(type, baseIndex, value, readOnly);
                }

                uint32_t visibleCount = 0;
                for (const Rtti::FieldInfo& field : type.m_fields)
                    visibleCount += IsVisibleField(field);

                const void* defaults = GetDefaultInstance(type);
                for (uint32_t fieldIndex = 0; fieldIndex < type.m_fields.size(); ++fieldIndex)
                {
                    const Rtti::FieldInfo& field = type.m_fields[fieldIndex];
                    if (!IsVisibleField(field))
                        continue;

                    // Runtime state is shown from the live value and cannot be edited.
                    const bool isTransient = Bit::AnySet(field.m_flags, Rtti::FieldFlags::kTransient);
                    const void* storage = isTransient && runtimeValue ? runtimeValue : value;
                    festd::inline_string label;
                    FormatFieldLabel(field, label);

                    PushStep(Rtti::PathStep::Kind::kField, fieldIndex);
                    if (Bit::AnySet(field.m_flags, Rtti::FieldFlags::kPointer))
                    {
                        DrawPointer(label.c_str(), field);
                    }
                    else
                    {
                        m_rowDefault = defaults && !isTransient ? field.GetAddress(defaults) : nullptr;
                        const bool isInline = IsInline(&field, *field.m_type, visibleCount == 1);
                        DrawValue(label.c_str(),
                                  &field,
                                  *field.m_type,
                                  field.GetAddress(storage),
                                  readOnly || isTransient,
                                  isInline);
                    }

                    PopStep();
                }
            }

            void DrawPointer(const char* label, const Rtti::FieldInfo& field)
            {
                PropertyContext context;
                context.m_label = label;
                context.m_type = field.m_type;
                context.m_field = &field;
                context.m_readOnly = true;
                context.m_rows = this;

                BeginRow(label, context);
                ImGui::TextDisabled("Pointer");
                EndRow();
            }

            void DrawBase(const Rtti::Type& type, const uint32_t baseIndex, const void* value, const bool readOnly)
            {
                const Rtti::PathStep step{ Rtti::PathStep::Kind::kBase, baseIndex };
                const Rtti::ValueRef base = Rtti::ResolveStep(type, const_cast<void*>(value), step);
                if (!base || base.m_type->m_fields.empty())
                    return;

                PropertyContext context;
                context.m_type = base.m_type;
                context.m_value = base.m_value;
                context.m_readOnly = readOnly;
                context.m_rows = this;

                PushStep(step.m_kind, step.m_index);
                const festd::inline_string label = GetDisplayName(*base.m_type);
                if (BeginTreeRow(label.c_str(), context))
                {
                    DrawFields(*base.m_type, base.m_value, nullptr, false, readOnly);
                    ImGui::TreePop();
                }

                PopStep();
            }

            void DrawScalar(const PropertyContext& context)
            {
                const ImGuiDataType dataType = GetScalarDataType(*context.m_type);
                if (dataType == ImGuiDataType_COUNT)
                {
                    DrawOpaque(context);
                    return;
                }

                BeginRow(context.m_label, context);
                alignas(8) std::byte candidate[8];
                memcpy(candidate, context.m_value, context.m_type->m_size);
                if (dataType == ImGuiDataType_Bool)
                {
                    if (UI::Checkbox("##value", reinterpret_cast<bool*>(candidate)))
                        context.Assign(candidate);
                }
                else
                {
                    double magnitude = 0;
                    if (dataType == ImGuiDataType_Float)
                        magnitude = *static_cast<const float*>(context.m_value);
                    else if (dataType == ImGuiDataType_Double)
                        magnitude = *static_cast<const double*>(context.m_value);

                    const Widgets::NumberFormat format = Widgets::GetNumberFormat(context, dataType, magnitude);
                    if (Widgets::DragNumber("##value", dataType, candidate, format))
                        context.Assign(candidate);
                }

                EndRow();
            }

            void DrawEnum(const PropertyContext& context)
            {
                const Rtti::Type& type = *context.m_type;
                const auto* shape = type.TryGetShape<Rtti::EnumShape>();
                const int64_t current = shape->m_get(context.m_value);

                BeginRow(context.m_label, context);
                if (type.m_enumValues.empty())
                {
                    int64_t candidate = current;
                    if (ImGui::InputScalar("##value", ImGuiDataType_S64, &candidate) && candidate != current)
                        AssignEnum(context, candidate);

                    EndRow();
                    return;
                }

                if (UI::BeginCombo("##value", GetEnumLabel(type, current).c_str()))
                {
                    festd::inline_string optionName;
                    for (const int64_t option : type.m_enumValues)
                    {
                        FormatEnumLabel(type, option, optionName);
                        ImGui::PushID(static_cast<int>(option));
                        if (ImGui::Selectable(optionName.c_str(), option == current) && option != current)
                            AssignEnum(context, option);

                        ImGui::PopID();
                    }

                    ImGui::EndCombo();
                }

                EndRow();
            }

            void AssignEnum(const PropertyContext& context, const int64_t underlying)
            {
                alignas(16) std::byte candidate[InspectorEdit::kMaxSize];
                memcpy(candidate, context.m_value, context.m_type->m_size);
                context.m_type->TryGetShape<Rtti::EnumShape>()->m_set(candidate, underlying);
                context.Assign(candidate);
            }

            void DrawString(const PropertyContext& context)
            {
                const auto& shape = *context.m_type->TryGetShape<Rtti::StringShape>();
                const std::string_view text = shape.m_get(context.m_value);
                char input[256];
                const size_t size = Math::Min(text.size(), sizeof(input) - 1);
                memcpy(input, text.data(), size);
                input[size] = '\0';

                BeginRow(context.m_label, context);
                const ImGuiInputTextFlags flags = shape.m_set ? ImGuiInputTextFlags_None : ImGuiInputTextFlags_ReadOnly;
                if (ImGui::InputText("##value", input, sizeof(input), flags) && BeginEdit(InspectorEdit::Kind::kSetString))
                    m_edit.m_text = festd::fixed_string{ input, static_cast<uint32_t>(strlen(input)) };

                EndRow();
            }

            void DrawHandle(const PropertyContext& context)
            {
                const Uuid current = context.m_type->TryGetShape<Rtti::HandleShape>()->m_get(context.m_value);
                BeginRow(context.m_label, context);
                if (const auto* reference = context.m_type->TryGetAttribute<IO::AssetReference>())
                {
                    DrawAssetPicker(reference->m_assetType.Get(), current);
                    EndRow();
                    return;
                }

                const festd::fixed_string text = current.IsValid() ? Fmt::FixedFormat("{}", current) : festd::fixed_string{};
                char input[64];
                memcpy(input, text.data(), text.size());
                input[text.size()] = '\0';

                const ImGuiInputTextFlags flags = ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CharsNoBlank;
                if (ImGui::InputTextWithHint("##value", "None", input, sizeof(input), flags))
                    SetHandle(Uuid::Parse(festd::ascii_view{ input, static_cast<uint32_t>(strlen(input)) }), current);

                EndRow();
            }

            void DrawAssetPicker(const Rtti::TypeID assetType, const Uuid current)
            {
                const AssetEntry* selected = nullptr;
                for (const AssetEntry& asset : m_context.m_assets)
                {
                    if (asset.m_id == current)
                        selected = &asset;
                }

                // References to assets outside the browsed directory still show their identity.
                const festd::fixed_string missing = Fmt::FixedFormat("{}", current);
                const char* preview = selected ? selected->m_name.c_str() : (current.IsValid() ? missing.c_str() : "None");
                if (!UI::BeginCombo("##value", preview))
                    return;

                if (ImGui::Selectable("None", !current.IsValid()))
                    SetHandle(Uuid::kNull, current);

                for (const AssetEntry& asset : m_context.m_assets)
                {
                    if (asset.m_type != assetType)
                        continue;

                    ImGui::PushID(Fmt::FixedFormat("{}", asset.m_id).c_str());
                    if (ImGui::Selectable(asset.m_name.c_str(), asset.m_id == current))
                        SetHandle(asset.m_id, current);

                    ImGui::SetItemTooltip("%s", asset.m_path.AsBaseString().c_str());
                    ImGui::PopID();
                }

                ImGui::EndCombo();
            }

            void SetHandle(const Uuid handle, const Uuid current)
            {
                if (handle != current && BeginEdit(InspectorEdit::Kind::kSetHandle))
                    m_edit.m_handle = handle;
            }

            void DrawElements(const PropertyContext& context)
            {
                const Rtti::Type& type = *context.m_type;
                const auto* sequence = type.TryGetShape<Rtti::SequenceShape>();
                const uint32_t count =
                    sequence ? sequence->m_size(context.m_value) : type.TryGetShape<Rtti::FixedArrayShape>()->m_count;
                const bool canInsert = sequence && sequence->m_insert && !context.m_readOnly;
                const bool canErase = sequence && sequence->m_erase && !context.m_readOnly;

                const bool open = BeginTreeRow(context.m_label, context);
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("%u items", count);
                if (canInsert)
                {
                    ImGui::SameLine();
                    if (UI::IconButton(FE_ICON_COD_ADD, "Add an element") && BeginEdit(InspectorEdit::Kind::kInsertElement))
                        m_edit.m_index = count;
                }

                if (!open)
                    return;

                const Rtti::Type& elementType = *Rtti::GetElementType(type);
                for (uint32_t index = 0; index < count; ++index)
                {
                    const Rtti::PathStep step{ Rtti::PathStep::Kind::kElement, index };
                    const Rtti::ValueRef element = Rtti::ResolveStep(type, const_cast<void*>(context.m_value), step);

                    PushStep(step.m_kind, step.m_index);
                    m_isNextRowErasable = canErase;
                    DrawValue(Fmt::FixedFormat("[{}]", index).c_str(),
                              nullptr,
                              elementType,
                              element.m_value,
                              context.m_readOnly,
                              false);
                    m_isNextRowErasable = false;
                    PopStep();
                }

                ImGui::TreePop();
            }

            void DrawVariant(const PropertyContext& context)
            {
                const auto& shape = *context.m_type->TryGetShape<Rtti::VariantShape>();
                const uint32_t current = shape.m_index(context.m_value);
                const bool isValid = current < shape.m_alternatives.size();
                const char* preview = isValid ? shape.m_alternatives[current]->m_name.data() : "";

                BeginRow(context.m_label, context);
                if (UI::BeginCombo("##value", preview))
                {
                    for (uint32_t index = 0; index < shape.m_alternatives.size(); ++index)
                    {
                        ImGui::PushID(static_cast<int>(index));
                        const bool isSelected = index == current;
                        const bool picked = ImGui::Selectable(shape.m_alternatives[index]->m_name.data(), isSelected);
                        if (picked && !isSelected && BeginEdit(InspectorEdit::Kind::kSetAlternative))
                            m_edit.m_index = index;

                        ImGui::PopID();
                    }

                    ImGui::EndCombo();
                }

                EndRow();
                if (!isValid)
                    return;

                PushStep(Rtti::PathStep::Kind::kAlternative, current);
                DrawNestedValue(*shape.m_alternatives[current],
                                shape.m_get(const_cast<void*>(context.m_value)),
                                context.m_readOnly);
                PopStep();
            }

            void DrawDynamic(const PropertyContext& context)
            {
                const auto& shape = *context.m_type->TryGetShape<Rtti::DynamicShape>();
                const Rtti::Type* current = shape.m_type(context.m_value);
                const festd::inline_string preview = current ? GetDisplayName(*current) : festd::inline_string("None");

                BeginRow(context.m_label, context);
                if (UI::BeginCombo("##value", preview.c_str()))
                {
                    if (ImGui::Selectable("None", current == nullptr) && current != nullptr)
                        SetDynamicType(nullptr);

                    for (const Rtti::Type& candidate : Rtti::TypeRegistry::GetTypes())
                    {
                        if (!IsDynamicCandidate(candidate, shape.m_base))
                            continue;

                        ImGui::PushID(&candidate);
                        const bool isSelected = &candidate == current;
                        if (ImGui::Selectable(GetDisplayName(candidate).c_str(), isSelected) && !isSelected)
                            SetDynamicType(&candidate);

                        ImGui::PopID();
                    }

                    ImGui::EndCombo();
                }

                EndRow();
                if (current == nullptr)
                    return;

                PushStep(Rtti::PathStep::Kind::kDynamic, 0);
                DrawNestedValue(*current, shape.m_value(const_cast<void*>(context.m_value)), context.m_readOnly);
                PopStep();
            }

            void SetDynamicType(const Rtti::Type* type)
            {
                if (BeginEdit(InspectorEdit::Kind::kSetDynamicType))
                    m_edit.m_dynamicType = type;
            }

            //! Draw the value held by a variant or dynamic value one level deeper than the row that chose its type.
            void DrawNestedValue(const Rtti::Type& type, const void* value, const bool readOnly)
            {
                ImGui::TreePush("##held");
                if (type.m_shape == Rtti::TypeShape::kStruct && FindPropertyDrawer(type) == nullptr)
                    DrawFields(type, value, nullptr, true, readOnly);
                else
                    DrawValue("Value", nullptr, type, value, readOnly, true);

                ImGui::TreePop();
            }

            void DrawOpaque(const PropertyContext& context)
            {
                // Read-only values, such as runtime handles, are shown by type name without a warning.
                if (!context.m_readOnly)
                    ReportMissingControl(*context.m_type);

                BeginRow(context.m_label, context);
                ImGui::TextDisabled("%s", GetDisplayName(*context.m_type).c_str());
                ImGui::SetItemTooltip("No property drawer is registered for this type");
                EndRow();
            }
        };
    } // namespace


    bool InspectorEdit::Apply(const Rtti::Type& type, void* value) const
    {
        if (m_kind == Kind::kResetToDefault)
        {
            if (m_path.empty())
            {
                Rtti::Any defaults;
                return defaults.Emplace(type) && Rtti::CopyValue(type, defaults.GetValue(), value);
            }

            const Rtti::PathStep last = m_path.back();
            const Rtti::ValueRef parent = Rtti::ResolvePath(type, value, { m_path.data(), m_path.size() - 1 });
            if (!parent || last.m_kind != Rtti::PathStep::Kind::kField || last.m_index >= parent.m_type->m_fields.size())
                return false;

            Rtti::Any defaults;
            if (!defaults.Emplace(*parent.m_type))
                return false;

            const Rtti::FieldInfo& field = parent.m_type->m_fields[last.m_index];
            return Rtti::CopyValue(*field.m_type, field.GetAddress(defaults.GetValue()), field.GetAddress(parent.m_value));
        }

        const Rtti::ValueRef target = Rtti::ResolvePath(type, value, m_path);
        if (!target)
            return false;

        switch (m_kind)
        {
        case Kind::kAssign:
            {
                if (target.m_type->m_size != m_size)
                    return false;

                memcpy(target.m_value, m_value, m_size);
                return true;
            }

        case Kind::kSetString:
            {
                const auto* shape = target.m_type->TryGetShape<Rtti::StringShape>();
                if (shape == nullptr || shape->m_set == nullptr)
                    return false;

                shape->m_set(target.m_value, std::string_view{ m_text.data(), m_text.size() });
                return true;
            }

        case Kind::kSetHandle:
            {
                const auto* shape = target.m_type->TryGetShape<Rtti::HandleShape>();
                if (shape == nullptr)
                    return false;

                shape->m_set(target.m_value, m_handle);
                return true;
            }

        case Kind::kInsertElement:
            {
                const auto* shape = target.m_type->TryGetShape<Rtti::SequenceShape>();
                if (shape == nullptr || shape->m_insert == nullptr || m_index > shape->m_size(target.m_value))
                    return false;

                return shape->m_insert(target.m_value, m_index);
            }

        case Kind::kEraseElement:
            {
                const auto* shape = target.m_type->TryGetShape<Rtti::SequenceShape>();
                if (shape == nullptr || m_index >= shape->m_size(target.m_value))
                    return false;

                shape->m_erase(target.m_value, m_index);
                return true;
            }

        case Kind::kSetAlternative:
            {
                const auto* shape = target.m_type->TryGetShape<Rtti::VariantShape>();
                if (shape == nullptr || m_index >= shape->m_alternatives.size())
                    return false;

                shape->m_emplace(target.m_value, m_index);
                return true;
            }

        case Kind::kSetDynamicType:
            {
                const auto* shape = target.m_type->TryGetShape<Rtti::DynamicShape>();
                return shape != nullptr && shape->m_reset(target.m_value, m_dynamicType);
            }

        default:
            return false;
        }
    }


    bool InspectorEdit::ApplyValid(const Rtti::Type& type, void* value) const
    {
        const auto isValid = [&type, value] {
            return !type.m_validate || type.m_validate(value);
        };

        double previous = 0;
        const bool isFloatAssign = m_kind == Kind::kAssign && ReadFloat(Rtti::ResolvePath(type, value, m_path), previous);
        if (!Apply(type, value))
            return false;

        if (isValid())
            return true;

        // Clamping searches between a valid previous value and the rejected one.
        const Rtti::ValueRef leaf = Rtti::ResolvePath(type, value, m_path);
        double rejected = 0;
        if (!isFloatAssign || !ReadFloat(leaf, rejected))
            return false;

        WriteFloat(leaf, previous);
        if (!isValid())
            return false;

        double accepted = previous;
        for (uint32_t iteration = 0; iteration < kClampIterations; ++iteration)
        {
            const double middle = (accepted + rejected) * 0.5;
            WriteFloat(leaf, middle);
            if (isValid())
                accepted = middle;
            else
                rejected = middle;
        }

        // The stored precision decides whether anything changed; a float may round the clamped value back to the previous one.
        WriteFloat(leaf, accepted);
        double stored = accepted;
        ReadFloat(leaf, stored);
        return stored != previous;
    }


    bool DrawReflectedValue(const Rtti::Type& type, const void* value, InspectorEdit& edit, const InspectorContext& context,
                            const bool readOnly, const void* runtimeValue)
    {
        edit = {};
        Inspector inspector{ edit, context };
        ImGui::BeginDisabled(readOnly);
        inspector.DrawRoot(type, value, runtimeValue);
        ImGui::EndDisabled();
        return inspector.HasEdit() && !readOnly;
    }


    const Rtti::Type* FindMissingPropertyControl(const Rtti::Type& type)
    {
        return FindMissingControl(type, 0);
    }


    festd::inline_string GetEnumLabel(const Rtti::Type& type, const int64_t value)
    {
        festd::inline_string result;
        if (!FormatEnumLabel(type, value, result))
            result = festd::inline_string(Fmt::FixedFormat("{}", value).c_str());

        return result;
    }


    festd::inline_string GetDisplayName(const Rtti::Type& type)
    {
        if (const auto* display = type.TryGetAttribute<Rtti::DisplayName>())
            return festd::inline_string(display->m_name);

        festd::inline_string result;
        FormatIdentifier(type.m_name, result);
        return result;
    }


    festd::ascii_view GetIcon(const Rtti::Type* type)
    {
        if (type)
        {
            if (const auto* icon = type->TryGetAttribute<Editor::Icon>())
                return icon->m_glyph;
        }

        return FE_ICON_MD_CUBE;
    }


    ImU32 GetIconColor(const Rtti::Type* type)
    {
        const auto* icon = type ? type->TryGetAttribute<Editor::Icon>() : nullptr;
        return UI::GetTintColor(icon ? icon->m_tint : Editor::IconTint::kDefault);
    }


    const Rtti::Type* FindEntityIconType(const festd::span<const Framework::EntityComponentInfo* const> components)
    {
        // Runtime companions are not authored, so they never decide the icon.
        const Rtti::Type* transform = nullptr;
        for (const Framework::EntityComponentInfo* component : components)
        {
            if (component->m_type->m_id == Rtti::GetTypeID<GameFramework::TransformComponent>())
            {
                transform = component->m_type;
                continue;
            }

            if (!component->m_policy.m_transient)
                return component->m_type;
        }

        return transform;
    }
} // namespace FE::Editor
