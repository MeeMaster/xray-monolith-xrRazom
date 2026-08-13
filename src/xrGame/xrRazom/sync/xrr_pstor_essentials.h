#pragma once

struct lua_State;

// Actor-pstor ESSENTIALS classifier — the ownership allowlist
// (docs/plans/xrr_actor_pstor_ownership.md §2–§4). A pstor key replicates
// host→peer iff the host owns it: task-ltx ids (+ _fetch/_fetch_count
// derivatives), *_target_id, the audited literals, and the declarative
// extension table (xrr_pstor_essentials.script). Everything else is
// per-player and stays off the join snapshot.
//
// Must answer identically on host and peer (§4.2): both inputs — the task ltx
// set and the extension table — are script-side files covered by the HELLO
// config fingerprint.
namespace XrrPstorEssentials
{
    // True iff the key is host-owned. Lazily builds the session cache (task
    // ltx CInifile + extension table read) on the first call — every caller
    // runs with a live VM and a loaded FS.
    bool is_essential(const char* key, size_t len, lua_State* L);

    // True iff the key (or its _fetch/_fetch_count base) names a task-ltx
    // section — the dual-writer class that merge-applies (§6).
    bool is_task_id_key(const char* key, size_t len, lua_State* L);

    // Length of the key with a _fetch/_fetch_count suffix stripped (== len
    // when no suffix) — the task id the live-task registry knows.
    size_t task_id_base_len(const char* key, size_t len);

    // True iff the key is a task-id key (or derivative) of a peer-local task
    // (_G.xrr_local_tasks). The join emission excludes these exactly as
    // JOIN_TASK_BULK does — a personal task never leaves its machine.
    bool is_local_task_key(const char* key, size_t len, lua_State* L);

    // Live read of xrr_pstor_essentials.dump_dropped — the §4.4 verbose
    // toggle for the join emission's dropped-key list.
    bool dump_dropped(lua_State* L);

    // Drop the session cache. Called from XrrNetManager::end_session.
    void reset();
}
