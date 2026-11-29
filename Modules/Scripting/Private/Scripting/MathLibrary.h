#pragma once

struct lua_State;

namespace FE::Scripting
{
    //! @brief Register vec, quat and euler, and the metatable of quat userdata.
    void RegisterMathLibrary(lua_State* state);
} // namespace FE::Scripting
