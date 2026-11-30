#pragma once
#include <Core/Math/Quaternion.h>
#include <Core/RTTI/Any.h>
#include <festd/string.h>

struct lua_State;

namespace FE::Scripting
{
    //! @brief A Luau string as a UTF-8 view, valid while the value stays on the stack; false for other values and invalid UTF-8.
    bool ToStringView(lua_State* state, int32_t index, festd::string_view& result);

    //! @brief Script name of a reflected field: without "m_" and with a lowercase first letter, e.g. "castShadows".
    festd::ascii_view GetFieldName(festd::ascii_view fieldName, festd::span<char> buffer);

    //! @brief Short script name of a type: the last part of its qualified name without a Component, Service or Settings
    //! suffix, e.g. "Transform" for FE::GameFramework::TransformComponent.
    festd::ascii_view GetShortTypeName(const Rtti::Type& type);

    //! @brief Restricts FindType to some types, e.g. the components registered in a world.
    struct TypeFilter final
    {
        bool (*m_accept)(const Rtti::Type& type, const void* userData) = nullptr;
        const void* m_userData = nullptr;
        //! What the accepted types are, for messages, e.g. "component".
        festd::ascii_view m_kind = "type";
    };


    //! @brief Find a type by qualified name, unqualified name or short name; reports ambiguous names with the candidates.
    const Rtti::Type* FindType(festd::string_view name, festd::string& error, const TypeFilter& filter = {});

    //! @brief Push a reflected value.
    //!
    //! Scalars become numbers or booleans, enums the names of their values without the "k" prefix, strings strings,
    //! handles UUID strings, Vector3 the native vector type, Quaternion a quat userdata, structs tables keyed by field
    //! script names, sequences and fixed arrays arrays, and variants and dynamic values their value; struct values of
    //! variants and dynamic values carry their type name in a "type" field.
    void Push(lua_State* state, const Rtti::Type& type, const void* value);

    //! @brief Push the value of an Any, or nil when it is empty.
    void PushAny(lua_State* state, const Rtti::Any& value);

    //! @brief Write a Luau value into an initialized value of a reflected type.
    //!
    //! Tables update only the fields they name, so other fields keep their values. Enums accept their value names with or
    //! without the "k" prefix, their display names and numbers; handles a UUID string, a type name or a value with a
    //! "uuid" field; quaternions a quat, Euler angles in degrees as a vector, or a table of x, y, z and w.
    //!
    //! @return False with a message that names the path of the value that did not convert.
    bool Read(lua_State* state, int32_t index, const Rtti::Type& type, void* value, festd::string& error);

    //! @brief Parse a UUID string such as "2f4a9c1e-7b3d-4e8a-9c1f-5d6e7a8b9c01"; false for other text.
    bool ParseUuid(festd::string_view text, Uuid& result);

    //! @brief Read a UUID from a UUID string, a type name or a value with a "uuid" field.
    bool ReadUuid(lua_State* state, int32_t index, Uuid& result, festd::string& error);

    void PushQuaternion(lua_State* state, Quaternion value);
    [[nodiscard]] bool ToQuaternion(lua_State* state, int32_t index, Quaternion& result);

    //! @brief Luau type annotation of a reflected type for declaration files, e.g. "{ translation: vector? }".
    //!
    //! Handles are written as "Handle", which the declaration file defines.
    void AppendTypeAnnotation(const Rtti::Type& type, festd::string& result, uint32_t depth = 0);
} // namespace FE::Scripting
