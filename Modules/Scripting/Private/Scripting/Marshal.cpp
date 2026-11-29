#include <Core/Math/Color.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Core/RTTI/Traversal.h>
#include <Core/Strings/Encoding.h>
#include <Scripting/Marshal.h>
#include <Scripting/VM.h>
#include <cmath>
#include <lua.h>
#include <lualib.h>
#include <stdio.h>

namespace FE::Scripting
{
    namespace
    {
        constexpr uint32_t kMaxNameSize = 128;
        constexpr uint32_t kMaxTypeCandidates = 8;
        constexpr uint32_t kMaxAnnotationDepth = 2;
        constexpr uint32_t kMaxEnumAnnotationValues = 24;
        constexpr int32_t kQuaternionTag = festd::to_underlying(UserdataTag::kQuaternion);
        constexpr festd::ascii_view kTypeSuffixes[] = { "Component", "Service", "Settings" };


        void AppendAscii(festd::string& result, const festd::ascii_view text)
        {
            result.append(text.data(), static_cast<uint32_t>(text.size()));
        }


        //! @brief A number as Luau prints it, e.g. 300 rather than 3E2.
        festd::fixed_string FormatNumber(const double number)
        {
            char buffer[64];
            snprintf(buffer, sizeof(buffer), "%.14g", number);
            return festd::fixed_string{ buffer };
        }


        template<class T>
        [[nodiscard]] bool IsType(const Rtti::Type& type)
        {
            return type.m_id == Rtti::GetTypeID<T>();
        }


        //! @brief Math types convert to vectors, quats or plain tables of their own instead of their reflected fields.
        [[nodiscard]] bool IsMathType(const Rtti::Type& type)
        {
            return IsType<Vector3>(type) || IsType<PackedVector3F>(type) || IsType<Quaternion>(type) || IsType<Transform>(type)
                || IsType<Vector2>(type) || IsType<Vector2Int>(type) || IsType<Vector2UInt>(type) || IsType<Vector4>(type)
                || IsType<Color4F>(type);
        }


        [[nodiscard]] bool IsScriptField(const Rtti::FieldInfo& field)
        {
            constexpr auto kExcluded = Rtti::FieldFlags::kStatic | Rtti::FieldFlags::kTransient | Rtti::FieldFlags::kPointer;
            return festd::to_underlying(field.m_flags & kExcluded) == 0;
        }


        [[nodiscard]] bool IsOpaque(const Rtti::Type& type)
        {
            if (type.m_shape == Rtti::TypeShape::kOpaque)
                return true;

            const bool hasUnreflected = festd::to_underlying(type.m_flags & Rtti::TypeFlags::kHasUnreflectedFields) != 0;
            return type.m_shape == Rtti::TypeShape::kStruct && hasUnreflected && type.m_fields.empty()
                && type.m_baseTypes.empty();
        }


        [[nodiscard]] festd::ascii_view GetUnqualifiedName(const Rtti::Type& type)
        {
            const festd::ascii_view name = type.m_qualifiedName.empty() ? type.m_name : type.m_qualifiedName;
            uint32_t start = 0;
            for (uint32_t index = 0; index + 1 < name.size(); ++index)
            {
                if (name[index] == ':' && name[index + 1] == ':')
                    start = index + 2;
            }

            return name.substr(start);
        }


        [[nodiscard]] bool IsAscii(const festd::string_view text)
        {
            for (uint32_t index = 0; index < text.size(); ++index)
            {
                if (static_cast<uint8_t>(text.byte_at(index)) >= 0x80)
                    return false;
            }

            return true;
        }


        [[nodiscard]] festd::ascii_view ToAscii(const festd::string_view text)
        {
            return festd::ascii_view{ text.data(), text.size() };
        }


        [[nodiscard]] bool TryParseUuidText(const festd::string_view text, Uuid& result)
        {
            constexpr uint32_t kUuidLength = 36;
            if (text.size() != kUuidLength)
                return false;

            for (uint32_t index = 0; index < kUuidLength; ++index)
            {
                const char byte = text.byte_at(index);
                const bool isSeparator = index == 8 || index == 13 || index == 18 || index == 23;
                if (isSeparator ? byte != '-' : !ASCII::IsHexDigit(byte))
                    return false;
            }

            result = Uuid::Parse(ToAscii(text));
            return true;
        }


        //! @brief A Luau string as a UTF-8 view; false for other values and invalid UTF-8.
        bool ToStringView(lua_State* state, const int32_t index, festd::string_view& result)
        {
            if (lua_type(state, index) != LUA_TSTRING)
                return false;

            size_t length = 0;
            const char* text = lua_tolstring(state, index, &length);
            if (!UTF8::IsValid(text, static_cast<uint32_t>(length)))
                return false;

            result = festd::string_view{ text, static_cast<uint32_t>(length) };
            return true;
        }


        void PushName(lua_State* state, const festd::ascii_view name)
        {
            lua_pushlstring(state, name.data(), name.size());
        }


        void PushFieldName(lua_State* state, const festd::ascii_view fieldName)
        {
            char buffer[kMaxNameSize];
            PushName(state, GetFieldName(fieldName, buffer));
        }


        void PushUuid(lua_State* state, const Uuid uuid)
        {
            const festd::fixed_string text = Fmt::FixedFormat("{}", uuid);
            lua_pushlstring(state, text.data(), text.size());
        }


