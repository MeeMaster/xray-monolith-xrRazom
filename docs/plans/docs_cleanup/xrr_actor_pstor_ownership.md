# Ledger: docs/designs/session/xrr_actor_pstor_ownership.md

Package S, target `docs/guides/session_lifecycle.md`, section "Actor pstor and m_data". Prefix `PS`.
`PP` = `src/xrGame/xrRazom/sync/xrr_peer_pstor.cpp`, `PE` = `sync/xrr_pstor_essentials.cpp`,
`PM` = `sync/xrr_peer_mdata.cpp`, `MS` = `xrRazom/gamedata/scripts/xrr_peer_mdata.script`. Other own-code
paths are relative to `src/xrGame/xrRazom/`.

Boundary: §7c (rotation) is superseded by `docs/designs/peer-authority/xrr_peer_mdata_sweep.md`, which scope
§2 also folds into this guide section. The m_data facts below are checked against the code as it is (the
sweep), but the sweep's own design detail belongs to that doc's ledger.

## 1. Verdict

**FOLD → `guides/session_lifecycle.md` "Actor pstor and m_data"** (confirmed). Stages 0–3 are all built; the
§7c rotation is built-then-replaced (sweep). Nothing in the doc is an unbuilt design except two items that
were never done and are now known gaps, not designs: the §8.2 arena-bridge collapse and §7a's `id_bearing`
annotation (both in §4 below). No TRIM remainder worth a proposed doc.

## 2. Facts to fold

### Ownership classifier (host → peer)
- Allowlist, four rules, identical on both machines: task-ltx section (+ `_fetch` / `_fetch_count`
  derivatives), suffix `_target_id`, six literals, two families `drx_sl_*` and `drx_df_*_relations`.
  `PE` `is_essential`, `ESSENTIAL_LITERALS`, `ESSENTIAL_FAMILIES`; suffixes `TASK_KEY_SUFFIXES`
  (`sync/xrr_pstor_essentials.h`). **[in-guide: Actor pstor and m_data]**
- The task database is `misc\task\task_manager.ltx` (+ its `#include`d `tm_*.ltx`), loaded once into a
  private `CInifile` (`PE` `ensure_ready`); a missing file logs `classifier ready: task ltx MISSING` and
  every rule-1 lookup answers false. **[missing]** (guide only says "its one input is the task ltx").
