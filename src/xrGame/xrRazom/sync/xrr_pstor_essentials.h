#pragma once

// Actor-pstor ESSENTIALS classifier — the ownership allowlist
// (docs/plans/xrr_actor_pstor_ownership.md §2–§4). A pstor key replicates
// host→peer iff the host owns it: task-ltx ids (+ _fetch/_fetch_count
// derivatives), *_target_id, and the audited base-game literals and families.
// Everything else is per-player and stays off the join snapshot.
//
// Must answer identically on host and peer (§4.2). Its only input is the task
// ltx set — a data file both machines must already share for tasks to resolve
// at all; every other rule is compiled in.
namespace XrrPstorEssentials
{
    // True iff the key is host-owned. Lazily opens the task ltx on the first
    // call — every caller runs with a loaded FS.
    bool is_essential(const char* key, size_t len);

    // True iff the key (or its _fetch/_fetch_count base) names a task-ltx
    // section — the dual-writer class that merge-applies (§6).
    bool is_task_id_key(const char* key, size_t len);

    // Length of the key with a _fetch/_fetch_count suffix stripped (== len
    // when no suffix) — the task id the live-task registry knows.
    size_t task_id_base_len(const char* key, size_t len);

    // True iff the key is a task-id key (or derivative) of a peer-local task
    // (_G.xrr_local_tasks). The join emission excludes these exactly as
    // JOIN_TASK_BULK does — a personal task never leaves its machine.
    bool is_local_task_key(const char* key, size_t len);

    // Drop the session cache. Called from XrrNetManager::end_session.
    void reset();
}
