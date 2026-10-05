# GAMMA co-op session triage — 2026-10-04

Two runs from one evening on the v1.4 build (protocol 116, exe built 2026-10-03 17:39). Host: Harbinger, GAMMA host install. Peer: pes, a remote install.

| Run | Time | Host log | Peer log | Ended |
|---|---|---|---|---|
| 1 | 00:41–04:21 | **lost.** Only the minidump `xray_player_10-04-26_04-20-43.mdmp` remains. | `xray_epilepsy (9).log` | Host CTD on disconnect; the peer then hit a FATAL |
| 2 | 04:21–08:13 | `xray_riabk.log` | `xray_epilepsy (10).log` | Clean exit on both sides |

The host `.bkp` dates from 2026-09-28 (v1.3), so run 1's host log did not survive the relaunch. The `.bkp` is not rotated on every launch. Archive the host log before relaunching whenever a run is worth keeping.

The host CTD is fixed separately. A save load while the game-over screen is up opened the main menu mid-load. The ALife rebuild then deleted the menu's dialog while the menu stayed flagged active, and disconnecting dereferenced the NULL dialog. The fix arms the host menu block in `xrr_level_on_host_save_load` for every host load. This document lists everything else.

## Findings

| # | Severity | Class | Finding |
|---|---|---|---|
| 1 | Bug | xrRazom | Peer item drops never reach the litter cleaner: `xrr_host_on_peer_item_drop` is not exported to `_G` |
| 2 | Crash (peer) | gap | Peer-side role predicates flip to "host" when the session drops under a live level |
| 3 | Visible desync | xrRazom | Join Phase-B item moves were dropped before the host avatar's mirror existed, so a stash diverged |
| 4 | Visible desync | gap | Emission-time `tb_tiny_cube` mutations never land on the peer |
| 5 | Latent | xrRazom | The death-settlement heuristic erased the freshly loaded PeerDb after a save load |
| 6 | Noise | gap | Peer-side surge and offline-combat sweeps look up the 65535 "no object" id |
| 7 | Minor | xrRazom | Join-time mirror weapon timeouts and one id collision |
| 8 | Noise | GAMMA | Four GAMMA script load errors repeat on every Lua VM boot |

### 1. Missing `_G` export for the peer-drop callback

`xrr_net_server.script:624` defines `xrr_host_on_peer_item_drop`. The `_G.` export block below it (lines 666–669) leaves it out. C++ (`raise_peer_item_drop`, `xrr_rpc_player_sync.cpp:421`) resolves the name by global lookup, so every drop logs:

```
! [05:46:08.372] [xrRazom][possess] drop: xrr_host_on_peer_item_drop missing — item 15154 dropped with no drop callback
```

That line appeared 34 times in run 2. The consumer is `xrr_patch_release_item_manager.script:30` (the `xrr_on_peer_item_drop` callback added in 6f2782223), so a peer's dropped items are never marked for the litter cleaner. **Fixed:** the export was added to that block.

### 2. Peer FATAL after losing the host: role predicates flip

Run 1, peer, 04:21:08. This was 0.3 s after `end_session` ran for "Connection dropped":

```
tasks_recover_mutant_data.script:115: attempt to index a nil value
  ← tasks_recover_mutant_data(134) ← task_objects(243) check_task ← task_manager(108) update ← bind_stalker(249)
```

- **What is nil:** the vanilla module-local `M[task_id]`. Only the host's quest state fills it, so on a peer it is always empty.
- **What normally prevents the crash:** three guards keep the functor off a peer. They are the `check_task` override in `xrr_patch_quests.script` (it clears `status_functor` when `XrrIsClient()`), the `HOST_ONLY` table in `xrr_patch_task_guards.script`, and the status wrapper in `xrr_patch_quests.script`.
- **Why they stopped working:** `XrrIsHost()` returns true when neither hosting nor connected (`xrr_core.script:48`). Once the connection drops, every guard takes the solo/host branch while the level is still ticking. The first actor tick ran the vanilla functor.

