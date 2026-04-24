#pragma once
// Include after pch_script.h — needs full Lua headers for lua_getglobal etc.

// Call the function already on top of the stack (below its arguments).
//   nargs    — number of argument values already pushed above the function
//   nresults — number of return values Lua will push after the call
//   ctx      — optional label printed with the error message (may be nullptr)
// Returns true on success; on failure pops the error string and returns false.
// The msgh (message handler) slot is always 0 — we never use custom handlers.
inline bool xrr_lua_pcall(lua_State* L, int nargs, int nresults, const char* ctx = nullptr)
{
    if (lua_pcall(L, nargs, nresults, 0) == 0) return true;
    if (ctx) Msg("[xrRazom] %s: %s", ctx, lua_tostring(L, -1));
    lua_pop(L, 1);
    return false;
}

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