        void PushScalar(lua_State* state, const Rtti::Type& type, const void* value)
        {
            const auto& shape = *type.TryGetShape<Rtti::ScalarShape>();
            switch (shape.m_kind)
            {
            case Rtti::ScalarKind::kBool:
                lua_pushboolean(state, *static_cast<const bool*>(value));
                return;

            case Rtti::ScalarKind::kSigned:
                switch (type.m_size)
                {
                case 1:
                    lua_pushnumber(state, *static_cast<const int8_t*>(value));
                    return;
                case 2:
                    lua_pushnumber(state, *static_cast<const int16_t*>(value));
                    return;
                case 4:
                    lua_pushnumber(state, *static_cast<const int32_t*>(value));
                    return;
                default:
                    lua_pushnumber(state, static_cast<double>(*static_cast<const int64_t*>(value)));
                    return;
                }

            case Rtti::ScalarKind::kUnsigned:
                switch (type.m_size)
                {
                case 1:
                    lua_pushnumber(state, *static_cast<const uint8_t*>(value));
                    return;
                case 2:
                    lua_pushnumber(state, *static_cast<const uint16_t*>(value));
                    return;
                case 4:
                    lua_pushnumber(state, *static_cast<const uint32_t*>(value));
                    return;
                default:
                    lua_pushnumber(state, static_cast<double>(*static_cast<const uint64_t*>(value)));
                    return;
                }

            case Rtti::ScalarKind::kFloat:
                if (type.m_size == sizeof(float))
                    lua_pushnumber(state, *static_cast<const float*>(value));
                else
                    lua_pushnumber(state, *static_cast<const double*>(value));

                return;
            }
        }


        //! @brief Value name without the "k" prefix, e.g. "Sum" for kSum.
        festd::ascii_view GetEnumScriptName(const festd::ascii_view name)
        {
            if (name.size() > 1 && name[0] == 'k' && ASCII::IsUpper(name[1]))
                return name.substr(1);

            return name;
        }


        void PushEnum(lua_State* state, const Rtti::Type& type, const void* value)
        {
            const int64_t underlying = type.TryGetShape<Rtti::EnumShape>()->m_get(value);
            for (uint32_t index = 0; index < type.m_enumValues.size(); ++index)
            {
                if (type.m_enumValues[index] != underlying || index >= type.m_enumNames.size())
                    continue;

                PushName(state, GetEnumScriptName(type.m_enumNames[index]));
                return;
            }

            lua_pushnumber(state, static_cast<double>(underlying));
        }


        //! @brief Type name that FindType resolves back to the type: its short name when unique, otherwise qualified.
        festd::ascii_view GetTypeScriptName(const Rtti::Type& type)
        {
            festd::string error;
            const festd::ascii_view shortName = GetShortTypeName(type);
            if (FindType(festd::string_view{ shortName }, error) == &type)
                return shortName;

            return type.m_qualifiedName;
        }


        void PushFields(lua_State* state, const Rtti::Type& type, const void* value);


        void PushStruct(lua_State* state, const Rtti::Type& type, const void* value)
        {
            lua_createtable(state, 0, static_cast<int32_t>(type.m_fields.size()));
            PushFields(state, type, value);
        }


        void PushFields(lua_State* state, const Rtti::Type& type, const void* value)
        {
            for (uint32_t index = 0; index < type.m_baseTypes.size(); ++index)
            {
                const Rtti::PathStep step{ Rtti::PathStep::Kind::kBase, index };
                const Rtti::ValueRef base = Rtti::ResolveStep(type, const_cast<void*>(value), step);
                if (base)
                    PushFields(state, *base.m_type, base.m_value);
            }

            for (const Rtti::FieldInfo& field : type.m_fields)
            {
                if (!IsScriptField(field))
                    continue;

                PushFieldName(state, field.m_name);
                Push(state, *field.m_type, field.GetAddress(value));
                lua_rawset(state, -3);
            }
        }


        //! @brief Push the value of a variant or dynamic value; structs name their type.
        void PushTyped(lua_State* state, const Rtti::Type& type, const void* value)
        {
            Push(state, type, value);
            if (type.m_shape != Rtti::TypeShape::kStruct || IsMathType(type) || !lua_istable(state, -1))
                return;

            PushName(state, GetTypeScriptName(type));
            lua_setfield(state, -2, "type");
        }


        void PushVector2(lua_State* state, const double x, const double y)
        {
            lua_createtable(state, 0, 2);
            lua_pushnumber(state, x);
            lua_setfield(state, -2, "x");
            lua_pushnumber(state, y);
            lua_setfield(state, -2, "y");
        }


        void SetNumberField(lua_State* state, const char* name, const double value)
        {
            lua_pushnumber(state, value);
            lua_setfield(state, -2, name);
        }


        bool PushMathType(lua_State* state, const Rtti::Type& type, const void* value)
        {
            if (IsType<Vector3>(type))
            {
                const auto& vector = *static_cast<const Vector3*>(value);
                lua_pushvector(state, vector.x, vector.y, vector.z);
                return true;
            }

            if (IsType<PackedVector3F>(type))
            {
                const auto& vector = *static_cast<const PackedVector3F*>(value);
                lua_pushvector(state, vector.x, vector.y, vector.z);
                return true;
            }

            if (IsType<Quaternion>(type))
            {
                PushQuaternion(state, *static_cast<const Quaternion*>(value));
                return true;
            }

            if (IsType<Vector2>(type))
            {
                const auto& vector = *static_cast<const Vector2*>(value);
                PushVector2(state, vector.x, vector.y);
                return true;
            }

            if (IsType<Vector2Int>(type))
            {
                const auto& vector = *static_cast<const Vector2Int*>(value);
                PushVector2(state, vector.x, vector.y);
                return true;
            }

            if (IsType<Vector2UInt>(type))
            {
                const auto& vector = *static_cast<const Vector2UInt*>(value);
                PushVector2(state, vector.x, vector.y);
                return true;
            }

            if (IsType<Vector4>(type))
            {
                const auto& vector = *static_cast<const Vector4*>(value);
                lua_createtable(state, 0, 4);
                SetNumberField(state, "x", vector.x);
                SetNumberField(state, "y", vector.y);
                SetNumberField(state, "z", vector.z);
                SetNumberField(state, "w", vector.w);
                return true;
            }

            if (IsType<Color4F>(type))
            {
                const auto& color = *static_cast<const Color4F*>(value);
                lua_createtable(state, 0, 4);
                SetNumberField(state, "r", color.r);
                SetNumberField(state, "g", color.g);
                SetNumberField(state, "b", color.b);
                SetNumberField(state, "a", color.a);
                return true;
            }

            if (IsType<Transform>(type))
            {
                const auto& transform = *static_cast<const Transform*>(value);
                const Vector3 translation = transform.Translation();
                lua_createtable(state, 0, 3);
                lua_pushvector(state, translation.x, translation.y, translation.z);
                lua_setfield(state, -2, "translation");
                PushQuaternion(state, transform.Rotation());
                lua_setfield(state, -2, "rotation");
                SetNumberField(state, "scale", transform.Scale());
                return true;
            }

            return false;
        }


