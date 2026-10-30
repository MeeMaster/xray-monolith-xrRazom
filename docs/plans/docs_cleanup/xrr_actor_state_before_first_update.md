# Ledger: docs/designs/session/xrr_actor_state_before_first_update.md

Package S, target `docs/guides/session_lifecycle.md`, section "Join" (the boot hold and the
actor-state hold). Own C++ paths relative to `src/xrGame/xrRazom/`. `RJ` = `net/xrr_rpc_join.cpp`;
`RPC` = `net/xrr_net_rpc.cpp`; `WE` = `net/xrr_world_entry.h`; `NET` = `docs/engine/networking.md`.

## 1. Verdict

**FOLD → `guides/session_lifecycle.md` "Join"** (confirmed), but most of the body is retired. The
doc describes three shapes: rev 4 (§3: snapshot behind `LOAD_LEVEL`, owed snapshot on a save load,
binder-update wait), then §7a (built 2026-09-09: snapshot behind `WORLD_CREATE`, the boot hold waits
for it, owed snapshot / binder wait / `ActorStatePending` / second save-load `LOAD_LEVEL` retired).
The code is the §7a shape. What survives is the hold (§3.3), the replay at the gate flip (§3.4), the
joining-peer delta audience (§3.2) and the rejected alternatives. Much of it is already in the guide
or in `NET` "The inbound queue and the dispatch pumps"; the rest is small. Nothing unbuilt remains:
§7's open items become guide known gaps (§4 below).

## 2. Facts to fold

### The snapshot group and where it rides
- `xrr_send_actor_snapshot` (`sync/xrr_join_sync.cpp`): `XrrJoinSync::info_portions`,
  `XrrNpcInfoSync::send_snapshot`, `XrrJoinSync::actor_pstor`, `xrr_peer_pstor_send_restore`, then
  `PEER_PSTOR` `XRR_PSTOR_SNAPSHOT_END`. Sent right behind `WORLD_CREATE` on the same reliable
  stream (`xrr_level_send_world_create`, `net/xrr_net_send_level.cpp`). **[in-guide: One ordered
  stream]** (item 4).
- Nuance: `NPC_INFO_PORTION` is `jf=0` and not an actor-state type, so the NPC-info part of the
  group is neither pumped by the boot hold nor held; it dispatches after game-live
  (`dispatch_pending`). **[missing]** one clause on item 4 ("rides the stream, not the hold").
