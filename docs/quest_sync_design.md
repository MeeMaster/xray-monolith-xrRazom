# Quest Sync Design — xrRazom

## Design Principles

- **Shared journal**: both host and peer see the same active tasks.
- **Any player's actions count**: either player can accept, advance, or complete quests.
- **Both players get rewards**: money, items, goodwill replicated to all.

---

## Vanilla Quest System Overview

### Task lifecycle (`task_manager.script` / `task_objects.script`)

```
NPC dialog → generate_available_tasks(npc) → player picks → give_task(task_id, giver_id)
    ↓
CGeneralTask created in task_info[task_id]
    ↓
check_task(tm) called every ~1s by task_manager:update()
    ↓
Evaluates condlists: stage, current_target, last_check_task
    ↓
last_check_task == "complete" or "fail" → task_callback(tsk, state) → remove
```

### Two completion paths (critical distinction)

| Path | Trigger | Mechanism |
|------|---------|-----------|
| **Condlist** | `check_task` evaluates condlist → `last_check_task = "complete"` | Fires `task_callback`. Does NOT call `set_task_completed`. |
| **Forced** | Code calls `set_task_completed(task_id)` | Sets `forced_status = "complete"`. Next `check_task` tick sees it and fires `task_callback`. |

**Key insight**: `set_task_completed` is NOT always called. Many tasks complete via condlist alone (e.g., info-portion gates, distance checks). The DRX storyline meet tasks complete via condlist after the blocking info portion is disabled in dialog.

### Task functors

`task_status_functor` / `task_functor` are stored as string names in task LTX:
```ini
status_functor = actor_has_fetch_item
condlist = {+info_portion_name} complete
```

These run inside `check_task` to determine stage/target/status.

### Info portions as gates

Many tasks use info portions as blocking gates:
- `give_info("drx_sl_meet_honcho_bar")` — blocks the meet task condlist from evaluating to "complete"
- Dialog action calls `disable_info("drx_sl_meet_honcho_bar")` — removes gate, condlist completes next tick

---

## DRX Storyline Specifics

### Task types and ID patterns

| Type | Pattern | Example |
|------|---------|---------|
| Start game | `drx_sl_<honcho>_start_game_<N>` | `drx_sl_bar_dolg_general_petrenko_stalker_start_game_1` |
| Meet | `drx_sl_<honcho>_meet_task_<N>` | `drx_sl_bar_dolg_general_petrenko_stalker_meet_task_1` |
| Mission | `drx_sl_<honcho>_task_<N>` | `drx_sl_bar_dolg_general_petrenko_stalker_task_4` |
| Faction change | `drx_sl_<honcho>_cf_task_<N>` | `drx_sl_bar_dolg_general_petrenko_stalker_cf_task_1` |
| Endgame | `drx_sl_find_wish_granter` | (unique) |

### Blocking info portions

| Info portion | Blocks | Removed by |
|-------------|--------|------------|
| `drx_sl_start_game_<honcho>` | start_game task auto-completion | `drx_sl_meet_random_honcho()` xr_effects |
| `drx_sl_meet_honcho_<honcho>` | meet task completion | `drx_sl_give_sl_task()` dialog action |
| `drx_sl_on_find_wish_granter` | endgame task completion | endgame dialog |

### Critical pstor variables

| Variable | Purpose |
|----------|---------|
| `drx_sl_current_honcho` | Active NPC tracker ID (e.g., `bar_dolg_general_petrenko_stalker`) |
| `drx_sl_current_task` | Active DRX task ID |
| `drx_sl_current_task_number` | Sequential task counter |
| `drx_sl_total_task_number` | Total tasks for current honcho |
| `drx_sl_task_giver_<id>` | Per-NPC task count (prevents giving same NPC twice) |

### Chain progression flow

```
1. on_game_start → drx_sl_setup_questlines() gives start_game_<honcho> info
2. start_game task auto-completes (condlist checks story_mode_disabled absent)
3. drx_sl_meet_random_honcho() fires → gives drx_sl_meet_honcho_<honcho>
   → starts meet_task_1
4. Player travels to honcho, dialog: "I've come to see you"
5. Dialog action: drx_sl_give_sl_task() → disable_info(drx_sl_meet_honcho_<honcho>)
6. Next check_task tick: condlist sees info gone → complete
7. task_callback fires → chain advances to next task/meet
```

---

## Shadow NPC System (Quest Target Anchors)

### Problem

Peer's alife is crippled (smart-terrain respawn NOPed). Quest targets may be off-level or non-existent in peer's alife. Map spots need a valid `se_object.id` to anchor to.

### Solution: shadow spawns

`xrr_create_shadow_npc(section, x, y, z, lvid, gvid)` creates a peer-local alife object as a map-spot anchor. Key properties:

- **Peer-local only** — host never knows about it
- **Bypasses alife_create block** — uses `_G.xrr_alife_create_orig` (saved by `xrr_patch_client`)
- **Deduped by key** = `section@floor(x),floor(y),floor(z)` in `_G.xrr_shadow_dedup`
- **Cannot be released via `alife_release_client`** — that delegates to host which doesn't have the entity. Must use `alife():release(se, true)` directly.

### Resolution chain (`xrr_resolve_task_anchor`)

```
1. XrrMirrors():ClientId(host_target_id) — mirror exists? use it
2. alife_object(host_target_id) — raw ID exists locally? use it
3. shadow_section provided? → xrr_create_shadow_npc
4. nil — no anchor available
```

### Shadow cleanup triggers