        //! @brief Conversion state of one Read call; failures name the path from the root value.
        struct Reader final
        {
            lua_State* m_state = nullptr;
            festd::string* m_error = nullptr;
            festd::string m_path;

            bool Fail(const festd::string_view message) const
            {
                if (m_path.empty())
                    *m_error = message;
                else
                    *m_error = Fmt::Format("{}: {}", m_path, message);

                return false;
            }

            bool Expected(const festd::string_view expected, const int32_t index) const
            {
                return Fail(Fmt::Format("expected {}, got {}", expected, luaL_typename(m_state, index)));
            }

            bool Read(int32_t index, const Rtti::Type& type, void* value);
            bool ReadField(int32_t index, festd::ascii_view name, const Rtti::Type& type, void* value);
            bool ReadElement(int32_t index, uint32_t element, const Rtti::Type& type, void* value);
            bool ReadNumber(int32_t index, double& result) const;
            bool ReadFloatField(int32_t table, const char* name, float& result);
            bool ReadScalar(int32_t index, const Rtti::Type& type, void* value) const;
            bool ReadEnum(int32_t index, const Rtti::Type& type, void* value) const;
            bool ReadString(int32_t index, const Rtti::Type& type, void* value) const;
            bool ReadHandle(int32_t index, const Rtti::Type& type, void* value) const;
            bool ReadFixedArray(int32_t index, const Rtti::Type& type, void* value);
            bool ReadSequence(int32_t index, const Rtti::Type& type, void* value);
            bool ReadVariant(int32_t index, const Rtti::Type& type, void* value);
            bool ReadDynamic(int32_t index, const Rtti::Type& type, void* value);
            bool ReadStruct(int32_t index, const Rtti::Type& type, void* value, bool skipTypeField);
            bool ReadTyped(int32_t index, const Rtti::Type& type, void* value);
            bool ReadMathType(int32_t index, const Rtti::Type& type, void* value, bool& isHandled);
            bool ReadVector(int32_t index, Vector3& result);
            bool ReadQuaternion(int32_t index, Quaternion& result);
            bool ReadTransform(int32_t index, Transform& result);
            bool ReadComponents(int32_t index, festd::span<const char* const> names, festd::span<float> components);
        };


        bool Reader::ReadField(const int32_t index, const festd::ascii_view name, const Rtti::Type& type, void* value)
        {
            const uint32_t pathSize = m_path.size();
            if (!m_path.empty())
                m_path += ".";

            AppendAscii(m_path, name);
            const bool isRead = Read(index, type, value);
            m_path.resize(pathSize, '.');
            return isRead;
        }


        bool Reader::ReadElement(const int32_t index, const uint32_t element, const Rtti::Type& type, void* value)
        {
            const uint32_t pathSize = m_path.size();
            const festd::fixed_string step = Fmt::FixedFormat("[{}]", element + 1);
            m_path.append(step.data(), step.size());
            const bool isRead = Read(index, type, value);
            m_path.resize(pathSize, '.');
            return isRead;
        }


        bool Reader::ReadNumber(const int32_t index, double& result) const
        {
            if (lua_type(m_state, index) != LUA_TNUMBER)
                return Expected("number", index);

            result = lua_tonumber(m_state, index);
            return true;
        }


        bool Reader::ReadFloatField(const int32_t table, const char* name, float& result)
        {
            lua_getfield(m_state, table, name);
            if (lua_isnil(m_state, -1))
            {
                lua_pop(m_state, 1);
                return true;
            }

            double number = 0.0;
            const uint32_t pathSize = m_path.size();
            m_path += m_path.empty() ? "" : ".";
            m_path += name;
            const bool isRead = ReadNumber(-1, number);
            m_path.resize(pathSize, '.');
            lua_pop(m_state, 1);
            result = static_cast<float>(number);
            return isRead;
        }


        template<class T>
        bool WriteInteger(const Reader& reader, const double number, void* value)
        {
            constexpr auto kMin = static_cast<double>(Constants::kMinValue<T>);
            constexpr auto kMax = static_cast<double>(Constants::kMaxValue<T>);
            if (number != std::floor(number))
                return reader.Fail(Fmt::Format("expected an integer, got {}", FormatNumber(number)));

            if (number < kMin || number > kMax)
                return reader.Fail(
                    Fmt::Format("{} is out of range [{}, {}]", FormatNumber(number), FormatNumber(kMin), FormatNumber(kMax)));

            *static_cast<T*>(value) = static_cast<T>(number);
            return true;
        }


        bool Reader::ReadScalar(const int32_t index, const Rtti::Type& type, void* value) const
        {
            const auto& shape = *type.TryGetShape<Rtti::ScalarShape>();
            if (shape.m_kind == Rtti::ScalarKind::kBool)
            {
                if (!lua_isboolean(m_state, index))
                    return Expected("boolean", index);

                *static_cast<bool*>(value) = lua_toboolean(m_state, index) != 0;
                return true;
            }

            double number = 0.0;
            if (!ReadNumber(index, number))
                return false;

            if (shape.m_kind == Rtti::ScalarKind::kFloat)
            {
                if (type.m_size == sizeof(float))
                    *static_cast<float*>(value) = static_cast<float>(number);
                else
                    *static_cast<double*>(value) = number;

                return true;
            }

            const bool isSigned = shape.m_kind == Rtti::ScalarKind::kSigned;
            switch (type.m_size)
            {
            case 1:
                return isSigned ? WriteInteger<int8_t>(*this, number, value) : WriteInteger<uint8_t>(*this, number, value);
            case 2:
                return isSigned ? WriteInteger<int16_t>(*this, number, value) : WriteInteger<uint16_t>(*this, number, value);
            case 4:
                return isSigned ? WriteInteger<int32_t>(*this, number, value) : WriteInteger<uint32_t>(*this, number, value);
            default:
                return isSigned ? WriteInteger<int64_t>(*this, number, value) : WriteInteger<uint64_t>(*this, number, value);
            }
        }


