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
//
// The cache is process-lifetime, warmed on the main thread from
// xrr_handshake_log_identity before the GNS poll thread exists — the poll
// thread reads sections_crc() at HELLO send, and the task ltx cannot change
// while the process runs, so there is deliberately no reset.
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

    // CRC32 over the merged task-ltx section names — the id universe rule 1
    // classifies against. Sent in HELLO (xrr_net_handshake.cpp) alongside the
    // pSettings config fingerprint, which does not cover task_manager.ltx and
    // its tm_*/mod_task_manager_* overlays: without this, a task-ltx-only mod
    // mismatch passes the handshake and is_essential silently disagrees across
    // machines. 0 when the task ltx is missing on this machine (0==0 matches
    // a peer in the same state instead of false-flagging).
    u32 sections_crc();
}
