# Task Target Sync — host-authoritative `current_target` with shadow-spawn fallback

Shipped 2026-05-01 on `player_sync_improvements`.

## Problem

Storyline tasks (e.g. `drx_sl_bar_visitors_stalker_mechanic_meet_task_1` — "Meet with Mangun") rendered the navigation marker at the wrong location on peers, or didn't render at all.

Two compounding causes:

1. **JOIN_TASK_BULK shipped only `task_id + giver_id + stage`.** Peer's `CGeneralTask:__init` re-resolved the target via `task_functor.target_condlist` → `get_story_object_id(target_name)` against its **own independent alife**. Host's save-loaded alife and peer's fresh-game alife had assigned different slots to the same `story_id` (host's offline simulation accumulated events that shifted slots; peer's was pristine), so the two sides arrived at different alife ids for the same story name.

2. **Peer's alife is heavily suppressed** (see [`xrr_patch_client.script`](../xrRazom/gamedata/scripts/xrr_patch_client.script)): `alife():create` blocked, smart-terrain `:try_respawn`/`:update` NOPed, `stop_respawns = true`. Most DRX storyline cast use `$spawn = "respawn\..."` which is triggered by smart-terrain activation — and those smart terrains never activate on peer. So Mangun (and peers like him) **never exists in peer's alife**, regardless of where the actor goes. `get_story_object_id` returns `nil` → no slot → no marker.

## Solution

Two-layer fix:

1. **Authoritative target sync.** Host ships its own resolved `current_target` (alife srv id) per task in JOIN_TASK_BULK and TASK_UPDATE. Peer stores it in `_G.xrr_synced_task_targets[task_id]`. Every entry of `task_functor` is wrapped so `field == "target"` lookups return the override, locking against `_orig_check_task`'s per-tick re-resolution (which previously caused a "task updated" news spam loop).

2. **Shadow-spawn anchor.** When peer's alife has nothing at host's target id (the suppressed-respawn case), host also ships the target's `section`, `position`, `level_vertex_id`, `game_vertex_id`. Peer calls the original `alife():create` (saved before the override-block at [`xrr_patch_client.script:25`](../xrRazom/gamedata/scripts/xrr_patch_client.script#L25)) to create an offline anchor. The marker pins to this shadow's local id. The shadow is offline-only — it has no AI, never updates, just exists as a position holder for the map spot.

## Wire format

### JOIN_TASK_BULK entry — extended

| field | type | notes |
|-------|------|-------|
| task_id | str | unchanged |
| giver_id | u32 | unchanged |
| stage | u16 | unchanged |
| target_id | u32 | host's `current_target`; 0 = no target |
| shadow_section | str | "" if target alife not found on host |
| shadow_x, y, z | f32 × 3 | host's `o_Position` |
| shadow_lvid | u32 | `m_tNodeID` |
| shadow_gvid | u16 | `m_tGraphID` |

### TASK_UPDATE — extended

