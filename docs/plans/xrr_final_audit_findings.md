# Final Lua→C++ promotion audit — findings

Accumulated Wave-1 auditor output + Wave-2 verification notes.
Plan: `xrr_final_audit.md` (v2). Inventory: `xrr_audit_coverage_inventory.md`.

Status legend: `WAVE1` = raw auditor verdict, `VERIFIED` / `REFUTED` /
`ADJUSTED` = Wave-2 (Fable) check against engine source.

---

## Batch 1 (launched 2026-07-12)

### Slice 2 — Quests (WAVE1 complete)

**Overall: 10/10 modules STAY-LUA. Zero PROMOTE candidates.**

Key structural fact (high confidence, engine-cited): `CGameTask` /
`CGameTaskManager` (src/xrGame/GameTask.h:37-133, GametaskManager.h:1-49) are
dumb data containers — `CGameTask::UpdateState()` only calls Lua-registered
`task_state_functors` (luabind). All stage/target/completion logic lives in
the Lua `task_functor` / `task_status_functor` / `xr_effects` /
`xr_conditions` dispatch tables (task_manager.script, task_objects.script).
There is no engine choke point for the quest pipeline; the C++ side that
exists (PartyItemCount peer_db accessor, QUEST_* RPC transport,
`XrrNet():IsApplyingRemoteInfo()`) is already the seam and already reused.

Per-module (all STAY-LUA, confidence high unless noted):

| Module | Notes |
|---|---|
| xrr_patch_quests | Core lifecycle broadcast, team-aware presence functors, offer-capture (medium conf), silent-restore mute, story pseudo-id dispatch — all over Lua-only registries. RPC handlers do substantive Lua work → not DLL→Lua→DLL loops. |
| xrr_patch_quest_drx | DRX Questlines = third-party Lua state machine; nothing engine-backed. |
| xrr_patch_quest_spawns | One-line XrrIsHost() guards at the xr_effects dispatch layer. |
| xrr_patch_quest_story_dialogs | Pseudo-id delegation over Lua dialog tables. |
| xrr_patch_quest_story_effects | `xr_logic.pick_section_from_condlist` confirmed absent from src/xrGame — Lua-only choke point. Already reuses IsApplyingRemoteInfo() seam (xrr_net_script.cpp:83-84). |
| xrr_patch_task_guards | **confidence: low** — see fragility note below. |
| xrr_quest_serialize | Pure Lua serialization of Lua-only pstor/task state. |
| xrr_quest_reward | Ini-string parsing of Lua xr_effects arg encoding. |
| tasks_stash | Modified DRX content script; host gates + team item check. |
| tasks_pump_station_defense | Host gate + nil-hardening of Lua-only task table. |

**Fragility note (not a promotion, tracked as residual risk):**
`xrr_patch_task_guards` HOST_ONLY allowlists for xr_conditions / xr_effects /
task_status_functor (lines ~31-61) are static tables — a future vanilla/mod
functor that is host-only-unsafe and absent from the list runs unguarded on
peer. The universal `task_functor` wrap iterates dynamically and does not
have this problem. A `task_status_functor` outside both the allowlist and the
`check_task` universal suppression (xrr_patch_quests.script:701-707) would be
the failure shape; none observed in the current task set.

Wave-2 verification: pending.

### Slice 1 — World/env (WAVE1 complete, Wave-2 verified)

**Overall: 1 PROMOTE (campfire, VERIFIED), everything else STAY-LUA.**

#### PROMOTE #1 — Campfire sync → `CZoneCampfire::turn_on_script/turn_off_script` seam — **VERIFIED (Wave 2)**

Current Lua implementation (`xrr_patch_activatables.script:49-123`): wraps only
the two player-facing entry points (`campfire_go_on/off`) + a **host-only 1s
poller** over `campfires_all` diffing `is_on()` to catch everything else.

Engine facts verified against source:
- `m_turned_on` is written ONLY in `turn_on_script`/`turn_off_script`
  (src/xrGame/ZoneCampfire.cpp:73-91); no other C++ writer exists.