**Class: general gap.** Any peer-side state keyed on `XrrIsHost()` / `XrrIsClient()` goes solo the moment a session ends under a live level. The other `HOST_ONLY` status functors (assault, smart_control, top_10, veh_destroy, gd, RIOC) are exposed the same way. Two directions are possible:
- latch the role until the level unloads;
- or have a lost session leave the level synchronously.

Same-level reloads and a menu-initiated disconnect never hit it, because the actor stops ticking first.

**Fixed (Lua role latch):** `OnSessionLost` sets `XrrPeerWorldOrphaned` before scheduling its disconnect kick. While that flag is set and `level.present()` is true, `XrrIsHost()` returns false. The VM rebuild on the next game start resets the flag, and in the main menu `level.present()` is false. **Not covered:** the C++ `xrr_is_peer_session()` keys on the live link, so engine-side peer gates still go solo for those last frames.

### 3. Join Phase-B item moves dropped (container 29212)

Run 2, initial join. The host actor used stash 29212 while the peer was joining. Facts that arrived between `JOIN_PRE_COMPLETE` (peer 04:23:27) and `PEER_LIVE` (04:23:32) were dropped:

- 7× `ItemMove 36119: the host actor's avatar mirror is not registered — fact dropped`
- `ItemMove 8772 -> 29212: no local copy … divergence, fact dropped`, and the same line for 56595

Items 8772 (stalker_salamander_outfit) and 56595 (helm_ach7ex) stayed under local 52171 on the peer. Every later open of 29212 logged `taken locally … minting identity-less` and `reconcile_set … adopt_fail=1–2` (eight opens, 04:27 to 04:55). The mismatch partly healed after host transfers at 04:37 and 04:49. **Cause.** The host actor's inventory comes in the join bundle as `ITEM_SPAWN parent=HOST_ACTOR`. Those spawns sit in `s_pending_parented` until the avatar's mirror registers, because the mirror spawn queue waits out precache. In this run that was 04:23:32.5, after `PEER_LIVE`.
- A move of one of those items found no entity, so it was dropped (8772, 56595). The parked spawn then landed the item under the avatar, which was the stale position.
- A move whose destination was the host actor was dropped outright (the 7 moves).

**Fixed in `xrr_item_facts_peer.cpp`:**
- A move of an item whose spawn is parked retargets that spawn. If the destination is the world, the item is placed on the ground.
- A move to the host actor parks with the sentinel left undecoded until the avatar resolves, for up to `PARENTED_WAIT_FRAMES`.
- `ITEM_REMOVE` forgets parked moves.

There is no wire change. Run 1 shows the same family: 347 `ItemSpawn(parent) … never landed — fact dropped` (a burst at 02:53:25) and 16 `ItemMove: avatar mirror not registered`.

### 4. Emission `tb_tiny_cube` mutations

The mods are "265- NPCs Die in Emissions for Real" (`surge_manager_tb_covers.script`) and "125- New Safe Zones" (`TB_Coordinate_Based_Safe_Zones.script`). At emission they mutate or spawn `tb_tiny_cube` statics.

- **Host 04:36:41:** `sestore mutate -> peers: 36 ids`, with no worldseed delta. The peer gave up on all 36 (04:37:10).
- **Host 05:48:00:** 36 ids again. The peer reported 29 `gave up` and 7 `wears physic_destroyable_object locally (wire tb_tiny_cube)` followed by `retry gave up`.
- **After that:** those 7 ids recurred as `STATIC_RELEASED … section mismatch — skipped` at 05:51, 05:54, 06:17 and 06:33.
- **Run 1:** 183 `[sestore] mutation gave up: sec=tb_tiny_cube`.