        bool Reader::ReadEnum(const int32_t index, const Rtti::Type& type, void* value) const
        {
            const auto& shape = *type.TryGetShape<Rtti::EnumShape>();
            if (lua_type(m_state, index) == LUA_TNUMBER)
            {
                const double number = lua_tonumber(m_state, index);
                if (number != std::floor(number))
                    return Fail(
                        Fmt::Format("expected an integer or a value name of {}, got {}", type.m_name, FormatNumber(number)));

                shape.m_set(value, static_cast<int64_t>(number));
                return true;
            }

            festd::string_view name;
            if (!ToStringView(m_state, index, name))
                return Expected(Fmt::Format("a value name of {}", type.m_name), index);

            for (uint32_t valueIndex = 0; valueIndex < type.m_enumValues.size(); ++valueIndex)
            {
                const festd::ascii_view declared = valueIndex < type.m_enumNames.size() ? type.m_enumNames[valueIndex] : "";
                const festd::ascii_view display =
                    valueIndex < type.m_enumDisplayNames.size() ? type.m_enumDisplayNames[valueIndex] : "";
                const bool matches = name == festd::string_view{ declared }
                    || name == festd::string_view{ GetEnumScriptName(declared) }
                    || (!display.empty() && name == festd::string_view{ display });
                if (!matches)
                    continue;

                shape.m_set(value, type.m_enumValues[valueIndex]);
                return true;
            }

            festd::string names;
            for (const festd::ascii_view declared : type.m_enumNames)
            {
                if (!names.empty())
                    names += ", ";

                const festd::ascii_view scriptName = GetEnumScriptName(declared);
                AppendAscii(names, scriptName);
            }

            return Fail(Fmt::Format("'{}' is not a value of {}; expected one of {}", name, type.m_name, names));
        }


        bool Reader::ReadString(const int32_t index, const Rtti::Type& type, void* value) const
        {
            const auto& shape = *type.TryGetShape<Rtti::StringShape>();
            if (shape.m_set == nullptr)
                return Fail(Fmt::Format("{} is read-only", type.m_name));

            festd::string_view text;
            if (!ToStringView(m_state, index, text))
                return Expected("a UTF-8 string", index);

            shape.m_set(value, std::string_view{ text.data(), text.size() });
            return true;
        }


        bool Reader::ReadHandle(const int32_t index, const Rtti::Type& type, void* value) const
        {
            Uuid uuid;
            festd::string error;
            if (!ReadUuid(m_state, index, uuid, error))
                return Fail(error);

            type.TryGetShape<Rtti::HandleShape>()->m_set(value, uuid);
            return true;
        }


        bool Reader::ReadFixedArray(const int32_t index, const Rtti::Type& type, void* value)
        {
            if (!lua_istable(m_state, index))
                return Expected("array", index);

            const auto& shape = *type.TryGetShape<Rtti::FixedArrayShape>();
            const uint32_t count = static_cast<uint32_t>(lua_objlen(m_state, index));
            if (count > shape.m_count)
                return Fail(Fmt::Format("expected at most {} elements, got {}", shape.m_count, count));

            for (uint32_t element = 0; element < count; ++element)
            {
                lua_rawgeti(m_state, index, static_cast<int32_t>(element + 1));
                void* elementValue = static_cast<std::byte*>(value) + element * shape.m_stride;
                const bool isRead = ReadElement(lua_gettop(m_state), element, *shape.m_element, elementValue);
                lua_pop(m_state, 1);
                if (!isRead)
                    return false;
            }

            return true;
        }


        bool Reader::ReadSequence(const int32_t index, const Rtti::Type& type, void* value)
        {
            if (!lua_istable(m_state, index))
                return Expected("array", index);

            const auto& shape = *type.TryGetShape<Rtti::SequenceShape>();
            const uint32_t count = static_cast<uint32_t>(lua_objlen(m_state, index));
            if (!shape.m_resize(value, count))
                return Fail(Fmt::Format("the sequence cannot hold {} elements", count));

            for (uint32_t element = 0; element < count; ++element)
            {
                lua_rawgeti(m_state, index, static_cast<int32_t>(element + 1));
                const bool isRead = ReadElement(lua_gettop(m_state), element, *shape.m_element, shape.m_at(value, element));
                lua_pop(m_state, 1);
                if (!isRead)
                    return false;
            }

            return true;
        }


        //! @brief Read the value of a variant alternative or a dynamic value: a struct table, or { value = ... }.
        bool Reader::ReadTyped(const int32_t index, const Rtti::Type& type, void* value)
        {
            if (IsMathType(type))
                return Read(index, type, value);

            if (type.m_shape == Rtti::TypeShape::kStruct && !IsOpaque(type))
                return ReadStruct(index, type, value, true);

            lua_getfield(m_state, index, "value");
            const bool isRead = lua_isnil(m_state, -1) || ReadField(lua_gettop(m_state), "value", type, value);
            lua_pop(m_state, 1);
            return isRead;
        }


        //! @brief Name of the type a table names in its "type" field; false when it has none.
        bool GetTypeField(lua_State* state, const int32_t index, festd::string_view& result)
        {
            if (!lua_istable(state, index))
                return false;

            lua_getfield(state, index, "type");
            const bool hasName = ToStringView(state, -1, result);
            lua_pop(state, 1);
            return hasName;
        }


        [[nodiscard]] bool IsTypeNamed(const Rtti::Type& type, const festd::string_view name)
        {
            return name == festd::string_view{ type.m_qualifiedName } || name == festd::string_view{ GetUnqualifiedName(type) }
            || name == festd::string_view{ GetShortTypeName(type) };
        }


        bool Reader::ReadVariant(const int32_t index, const Rtti::Type& type, void* value)
        {
            const auto& shape = *type.TryGetShape<Rtti::VariantShape>();
            festd::string_view name;
            if (!GetTypeField(m_state, index, name))
            {
                const Rtti::Type& current = *shape.m_alternatives[shape.m_index(value)];
                return lua_istable(m_state, index) ? ReadTyped(index, current, value) : Read(index, current, shape.m_get(value));
            }

            for (uint32_t alternative = 0; alternative < shape.m_alternatives.size(); ++alternative)
            {
                const Rtti::Type& candidate = *shape.m_alternatives[alternative];
                if (!IsTypeNamed(candidate, name))
                    continue;

                if (shape.m_index(value) != alternative)
                    shape.m_emplace(value, alternative);

                return ReadTyped(index, candidate, shape.m_get(value));
            }

            return Fail(Fmt::Format("'{}' is not an alternative of {}", name, type.m_name));
        }


