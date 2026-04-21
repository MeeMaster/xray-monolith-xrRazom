#pragma once
// Include after pch_script.h — needs full Lua headers for lua_getglobal etc.

// Push args first, then call fn by name.  Handles not-found and pcall errors.
inline bool xrr_lua_call_safe(lua_State* L, const char* fn, int nargs)
{
    lua_getglobal(L, fn);
    if (!lua_isfunction(L, -1))
    {
        lua_pop(L, 1 + nargs);
        return false;
    }
    lua_insert(L, -(nargs + 1));
    if (lua_pcall(L, nargs, 0, 0) != 0)
    {
        Msg("[xrRazom] Lua error in %s: %s", fn, lua_tostring(L, -1));
        lua_pop(L, 1);
        return false;
    }
    return true;
}