**Investigated.** The cubes are New Safe Zones' PDA map-icon anchors, which Demonized's `surge_manager_tb_covers` also uses as surge-cover points. At emission or psi-storm start, `actor_on_update` calls `alife_create_item` at about 36 hard-coded positions across many levels, and releases the cubes when the event ends. On the host they are saveable, parentless, runtime fixtures (`xrr_is_static_world_seed_se`). They reach a peer through a world-seed delta when they online on the host's level, or in the join seed at LOAD_LEVEL. Two separate problems:

- **04:36 (noise).** Military has no cubes, so none onlined and no delta went out. `flush_se_mutations`, however, sends se-store mutations for every eligible fixture, offline ones included. The peer queued 36 mutations for fixtures it never had and gave up after `XRR_SEED_RETRY_FRAMES`. Nothing was lost: a fixture's blob rides its own delta or seed entry. **Fix:** skip a saveable seed fixture that is not in `s_host_seeded`.
- **05:48 (real, general gap).** 7 cube ids collided with `physic_destroyable_object` entities the peer still held. These were **host** break debris, received at 05:35:02 just before the military → deadcity transition. A peer never runs `GenSpawnReplace` (`PHDestroyable.cpp:160`). The host released those ids during or after the transition with no message to the peer, then re-minted them for the cubes. The removal broadcast is suppressed while `!g_pGameLevel`, and a non-saved object vanishes at a world rebuild with no release hook. The peer's copies outlived the transition, and every later STATIC_RELEASED replay for those ids was skipped as a section mismatch. **Class:** any host runtime world object released across a level transition leaves an orphan copy on the peer that can collide with the next tenant of its id. Debris and mod fixtures are both in this class. The run-2 host log was lost, so the exact host release path is unconfirmed. Finding 7's harmonica collision (id 32262) may be the same family.

**Fixed (repair on collision, not the root cause):**
- `xrr_release_squatter` (`xrr_entity_release`) now holds the rule the parented-spawn path already used: the host just minted the id, so a different local entity at it is stale and gets released, and the fact retries. It keeps our actor, our inventory, mirrors and avatars.
- The world seed calls it instead of waiting 3000 frames for the id to free itself.
- `spawn_item_into_parent` calls it instead of its own copy of the rule.
- `flush_se_mutations` skips saveable seed fixtures that are not in `s_host_seeded` (problem 1).

**Not covered yet:**
- The host still releases runtime objects silently across a level transition. The peer's a-life survives a cross-level transition, so an orphan that never collides stays on the peer as a ghost prop. Pinning this needs an archived host log.
- Two more sites could use the same helper: the world-object spawn (`try_link_existing_world_object` mismatch, which mints identity-less) and the ground-item link (`LinkOutcome::Blocked`). The harmonica collision goes through the ground-item path and is under separate investigation.

**Gameplay impact:** small. Without the cubes the peer's PDA shows no safe-zone icons. The safety itself is coordinate-based, so the peer is still protected inside a safe zone.

### 5. Death settlement against a freshly loaded PeerDb

Run 2, host. The peer died at 06:38:55 and the host loaded quicksave_10 at 06:38:59.061. At 06:38:59.202 the host logged 200× `settlement: <item> looted off 'pes' corpse — PeerDb entry erased`. The source is the "survived a frame = looted" heuristic in `xrr_possession.cpp` (around lines 1868–1885). It ran after the PeerDb reload from the sidecar but before `level objects removed`, so items still in the old world counted as looted.

A second `PeerDb Loaded` at 06:39:06 masked it here, and the peer got 205 of 205 items. A save landing between the erase and the reload would persist the loss. The settlement pass should not run once a host save load has started.

### 6. Peer-side sweeps over ids it doesn't have

`alife():object(id) ! invalid id specified` with a Lua stack:

- **Run 2, peer, 4580 total:** 3547 from `surge_manager_kill_objects_at_pos`, entered via `xrr_patch_weather.script:151 sched_peer_tick`, which runs `orig(mgr)` on the peer; 1033 from `sim_offline_combat.script:303`, a steady 4 per minute.
- **Run 1:** 1890 + 299 + 6 (psi storm).