        [[nodiscard]] bool DerivesFrom(const Rtti::Type& type, const Rtti::Type& base)
        {
            if (type.m_id == base.m_id)
                return true;

            for (const Rtti::TypeID baseID : type.m_baseTypes)
            {
                const Rtti::Type* baseType = Rtti::TypeRegistry::FindType(baseID);
                if (baseType && DerivesFrom(*baseType, base))
                    return true;
            }

            return false;
        }


        bool Reader::ReadDynamic(const int32_t index, const Rtti::Type& type, void* value)
        {
            const auto& shape = *type.TryGetShape<Rtti::DynamicShape>();
            festd::string_view name;
            if (GetTypeField(m_state, index, name))
            {
                festd::string error;
                const Rtti::Type* held = FindType(name, error);
                if (held == nullptr)
                    return Fail(error);

                if (shape.m_base && !DerivesFrom(*held, *shape.m_base))
                    return Fail(Fmt::Format("{} is not a {}", held->m_name, shape.m_base->m_name));

                if (shape.m_type(value) != held && !shape.m_reset(value, held))
                    return Fail(Fmt::Format("{} cannot be constructed", held->m_name));

                return ReadTyped(index, *held, shape.m_value(value));
            }

            if (lua_isnil(m_state, index))
                return shape.m_reset(value, nullptr) || Fail("the value cannot be cleared");

            const Rtti::Type* held = shape.m_type(value);
            if (held == nullptr)
                return Fail("an empty value needs a table with a 'type' field");

            return lua_istable(m_state, index) ? ReadTyped(index, *held, shape.m_value(value))
                                               : Read(index, *held, shape.m_value(value));
        }


        //! @brief Find a field by script name or reflected name, in the type or its bases.
        bool FindField(const Rtti::Type& type, void* value, const festd::string_view key, Rtti::ValueRef& result,
                       festd::ascii_view& name)
        {
            for (const Rtti::FieldInfo& field : type.m_fields)
            {
                if (!IsScriptField(field))
                    continue;

                char buffer[kMaxNameSize];
                const festd::ascii_view scriptName = GetFieldName(field.m_name, buffer);
                if (key != festd::string_view{ scriptName } && key != festd::string_view{ field.m_name })
                    continue;

                result = Rtti::ValueRef{ field.m_type, field.GetAddress(value) };
                name = field.m_name;
                return true;
            }

            for (uint32_t index = 0; index < type.m_baseTypes.size(); ++index)
            {
                const Rtti::ValueRef base = Rtti::ResolveStep(type, value, { Rtti::PathStep::Kind::kBase, index });
                if (base && FindField(*base.m_type, base.m_value, key, result, name))
                    return true;
            }

            return false;
        }


        void AppendFieldNames(const Rtti::Type& type, festd::string& result)
        {
            for (const Rtti::TypeID baseID : type.m_baseTypes)
            {
                if (const Rtti::Type* base = Rtti::TypeRegistry::FindType(baseID))
                    AppendFieldNames(*base, result);
            }

            for (const Rtti::FieldInfo& field : type.m_fields)
            {
                if (!IsScriptField(field))
                    continue;

                if (!result.empty())
                    result += ", ";

                char buffer[kMaxNameSize];
                const festd::ascii_view scriptName = GetFieldName(field.m_name, buffer);
                AppendAscii(result, scriptName);
            }
        }


        bool Reader::ReadStruct(const int32_t index, const Rtti::Type& type, void* value, const bool skipTypeField)
        {
            if (IsOpaque(type))
                return Fail(Fmt::Format("{} cannot be set from scripts", type.m_name));

            if (!lua_istable(m_state, index))
                return Expected(Fmt::Format("table for {}", type.m_name), index);

            lua_pushnil(m_state);
            while (lua_next(m_state, index) != 0)
            {
                festd::string_view key;
                if (!ToStringView(m_state, -2, key))
                {
                    lua_pop(m_state, 2);
                    return Fail(Fmt::Format("{} fields are named by strings", type.m_name));
                }

                if (skipTypeField && key == "type")
                {
                    lua_pop(m_state, 1);
                    continue;
                }

                Rtti::ValueRef field;
                festd::ascii_view fieldName;
                if (!FindField(type, value, key, field, fieldName))
                {
                    lua_pop(m_state, 2);
                    festd::string names;
                    AppendFieldNames(type, names);
                    return Fail(Fmt::Format("{} has no field '{}'; its fields are {}", type.m_name, key, names));
                }

                char buffer[kMaxNameSize];
                const bool isRead = ReadField(lua_gettop(m_state), GetFieldName(fieldName, buffer), *field.m_type, field.m_value);
                lua_pop(m_state, 1);
                if (!isRead)
                {
                    lua_pop(m_state, 1);
                    return false;
                }
            }

            return true;
        }


        bool Reader::ReadComponents(const int32_t index, const festd::span<const char* const> names,
                                    const festd::span<float> components)
        {
            if (const float* vector = lua_tovector(m_state, index))
            {
                for (uint32_t component = 0; component < Math::Min(static_cast<uint32_t>(components.size()), 3u); ++component)
                    components[component] = vector[component];

                return true;
            }

            if (!lua_istable(m_state, index))
                return Expected("vector or table", index);

            lua_pushnil(m_state);
            while (lua_next(m_state, index) != 0)
            {
                festd::string_view key;
                auto component = static_cast<uint32_t>(components.size());
                if (ToStringView(m_state, -2, key))
                {
                    for (uint32_t candidate = 0; candidate < static_cast<uint32_t>(names.size()); ++candidate)
                    {
                        if (key == names[candidate])
                            component = candidate;
                    }
                }

                lua_pop(m_state, 1);
                if (component == components.size())
                {
                    lua_pop(m_state, 1);
                    return Fail(Fmt::Format("unexpected key '{}'", key));
                }
            }

            for (uint32_t component = 0; component < static_cast<uint32_t>(components.size()); ++component)
            {
                if (!ReadFloatField(index, names[component], components[component]))
                    return false;
            }

            return true;
        }