- The six literals by name: `task_target_anomaly`, `_level`, `_analyzed`, `warfare_escort_task_smart`,
  `base_defense_level`, `zat_b30_days_cnt` (`PE` `ESSENTIAL_LITERALS`). **[missing]** (guide: "audited story
  literals"). One line is enough.
- `drx_sl_*` / `drx_df_*_relations` are base Anomaly (axr_task_manager's storyline cursor,
  game_relations' faction matrix), compiled in, not a mod table (`PE` comment above `Family`).
  **[missing]** — worth one clause: it explains why there is no Lua extension point.
- Task-ltx parity is enforced: `HELLO` carries `XrrPstorEssentials::sections_crc()`
  (`net/xrr_net_handshake.cpp`, write and check). **[in-guide: Connect: the HELLO checks]**
- Host join emission: `XrrJoinSync::actor_pstor` (`sync/xrr_join_sync.cpp`) sends essentials minus
  peer-local task keys (`is_local_task_key`), depth 3, and always logs
  `SyncJoinActorPstor: N essentials (M dropped by ownership filter)`. **[missing]** (the log line and the
  local-task exclusion).
- `xrr_pstor_dump_dropped` (console int 0/1, `console_commands.cpp`; `g_xrr_pstor_dump_dropped` in
  `sync/xrr_join_sync.cpp`) logs the dropped key names — the diagnostic for "a quest broke on the peer".
  **[missing]**
- Task refresh: `TASK_UPDATE` carries the whole task family (`""`, `_fetch`, `_fetch_count`) from the
  host's live pstor (`net/xrr_rpc_pda.cpp` `write_task_pstor_family`), applied before `OnPlayerTask`
  (`apply_task_pstor_family`). **[missing]** (guide says essentials arrive at join only; the rider is the
  one mid-session host→peer pstor path). Non-task essentials (`drx_sl_*` etc.) reach the peer at join only.
  **[missing]**

### Merge-apply of task keys (peer)
- One apply function for all three sites: `xrr_pstor_apply_host_value` (`PP`), called by
  `handle_join_actor_pstor` (`net/xrr_rpc_join.cpp`) and `apply_task_pstor_family`; the own-bucket
  restore overlays through `apply_own_overlay` (`PP`). Table value under a task-id key merges field-wise:
  host fields overwrite, peer-only fields survive; scalars replace. **[in-guide]** (merge only).
- Host-deleted fields are removed: the peer keeps the last host delivery per task key
  (`s_host_baseline`), and a field in the previous delivery but absent from this one is nil'd.
  Logged `task '%s' merged: %u host fields, %u own kept`. **[missing]**
- Own-bucket restore over a task key adds only fields the live (host) value lacks — host-named fields win
  (`apply_own_overlay`). **[missing]**

### Peer's own pstor (peer → host)
- Capture: every 5 s (`REPORT_PERIOD_MS`, `Device.dwTimeGlobal`) the peer serializes every capturable key
  of `xrr_get_actor_pstor()` (`xrr_core.script`) and sends changed keys and deletions as
  `PEER_PSTOR` `DELTA` (`PP` `snapshot_capturable`, `report`). Capturable = every non-essential key whole,
  plus a task-id table's **own fields only** (fields absent from `s_host_baseline`); a task key whose task
  is no longer in `task_manager.get_task_manager().task_info` is not captured, so the next diff DELETEs it
  host-side (`live_task_ids`). Function/userdata/thread values are skipped. **[in-guide]** (5 s report)
  / **[missing]** (own-fields rule, dead-task GC, a periodic diff and not a `save_var` wrap).
- No prefix filter: a peer's `xrr_local_*` key is captured like any other. **[in-guide]**
- Flushes: `xrr_peer_pstor_flush(.., "session end")` from `XrrNetManager::send_final_peer_reports`
  (`net/xrr_net_manager.cpp`) and `xrr_peer_pstor_on_level_change` on **every `LOAD_LEVEL` receipt**
  (`net/xrr_rpc_join.cpp` `xrr_dispatch_join_msg`), which also disarms. **[guide-wrong: Actor pstor and
  m_data]** — guide "flushes on a clean leave and at a transition start"; code flushes at every
  `LOAD_LEVEL`, including a DETACH and a same-level fresh rejoin. Minor wording; see also §8b.
- Caps: key ≤ 64 B, value ≤ 4 KB, ≤ 256 keys, bucket ≤ 64 KB (`sync/xrr_peer_pstor.h`
  `XRR_PEER_PSTOR_*`); host-enforced in `xrr_pstor_store_delta_entries`, mirrored at capture; an over-cap
  key at capture keeps its previous baseline (no delete) and logs `over cap at capture`. **[in-guide]**
  (caps named, not values) — values worth one line.
- Arm discipline: the reporter is disarmed until the RESTORE terminator (count 0) lands; the host always
  sends one, even for an empty bucket (`xrr_peer_pstor_send_restore`, `handle_restore`). Only keys that
  actually applied enter the diff baseline (an unapplied key would diff as a delete). **[missing]**
- Cross-level ChangeLevel: the peer keeps its own live pstor; the RESTORE only seeds the baseline
  (`own_pstor_kept()`, set in `handle_load_level` for the in-game non-fresh branch). **[in-guide: LOAD_LEVEL
  and its three branches]** ("the peer keeps its own pstor").
- Restore placement: the bucket rides the actor snapshot after `WORLD_CREATE`
  (`xrr_send_actor_snapshot`, `sync/xrr_join_sync.cpp`: info portions, NPC infos, essentials, RESTORE,
  `SNAPSHOT_END`). **[in-guide: One ordered stream]**
- `PEER_PSTOR` sub-actions: `DELTA 0x00`, `RESTORE 0x01`, `MDATA 0x02`, `SNAPSHOT_END 0x04`; `0x03` is
  unused (`net/xrr_net_rpc.h` `XrrPeerPstorSub`); jf=1 (`net/xrr_msg_table.h`). No Lua handler; C++ applies.
  **[missing]** (one line).
- PeerDb fields `pstor`, `mdata` (both key → codec bytes), `mdata_at` (`player/xrr_peer_data.h`);
  sidecar `XRR_PEERS_VERSION = 19`, min 9 (`player/xrr_peer_db.cpp`). **[in-guide: Saves]** (fields named
  generically; no version needed in the guide).

### m_data surrogate (as built now, sweep model)
- Manifest: `MS` `manifest` (15 keys) + `sub_filter`, extended by `xrr_peer_mdata.register(key, subs)`
  from a mod's own patch (callers: `xrr_patch_experience_framework`, `_haru_quick_action_wheel`,
  `_remember_outfit_belt`, `_wearable_devices`). A sub-filtered key travels as only its listed sub-keys and
  applies as a merge into the live key. **[in-guide]** (manifest) / **[missing]** (register + sub_filter).
- Peer → host: every 5 s the engine sweeps **every** manifest key off the live
  `alife_storage_manager.get_state()` (no `save_state` fire), diffs each against the bytes the host holds
  and sends changed/absent keys as `PEER_PSTOR` `MDATA` per-key deltas (`PM` `xrr_peer_mdata_tick`,
  `sweep`). Value depth 7 (`MDATA_VALUE_DEPTH`), CTime encoded engine-side as `{__xrr_ctime=…}`
  (`pstor_write_mdata_value`, `sync/xrr_pstor_serialize.cpp`), decoded in Lua (`MS` `decode_value`).
  Value cap 32 KB (`XRR_PEER_MDATA_VALUE_MAX`), else pstor caps. **[missing]** — guide says only
  "PeerDb keeps them per key".
- Boundaries: `xrr_peer_mdata_send` fires `xrr_peer_mdata_prime` (`SendScriptCallback("save_state",
  get_state())`) then sweeps, at session end (`final`) and at every `LOAD_LEVEL` (via
  `xrr_peer_pstor_on_level_change` → `xrr_peer_mdata_on_level_change`, which then disarms). A skipped
  final boundary logs `![…] save skipped (session end): not armed`. **[missing]**
- Host → peer: `WORLD_CREATE` always carries `u32 len` + blob + `u64 mdata_at`, ahead of the gear block
  (`net/xrr_net_send_level.cpp`, `xrr_peer_mdata_assemble`); empty for a first session and for a
  cross-level transition (no `pd` passed). **[in-guide: One ordered stream]** (blob in `WORLD_CREATE`) /
  **[missing]** (always present; `mdata_at`).
- Apply at world-create, ahead of the gear: `XrrPendingRestore::apply_mdata` (`player/xrr_pending_restore.cpp`)
  → `xrr_peer_mdata_apply` → `MS` `xrr_peer_mdata_apply`: overlay manifest keys onto the live m_data, then
  `SendScriptCallback("load_state", m)` — **no `save_state` first** (no actor yet). Logs
  `load: applied N keys (B), stored S s of game time ago`. **[in-guide: Join]** ("gear and m_data land at
  world creation") / **[missing]** (load_state fired, no save_state first).
- Arm: `s_applied` latches on any successful apply, an empty blob included; at world-ready
  (`XrrNetManager::tick_peer_world_entry`, game live + no pending world sync) `xrr_peer_mdata_fire_if_ready`
  primes once and arms. A failed apply never arms, so the host keeps its copy. **[missing]**
- The sweep's diff cache is seeded from the delivered blob (`xrr_peer_mdata_split_blob`), so the first
  sweep can delete a key a mod nil'd while disarmed. **[missing]**
- Copy-class keys (a mod that rebuilds its table inside `save_state`, e.g. `inspected_weapons`) are only
  as fresh as the last prime. **[missing]** (one line, known limit).

### Host side, durability
- PeerDb reaches disk only in the `.xrr_peers` sidecar at host save creation. **[in-guide: Saves]**
- Host transition keeps the live PeerDb: `XrrHostTransition::begin` arms `m_peerdb_keep_live` (only when the
  host has peers: `on_host_level_change` returns early otherwise), consumed by `xrr_level_on_alife_load`
  to skip the sidecar clear-and-reload, so departing peers' flushes that land after the autosave survive.
  A save load consumes it to disarm (`xrr_level_on_host_save_load`) and always reloads.
  (`net/xrr_net_level_change.cpp`). **[missing]**
- The peer's leave closes with linger (`XrrLink::close_session` → `m_client.disconnect(true)`,
  `net/xrr_link.cpp`), so the final flush is not discarded. **[missing]** (one clause: the reason it is
  `true`).

## 3. Decisions worth keeping

None of these is in the guide yet.
- **Allowlist, not denylist.** A too-tight allowlist breaks a quest visibly (one pattern fixes it); a
  denylist clobbers peer state silently, and 577 mods make it unbounded.
- **No Lua extension table for host-owned keys.** The two families are base Anomaly and compiled in; no mod
  in the surveyed set owns a host-side actor-pstor key outside rules 1–3. A new case gets one
  `ESSENTIAL_FAMILIES` line. (Reasons: base-game sync must not depend on a deployed script; the table also
  sat outside the handshake's reach.)
- **Capture is a periodic C++ diff, not a `save_var` wrap and not a `__newindex` proxy.** Mods write
  `st.pstor[k]` directly and through wrapper modules; LuaJIT 5.1 has no `__pairs`, so a proxy breaks every
  mod that iterates the pstor.
- **Own bucket in PeerDb, not bigger `PEER_VAR`.** `PEER_VAR` is string→string with per-consumer
  encoding; it stays small and for its existing users.
- **Task keys merge, not first-delivery-only.** The host legitimately re-rolls params mid-task.
- **Own-fields-only capture of task keys.** Capturing the whole merged table would let stale host fields
  masquerade as the peer's and resurrect at rejoin.
- **m_data boundaries fire `save_state` on the real `m_data`, not a scratch table.** Some mods ignore the
  argument and read `get_state()` (Soulslike). The periodic never fires: the registry fire was measured at
  51–70 ms on GAMMA (stage-0 ledger).
- **No `save_state` ahead of the world-create `load_state`.** No actor exists yet; `axr_main.make_callback`
  does not pcall, so one raise aborts the chain. Accepted consequence: a non-manifest mod that assigns
  straight through reads nil where it used to read its default.
- **`on_before_load_state` / `on_after_load_state` are not fired.** They are GAME_VERSION migration passes;
  the "after" one releases and re-creates alife objects.
- **Manifest screening rules:** never a key another channel replicates live (the blob applies last); never
  a world/spawn table (`tb_*`, `slht_reward_table`, `disguise_previous_relation`); never a key whose
  consumer reads it at first update before the apply (rejected `bolts`, `npe`,
  `disguise_can_communicate`, `drx_da_opened_articles` — the last would destroy data); id-bearing keys
  (`lastHelmetId`, `item_uses_data`, `carried_mags`, `zoomed_out_scope_draw_saved_magnifications`)
  excluded. `soulslike` excluded by decision (not a support target). `bolt_slot` removed (would become a
  bolt-duplication loop). Check whether `docs/guides/modding_guide.md` §5.2 already holds these before
  adding them to the guide.
- **Peer durability = world durability.** A sidecar fresher than its save would restore peer state from a
  future the world rolled back past. Do not write the sidecar outside save creation.
- **Dropped point fixes, do not re-propose without new evidence:** a session seam at `CLevel::net_Stop`
  for exact exit fidelity; a transition-time sidecar rewrite. Alt-F4 fidelity is a user-severity
  non-goal.

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed by source | Home |
|---|---|---|---|
| §8.2 arena bridge never collapsed: peer still writes `PEER_VAR "arena_deposit"`, host `xrr_local_arena_deposit` | yes (`xrr_patch_common.script` ~677–740) | G3 never recorded | guide known gaps (or drop the plan: both paths work) |
| `arena_deposit` value is a csv of item ids (id-bearing) | yes (same lines) | — | guide known gaps, with the above |
| §7a `id_bearing` annotation / remap never built; id-bearing keys are simply excluded from the manifest | yes (no annotation in `MS`) | — | guide known gaps (one line) |
| A mod registered for `load_state` but not `save_state` that assigns straight through | n/a (class, not code) | "not observed" | guide known gaps |
| A manifest mod whose `load_state` registers after `on_game_start` has its default written back by the prime | n/a | "none hits it" | guide known gaps |
| Boundary harvest can be poorer than the sweep: a mod nils its own key inside `save_state` (`disguise_state` suspected) | not checkable statically | observed once in a log, key inferred from a byte count | memory or guide known gaps |
| iTheon feat keys (`brain_game_task_data`, …) held: depends on whether a peer gets `monster_on_death_callback` with `killer:id()==AC_ID` for a mirror kill | yes, not in manifest | unverified in-game | memory |
| Mature-save `save_state` fire cost unmeasured (prime runs at every boundary + world-ready) | — | unmeasured | stage-0 ledger / memory |
| `PEER_PERSISTENCE.md` finding #11 (`tasks_assault` host-shared?) to be settled by G4 | — | G4 never recorded | memory |
| Host side never prunes the bucket of finished tasks before RESTORE (see PS2) | yes | — | guide known gaps (harmless: the peer's first diff deletes it) |

## 5. Contradictions

- **PS1 restore placement.** Design §5.5 / §9: bucket RESTORE is emitted from `sync_join_all` in Phase A,
  after `JOIN_TASK_BULK` / `JOIN_ACTOR_PSTOR`, before `JOIN_PRE_COMPLETE`. Code: `xrr_send_actor_snapshot`
  behind `WORLD_CREATE`, ended by `SNAPSHOT_END` (`sync/xrr_join_sync.cpp`). Guide is right.
- **PS2 host-side GC.** Design §5.3: "the host prunes the same way against its task registry when emitting
  RESTORE". Code: `xrr_peer_pstor_send_restore` sends every `pd->pstor` entry unfiltered; only the peer's
  capture drops dead tasks. Doc wrong, or a dropped feature — consequence is only a transient restore of a
  dead task's own fields, deleted by the next report.
- **PS3 m_data model.** Design §7 / §7b / §7c: Stage 2 single blob (`mdata_blob`), `MDATA_RESTORE 0x03`,
  rotation one key per tick, `__xrr_meta` stamp, Lua manifest walk encodes CTime, sidecar v12. Code: per-key
  map `pd->mdata` + `mdata_at`, full sweep per 5 s tick (`PM` `sweep`), no `0x03`, no stamp (legacy key
  skipped in `xrr_peer_mdata_split_blob`), CTime encoded in C++, sidecar v19. The doc's own §7c banner
  admits supersession; §7/§7b/§9/§10 text still describes the old shape.
- **PS4 manifest.** Design §7b/§7d: 17 keys (v1 12 incl. `drink`, `sleep`, minus `bolt_slot`, plus six).
  Code: 15 keys — `drink` and `sleep` removed (commit f860ff4ce "drop sleep/drink from the peer m_data
  manifest"). Doc stale.
- **PS5 m_data fire point in §9 / §10 G6.** Design: `load: applied` after `JOIN_BULK_COMPLETE`, at world
  ready; G6 says "after `JOIN_BULK_COMPLETE`, not during Phase A". Code (and §7e): apply at world-create
  ahead of the gear; world-ready only primes and arms. Doc §9 partially updated, §10 not.
- **PS6 `xrr_peer_mdata.dump_keys`.** Design G7/§7b: enable `xrr_peer_mdata.dump_keys` to list collected
  keys. Code: no such flag; `MS` has `dump_timing` and `dump_sends`; boundary sweeps always log key names
  (`PM` `sweep`). `docs/guides/lua_api.md` already says `dump_keys` is gone.
- **PS7 MACHINE-LOCAL class.** Design §2 table: `xrr_local_` keys "never" sync. Code: host never sends
  them (not essential), but a peer's own `xrr_local_*` key is captured into PeerDb and restored
  (`snapshot_capturable` has no prefix filter). The doc's §5.3 says the same as the code; §2's table
  is the odd one. Guide is right.
- **PS8 transition flush trigger.** Design §5.3: forced flush "at the start of a level transition". Code:
  on every `LOAD_LEVEL` receipt, any kind (`xrr_dispatch_join_msg`). Not a regression; see §8b for why the
  DETACH case may matter.
- Note (not counted): design §7a says a peer item's id is "opportunistically preserved, never
  guaranteed"; the guide's "Ids in a session" model is stronger (kept across rejoin, save load and
  transition, re-keyed only when something else owns the number), and the code still has the re-key path
  (`player/xrr_pending_restore.cpp` around `xrr_adopt_host_id`). The manifest's exclusion of id-bearing
  keys stands either way.

## 6. In-game test status (claims, verbatim-ish)

- Header: "Stages 0–3 shipped and merged (PR #25)".
- Stages table: Stage 1a "implemented 2026-08-13 — uncommitted; gates pending in-game" (G1, G1b, G5).
- Stage 1b: "G2 PASSED in-game (limb damage survived two rejoins, counts 12/12/12)".
- Stage 1c (merge-apply): "implemented (d13db4c32) — gate pending" (G4).
- Stage 2: "G6 PASSED in-game 2026-08-14 (3rd run)"; §7b "Third run — chain verified end to end (G6 passes)".
- Stage 3: "G10 PASSED (200 s idle silence, 5–51 µs encodes), XP correct on rejoin. G9/G11/G12 still
  unexercised" (rotation model, since replaced by the sweep).
- §4.3: rule 4 (drx families) "Built and verified in-game the same day … 12 essentials (0 dropped) …
  applied 12/12"; "rules 1–3 are still unexercised since the refactor".
- §3: "rules 2–3 hit zero keys in either save — unexercised, not disproven".
- §7b open item 3: "G7 unexercised".
- §7b open item 4 / §7e: "G8 answered in play, and it failed" (Doom-like inspection) → fixed by the
  world-create apply; §7e "Tested 2026-09-09" (detached save-load bundle timing). No recorded re-run of G8
  after the fix.
- §7c: "harvest-then-`quit` delivery … has never been verified in-game".
- §7d: iTheon feat keys "Blocked on one unverified in-game fact" (mirror kill callback on the peer).
- §8.2: G3 (arena deposit round-trip) — no result recorded; the collapse never happened.
- G5 / G12 (solo byte-identical) — no result recorded.
- §6: finding #11 (`tasks_assault`) "gets settled by the in-game gate G4" — no result recorded.
- The sweep that replaced §7c is not tested by anything in this doc (see the sweep doc's own ledger).

## 7. Drop list

- Status block, Stages table, "Each stage lands as its own clean commit".
- §1 problem narrative (the old wholesale replication, stale line refs `xrr_join_sync.cpp:85`,
  `xrr_rpc_join.cpp:156`, `xrr_net_manager_send.cpp:291`, `xrr_rpc_pda.cpp:18`, `xrr_pstor_serialize.cpp:26`).
- §3 consumer audit table (the evidence behind the allowlist; keep only the decision).
- §3a harness description, run points, exit criteria (Stage 0 history; harness is the `.diff`, see its ledger).
- §4.1 "what changes"; §4.2 correction/gap-closed history; §4.3 extension-table history (keep the decision).
- §5.2 sidecar v12 format; §5.4 "0xB5 is the next-free slot", "no proto bump"; §5.5 Phase A diagram (wrong
  now, PS1).
- §7 Stage-2 surrogate-table design and 60 s cadence; §7b deviations narrative, delivery/transition defect
  histories with log timestamps, manifest v1 list; §7c whole section (superseded) including Verification
  log excerpts and the "new finding" byte arithmetic (keep only the open item in §4); §7d per-key rationale
  beyond the screening rules in §3 (the manifest comments carry per-key reasons); §7e failure narrative,
  proto 96/98/100 history, the menu-wait crash history (the boot-hold facts belong to the
  `xrr_actor_state_before_first_update` ledger).
- §8 migration (8.1 done; 8.2 never done → known gap; 8.3 behaviour changes list).
- §9 diagram (PS1, PS5). §10 gate table (unrun gates listed in §6). §11 out-of-scope list.

## 8. Code findings

### (a) Wrong code comments
- `net/xrr_net_rpc.h`, `XrrPeerPstorSub::XRR_PSTOR_MDATA`: "the restore direction rides the LOAD_LEVEL gear
  bundle". The blob rides `WORLD_CREATE` (`net/xrr_net_send_level.cpp`, `handle_world_create` in
  `net/xrr_rpc_join.cpp`).
- `net/xrr_net_manager.cpp`, `XrrNetManager::send_final_peer_reports`: "The only boundary that runs the
  registry fire; a skip here is an error." The level-change boundary runs the same fire
  (`xrr_peer_mdata_on_level_change` → `xrr_peer_mdata_send` → `xrr_peer_mdata_prime`), and so does
  world-ready (`xrr_peer_mdata_fire_if_ready`). What is unique to session end is that a skip is an error.
- `sync/xrr_pstor_serialize.cpp`, `pstor_strip_key` (header: "Filter for the NPC-pstor dialog-lock snapshot
  only"): the list is still the old actor-pstor denylist (`grw_in_water`, `heli_enemy_flag`,
  `itm_sleepbag_id`, `drug_*_expiration`, `companion_*`, `task_companion_slot_1`, `s_kill_count`), keys an NPC
  pstor does not carry. Not wrong behaviour, but the comment "Own-machine-derived vanilla keys" describes
  actor keys. Low priority hygiene.
- `sync/xrr_peer_mdata.h`, comment on `xrr_peer_mdata_tick`: "Never fires save_state, which scales with
  online-NPC count." A measurement claim from the stage-0 GAMMA run (design §7/§7c says the same); vanilla
  `bind_stalker.script` is the actor binder and vanilla `bind_monster.script` registers no `save_state`, so
  it holds only if GAMMA's overrides register per-NPC binders. Unverifiable from the tree; possibly wrong.
- `MS` header: "A peer saves only in change_level()'s autosave" — true, but "prime() and apply() fire
  save_state / load_state at session boundaries" omits that apply fires at every world-create. Borderline;
  list only.

### (b) Suspected code defects
- **DETACH flush stores discarded-timeline keys into the loaded save's PeerDb record.** On a host save load,
  `xrr_level_on_host_save_load` routes from a separate `save_db`, sends each peer a DETACH `LOAD_LEVEL`,
  then reloads `peer_db` (`xrr_level_on_alife_load`, end of that function); the real a-life load reloads
  it again (`xrr_on_alife_ids_restored`, `mirror/xrr_mirror_registry.cpp`) and only then
  `xrr_on_alife_load` sends `WORLD_CREATE` (`xrr_level_flush_save_load_notify`). The peer's
  `xrr_dispatch_join_msg` runs `xrr_peer_pstor_on_level_change` on that DETACH, flushing pstor deltas and a
  primed m_data sweep of its *pre-load* state; the host stores them with no gate (`handle_delta`,
  `xrr_peer_mdata_handle`). A flush processed before the last reload is wiped (harmless). One processed
  after it is stored over the loaded record: keys the save also has are healed by the peer's next
  report/sweep (baseline and cache are seeded from the restore), but **keys the save lacks are never
  deleted** — they are in neither the peer's baseline nor its cache, so the stale value stays in PeerDb and
  comes back at the next rejoin. Which case happens depends on whether the host pumps inbound between the
  reloads and the `WORLD_CREATE` send; not checked. Confidence: low-medium (reasoning, no log). The guide's
  own rule ("A DETACH also drops the held actor-state messages: they belong to the discarded timeline")
  points the other way. Related memory open item: "rejoin/save PeerDb staleness"
  (`project-peer-state-freshness-after-1-4.md`).
- **Cross-level transition: a key a mod nil'd is never deleted host-side.** A cross-level `WORLD_CREATE`
  carries an empty blob (`pd` not passed), so `xrr_peer_mdata_apply` seeds an empty `s_cache`; the first
  sweep re-sends every live key but cannot delete a host-held key that is now absent (the orphan pass only
  walks the cache). The `PM` comment at the seed says seeding from the host's set exists precisely to allow
  that delete. Low confidence/impact: such a key would be restored at the next fresh rejoin.
- `PE` `ensure_ready` sets `s_ready = true` before loading; if the first call ever ran before
  `$game_config$` resolves, the classifier would cache "task ltx MISSING" for the process. The comment
  says it is warmed at net init on the main thread, so likely fine. Low confidence; noted because the
  design names the same shape as the Lua table's fatal flaw.

## 9. Stale claims in other docs

- `docs/guides/lua_api.md` ("Related: the actor pstor …" under the PeerVar table): "The `xrr_local_` prefix
  marks a key machine-local: it never crosses the wire". Code: a peer's `xrr_local_*` key goes into PeerDb
  (PS7). Also "saved per player beside the host's savegame every few seconds" — reported to the host every
  5 s, written to the sidecar only at host save. The guide (`session_lifecycle.md`) is right.
- `docs/gamma/PEER_PERSISTENCE.md` (package G): the 2026-08-21 stale-mechanism banner is accurate, but the
  body still says the actor pstor replicates host→peer wholesale (mechanism #2), that `xrr_local_` is
  "stripped from both sync paths", that the arena bridge sits at `xrr_patch_common.script ~line 520` (now
  ~677), and that "item-id-keyed tables are bridgeable as-is" (the manifest excludes id-bearing keys). Its
  per-mod classifications also over-count PER_PLAYER (design §7d: dead writers — Fair Autocomplete,
  `idtable`/`nametable`, `ftl_next_travel`, `cb_note_given`, `saved_lasers`), so the guide's "only its
  per-mod classifications still hold" is itself too generous.
- `docs/audits/shipped_host_save_considerations_2026-10-17.md` quotes "51–70 ms on GAMMA" for `save_state`
  (see the stage-0 ledger).
- `docs/designs/peer-authority/xrr_peer_mdata_sweep.md` is the live description of the m_data channel and
  folds into the same guide section; coordinate so the two ledgers don't both write the sweep.
