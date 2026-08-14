#include "stdafx.h"
#include "xrr_pstor_essentials.h"
#include "xrr_join_sync.h"   // XrrJoinSync::xrr_task_is_local
#include <cstring>

namespace
{

CInifile* s_task_ini      = nullptr;
bool      s_ready         = false;
u32       s_sections_crc  = 0;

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

void ensure_ready()
{
    if (s_ready) return;
    s_ready = true;

    // Same file the Lua side opens (ini_file "misc\task\task_manager.ltx"):
    // task ids are its sections, tm_*.ltx arrive through its #includes.
    string_path fname;
    FS.update_path(fname, "$game_config$", "misc\\task\\task_manager.ltx");
    if (FS.exist(fname))
        s_task_ini = xr_new<CInifile>(fname, TRUE);

    // Section names only — is_essential only ever calls section_exist, never
    // reads a value. sections() is already sorted by name (Xr_ini.cpp
    // InsertIntoDATA runs unconditionally at the end of every CInifile::Load,
    // not just the root pSettings load), so hashing in that order matches
    // across machines the same way xrr_local_config_fingerprint's walk does.
    if (s_task_ini)
    {
        for (const CInifile::Sect& sect : s_task_ini->sections())
        {
            pcstr sn = sect.Name.c_str();
            if (sn)
                s_sections_crc = crc32(sn, (u32)xr_strlen(sn), s_sections_crc);
        }
    }

    Msg("[xrRazom][PstorEssentials] classifier ready: task ltx %s (sections crc %08x)",
        s_task_ini ? "loaded" : "MISSING", s_sections_crc);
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

// Rule 4: host-owned key families. Both are base Anomaly 1.5.3 despite the
// author prefix — `drx_sl_*` is the storyline cursor axr_task_manager writes,
// `drx_df_*_relations` the dynamic faction matrix game_relations persists in
// the actor pstor. Half the essentials channel on a live save rides these
// (stage-0 results appendix A), so they are compiled in, not data.
struct Family { const char* prefix; const char* suffix; };

const Family ESSENTIAL_FAMILIES[] = {
    { "drx_sl_", nullptr },
    { "drx_df_", "_relations" },
};

bool family_matches(const Family& f, const char* k, size_t n)
{
    const size_t pn = std::strlen(f.prefix);
    const size_t sn = f.suffix ? std::strlen(f.suffix) : 0;
    if (n < pn + sn) return false;
    if (std::memcmp(k, f.prefix, pn) != 0) return false;
    return sn == 0 || ends_with(k, n, f.suffix, sn);
}

} // namespace

namespace XrrPstorEssentials
{

bool is_essential(const char* key, size_t len)
{
    ensure_ready();

    // Rule 1: task-id keys — the task database is the shared source of truth.
    if (task_ltx_has(key, task_base_len(key, len))) return true;

    // Rule 2: host-rolled story-task target references.
    if (ends_with(key, len, "_target_id", 10)) return true;

    // Rule 3: audited literals.
    for (const char* lit : ESSENTIAL_LITERALS)
        if (std::strlen(lit) == len && std::memcmp(key, lit, len) == 0) return true;

    // Rule 4: audited families.
    for (const Family& f : ESSENTIAL_FAMILIES)
        if (family_matches(f, key, len)) return true;

    return false;
}

bool is_task_id_key(const char* key, size_t len)
{
    ensure_ready();
    return task_ltx_has(key, task_base_len(key, len));
}

size_t task_id_base_len(const char* key, size_t len)
{
    return task_base_len(key, len);
}

bool is_local_task_key(const char* key, size_t len)
{
    ensure_ready();
    const size_t base_len = task_base_len(key, len);
    if (!task_ltx_has(key, base_len)) return false;
    string256 base;
    const char* b = task_base(key, base_len, base);
    return b && XrrJoinSync::xrr_task_is_local(b);
}

u32 sections_crc()
{
    ensure_ready();
    return s_sections_crc;
}

} // namespace XrrPstorEssentials