        bool Reader::ReadVector(const int32_t index, Vector3& result)
        {
            constexpr const char* kNames[] = { "x", "y", "z" };
            float components[] = { result.x, result.y, result.z };
            if (!ReadComponents(index, kNames, components))
                return false;

            result = Vector3(components[0], components[1], components[2]);
            return true;
        }


        bool Reader::ReadQuaternion(const int32_t index, Quaternion& result)
        {
            if (ToQuaternion(m_state, index, result))
                return true;

            if (const float* angles = lua_tovector(m_state, index))
            {
                constexpr float kDegreesToRadians = Constants::kPI / 180.0f;
                const Vector3 radians = Vector3(angles[0], angles[1], angles[2]) * kDegreesToRadians;
                result = Math::Normalize(Math::FromEulerYXZ(radians));
                return true;
            }

            if (!lua_istable(m_state, index))
                return Expected("quat, Euler angles in degrees or table", index);

            constexpr const char* kNames[] = { "x", "y", "z", "w" };
            float components[] = { result.x, result.y, result.z, result.w };
            if (!ReadComponents(index, kNames, components))
                return false;

            result = Quaternion(components[0], components[1], components[2], components[3]);
            return true;
        }


        bool Reader::ReadTransform(const int32_t index, Transform& result)
        {
            if (!lua_istable(m_state, index))
                return Expected("table for Transform", index);

            Vector3 translation = result.Translation();
            Quaternion rotation = result.Rotation();
            float scale = result.Scale();

            lua_pushnil(m_state);
            while (lua_next(m_state, index) != 0)
            {
                festd::string_view key;
                const bool isNamed = ToStringView(m_state, -2, key);
                const int32_t valueIndex = lua_gettop(m_state);
                const uint32_t pathSize = m_path.size();
                if (isNamed)
                {
                    m_path += m_path.empty() ? "" : ".";
                    m_path.append(key.data(), key.size());
                }

                bool isRead = false;
                if (isNamed && key == "translation")
                {
                    isRead = ReadVector(valueIndex, translation);
                }
                else if (isNamed && key == "rotation")
                {
                    isRead = ReadQuaternion(valueIndex, rotation);
                }
                else if (isNamed && key == "scale")
                {
                    double number = 0.0;
                    isRead = ReadNumber(valueIndex, number);
                    scale = static_cast<float>(number);
                }
                else
                {
                    m_path.resize(pathSize, '.');
                    isRead = Fail(Fmt::Format("Transform has no field '{}'; its fields are translation, rotation, scale", key));
                }

                m_path.resize(pathSize, '.');
                lua_pop(m_state, 1);
                if (!isRead)
                {
                    lua_pop(m_state, 1);
                    return false;
                }
            }

            result = Transform::Create(translation, rotation, scale);
            return true;
        }


        template<class T>
        bool ReadVector2(Reader& reader, const int32_t index, void* value)
        {
            constexpr const char* kNames[] = { "x", "y" };
            auto& vector = *static_cast<Vector2Base<T>*>(value);
            float components[] = { static_cast<float>(vector.x), static_cast<float>(vector.y) };
            if (!reader.ReadComponents(index, kNames, components))
                return false;

            if constexpr (!std::is_floating_point_v<T>)
            {
                for (const float component : components)
                {
                    if (component != std::floor(component) || (std::is_unsigned_v<T> && component < 0.0f))
                        return reader.Fail(Fmt::Format("expected integer components, got {}", FormatNumber(component)));
                }
            }

            vector.x = static_cast<T>(components[0]);
            vector.y = static_cast<T>(components[1]);
            return true;
        }


        bool Reader::ReadMathType(const int32_t index, const Rtti::Type& type, void* value, bool& isHandled)
        {
            isHandled = true;
            if (IsType<Vector3>(type))
                return ReadVector(index, *static_cast<Vector3*>(value));

            if (IsType<PackedVector3F>(type))
            {
                auto& packed = *static_cast<PackedVector3F*>(value);
                Vector3 vector(packed.x, packed.y, packed.z);
                if (!ReadVector(index, vector))
                    return false;

                packed = PackedVector3F(vector.x, vector.y, vector.z);
                return true;
            }

            if (IsType<Quaternion>(type))
                return ReadQuaternion(index, *static_cast<Quaternion*>(value));

            if (IsType<Transform>(type))
                return ReadTransform(index, *static_cast<Transform*>(value));

            if (IsType<Vector2>(type))
                return ReadVector2<float>(*this, index, value);

            if (IsType<Vector2Int>(type))
                return ReadVector2<int32_t>(*this, index, value);

            if (IsType<Vector2UInt>(type))
                return ReadVector2<uint32_t>(*this, index, value);

            if (IsType<Vector4>(type))
            {
                constexpr const char* kNames[] = { "x", "y", "z", "w" };
                auto& vector = *static_cast<Vector4*>(value);
                float components[] = { vector.x, vector.y, vector.z, vector.w };
                if (!ReadComponents(index, kNames, components))
                    return false;

                vector = Vector4(components[0], components[1], components[2], components[3]);
                return true;
            }

            if (IsType<Color4F>(type))
            {
                constexpr const char* kNames[] = { "r", "g", "b", "a" };
                auto& color = *static_cast<Color4F*>(value);
                float components[] = { color.r, color.g, color.b, color.a };
                if (!ReadComponents(index, kNames, components))
                    return false;

                color = Color4F(components[0], components[1], components[2], components[3]);
                return true;
            }

            isHandled = false;
            return false;
        }