The engine logs this only for id 65535 (`alife_simulator_script.cpp:44`). An id the peer lacks returns nil silently. So neither caller is looking up host-only objects: both pass the "no object" value.

- **Surge and psi-storm kill sweep (general gap).** Peer mirrors are spawned without a squad, so their `group_id` is 65535, and `kill_objects_at_pos` looks that up for every mirror on every sweep (`surge_manager.script:1337`, `psi_storm_manager.script:509`). The squad check after it skipped the kill, so nothing died on the peer, but only by accident. "NPCs Die in Emissions for Real" drops that check: with it enabled, the peer would kill mirrors by its own, actor-relative wave. The base Anomaly loop is identical; Preblowout Murder's `surge_manager` only adds sounds. **Fixed:** while connected, the peer skips `kill_objects_at_pos` on both managers. NPC deaths come from the host and replicate. The peer's own actor damage and death, the hide task and the effects stay local. Crows still die from the peer's sweep; a crow's death reaches the host through `xrr_on_crow_die`.
- **`sim_offline_combat.script:303` (xrRazom).** The wire carries a missing task giver as 65535. `apply_remote_task` turned it back into nil, but `OnPlayerTask`, `OnTaskSyncWith` and `OnJoinTask` then wrote the raw 65535 into `task_giver_id`, so the offline-combat cycle looked it up for every giverless story task. Offline combat is otherwise inert on the peer: its only triggers, the squad and smart-terrain `update()`s, are stubbed there. **Fixed:** all four sites normalise 65535 to nil.

Verified in-game: a full surge on the GAMMA test pair logged no `invalid id specified` on either side.

### 7. Minor

- **Run 2 join only:** 30 `mirror weapon arm timeout` / `NOT minted … waiting for the host's inventory snapshot` (peer 04:23:41–44). They did not recur on the 9 later entries. Run 1 had 34.
- **Id collision, run 2 (06:37:02):** host id 32262 was reused for a disassembled `prt_w_bolt_9` while the peer still held `harmonica_a` under that id, so the peer released its copy. Why the host's harmonica vanished without a release line is unverified.
- **Run 1, 75 `pending item props EXPIRED`:** the known X10 queue issue.
- **Run 2, host:** `lease id … already taken AT ALIFE LOAD … NO entity`, with 2–3 ids lost on 5 of 10 loads. No collision followed.

### 8. GAMMA script load errors (every VM boot, both sides)

| Script:line | Cause |
|---|---|
| `a_faction_prices.script:16` | `faction_stocks` nil; no mod in the list provides it |
| `mags_patches.script:4` | `magazine_binder` nil; its provider mod is disabled |
| `zz_ui_inventory_better_stats_bars.script:41` | `better_stats_bars_mcm` nil; its provider mod is disabled |
| `zzz_mspizza_godis_zoomcalc.script:113` | Syntax error: a C-style `/*` comment in Lua |

These are not co-op related. Causes were checked against this machine's `D:\GAMMA` modlist only.

## Healthy

- **Every world entry completed.** Run 2 had 10: 8 level changes and 2 save loads, each running LOAD_LEVEL → loaded → PEER_LIVE → `JOIN_PRE_COMPLETE` → shroud off. `spawn_fail` was never non-zero.
- **Host load time:** cross-level loads take 17–23 s from level change to `JOIN_PRE_COMPLETE`, including a 14–16 s main-thread freeze at `set_game_loaded`.
- **Double `set_game_loaded(true)` on host save loads is expected.** The first comes from `xrr_net_level_change.cpp`, the second from `actor_on_first_update` after the VM rebuild. Both are idempotent.
- **Wounded/rescue worked.** There were 4 down/rescue cycles. After the peer died, the reload restored 205 of 205 gear items, the money and the quickslots.