- The only C++ callers are the luabind binding (MosquitoBald_script.cpp:26-27)
  and commented-out debug code — every real toggle, from any Lua path, funnels
  through these two methods. True single choke point.
- Confirmed coverage holes closed by the seam: `smart_terrain.script`
  `turn_off_campfires_by_smart_name` calls `campfire:turn_off()` directly
  (bind_campfire.script:54, 343 for turn_on), and bind_campfire's internal
  state machine does the same (lines 264, 323, 326). Today these are caught
  only by the poller, up to 1s late.

Wave-2 implementation notes (beyond auditor's proposal):
1. **Hook must sit AFTER the `psDeviceFlags.test(rsR2|rsR3|rsR4)` gate** —
   both methods no-op on non-R2+ renderers; broadcasting before the gate
   would send transitions that didn't happen.
2. Guard `xrr_is_host()` + session-active. Peer applying an inbound campfire
   state calls the same `cf:turn_on()/turn_off()` — host gate prevents echo.
3. Keep the **join-bulk snapshot** (`xrr_collect_interactable_states`
   campfire section) — the seam is delta-only; joiners still need a snapshot.
4. Keep the peer→host request forwarding (SendInteract on use) in Lua — only
   the authoritative host broadcast moves to C++.
5. Deletes: 1s poller, `cf_prev_state`/`cf_next_check` bookkeeping,
   `campfire_go_on/off` broadcast wraps.

Criteria fired: 5 (patch fragility — partial call-path wrap) + 3 (host-side
per-second poller for state the engine can report instantly).

#### STAY-LUA (all others, per-module)

| Module | Notes |
|---|---|
| xrr_patch_anomalies | Zone layers, artifact paths, pulse anomaly = Lua binder state, no engine fields (CustomZone.cpp has no layer concept). Dyn enable/disable is HYBRID but the thing replicated is vanilla's *decision to skip* Enable/Disable near the player — never reaches C++; hooking CCustomZone::Enable/Disable would miss the skips. Pulse duplication (~200 lines of vanilla tuning) is inherent to overriding a file-local — noted, unfixable by seam. |
| xrr_patch_weather | Surge/psi phase timers = Lua state machines (CALifeSurgeManager is ALife-spawn-only, unrelated — verified claim by auditor). Weather selection, sleep, anabiotic = Lua-only. |
| xrr_patch_effects | Real choke point exists (ActorEffector.h AddEffector) and the Lua-binding rebind misses native C++ callers **by construction** — but those native callers (monster abilities) are already synced via the dedicated MONSTER_ABILITY_EFFECT channel with correct mirror/proximity semantics. Merging would be an architecture regression. Split is correct as-is. |
| xrr_patch_teleport | Gating logic already promoted (apply_teleport_filtered, xrr_net_manager_send.cpp:1732); remaining Lua is inherently patrol-API-bound. |
| xrr_patch_radio | No C++ item_radio class exists. Secondary note (low conf): hand-rolled Lua byte-blob encoder duplicates XrrWriter/XrrReader — infra cleanup candidate, not an engine-seam finding. |
| xrr_patch_mines | txr_mines timer/witness state is Lua-only; planted entity already rides the world-items engine channel. |
| xrr_patch_routes | txr_routes = mlr_utils vars + save-state, no engine representation. |
| xrr_patch_activatables (rest) | Instruments/button/door = Lua binders; engine `doors::door` (doors_door.cpp) confirmed unrelated to ph_door.script. |

### Slice 5 — Infrastructure (WAVE1 complete, Wave-2 verified)

**Overall: 1 PROMOTE (save/load, VERIFIED — top finding of Batch 1),
1 PARTIAL (OnLoadLevel, VERIFIED with constraint), 2 PROMOTEs REFUTED
(reclassified STAY-LUA), everything else STAY-LUA.**

#### ~~PROMOTE #2~~ — Peer Esc-menu save/load block — **RECLASSIFIED (user, 2026-07-12): intentional behaviour, not a bug**

User decision: the peer-session block on menu save/load is deliberate. The
follow-up is **UX, not promotion**: grey out / visually disable the Save and
Load entries in the peer's pause menu while a co-op session is active, so
the block is communicated instead of silent. No console-command forwarding.
(Facts below kept for reference — the call-path analysis stands.)

Verified facts:
- The Lua delegation (`xrr_callbacks.script:347-362`,
  `on_before_save_input`/`on_before_load_input`) covers ONLY the
  `level_input.script` keybind path (F5/F9).
- The Esc-menu Save dialog (`ui_save_dialog.script:258`) and Load dialog
  (`ui_load_dialog.script`) plus the hard-save button call
  `exec_console_cmd("save/load ...")` directly — they never fire those
  callbacks.
- On a peer those land in `CCC_ALifeSave` (console_commands.cpp:1023-1027)
  and `CCC_ALifeLoadFrom` (:1110-1114), whose `xrr_is_peer_session()` blocks
  do `Msg(...); return;` — **no forward, no UI feedback**. The peer clicks
  Save/Load in the menu and nothing visibly happens.
- The precedent is one function away in the same file: `CCC_LoadLastSave`
  (:1198-1202) already forwards via `xrr_send_peer_load_last_save_request()`
  (bridge fn in xrr_engine_bridge.h, zero-arg, backed by
  `XrrNetManager::send_peer_load_last_save_request`).

Proposed fix (as auditor, confirmed): call the existing zero-arg bridge
forwards (`xrr_send_peer_quicksave_request` equivalent for save, load-last-
save for load) inside those two blocks instead of silently returning. Single
choke point — closes keybind, menu-dialog, and hardsave paths at once. Keep
the Lua handlers (harmless; they intercept F5/F9 earlier and skip vanilla
save-naming busywork; no double-send since interception prevents the console
command from firing on that path).

Wave-2 semantic caveats (user decision needed before implementing):
1. `save <name>`: forwarding drops the peer-chosen save name (host numbers
   its own quicksave). Acceptable — saves live host-side — but a visible
   "save delegated to host" tip would help.
2. `load <file>`: the peer's load dialog lists the peer's LOCAL (pre-join,
   stale) saves. Forwarding as "host: load your last save" loads something
   other than what the user clicked. Options: (a) forward as last-save
   anyway, (b) keep blocking but surface visible UI feedback instead of a
   silent console Msg. Recommend (b) for named loads + (a) semantics only
   where no name was given.

Criteria fired: 5 (partial call-path wrap — the definitive example of the
audit's thesis) + fixes a silent in-game failure.

#### PARTIAL — OnLoadLevel same-level-reload branch duplicated in Lua — **VERIFIED, downgraded priority**

Confirmed: `handle_load_level` (xrr_rpc_join.cpp:334-336) computes
`same_level` BEFORE the Lua call and (:358-371) re-arms all rejoin state
after it; Lua `OnLoadLevel` (xrr_net_client.script:483-493) independently
re-derives `level.name() == level_name` and issues the disconnect. Two
computations of one condition — drift risk is real but small.

Wave-2 constraint the auditor missed: the Lua branch's `CreateTimeEvent`
deferral is load-bearing — an immediate disconnect inside `dispatch_pending`
would tear the level down under the RPC dispatcher (same UAF family as
597dd0968). Promotion must add a C++ deferred-disconnect (pending flag
consumed in `XrrNetManager::update` after dispatch drains), not a direct
`Console->Execute("disconnect")`. Feasible, but not the one-liner the
auditor implied. Priority: low.

#### REFUTED (Wave 2) — actor_on_sleep / actor_on_interaction "round trips"

Auditor flagged these per the mandatory DLL→Lua→DLL check (handler body =
single `SendPeerAnim` call with hardcoded payload). Refuted: both callbacks
are fired FROM Lua (`ui_sleep_dialog.script` / `xr_motivator.script` via
SendScriptCallback), so the chain is Lua→Lua→DLL — not the forbidden
pattern. No engine choke point for "sleep begins"/"mutant struggle" exists
(auditor agreed). Reclassified **STAY-LUA**. No action.

#### STAY-LUA (rest of slice, notable reasoning)

- `xrr_core`: MCM push, alife wrappers, predicates — canonical essentials-
  Lua. pstor bridge fns are C++→Lua DATA QUERIES of Lua-only state, not
  round trips.
- `xrr_net_client`: task shadow/anchor resolver, stats/condition blobs,
  session-end UI — all Lua-only state translation with real work per hook.
- `xrr_net_server`: join orchestration, stash deploy, treasure/trade helpers
  — real Lua-only decision logic precedes every C++ call.
- Minor cleanup noted: `OnPlayerConnected` in xrr_net_client.script:95-102
  is never exported to `_G` — dead code (peer tips arrive via host's
  OnClientReady broadcast instead).

---

## Batch 1 rollup — ranked promotion backlog

1. **Campfire → CZoneCampfire seam** (slice 1) — no observed bug, but
   deletes a permanent 1s poller and closes two real bypass paths; clean
   single-choke-point promotion.
2. **OnLoadLevel same-level branch → C++** (slice 5) — correctness
   hardening only; needs deferred-disconnect plumbing; do opportunistically
   or skip.

UX task (was promotion #1, reclassified by user 2026-07-12): grey out /
disable Save & Load in the peer's pause menu during a session — the console
block is intentional; make it visible instead of silent.

Secondary/cleanup (not promotions):
- task_guards static HOST_ONLY allowlist fragility (slice 2) — residual risk note.
- xrr_patch_radio hand-rolled Lua byte-blob encoder duplicates XrrWriter (slice 1) — infra cleanup.
- Dead `OnPlayerConnected` in xrr_net_client (slice 5) — delete when convenient.

Batch-1 headline: **3 promotion candidates out of ~24 modules audited; the
Lua layer is overwhelmingly correctly Lua** — the quest/task system, world
scripting (condlists, xr_effects), and UI/news layers have no engine
representation to promote onto, and where seams exist (teleport filter,
rename, sound, world-items, monster abilities) they are already promoted.

---

## Batch 2 (launched 2026-07-12)

### Slice 3 — NPC/social (WAVE1 complete, Wave-2 verified)

**Overall: 1 PROMOTE (disguise v2 evaluator, VERIFIED with scope notes),
everything else STAY-LUA.**

#### PROMOTE #3 — Disguise v2 host suspicion evaluator → new `sync/xrr_disguise_sync.cpp` — **VERIFIED (Wave 2)**

Current shape (`xrr_patch_disguise.script:225-456`): a host-side Lua
evaluator, throttled to 4 Hz (line 484), that for EVERY disguised peer proxy
iterates ALL `db.OnlineStalkers`, per NPC doing engine crossings —
`npc:see(proxy)`, positions, `character_community`, plus per-tick
`force_set_goodwill` ally-pinning for the host actor and every companion.
Suspicion/memory state lives in Lua tables (`host_memory`), and the whole
thing runs under a pcall shield (lines 491-497) added after a
mid-tick-nil crash class — direct evidence of the stability criterion.

Verified engine touchpoints (both ends already C++):
- Inputs: `PeerPlayerData::disguise_faction/disguise_item_factor/
  disguise_spike` (xrr_peer_data.h:54-63).
- Outputs: `ExposeProxy`/`SendDisguiseSuspicion` bindings
  (xrr_net_script.cpp:869-874); apply side
  `xrr_apply_disguise_community` (xrr_relation_sync.cpp:489, 4 call sites).

The Lua middle — the O(proxies×NPCs) loop, memory expiry, ally pinning — is
exactly the "heavy sync logic belongs in C++" profile: hand-ported vanilla
`calculate_npc_suspicion` formula, hot path, fragile deref chains.

Wave-2 scope notes (auditor missed both):
1. **Cost is conditional** — the heavy loop runs only while ≥1 peer is
   actually disguised (idle cost = peer-count check + pset build at 4 Hz).
   Perf criterion fires during disguise play, not constantly.
2. **The expose-penalty half is not free to port**: `host_expose` calls Lua
   `game_relations.change_faction_relations` /
   `change_factions_community_num` / `is_faction_unaffected` and
   `gameplay_disguise.get_npc_awareness` (ini-driven). Options: port via the
   existing relation plumbing in `xrr_relation_sync.cpp` + direct pSettings
   awareness reads, or (simpler first cut) keep the penalty half as ONE Lua
   callout fired from C++ — that's real Lua-only relation-table work, not a
   round trip. Either way this is a medium-sized feature, not a quick win.

Criteria fired: 2 (performance, conditional) + 3 (stability — pcall shield)
+ 4 (reuse — inputs/outputs already in C++ structs).

#### STAY-LUA (rest of slice, notable reasoning)

| Module | Notes |
|---|---|
| xrr_patch_meet | Meet scheme = Lua ALife scheme; outputs already ride CSoundPlayer::play + AI_BULK. Posture predicates read engine-synced WPN_STATE_EDGE flags via existing facade. |
| xrr_patch_wounded | Dialog actions forward over the generic QUEST_ACCEPT pseudo-id channel (engine-backed transport, Lua content) — the intended pattern. |
| xrr_patch_companions | Same QUEST_ACCEPT delegation; squad state already covered by SQUAD_REGISTRY C++ sync. |
| xrr_patch_disguise v1 + HUD | 1 Hz community diff poll must stay Lua (`character_community` has no change notification); apply half already C++. HUD paint = Lua. |
| xrr_patch_warfare | Expensive part (NearestPlayerInRangeXZ) already promoted; rest is bounded smart-terrain bookkeeping. Collectors consumed by XrrSquadSync = correct factoring. |
| xrr_patch_pda | Rankings/PDA-info ride deliberate opaque-blob RPCs (schema-free C++ by design — content mods change the schema). Low-conf note: ranking request does a 65534-slot alife scan, but 5s-per-peer cooldown bounds it. |
| xrr_patch_encyclopedia | Reference example of correct factoring — wire/dedup/join-bulk already in XrrEncyclopediaSync (C++); only ini-driven content lookup remains Lua (unlock tables have no engine existence). |

### Slice 4 — Player/economy + UI strays (WAVE1 complete, Wave-2 verified)

**Overall: 1 PROMOTE (client alife-create gate, VERIFIED), everything else
STAY-LUA (13 modules incl. all 6 UI/infra strays — no surprises found).**

#### PROMOTE #4 — Client-side `alife():create/register` block → gate the luabind bindings in C++ — **VERIFIED (Wave 2)**

Current shape (`xrr_patch_client.script:102-161`): on the peer,
`_G.alife_create` is replaced and `alife().create` / `alife().register` are
monkey-patched on the luabind object to block client-side spawning; the
original is stashed in `_G.xrr_alife_create_orig`.

Verified fragility (grep, 4 files):
- `xrr_patch_workshop.script:38-47` — save/swap/restore dance around
  `sim.create` (pcall-guarded so an error can't leave the gate open, but
  the pattern is inherently fragile).
- `xrr_patch_anomalies.script:302` and `xrr_net_client.script:674-690` —
  call the stashed `_G` original directly; depend on capture order.
- The block itself relies on luabind per-object member assignment sticking
  across `alife()` calls and on xrr_patch_client running before any consumer
  — a load-order race by construction.

Proposed seam (auditor's, confirmed with design notes): gate the Lua-facing
binding wrappers in `alife_simulator_script.cpp` (:643-646 create overloads,
:662 register) on a peer-session predicate. Engine-internal C++ spawn paths
(mirrors, proxies) call the class methods directly and are untouched —
baseline single-player behaviour unchanged when no session is active.

Wave-2 design notes:
1. Gate predicate is **peer-session-active** (cf. `xrr_is_peer_session()`),
   NOT `xrr_is_host()` — and must leave solo play byte-identical.
2. For the legitimate client-create sites, prefer exposing ONE direct
   bypass binding (e.g. `xrr_alife_create_direct(...)`) over a
   toggle-flag pair — call sites switch to it and the swap/restore
   pattern disappears entirely, with no restore-on-error hazard.
3. The semantic parts of the Lua wrapper stay: sleepbag-deploy forwarding
   (`ph_sleepbag` → SendPeerStashDeploy + stub) and the `level_changer`
   allowance are policy, not gating.

Criteria fired: 3 (stability/churn) + 4 (reuse — 4 modules depend on it)
+ 5 (patch fragility — load-order race, per-object luabind patch subtlety).

#### STAY-LUA (rest of slice, notable reasoning)

| Module | Notes |
|---|---|
| xrr_patch_inventory | Tronex UI menu construction is Lua by convention; SendGiveItem wire already engine-backed. |
| xrr_patch_workshop | Craft/cook/repair = Lua UI flows; discharge rides SetRemainingUses → REMAINING_USES mutate (engine-backed); result spawn rides actor-parented take hook. Bypass dance resolved by PROMOTE #4. |
| xrr_patch_currency + xrr_currency | " RU" suffix was only ever string literals at Lua display sites — documented no-choke-point case. |
| xrr_patch_client (rest) | Sim-disable sweep = vanilla Lua behavior-tree classes, nothing to hook (C++ mirror AI cut already exists; some evaluator NOPs possibly redundant on top — low-conf observation, not confirmed dead). Wounded pstor reads ride shipped NPC_LOCK_RESULT snapshot. |
| xrr_patch_common | All 13 hooks = thin Lua glue over already-existing engine channels (TRANSITION_PENDING, STAT_INCREMENT, QUEST_REWARD, WORLD_HUD_TIMER, stash-removal seam). |
| xrr_achievement_sync | Wire/dedup/fan-out already in XrrAchievementSync C++; Lua keeps only vanilla reward semantics. Correct split. |
| UI strays (chat, peer_hud, mcm, ui_peer_faction, ui_main_menu, ea_prefetcher) | All clean: throttled polls or one-shot; the two per-frame `Update()` pumps (faction dialog, main menu) are the documented deliberate pre-game message pumps, not stray hot loops. |

---

## FINAL ROLLUP — full audit complete (both batches, 2026-07-12)

**~37 modules audited across 5 slices. 4 verified promotion candidates.
Everything else is correctly Lua** — the dominant pattern found is thin Lua
glue over already-promoted engine channels, which is the intended
architecture working.

Ranked promotion backlog:

1. **Campfire → CZoneCampfire::turn_on_script/turn_off_script seam**
   (slice 1) — small, clean; deletes a permanent 1s poller and closes two
   real bypass paths. Hook AFTER the psDeviceFlags gate; keep join-bulk
   snapshot + Lua request forwarding.
2. **Client alife-create gate → alife_simulator_script.cpp bindings**
   (slice 4) — small; kills a load-order-racy luabind monkey-patch and the
   swap/restore bypass pattern spread over 4 files. Add one
   `xrr_alife_create_direct` bypass binding.
3. **Disguise v2 suspicion evaluator → new sync/xrr_disguise_sync.cpp**
   (slice 3) — medium feature; 4Hz O(proxies×NPCs) Lua loop with engine-
   backed ends and a pcall shield. First cut keeps the expose-penalty half
   as one Lua callout.
4. **OnLoadLevel same-level branch → C++** (slice 5) — low; needs deferred-
   disconnect plumbing; opportunistic only.

UX task (not a promotion): grey out / disable Save & Load in the peer's
pause menu during a session (block itself is intentional — user decision
2026-07-12).

Cleanup notes: task_guards static allowlist fragility (slice 2);
xrr_patch_radio Lua byte-blob encoder duplicates XrrWriter (slice 1); dead
`OnPlayerConnected` in xrr_net_client (slice 5); possibly-redundant client
AI evaluator NOPs atop the C++ mirror cut (slice 4, low conf).

Refuted along the way: actor_on_sleep / actor_on_interaction "round trips"
(Lua-fired, not DLL→Lua→DLL); effects-module AddEffector "gap" (monster
abilities correctly ride their own channel).

---

## IMPLEMENTATION STATUS (2026-07-12, working tree — uncommitted)

Candidates 1–3 implemented across two sessions (parallel account started,
second session completed + reviewed). **Wire-neutral**: campfire reuses
INTERACT type 0, disguise reuses the existing DISGUISE_* channels — no new
XrrMsgType, protocol stays 42. NOT built / NOT in-game tested yet.

1. **Campfire** — `xrr_on_campfire_toggle` seam in
   `CZoneCampfire::turn_on_script/turn_off_script` (inside the psDeviceFlags
   gate), impl in xrr_rpc_world.cpp; 1s Lua poller + cf_suppress deleted from
   xrr_patch_activatables; peer request path kept (host now skips its own
   SendInteract — the seam broadcasts). Verified: all live vanilla toggle
   paths are is_on()-guarded/edge-triggered (bind_campfire net_spawn,
   smart_terrain 12000-game-sec throttle) — no broadcast flood; the
   dispatch-relay + seam double-send to non-originating peers is idempotent.
2. **Client alife-create gate** — gated create/register wrappers in
   alife_simulator_script.cpp + ungated `alife():xrr_create_direct` alias;
   armed via `XrrNet():SetClientCreateGate` from xrr_patch_client.apply
   (cleanup disarms), scoped bypass `SetClientCreateBypass` for the workshop
   craft window; gate state in xrr_mirror_registry.cpp, inert outside a peer
   session. Monkey-patch + `_G.xrr_alife_create_orig` swap/restore removed
   from xrr_patch_client / xrr_patch_workshop / xrr_patch_anomalies /
   xrr_net_client. create_ammo deliberately ungated (old patch never covered
   it).
   **Post-test fix (2026-07-12): actor-parented spawns (id_parent == 0) are
   exempt from the gate.** The airtight C++ gate was stricter than the old
   monkey-patch, which itms_manager's direct `alife():create` (ItemProcessor,
   itms_manager.script:1340) escaped — peer-log evidence showed the gate
   blocking bolt replenish on load, debug spawn-to-inventory
   (UIDebugISpawner), and sleepbag pack-up return. Policy: the peer owns its
   own inventory (delta-inventory reporting syncs actor-parented items like
   pickups — same principle as the existing xrr_spawn_actor_item C++ path);
   the gate blocks only host-owned spawning (world / other-parented).
   register is likewise exempt for objects with ID_Parent == 0.
3. **Disguise v2 evaluator** — `xrr_disguise_host_tick` in
   sync/xrr_relation_sync.cpp (existing file, not a new module), self-
   throttled 4 Hz off XrrNetManager::update. Lua pushes tuning via
   `XrrPlayers():SetDisguiseCfg/SetDisguiseFactors/SetDisguiseAwareness`
   (refresh_host_config, re-pushed on MCM change); expose penalty stays Lua
   (`_G.XrrDisguiseExposePenalty`, pcall callout, fail-safe 0). Port measures
   stay/memory in real ms (Lua's game-time ÷ time_factor cancels —
   deliberate). Hardening added in review: per-NPC memo growth capped at 24h
   (repeated ×memory_multi would overflow u32 / UB float→u32 cast). Lua host
   evaluator (~240 lines) deleted; now-dead per-proxy Lua accessor bindings
   (ProxyDisguiseFaction/ProxyTrueFaction/ProxyDisguiseItemFactor/
   ProxyDisguiseSpike/ExposeProxy/SendDisguiseSuspicion/GetPeerHostIdAt .defs)
   removed — the C++ evaluator calls the free functions directly.

Cleanup done: dead `OnPlayerConnected` deleted from xrr_net_client.script.

Not implemented: #4 OnLoadLevel dedup (low, "opportunistic or skip");
radio byte-blob encoder cleanup.

**UX task DONE (2026-07-12, uncommitted, NOT built/tested):** peer pause-menu
Save/Load grey-out. New engine method `CUIMMShniaga::SetButtonDisabled(name,
disabled)` (UIMMShniaga.cpp/.h) greys a menu button by window name and
`OnBtnClick` swallows clicks on a disabled one (covers mouse + keyboard Enter);
disabled set keyed on the live wnd, cleared in `SetPage` before the list is
deleted (no stale-pointer alias). Bound as `shniaga:SetButtonDisabled` in
UIWindow_script.cpp. ui_main_menu.script (xrRazom override) calls it for
`btn_save` + `btn_load` when `XrrIsClient() and level.present()`. "Last save"
(`btn_lastsave`) stays active — it already delegates load_last_save to the
host. Vanilla/host/solo untouched (method inert unless called).