        bool Reader::Read(const int32_t index, const Rtti::Type& type, void* value)
        {
            bool isHandled = false;
            const bool isRead = ReadMathType(index, type, value, isHandled);
            if (isHandled)
                return isRead;

            switch (type.m_shape)
            {
            case Rtti::TypeShape::kScalar:
                return ReadScalar(index, type, value);
            case Rtti::TypeShape::kEnum:
                return ReadEnum(index, type, value);
            case Rtti::TypeShape::kString:
                return ReadString(index, type, value);
            case Rtti::TypeShape::kHandle:
                return ReadHandle(index, type, value);
            case Rtti::TypeShape::kFixedArray:
                return ReadFixedArray(index, type, value);
            case Rtti::TypeShape::kSequence:
                return ReadSequence(index, type, value);
            case Rtti::TypeShape::kVariant:
                return ReadVariant(index, type, value);
            case Rtti::TypeShape::kDynamic:
                return ReadDynamic(index, type, value);
            case Rtti::TypeShape::kStruct:
                return ReadStruct(index, type, value, false);
            case Rtti::TypeShape::kOpaque:
                break;
            }

            return Fail(Fmt::Format("{} cannot be set from scripts", type.m_name));
        }


        void AppendStructAnnotation(const Rtti::Type& type, festd::string& result, const uint32_t depth, bool& isFirst)
        {
            for (const Rtti::TypeID baseID : type.m_baseTypes)
            {
                if (const Rtti::Type* base = Rtti::TypeRegistry::FindType(baseID))
                    AppendStructAnnotation(*base, result, depth, isFirst);
            }

            for (const Rtti::FieldInfo& field : type.m_fields)
            {
                if (!IsScriptField(field))
                    continue;

                result += isFirst ? " " : ", ";
                isFirst = false;

                char buffer[kMaxNameSize];
                const festd::ascii_view name = GetFieldName(field.m_name, buffer);
                AppendAscii(result, name);
                result += ": ";
                AppendTypeAnnotation(*field.m_type, result, depth + 1);
                result += "?";
            }
        }


        bool AppendMathAnnotation(const Rtti::Type& type, festd::string& result)
        {
            if (IsType<Vector3>(type) || IsType<PackedVector3F>(type))
                result += "vector";
            else if (IsType<Quaternion>(type))
                result += "Quat";
            else if (IsType<Transform>(type))
                result += "{ translation: vector?, rotation: Quat?, scale: number? }";
            else if (IsType<Vector2>(type) || IsType<Vector2Int>(type) || IsType<Vector2UInt>(type))
                result += "{ x: number?, y: number? }";
            else if (IsType<Vector4>(type))
                result += "{ x: number?, y: number?, z: number?, w: number? }";
            else if (IsType<Color4F>(type))
                result += "{ r: number?, g: number?, b: number?, a: number? }";
            else
                return false;

            return true;
        }
    } // namespace


    festd::ascii_view GetFieldName(const festd::ascii_view fieldName, const festd::span<char> buffer)
    {
        festd::ascii_view name = fieldName;
        if (name.size() > 2 && name[0] == 'm' && name[1] == '_')
            name = name.substr(2);

        const uint32_t size = Math::Min(static_cast<uint32_t>(name.size()), static_cast<uint32_t>(buffer.size()));
        memcpy(buffer.data(), name.data(), size);
        if (size > 0)
            buffer[0] = ASCII::ToLower(buffer[0]);

        return festd::ascii_view{ buffer.data(), size };
    }


    festd::ascii_view GetShortTypeName(const Rtti::Type& type)
    {
        const festd::ascii_view name = GetUnqualifiedName(type);
        for (const festd::ascii_view suffix : kTypeSuffixes)
        {
            if (name.size() > suffix.size() && name.ends_with(suffix))
                return name.substr(0, name.size() - suffix.size());
        }

        return name;
    }


    const Rtti::Type* FindType(const festd::string_view name, festd::string& error, const TypeFilter& filter)
    {
        if (name.empty() || !IsAscii(name))
        {
            error = Fmt::Format("'{}' is not a {} name", name, filter.m_kind);
            return nullptr;
        }

        const auto isAccepted = [&filter](const Rtti::Type& type) {
            return filter.m_accept == nullptr || filter.m_accept(type, filter.m_userData);
        };

        if (const Rtti::Type* type = Rtti::TypeRegistry::FindType(ToAscii(name)); type && isAccepted(*type))
            return type;

        const Rtti::Type* candidates[kMaxTypeCandidates];
        uint32_t candidateCount = 0;
        for (const Rtti::Type& type : Rtti::TypeRegistry::GetTypes())
        {
            if (festd::to_underlying(type.m_flags & Rtti::TypeFlags::kSynthesized))
                continue;

            const bool matches =
                name == festd::string_view{ GetShortTypeName(type) } || name == festd::string_view{ GetUnqualifiedName(type) };
            if (!matches || !isAccepted(type))
                continue;

            if (candidateCount < kMaxTypeCandidates)
                candidates[candidateCount] = &type;

            ++candidateCount;
        }

        if (candidateCount == 1)
            return candidates[0];

        if (candidateCount == 0)
        {
            error = Fmt::Format("unknown {} '{}'", filter.m_kind, name);
            return nullptr;
        }

        festd::string names;
        for (uint32_t index = 0; index < Math::Min(candidateCount, kMaxTypeCandidates); ++index)
        {
            if (!names.empty())
                names += ", ";

            AppendAscii(names, candidates[index]->m_qualifiedName);
        }

        error = Fmt::Format("'{}' names {} {}s; use one of {}", name, candidateCount, filter.m_kind, names);
        return nullptr;
    }


