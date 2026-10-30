#pragma once

// Actor-pstor essentials: the allowlist of pstor keys the host owns and replicates
// to peers; every other key is per-player. Must answer identically on host and
// peer, and its one data input is the task ltx both machines share.
namespace XrrPstorEssentials
{
    // A task's pstor keys are task_id + each suffix; "" is the task table itself.
    constexpr const char* TASK_KEY_SUFFIXES[] = { "", "_fetch", "_fetch_count" };

    bool is_essential(const char* key, size_t len);

    // Includes the _fetch / _fetch_count derivatives. On a peer a table value
    // under one of these keys merges; any other value overwrites.
    bool is_task_id_key(const char* key, size_t len);

    // len minus any _fetch / _fetch_count suffix.
    size_t task_id_base_len(const char* key, size_t len);

    // A task-id key of a peer-local task, which never leaves its machine.
    bool is_local_task_key(const char* key, size_t len);

    // Task-ltx section names, sent in HELLO because the config fingerprint does
    // not cover them. 0 when the task ltx is missing.
    u32 sections_crc();
}