- A host save load sends the destination-only DETACH `LOAD_LEVEL` at once and the group behind the
  `WORLD_CREATE` from the alife-load seam (`xrr_level_flush_save_load_notify`,
  `net/xrr_net_level_change.cpp`), before the host's actor exists. That works because
  `xrr_get_actor_pstor` (`xrr_core.script`) falls back to the loaded save's
  `game_object[0].pstor_all` when `db.actor` is nil, and the other collectors read the registry and
  PeerDb. **[in-guide: The host's save load]** for the WORLD_CREATE timing; **[missing]** that the
  snapshot rides it and the `pstor_all` fallback that makes it possible.

### The boot hold waits for the group
- Every `LOAD_LEVEL` dispatch arms `arm_await_bundle` (`RJ handle_load_level`), which sets both
  `m_await_bundle` (cleared by `WORLD_CREATE`) and `m_await_group` (cleared when `SNAPSHOT_END` is
  **held**, `RPC dispatch_typed`); `awaiting_bundle()` is their OR (`WE`). The boot hold
  (`xrr_boot_hold`, `net/xrr_net_level_change.cpp`, the loading event `CLevel::xrr_net_start_hold`)
  returns `XRR_BOOT_PROCEED` only once it is false. **[in-guide: One ordered stream]** ("holds … until
  `WORLD_CREATE` and the snapshot land").
- Released where `SNAPSHOT_END` is held, not where its handler runs: the replay that runs the
  handler needs the first update, which the hold itself blocks. The handler
  (`xrr_peer_pstor_handle`, `sync/xrr_peer_pstor.cpp`) only logs. **[missing]** (one line, it is the
  design's one non-obvious correction)
- One real-time ceiling for the pair: `XRR_AWAIT_BUNDLE_MS` = 120 s (`RJ`, `TimerAsync`, because
  `dwTimeGlobal` is frozen in the pump). Expiry sets `ui_xrr_gear_bundle_timeout` and requests a
  session reset (`boot_abort_reason`, `net/xrr_net_level_change.cpp`); a lost connection or a
  `SESSION_RESET` aborts the same way. **[missing]**
- A refused ChangeLevel clears both flags (`RJ handle_load_level`). **[in-guide: LOAD_LEVEL and its
  three branches]** ("A refused ChangeLevel rolls back").
- A `WORLD_CREATE` with no boot in flight is discarded (`RJ handle_world_create`,
  `boot_in_flight()`), so a stash cannot leak into the next world. **[missing]**

### The actor-state hold
- `dispatch_typed` (`RPC`) holds `is_actor_state_msg` types (`JOIN_INFO_PORTIONS`,
  `INFO_PORTION_DISABLE`, `JOIN_ACTOR_PSTOR`, `PEER_PSTOR`, `JOIN_TASK_BULK`, `JOIN_PRE_COMPLETE`) on
  a peer while `!(is_game_loaded() && g_pGameLevel)`, in arrival order, into
  `XrrWorldEntry::m_held_actor_state`. **[in-engine-doc: networking.md The inbound queue and the
  dispatch pumps]** — but `NET` lists five types ("info portions, `JOIN_ACTOR_PSTOR`, `PEER_PSTOR`,
  `JOIN_TASK_BULK`, `JOIN_PRE_COMPLETE`"); `INFO_PORTION_DISABLE` is only implied by "info
  portions". See §9.
- Replay: `XrrNetManager::set_game_loaded(true)` (`net/xrr_net_manager.cpp`), peer with a session,
  dispatches every held message through `dispatch_one` and logs `actor-state hold: replayed N
  before first update`. It runs inside the binder's first update, ahead of every
  `actor_on_first_update` reader. **[in-engine-doc: networking.md The inbound queue and the dispatch pumps]**, **[in-guide: One ordered
  stream]**.
- Lifetime: not cleared by `reset_for_level()` (it runs inside the boot the hold outlives); cleared
  by `XrrWorldEntry::reset()` at session end (`RJ`). Dropped with a log line on a DETACH in the
  fresh-rejoin branch (`drop_held_actor_state("save-load detach")`, `RJ handle_load_level`) and when
  a newer `LOAD_LEVEL` supersedes a building boot (`boot_abort_superseded`,
  `net/xrr_net_level_change.cpp`). **[in-guide: LOAD_LEVEL and its three branches]** (DETACH drop);
  **[missing]** the superseded drop and the reset/reset_for_level lifetime.
- Behind a deferred `LOAD_LEVEL` (a boot in flight), actor-state messages go into the deferred
  queue with it, not into the hold (`RPC dispatch_typed`, `has_deferred_load_level`), so they belong
  to the next world. **[missing]**
- Rows: `INFO_PORTION_DISABLE` is `jf=1` so it drains into the hold in order with the gives
  (`net/xrr_msg_table.h`); every held row's comment names the hold. **[in-engine-doc: networking.md The inbound queue
  and the dispatch pumps]** (actor-state rows listed among `jf=1`).

### Deltas reach joining peers
- `send_info_portion` / `send_info_portion_disabled` (`RJ`) call `route_any_to_any` with
  `include_joining=true`, which sends to `ready_conns(originator, XrrReach::Connected)`
  (`XrrNetManager::route_any_to_any`). A give or disable on the host during the peer's load is held
  and replayed in order with the union snapshot, so it is never lost. **[missing]**; the guide's
  invariant "Info-portion deltas relay any to any" lacks the joining-peer audience.

### Dead on arrival
- A peer joining at health 0 spawns alive at ≥ 0.01 hp (`set_health(_max(join_hp, 0.01f))` in
  `xrr_seed_join_health`, `net/xrr_net_level_change.cpp`), so its first update runs and the hold replays;
  `join_died` kills it at world-live through the ordinary `Die()` path
  (`XrrNetManager::tick_peer_world_entry`). **[missing]** (the guide says only "0 marks death");
  contradicts the design's §5, see MB12.

### Retired, confirmed absent
- `ActorStatePending`, `actor_state_pending`, `snapshot_owed`, `xrr_actor_binder_update`,
  `MDATA_RESTORE` / `xrr_peer_mdata_send_restore`, the `OnJoinPreComplete`
  `fill_primary_objects` re-run, `xrr_patch_psy_north`: no hits in own code or scripts.
  Nothing to fold.
- `tasks_defense.actor_on_first_update` is still NOP'd (`xrr_patch_client.script`), with its own
  reason in the comment there (its state is host-only m_data, absent on a fresh peer). **[in-guide]**
  not needed.

### The world clock
- `WORLD_CREATE` carries the host clock; `xrr_inject_peer_gear` applies it at the world step
  ahead of the gear, forward-only. **[in-engine-doc: networking.md The world clock]** (the
  paragraph "the world-create clock is seeded before the peer's world runs"). Nothing to add.

## 3. Decisions worth keeping

Not in the guide yet (the guide has no Decisions section).
- **Actor state rides the world-create stream, not Phase A.** Phase A follows `CLIENT_READY`, which
  is sent from the actor's `net_Spawn`, so it loses the race to the first update by a round trip
  every time. **[in-guide: Cross-module invariants]** already says "never the join bulk" — keep the
  why in Decisions.
- **Rejected: holding the first update until `JOIN_PRE_COMPLETE` (A).** Adds the Phase A round trip
  (~5 s) to every entry and leaves an actor born blank and patched later.
- **Rejected: a second copy in Phase A (B′).** Two sources of truth; the joining-peer delta audience
  makes it redundant.
- **Rejected: the group ahead of `LOAD_LEVEL` (B″).** It applied into the world being discarded and
  was lost outright on a same-level rebuild.
- **Rejected: booting the peer on the bundle instead of the DETACH (D).** Serialises the two loads;
  the peer's fresh boot overlaps the host's save load.
- **Rejected: sending the save-load group from the host's first live frame** (§7a step 1 as
  drafted): a full level load later than the alife-load seam; the `pstor_all` fallback made the seam
  enough.
- **Rejected for now: a silent registry write at `xrr_on_object_net_spawn` (C).** No `db.storage`
  for pstor that early, and it changes the apply's side effects (no `on_info` callbacks). The answer
  if an `actor_on_net_spawn` info reader ever matters.
- **Replay at the gate flip, not at world-create:** `give_info` needs `db.actor`, absent at
  `net_start2`.
- **No table column for the held types;** a six-case switch, with row comments.
- **The hold is unbounded** while a peer sits on the faction screen (a few hundred bytes a minute).
- **A DETACH drops held gives:** they describe the discarded timeline, and a union snapshot cannot
  undo them.
- **`apply_mdata` consumes its blob even when the apply fails** (by design).

## 4. Open items / known gaps (the guide's Known gaps bullet points at §7 — each needs a home)

| §7 item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| `actor_on_net_spawn` readers run before the seam | n/a (GAMMA census: one unmodified vanilla copy) | — | drop; seam C is in Decisions |
| m_data at first update | closed: blob applies at world-create (`XrrPendingRestore::apply_mdata`) | — | drop (in guide) |
| Module-load / `on_game_start` readers | not this class | — | drop |
| Join clock (issue #56) | closed (`xrr_inject_peer_gear`) | "closed 2026-09-09" | drop; in `NET` "The world clock" |
| Boot-hold abort past the 120 s ceiling / host killed mid-hold | path present (`boot_abort_reason`, `XRR_AWAIT_BUNDLE_MS`) | "unexercised" | guide known gaps (untested) |
| A snapshot delivered into a world that then ChangeLevels strands the next world's first-update wait | **cannot tell.** The wait it names (binder-update wait) is retired. In the new shape the group follows `LOAD_LEVEL`, whose ChangeLevel branch calls `set_game_loaded(false)` synchronously after a successful `lua_change_level`, so later messages in the same drain are held. One loose end: a `SNAPSHOT_END` dispatched live does not clear `m_await_group` (only the held path does, `RPC dispatch_typed`); no reachable path found statically, since every `LOAD_LEVEL` re-arms and a refused one clears | "Latent, unfixed" | ask the user; guide known gaps if kept, reworded to the boot hold |
| Second DETACH deferred mid-boot | fixed: actor-state messages ride the deferred queue (`RPC dispatch_typed`) | "fixed, never exercised" | guide known gaps (untested) or † |
| Error paths: refused ChangeLevel rollback; `WORLD_CREATE` with no boot discarded; m_data length always sent ahead of the gear | all present (`RJ handle_load_level`, `handle_world_create`; `xrr_level_send_world_create`) | "never exercised" | guide † / test list |
| `LOAD_LEVEL` during the hold; the hold draining the whole join flow | unreachable by send-site ordering | — | Decisions ("deliberately unchanged") or drop |
| World-create `load_state` fires without a `save_state` first, so a non-manifest mod's straight-through `load_state` reads nil (`TB_Coordinate_Based_Safe_Zones`: false → nil, benign) | yes (`xrr_peer_mdata_apply` comment and body, both C++ and Lua) | — | guide known gaps (Actor pstor and m_data) |
| Gates: first-time peer; a deliberately broken manifest mod's `load_state` | — | unrun | test list; expected lines are now `load: empty blob — nothing to overlay`, `sweep armed: N manifest keys, 0 host-held`, and at a boundary `save skipped (<reason>): not armed` (the doc's `nothing stored for this peer` / `rotation armed` no longer exist) |
| New, from this check: a peer on the faction screen keeps held info deltas across a host save load | see §8(b) | — | code_issues_to_revalidate |

## 5. Contradictions

- **MB8.** Doc §3.1/§3.5/§6: snapshot behind `LOAD_LEVEL`, owed on a save load and paid at
  `CLIENT_READY`, binder-update wait on `ActorStatePending`, `JOIN_BULK_COMPLETE` release with a
  warning, mdata restore inside the group. Code: none of these exist; the group follows
  `WORLD_CREATE`; the boot hold waits for it. The doc's own §7a status says so; the body was never
  rewritten. History.
- **MB9.** Doc §3.3: the hold predicate is `!m_game_loaded`, four types. Code: `!(is_game_loaded()
  && g_pGameLevel)` (a late first update can raise the flag at the menu), six types
  (`JOIN_TASK_BULK`, `JOIN_PRE_COMPLETE` added). `NET` matches the code.
- **MB10.** Doc status: "verified in GAMMA (2026-09-05)" (G1, G5, G6, G6b). Those runs verified rev
  4, whose save-load path (owed snapshot, binder wait) §7a retired on 2026-09-09. §7a says "Run
  G1/G5/G6/G6b after each step" and records no run. Cannot tell from the tree whether the as-built
  shape was ever gated. Ask.
- **MB11.** Doc §3.6: `tasks_defense` stays NOP'd "because the m_data surrogate still fires at
  world-ready". Code: the surrogate applies at world-create; the NOP stays because
  `tasks_defense`'s state is host-only m_data (`xrr_patch_client.script` comment). Stale reason.
- **MB12.** Doc §5 "Dead-on-arrival peer … the gate never flips and the hold never replays". Code:
  the actor spawns alive (≥ 0.01 hp) and is killed at world-live, so the first update and the replay
  do run. Doc stale.
- **MB13.** Doc §7 join clock: "Only the gap between the host's stamp and the boot's frozen frame is
  applied, signed." Code: forward-only (`delta > 0` in `xrr_inject_peer_gear`, logs "already ahead,
  kept"). `NET` matches the code.
- **MB14.** Code comment vs code (see §8a): `set_game_loaded` still speaks of "a save load's second
  LOAD_LEVEL (the gear bundle)", which §7a retired.

## 6. In-game test status (verbatim-ish)

- Status line: "implemented and verified in GAMMA (2026-09-05) … Verified gates: G1, G5, G6, G6b; G2,
  G3, G4, G7, G8, G9 unrun, as is the DETACH hold-drop."
- §7a: "Not done blind … Run G1/G5/G6/G6b after each step, not at the end." No run recorded.
  **The verified gates are for the retired rev-4 shape; nothing in the doc records a run of the
  as-built §7a shape.** This is the main question for the user.
- §8 G6's expected evidence ("host logs `snapshot owed` … pays it at `CLIENT_READY`; peer logs held
  first-update frames") and G6b ("first update held until `SNAPSHOT_END`") describe retired
  mechanisms; the gate text itself is stale.
- §7: "Open: the boot hold's abort path is unexercised (host killed mid-hold, past the 120 s
  ceiling)."
- §7: "A second DETACH deferred mid-boot — fixed, never exercised … no `deferring LOAD_LEVEL` line
  appeared."
- §7: "Error paths fixed in the same review round, never exercised" (failed ChangeLevel rollback,
  `WORLD_CREATE` with no boot discarded; cross-level transition then quickload rejoin for the m_data
  ordering).
- §7: "Open gates: a first-time peer …, and a deliberately broken manifest mod's `load_state`."
- **Ask:** has the §7a shape (boot hold waits for `SNAPSHOT_END`, save-load group from the
  alife-load seam) been run — host save load with a peer connected, both race orders? Has the
  DETACH hold-drop or the double quickload been seen?

## 7. Drop list

- Status block and revision history; issue #50 narrative and the `north-stash` stash.
- §1 measured timeline and GAMMA census numbers (keep one sentence of why in Decisions).
- §3.1 call-site table with line numbers (sites moved; the owed column is retired), §3.5 entirely
  (retired wait), §3.6 retirement list, §3.7 proto bump.
- §5 edge cases except what is folded (dead-on-arrival is now different; host-quits/menu abort is
  `reset()`, already folded as lifetime).
- §6 change list; §7a's original design note and steps; §8 gates as a plan.
- All `file:line` citations.

## 8. Code findings

(a) Wrong code comments
- `net/xrr_net_manager.cpp`, `XrrNetManager::set_game_loaded`: "From here a save load's second
  LOAD_LEVEL (the gear bundle) is not a boot request." A save load now sends one `LOAD_LEVEL`
  (DETACH) and a `WORLD_CREATE`; the second `LOAD_LEVEL` is gone. The call it sits on
  (`clear_boot_latches`) still matters for `boot_in_flight`.
- Same function: "Second seam for the LOAD_LEVEL lease: net_start2 misses it on a save-load
  rejoin." The first lease rides `WORLD_CREATE` (`xrr_level_send_world_create`). Probably stale
  wording; not checked whether the second seam is still needed.
- `net/xrr_net_rpc.cpp`, `dispatch_typed`: "The boot hold after a DETACH waits for this
  terminator." Every boot waits for it: `arm_await_bundle` runs on every `LOAD_LEVEL`.

(b) Suspected defects
- **A faction-screen peer keeps discarded-timeline info deltas across a host save load.** Info
  deltas go to joining peers (`include_joining=true`, `RJ send_info_portion`), and a peer that is
  connected but not loaded holds them (`RPC dispatch_typed`). On a host save load such a peer gets
  no message at all (`xrr_level_on_host_save_load`: "keeping pending peer"), so nothing drops its
  hold; when it later selects a character, its `LOAD_LEVEL` takes the not-in-game branch, which
  does not drop the hold either, and the stale gives/disables replay over the loaded world's
  snapshot. The design's own reasoning (a union snapshot cannot undo a discarded give) says this is
  wrong. Medium confidence: the path is read end to end, but not run.
- `SNAPSHOT_END` dispatched live (not held) never clears `m_await_group` (`RPC dispatch_typed` is
  the only clearer besides abort/refusal/reset). No reachable path found; low. Tied to the open §7
  item above.
- Held messages lose their `recv_ms` (`hold_actor_state` stores `{conn, raw}` only, replayed with
  0). Only matters to a held handler that reads `xrr_msg_queue_wait_ms`; none checked. Low.

## 9. Stale claims in other docs

- `docs/engine/networking.md` "The inbound queue and the dispatch pumps": the held types list
  ("info portions, `JOIN_ACTOR_PSTOR`, `PEER_PSTOR`, `JOIN_TASK_BULK`, `JOIN_PRE_COMPLETE`") — make
  "info portions" explicit as `JOIN_INFO_PORTIONS` and `INFO_PORTION_DISABLE`
  (`is_actor_state_msg`). Also "`XrrNetManager::set_game_loaded(true)` replays them" — right.
- `docs/engine/networking.md` "Gates around a transition": "The world cut and the gear bundle ride
  `LOAD_LEVEL` only for a same-level change" — they follow it as `WORLD_ROWS` / `WORLD_CREATE`.
- `docs/guides/session_lifecycle.md` Known gaps: the §7 link (replace per §4 above).
- `docs/designs/session/xrr_actor_pstor_ownership.md` §5.5/§9 "before first-update" claims — the
  design says so itself; that doc's own ledger owns it.
