#include "stdafx.h"
#include "pch_script.h"
#include "xrr_pstor_essentials.h"
#include "xrr_join_sync.h"   // XrrJoinSync::xrr_task_is_local
#include <cstring>

namespace
{

struct ExtEntry
{
    xr_string literal;
    xr_string prefix;
    xr_string suffix;
};

CInifile*           s_task_ini = nullptr;
xr_vector<ExtEntry> s_ext;
bool                s_ready = false;

bool ends_with(const char* k, size_t n, const char* suf, size_t suf_n)
{
    return n >= suf_n && std::memcmp(k + n - suf_n, suf, suf_n) == 0;
}

// "<task_id>_fetch" / "<task_id>_fetch_count" are essentials by derivation
// (fetch item/count rolled at task give) — classify by the base task id.
size_t task_base_len(const char* k, size_t n)
{
    if (ends_with(k, n, "_fetch_count", 12)) return n - 12;
    if (ends_with(k, n, "_fetch", 6))        return n - 6;
    return n;
}

// Null-terminate the base into buf for the CInifile / Lua lookups.
const char* task_base(const char* k, size_t base_len, string256& buf)
{
    if (base_len == 0 || base_len >= sizeof(buf)) return nullptr;
    std::memcpy(buf, k, base_len);
    buf[base_len] = 0;
    return buf;
}

bool task_ltx_has(const char* k, size_t base_len)
{
    if (!s_task_ini) return false;
    string256 base;
    const char* b = task_base(k, base_len, base);
    return b && s_task_ini->section_exist(b);
}

bool entry_matches(const ExtEntry& e, const char* k, size_t n)
{
    if (!e.literal.empty())
        return e.literal.size() == n && std::memcmp(k, e.literal.c_str(), n) == 0;
    const size_t pn = e.prefix.size(), sn = e.suffix.size();
    if (pn + sn == 0 || n < pn + sn) return false;
    if (pn && std::memcmp(k, e.prefix.c_str(), pn) != 0) return false;
    if (sn && std::memcmp(k + n - sn, e.suffix.c_str(), sn) != 0) return false;
    return true;
}

void read_ext_field(lua_State* L, int entry_idx, const char* name, xr_string& out)
{
    lua_getfield(L, entry_idx, name);
    if (lua_isstring(L, -1)) out = lua_tostring(L, -1);
    lua_pop(L, 1);
}

// One-direction read of the declarative extension table (§4.3): Lua is a data
// source here, never called back into. The module is guaranteed loaded — the
// axr_main on_game_start scan touches _G[<name>] for every script file.
void read_extension_table(lua_State* L)
{
    lua_getglobal(L, "xrr_pstor_essentials");
    if (!lua_istable(L, -1))
    {
        Msg("![xrRazom][PstorEssentials] xrr_pstor_essentials.script missing — extension table empty");
        lua_pop(L, 1);
        return;
    }
    lua_getfield(L, -1, "keys");
    if (lua_istable(L, -1))
    {
        const int keys_idx = lua_gettop(L);
        for (int i = 1;; ++i)
        {
            lua_rawgeti(L, keys_idx, i);
            if (!lua_istable(L, -1)) { lua_pop(L, 1); break; }
            ExtEntry e;
            read_ext_field(L, lua_gettop(L), "literal", e.literal);
            read_ext_field(L, lua_gettop(L), "prefix",  e.prefix);
            read_ext_field(L, lua_gettop(L), "suffix",  e.suffix);
            if (!e.literal.empty() || !e.prefix.empty() || !e.suffix.empty())
                s_ext.push_back(std::move(e));
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 2);
}

void ensure_ready(lua_State* L)
{
    if (s_ready) return;
    s_ready = true;

    // Same file the Lua side opens (ini_file "misc\task\task_manager.ltx"):
    // task ids are its sections, tm_*.ltx arrive through its #includes.
    string_path fname;
    FS.update_path(fname, "$game_config$", "misc\\task\\task_manager.ltx");
    if (FS.exist(fname))
        s_task_ini = xr_new<CInifile>(fname, TRUE);

    if (L)
        read_extension_table(L);

    Msg("[xrRazom][PstorEssentials] classifier ready: task ltx %s, %u extension entries",
        s_task_ini ? "loaded" : "MISSING", (u32)s_ext.size());
}

// The §3 audit's named singles (essentials set v1 rule 3).
const char* const ESSENTIAL_LITERALS[] = {
    "task_target_anomaly",
    "task_target_anomaly_level",
    "task_target_anomaly_analyzed",
    "warfare_escort_task_smart",
    "base_defense_level",
    "zat_b30_days_cnt",
};

} // namespace

namespace XrrPstorEssentials
{

bool is_essential(const char* key, size_t len, lua_State* L)
{
    ensure_ready(L);

    // Rule 1: task-id keys — the task database is the shared source of truth.
    if (task_ltx_has(key, task_base_len(key, len))) return true;

    // Rule 2: host-rolled story-task target references.
    if (ends_with(key, len, "_target_id", 10)) return true;

    // Rule 3: audited literals.
    for (const char* lit : ESSENTIAL_LITERALS)
        if (std::strlen(lit) == len && std::memcmp(key, lit, len) == 0) return true;

    // Rule 4: the extension table.
    for (const ExtEntry& e : s_ext)
        if (entry_matches(e, key, len)) return true;

    return false;
}

bool is_task_id_key(const char* key, size_t len, lua_State* L)
{
    ensure_ready(L);
    return task_ltx_has(key, task_base_len(key, len));
}

size_t task_id_base_len(const char* key, size_t len)
{
    return task_base_len(key, len);
}

bool is_local_task_key(const char* key, size_t len, lua_State* L)
{
    ensure_ready(L);
    const size_t base_len = task_base_len(key, len);
    if (!task_ltx_has(key, base_len)) return false;
    string256 base;
    const char* b = task_base(key, base_len, base);
    return b && XrrJoinSync::xrr_task_is_local(b);
}

bool dump_dropped(lua_State* L)
{
    if (!L) return false;
    lua_getglobal(L, "xrr_pstor_essentials");
    if (!lua_istable(L, -1)) { lua_pop(L, 1); return false; }
    lua_getfield(L, -1, "dump_dropped");
    const bool v = lua_toboolean(L, -1) != 0;
    lua_pop(L, 2);
    return v;
}

void reset()
{
    xr_delete(s_task_ini);
    s_ext.clear();
    s_ready = false;
}

} // namespace XrrPstorEssentials