| Trigger | When | Logic |
|---------|------|-------|
| Level transition | `OnLoadLevel` | Release shadows on destination level |
| Post-join sweep | 2s after `OnJoinPreComplete` | Release same-level shadows (mirrors now available) |
| Session cleanup | `xrr_session_cleanup` | Clear `_G.xrr_shadow_dedup` table |

**Critical**: shadows on the current level are always redundant — the mirror system handles on-level NPCs. Off-level shadows remain valid (no mirror will arrive for them).

---

## Tricky Scenarios & Pitfalls

### 1. Condlist completion doesn't call `set_task_completed`

**Trap**: assuming `set_task_completed` is the only completion path.
**Fix**: `task_callback` patch detects ALL completions (both forced and condlist) and sends `SendForcedTaskState`. Guard with `if not rtask.forced_status` to avoid double-send for explicit forced completions.

### 2. Dialog options persist after task completion on peer

**Trap**: host completes a dialog-gated task (disables blocking info), peer still has the info portion → dialog still shows.
**Fix**: `xrr_drx_on_task_complete(task_id)` in peer's `OnForcedTaskState` handler disables the matching blocking info portion locally.

### 3. Shadow NPCs can't be released via host delegation

**Trap**: `alife_release_client` on peer sends `RequestEntityDespawn` to host. Host doesn't have the entity → silent no-op.
**Fix**: dedicated `release_shadow()` helper uses `alife():release(se, true)` directly (peer-local operation).

### 4. Join bulk ordering: tasks arrive before mirrors

**Trap**: `OnJoinTask` fires in Phase A, mirrors arrive in Phase B. Shadow created for on-level NPC because mirror not registered yet.
**Fix**: deferred sweep 2s after `OnJoinPreComplete` releases same-level shadows. Task target re-resolves to mirror on next `check_task` tick.

### 5. `story_mode_disabled` info portion on peer

**Trap**: MCM defaults + join info sync gives peer `story_mode_disabled`. DRX condlists see it → block storyline.
**Fix (retired)**: a join-time strip (`xrr_reconstruct_drx_state()` at `OnJoinPreComplete`) removed it when the peer had a pending faction. Once the join flow stopped writing `new_game_faction` (peer runs no vanilla character setup), the only source of `story_mode_disabled` on the peer became the host's own join bulk — so the strip only ever fired on freeplay/warfare hosts, and the bidirectional disable sync echoed the strip onto the host's save (spurious DRX honcho PDA news + psi gates re-armed). The strip is deleted with no replacement; do not reintroduce a pre-emptive join strip.

### 6. Pstor variables not reaching peer

**Trap**: host progresses DRX chain (new honcho, new task number). These are pstor writes, not task state changes. Peer's pstor doesn't update automatically.
**Fix**: `xrr_drx_task_received(task_id)` called on every task reception path (OnPlayerTask, OnJoinTask, OnTaskSyncWith). Extracts honcho/task info from task_id pattern and writes to peer's pstor.

### 7. `alife_create` vs `alife_create_client`

**Trap**: `alife_create_client` doesn't exist as a global. Stashed reference used it (STogether convention).
**Reality**: vanilla Anomaly uses `alife_create()`. xrr_patch_client blocks it on peer → use `_G.xrr_alife_create_orig` for peer-local spawns.

### 8. Fetch item tracking across players

**Trap**: host's `actor_has_fetch_item` only checks host's inventory. Peer's items don't count.
**Fix (current)**: the host reads party fetch counts straight from `peer_db` via `XrrAlife():PartyItemCount(section)` — `peer_db` already mirrors every peer's full inventory (unfiltered `PLAYER_INVENTORY` + `INV_ITEM_OP` deltas), so the patched functor just adds host + peer counts. **Superseded (proto ≤27)**: a dedicated `QUEST_FETCH_UPDATE` channel had the peer push a section→count histogram into `_G.xrr_party_items`; retired in proto 28 as a redundant second source of truth.

### 9. Double reward prevention

**Trap**: `task_callback` fires on both host and peer. If both run `give_reward` effects, items/money double.
**Fix**: peer's `give_reward` is NOPed (`if not IIsHost() and IIsConnected() then return end`). Peer receives explicit `QUEST_REWARD` message instead.

### 10. `on_complete` condlist effects on peer

**Trap**: condlist effects like `reward_stash(true)`, `spawn_item_at_pos(x)` run when task engine processes completion. Peer would duplicate spawns/rewards.
**Fix**: peer's `tsk.on_complete = nil` set in `OnForcedTaskState` before vanilla processes it. All reward effects come via `QUEST_REWARD` message or host-only execution.

---

## Wire Protocol Summary

| Message | Direction | Payload |
|---------|-----------|---------|
| `QUEST_LIST_REQUEST` (0x5A) | peer → host | `npc_host_id: u32` |
| `QUEST_LIST_RESPONSE` (0x5B) | host → peer | `npc_host_id: u32`, `blob: bytes` |
| `QUEST_ACCEPT` (0x5C) | peer → host | `task_id: str`, `npc_host_id: u32` |
| `QUEST_SKIP` (0x5D) | peer → host | `npc_host_id: u32` |
| `QUEST_REWARD` (0x5E) | host → all | `task_id: str`, `money: s32`, `items_blob: str`, `gw_blob: str` |
| ~~`QUEST_FETCH_UPDATE`~~ (retired proto 28) | — | replaced by host-side `XrrAlife():PartyItemCount()` read over `peer_db` |
| `FORCED_TASK` (existing) | both → all | `netid: u64`, `task_id: str`, `state: u8` |

State codes for FORCED_TASK: `1` = fail, `2` = complete.