Same six new fields appended after the existing `state` byte. The 4th Lua arg slot (formerly STogether's `task_mid`, hard-zeroed) now carries `target_id`. Lua `OnPlayerTask` arity is now 12.

## Components

### Host side

- [`xrr_join_sync.cpp tasks()`](../src/xrGame/xrRazom/sync/xrr_join_sync.cpp) — pulls `current_target` from each `task_info` entry and calls `XrrJoinSync::write_task_shadow_meta`.
- [`xrr_net_manager_send.cpp rpc_get_task`](../src/xrGame/xrRazom/net/xrr_net_manager_send.cpp) — same helper, runtime delta.
- [`XrrJoinSync::write_task_shadow_meta`](../src/xrGame/xrRazom/sync/xrr_join_sync.cpp) — shared helper that resolves `target_id → CSE_ALifeDynamicObject` via `ai().get_alife()->objects().object(id, true)` and writes the 6 fields, with empty section + zeros if not found.
- [`xrr_patch_tasks.script broadcast_task`](../xrRazom/gamedata/scripts/xrr_patch_tasks.script) — passes `tma.current_target or 0` to `OnIGetTask`.

### Peer side

- [`xrr_rpc_join.cpp handle_join_task_bulk`](../src/xrGame/xrRazom/net/xrr_rpc_join.cpp) — reads 6 new fields, pushes 10 args to `OnJoinTask`.
- [`xrr_net_rpc.cpp handle_task_update`](../src/xrGame/xrRazom/net/xrr_net_rpc.cpp) — reads 6 new fields, pushes 12 args to `OnPlayerTask`.
- [`xrr_net_client.script xrr_create_shadow_npc`](../xrRazom/gamedata/scripts/xrr_net_client.script) — module-level helper. `pcall`s `_G.xrr_alife_create_orig` (the saved bound method) with section + position + vids. Deduped by `section@x,y,z` (rounded ints) in `_G.xrr_shadow_dedup` so rejoins don't accumulate.
- [`xrr_net_client.script OnJoinTask` / `OnPlayerTask`](../xrRazom/gamedata/scripts/xrr_net_client.script) — anchor resolution: prefer host's id if `alife_object` resolves, else shadow-spawn. Stores anchor in `_G.xrr_synced_task_targets[task_id]`.
- [`xrr_patch_tasks.script wrap_task_functors`](../xrRazom/gamedata/scripts/xrr_patch_tasks.script) — wraps every entry in `task_functor` table at `apply()` time. For `field == "target"` and a non-host context, returns `_G.xrr_synced_task_targets[task_id]` if it resolves on local alife, else falls through to the original functor. Universal — works for `target_condlist`, `zat_b29_adv_target`, `surge_task_target`, etc.
- [`xrr_patch_client.script apply()`](../xrRazom/gamedata/scripts/xrr_patch_client.script) — saves `alife().create` into `_G.xrr_alife_create_orig` **before** the override is installed. The shadow helper bypasses the block via this saved reference.

### Mirror collision handling

When peer travels to a level that has shadows, host's mirror system would deliver the real online entity at the same position. To avoid two visible NPCs:

- [`xrr_net_client.script OnLoadLevel`](../xrRazom/gamedata/scripts/xrr_net_client.script) iterates `_G.xrr_shadow_dedup`, releases (`alife_release_client_id`) every shadow whose `m_game_vertex_id` maps to the level being entered, and drops their `_G.xrr_synced_task_targets` entries.
- The wrap then falls through to the orig functor on next `check_task` tick. After the mirror lands and registers its `story_id`, `get_story_object_id` returns the mirror's local id — the marker re-anchors automatically.

## Diag logs

Gated behind `_G.XrrDebugTasks` (default `nil` / off):

```
[xrRazom][task] OnJoinTask task=... host_target=... anchor=... section=...
[xrRazom][task] OnJoinTask post-give task=... current_target=... spot=...
```

Always-on (rare events):

```
[xrRazom] SyncJoinTasks: task=... target=N            -- per-task on host
[xrRazom][shadow] created section=... id=N pos=...    -- per shadow created
[xrRazom][shadow] released id=N on level=...          -- per shadow on level entry
```

## Known limitations / TODOs

- **Task targets without a host-resolved value.** If host's `target_functor` returns `nil` (condlist branch unmatched), `target_id = 0` ships, no override, peer falls back to local resolution. Same as host's PDA: no marker. Expected behaviour, but worth flagging when a task seems intentionally markerless.

- **Shadow at wrong position when host's NPC has moved.** For mobile NPCs (rare in story tasks), the shadow is anchored at host's `o_Position` snapshot at JOIN time. Subsequent movement on host doesn't update the shadow — the marker stays at the snapshot point. For stationary smart-terrain stalkers (Mangun and most of the storyline cast), this is invisible.

- **Mirror collision on level transition** — the OnLoadLevel release happens at LOAD_LEVEL message receipt, not at the moment the new level is fully online. If timing is off, there could be a brief overlap. Not observed in practice; revisit if reported.

- **TASK_SYNC_WITH (peer-to-peer task state sync) not extended.** The current change covers JOIN_TASK_BULK + TASK_UPDATE only. `TASK_SYNC_WITH` (used in player_manager.cpp:73) still ships only task_id/giver/stage. Low-priority — used for multi-peer scenarios not yet exercised.

- **Wire format breaking change.** Old-format peers can't read new packets. Build + deploy hosts and peers together (build.ps1 already does both).

## Test status

Validated 2026-05-01 with "Meet with Mangun" task: marker now appears at host's Bar position on peer (Bar `bar_visitors` smart terrain inert on peer; shadow created at host's reported coords; navigation arrow works). Pre-existing bug on this task confirmed against pre-change baseline.

Pending:
- Other storyline meet tasks across factions (Petrenko / Lukash / Sakharov / etc.).
- Save-load on host between joins to verify shadow dedup.
- Peer disconnect+reconnect flow (full coverage waiting on level-transition sync, per [XRR-TODO(level-transition-sync)](../xrRazom/gamedata/scripts/xrr_net_client.script)).