    void Push(lua_State* state, const Rtti::Type& type, const void* value)
    {
        if (PushMathType(state, type, value))
            return;

        switch (type.m_shape)
        {
        case Rtti::TypeShape::kScalar:
            PushScalar(state, type, value);
            return;

        case Rtti::TypeShape::kEnum:
            PushEnum(state, type, value);
            return;

        case Rtti::TypeShape::kString:
            {
                const std::string_view text = type.TryGetShape<Rtti::StringShape>()->m_get(value);
                lua_pushlstring(state, text.data(), text.size());
                return;
            }

        case Rtti::TypeShape::kHandle:
            PushUuid(state, type.TryGetShape<Rtti::HandleShape>()->m_get(value));
            return;

        case Rtti::TypeShape::kFixedArray:
            {
                const auto& shape = *type.TryGetShape<Rtti::FixedArrayShape>();
                lua_createtable(state, static_cast<int32_t>(shape.m_count), 0);
                for (uint32_t index = 0; index < shape.m_count; ++index)
                {
                    Push(state, *shape.m_element, static_cast<const std::byte*>(value) + index * shape.m_stride);
                    lua_rawseti(state, -2, static_cast<int32_t>(index + 1));
                }

                return;
            }

        case Rtti::TypeShape::kSequence:
            {
                const auto& shape = *type.TryGetShape<Rtti::SequenceShape>();
                const uint32_t size = shape.m_size(value);
                lua_createtable(state, static_cast<int32_t>(size), 0);
                for (uint32_t index = 0; index < size; ++index)
                {
                    Push(state, *shape.m_element, shape.m_at(const_cast<void*>(value), index));
                    lua_rawseti(state, -2, static_cast<int32_t>(index + 1));
                }

                return;
            }

        case Rtti::TypeShape::kVariant:
            {
                const auto& shape = *type.TryGetShape<Rtti::VariantShape>();
                const Rtti::Type& alternative = *shape.m_alternatives[shape.m_index(value)];
                PushTyped(state, alternative, shape.m_get(const_cast<void*>(value)));
                return;
            }

        case Rtti::TypeShape::kDynamic:
            {
                const auto& shape = *type.TryGetShape<Rtti::DynamicShape>();
                const Rtti::Type* held = shape.m_type(value);
                if (held == nullptr)
                    lua_pushnil(state);
                else
                    PushTyped(state, *held, shape.m_value(const_cast<void*>(value)));

                return;
            }

        case Rtti::TypeShape::kStruct:
            if (!IsOpaque(type))
            {
                PushStruct(state, type, value);
                return;
            }

            break;

        case Rtti::TypeShape::kOpaque:
            break;
        }

        const festd::fixed_string text = Fmt::FixedFormat("<{}>", type.m_name);
        lua_pushlstring(state, text.data(), text.size());
    }


    void PushAny(lua_State* state, const Rtti::Any& value)
    {
        if (!value.HasValue())
        {
            lua_pushnil(state);
            return;
        }

        Push(state, *value.GetType(), value.GetValue());
    }


    bool Read(lua_State* state, const int32_t index, const Rtti::Type& type, void* value, festd::string& error)
    {
        Reader reader;
        reader.m_state = state;
        reader.m_error = &error;
        return reader.Read(lua_absindex(state, index), type, value);
    }


    bool ParseUuid(const festd::string_view text, Uuid& result)
    {
        return TryParseUuidText(text, result);
    }


    bool ReadUuid(lua_State* state, const int32_t index, Uuid& result, festd::string& error)
    {
        const int32_t type = lua_type(state, index);
        if (type == LUA_TNIL)
        {
            result = Uuid::kNull;
            return true;
        }

        festd::string_view text;
        if (ToStringView(state, index, text))
        {
            if (TryParseUuidText(text, result))
                return true;

            festd::string typeError;
            if (const Rtti::Type* found = FindType(text, typeError))
            {
                result = found->m_id;
                return true;
            }

            error = Fmt::Format("'{}' is neither a UUID nor a type name", text);
            return false;
        }

        if (type == LUA_TTABLE || type == LUA_TUSERDATA)
        {
            lua_getfield(state, index, "uuid");
            const bool hasUuid = ToStringView(state, -1, text) && TryParseUuidText(text, result);
            lua_pop(state, 1);
            if (hasUuid)
                return true;
        }

        error = Fmt::Format("expected a UUID string or a value with a 'uuid' field, got {}", luaL_typename(state, index));
        return false;
    }


    void PushQuaternion(lua_State* state, const Quaternion value)
    {
        auto* components = static_cast<float*>(lua_newuserdatataggedwithmetatable(state, sizeof(float) * 4, kQuaternionTag));
        components[0] = value.x;
        components[1] = value.y;
        components[2] = value.z;
        components[3] = value.w;
    }


    bool ToQuaternion(lua_State* state, const int32_t index, Quaternion& result)
    {
        const auto* components = static_cast<const float*>(lua_touserdatatagged(state, index, kQuaternionTag));
        if (components == nullptr)
            return false;

        result = Quaternion(components[0], components[1], components[2], components[3]);
        return true;
    }


    void AppendTypeAnnotation(const Rtti::Type& type, festd::string& result, const uint32_t depth)
    {
        if (AppendMathAnnotation(type, result))
            return;

        switch (type.m_shape)
        {
        case Rtti::TypeShape::kScalar:
            result += type.TryGetShape<Rtti::ScalarShape>()->m_kind == Rtti::ScalarKind::kBool ? "boolean" : "number";
            return;

        case Rtti::TypeShape::kEnum:
            {
                if (type.m_enumNames.empty() || type.m_enumNames.size() > kMaxEnumAnnotationValues)
                {
                    result += "string";
                    return;
                }

                for (uint32_t index = 0; index < type.m_enumNames.size(); ++index)
                {
                    const festd::ascii_view name = GetEnumScriptName(type.m_enumNames[index]);
                    result += index == 0 ? "\"" : " | \"";
                    AppendAscii(result, name);
                    result += "\"";
                }

                return;
            }

        case Rtti::TypeShape::kString:
            result += "string";
            return;

        case Rtti::TypeShape::kHandle:
            result += "Handle";
            return;

        case Rtti::TypeShape::kFixedArray:
        case Rtti::TypeShape::kSequence:
            result += "{ ";
            AppendTypeAnnotation(*Rtti::GetElementType(type), result, depth + 1);
            result += " }";
            return;

        case Rtti::TypeShape::kVariant:
        case Rtti::TypeShape::kDynamic:
            result += "{ [string]: any }";
            return;

        case Rtti::TypeShape::kStruct:
            {
                if (IsOpaque(type))
                    break;

                if (depth > kMaxAnnotationDepth)
                {
                    result += "{ [string]: any }";
                    return;
                }

                bool isFirst = true;
                result += "{";
                AppendStructAnnotation(type, result, depth, isFirst);
                result += isFirst ? "}" : " }";
                return;
            }

        case Rtti::TypeShape::kOpaque:
            break;
        }

        result += "any";
    }
} // namespace FE::Scripting
