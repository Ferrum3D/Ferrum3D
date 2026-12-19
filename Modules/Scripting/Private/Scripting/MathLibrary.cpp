#include <Scripting/Marshal.h>
#include <Scripting/MathLibrary.h>
#include <Scripting/VM.h>
#include <lua.h>
#include <lualib.h>
#include <stdio.h>

// Errors unwind native frames without running destructors, so the functions here only keep trivial values alive.

namespace FE::Scripting
{
    namespace
    {
        constexpr float kDegreesToRadians = Constants::kPI / 180.0f;


        Quaternion CheckQuaternion(lua_State* state, const int32_t index)
        {
            Quaternion result;
            if (!ToQuaternion(state, index, result))
                luaL_typeerror(state, index, "quat");

            return result;
        }


        Vector3 CheckVector(lua_State* state, const int32_t index)
        {
            const float* components = lua_tovector(state, index);
            if (components == nullptr)
                luaL_typeerror(state, index, "vector");

            return Vector3(components[0], components[1], components[2]);
        }


        void PushVector(lua_State* state, const Vector3 value)
        {
            lua_pushvector(state, value.x, value.y, value.z);
        }


        Vector3 CheckAngles(lua_State* state)
        {
            if (lua_isvector(state, 1))
                return CheckVector(state, 1);

            const auto x = static_cast<float>(luaL_checknumber(state, 1));
            const auto y = static_cast<float>(luaL_checknumber(state, 2));
            const auto z = static_cast<float>(luaL_checknumber(state, 3));
            return Vector3(x, y, z);
        }


        int32_t CreateVector(lua_State* state)
        {
            const auto x = static_cast<float>(luaL_optnumber(state, 1, 0.0));
            const auto y = static_cast<float>(luaL_optnumber(state, 2, 0.0));
            const auto z = static_cast<float>(luaL_optnumber(state, 3, 0.0));
            lua_pushvector(state, x, y, z);
            return 1;
        }


        //! quat() is the identity, quat(axis, degrees) a rotation about an axis, quat(x, y, z, w) the components.
        int32_t CreateQuaternion(lua_State* state)
        {
            if (lua_gettop(state) == 0)
            {
                PushQuaternion(state, Quaternion::kIdentity);
                return 1;
            }

            if (lua_isvector(state, 1))
            {
                const Vector3 axis = Math::Normalize(CheckVector(state, 1));
                const auto degrees = static_cast<float>(luaL_checknumber(state, 2));
                PushQuaternion(state, Quaternion::AxisAngle(axis, degrees * kDegreesToRadians));
                return 1;
            }

            const auto x = static_cast<float>(luaL_checknumber(state, 1));
            const auto y = static_cast<float>(luaL_checknumber(state, 2));
            const auto z = static_cast<float>(luaL_checknumber(state, 3));
            const auto w = static_cast<float>(luaL_checknumber(state, 4));
            PushQuaternion(state, Quaternion(x, y, z, w));
            return 1;
        }


        //! euler(x, y, z) or euler(vector): a rotation from Euler angles in degrees, like the inspector shows them.
        int32_t CreateFromEuler(lua_State* state)
        {
            const Vector3 angles = CheckAngles(state);
            PushQuaternion(state, Math::Normalize(Math::FromEulerYXZ(angles * kDegreesToRadians)));
            return 1;
        }


        int32_t GetEuler(lua_State* state)
        {
            const Quaternion value = CheckQuaternion(state, 1);
            PushVector(state, Math::ToEulerYXZ(value) / kDegreesToRadians);
            return 1;
        }


        int32_t GetInverse(lua_State* state)
        {
            PushQuaternion(state, Math::Invert(CheckQuaternion(state, 1)));
            return 1;
        }


        int32_t GetNormalized(lua_State* state)
        {
            PushQuaternion(state, Math::Normalize(CheckQuaternion(state, 1)));
            return 1;
        }


        int32_t Rotate(lua_State* state)
        {
            const Quaternion rotation = CheckQuaternion(state, 1);
            PushVector(state, Math::Rotate(CheckVector(state, 2), rotation));
            return 1;
        }


        int32_t Index(lua_State* state)
        {
            const Quaternion value = CheckQuaternion(state, 1);
            size_t length = 0;
            const char* key = lua_tolstring(state, 2, &length);
            if (key != nullptr && length == 1)
            {
                switch (key[0])
                {
                case 'x':
                    lua_pushnumber(state, value.x);
                    return 1;
                case 'y':
                    lua_pushnumber(state, value.y);
                    return 1;
                case 'z':
                    lua_pushnumber(state, value.z);
                    return 1;
                case 'w':
                    lua_pushnumber(state, value.w);
                    return 1;
                default:
                    break;
                }
            }

            lua_pushvalue(state, 2);
            lua_rawget(state, lua_upvalueindex(1));
            return 1;
        }


        int32_t NewIndex(lua_State* state)
        {
            luaL_error(state, "quat values cannot be changed; create a new one");
        }


        int32_t Multiply(lua_State* state)
        {
            const Quaternion lhs = CheckQuaternion(state, 1);
            if (lua_isvector(state, 2))
            {
                PushVector(state, Math::Rotate(CheckVector(state, 2), lhs));
                return 1;
            }

            PushQuaternion(state, lhs * CheckQuaternion(state, 2));
            return 1;
        }


        int32_t Equal(lua_State* state)
        {
            Quaternion lhs;
            Quaternion rhs;
            const bool isEqual = ToQuaternion(state, 1, lhs) && ToQuaternion(state, 2, rhs) && lhs.x == rhs.x && lhs.y == rhs.y
                && lhs.z == rhs.z && lhs.w == rhs.w;
            lua_pushboolean(state, isEqual);
            return 1;
        }


        int32_t ToString(lua_State* state)
        {
            const Quaternion value = CheckQuaternion(state, 1);
            const festd::fixed_string text = Fmt::FixedFormat("quat({:g}, {:g}, {:g}, {:g})", value.x, value.y, value.z, value.w);
            lua_pushlstring(state, text.data(), text.size());
            return 1;
        }


        void SetFunction(lua_State* state, const char* name, const lua_CFunction function)
        {
            lua_pushcfunction(state, function, name);
            lua_setfield(state, -2, name);
        }
    } // namespace


    void RegisterMathLibrary(lua_State* state)
    {
        lua_pushcfunction(state, CreateVector, "vec");
        lua_setglobal(state, "vec");
        lua_pushcfunction(state, CreateQuaternion, "quat");
        lua_setglobal(state, "quat");
        lua_pushcfunction(state, CreateFromEuler, "euler");
        lua_setglobal(state, "euler");

        lua_newtable(state);

        lua_newtable(state);
        SetFunction(state, "euler", GetEuler);
        SetFunction(state, "inverse", GetInverse);
        SetFunction(state, "normalized", GetNormalized);
        SetFunction(state, "rotate", Rotate);
        lua_setreadonly(state, -1, true);
        lua_pushcclosure(state, Index, "quat.__index", 1);
        lua_setfield(state, -2, "__index");

        SetFunction(state, "__newindex", NewIndex);
        SetFunction(state, "__mul", Multiply);
        SetFunction(state, "__eq", Equal);
        SetFunction(state, "__tostring", ToString);
        lua_pushstring(state, "quat");
        lua_setfield(state, -2, "__type");
        lua_pushstring(state, "quat");
        lua_setfield(state, -2, "__metatable");
        lua_setreadonly(state, -1, true);
        lua_setuserdatametatable(state, festd::to_underlying(UserdataTag::kQuaternion));
    }
} // namespace FE::Scripting
