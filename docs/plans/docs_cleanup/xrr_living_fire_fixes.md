# Ledger: docs/designs/world/xrr_living_fire_fixes.md

Package G, target `docs/gamma/mods/new_tasks_itheon.md` (existing note). Paths are relative to
`src/xrGame/xrRazom/` unless stated. `NTA` = `xrRazom/gamedata/scripts/xrr_patch_nta.script`;
`TLF` = mod 403's `tasks_the_living_fire.script`; `NU` = mod 463's `nta_utils.script` (the winning copy);
`ZX` = mod 403's `z_nta_xr_effects.script`.

## 1. Verdict

**TRIM confirmed, but nothing unbuilt is left to keep as a proposed doc.** PR 88 merged (shipped at
proto 116; the README "proposed" row is stale). Every fix landed:

| Fix | State | Anchor | Home |
|---|---|---|---|
| 0 — info under the identity swap | **landed** (rev-4 shape) | `CXrrPeerAvatar::TransferInfo` / `HasInfo` forward to `g_actor` (`player/xrr_peer_avatar.cpp`) | **already in** `engine/actor-avatar-npc.md` ("the avatar has no info portions of its own"), `player_sync.md` (avatar overrides), `npc_mirror_sync.md` (condlists under the swap). Note points |
| 1a — `xrr_patch_nta` revenge/finale | **landed, changed shape** | `NTA` `install_peer_spawn_guard`, `install_living_fire`, plus `install_living_fire_quake` (not in the design) | mod note (the only fix that is mod-specific) |
| 1b — peer hit reaches stalker listeners | **landed exactly** | `xrr_handle_peer_npc_hit` `stalker_target` exemption (`net/xrr_rpc_npc_hit.cpp`) | **already in** `engine/actor-avatar-npc.md` (invulnerability and relayed hits) and `npc_mirror_sync.md` (GAMMA before-hit table, Living Fire row). Note points |
| 2 — non-saved runtime zones | **landed, changed shape** (seed retired) | `build_cut` keeps unsaved zones; `xrr_rows_carry_root` (`sync/xrr_world_rows.cpp`); creation rows' unsaved skip exempts zones (`sync/xrr_creation_rows.cpp`); `xrr_is_static_world_seed_se` zone exemption (`sync/xrr_world_seed.cpp`) | **already in** `world_sync_objects.md` (The cut: "Unsaved zones are kept"). Note gets the recipe in one line |
| 3 — runtime explosives | **landed**; (a)'s join-auth clause **moot** | see §2 | **no guide holds it** — belongs to package I (`item_sync.md`) / W1 (`world_sync_objects.md`), not the mod note |

The proposed-doc remainder would be empty: the stale-tombstone follow-up (§3.3) is moot (no static
release replay to joiners exists any more; no `s_released_statics`), and G14 is a test gate, not a
design. **Recommendation: delete the source outright; open gates go to the note's known gaps and the
memory note.**

Profile (cite text; the doc's line numbers drifted): `+403- New Tasks - iTheon` (line 462, doc says 460),
`+463- Tasks QoL Pack - Serious` (line 141, doc says 139), `-Pre-0.9.3.1 Saves Fix` (154, disabled),
`+G.A.M.M.A. Close Quarter Combat` (365, Ballistics Overhaul's winning `grok_bo.script` per the design).

## 2. Facts to fold

### Into `new_tasks_itheon.md` (new section "The Living Fire")

- **Peer spawn guard** (`NTA` `install_peer_spawn_guard`): `nta_utils.spawn_at_position` returns nil on
  a peer (`XrrIsClient()` per call). It is the mod's spawn choke point (`NU` `spawn_helper` /
  `mass_spawn_helper` call it bare, so the module-table swap reaches them). Peer mirrors run `[death]`
  effects and before-hit too, and `alife_create` returns nil there. Replaces the old per-effect death
  guards (`install_death_effect_guards` — confirmed gone). Consequence: a peer still runs the rest of
  a death effect; `ZX` `xr_effects.destroy_with_explosion` calls `safe_release_manager.release({id})`,
  which the peer's srm refuses (`[xrRazom][srm] refused host-owned …`, one line per death; see §4).
  Callers that dereference the returned id run only from task status functors, which a peer never runs
  (`xrr_patch_quests.script` `check_task` wrap).
- **One owner per branch on Prometheus** (`NTA` `install_living_fire`, `skip`/`wrapped`): `TLF`
  `npc_on_before_hit` is re-registered (unregister the original value, register the wrapper, and write
  the module entry so a later registration by the mod also gets it).
  - Not Prometheus (`get_story_object_id("the_living_fire_prometheus")`) → return.
  - Peer: skip once `the_living_fire_endgame_finale` is given (the host owns release, explosions, info).
  - Host, hitter is a player dummy: skip before the finale (that peer's machine runs its own revenge;
    run under the swap, the mod's 2 s time event would fire with `db.actor` restored and burn the
    host); after the finale skip only if `level.object_by_id(shit.weapon_id)` is nil, logging
    `![xrRazom][nta] living fire: peer weapon … unresolved`.
  - A skipped hit is zeroed and healed (`shit.power = 0`, `npc:set_health_ex(1)`), as the mod does to
    every hit on him, so damage an earlier listener applied by script (Ballistics Overhaul) cannot kill
    him.

  | Shooter | Before the finale info | After it |
  |---|---|---|
  | host | host burns and dies for real | the mod's finale |
  | peer, on the peer | sound, no zone (spawn inert), the peer dies for real | nothing |
  | peer, on the host (needs fix 0 + 1b) | skipped | the mod's finale under the swap: release, explosions, `_killed_gg` |

- **The revenge is a real death in a session** (`NTA` `install_living_fire`, the
  `prometheus_kill_actor` replacement): repeats `TLF` `prometheus_kill_actor`'s sequence (sound; after 2 s
  `zone_zhar` at the actor via `spawn_helper`, inert on a peer; after 0.2 s death) but ends in
  `db.actor:kill(db.actor)` instead of `set_health_ex(0)`, because a script's lethal health write on the
  local player only downs them in a session (`xrr_wounded_on_external_health`, see
  `engine/actor-avatar-npc.md` "Scripted health writes and death"). Both callers (before-hit revenge,
  stage-25 timer) call it bare, so one module swap covers them. Solo / no session → original.
- **The `hit_already` latch is cleared by the patch** after each revenge (`debug.setupvalue` on
  `TLF` `npc_on_before_hit`'s upvalue, index found once with `NTA` `upvalue`; missing → log
  `… hit_already not found — latch not cleared`). A death does not always rebuild the VM: GAMMA's
  soulslike mode vetoes `actor_on_before_death`; a dead peer's "load last save" is a host request.
- **The quake is relayed** (`NTA` `install_living_fire_quake`): after `TLF` `earthquake_effect`, the
  host relays two sounds and `camera_effects\earthquake.anm` (cam id 3) through `xrr_patch_effects`
  (`relay_sound`, `relay_cam`), and stops the cam after 6 s on its own timer, mirroring the mod's.
- **The fire ring reaches peers** through the general layer: `NU` `spawn_at_position` with
  `is_anomaly` writes `object_flags = 31` (clears `flCanSave`) through `utils_stpk`; the cut and
  creation rows keep unsaved zones anyway → `world_sync_objects.md` (The cut). A peer standing in the
  host's fire is burned by its own copy (zone damage is local, `xrr_relay_npc_hit_to_peer` drops zone
  hits).
- **The quest's explosions reach peers** through the general explosive path (§2, fix 3 below; link
  wherever its writer puts it).
- **Hover pose, PDA news, weather FX** came from the same investigation and are general mechanisms
  documented elsewhere (`npc_mirror_sync.md` / `world_sync_creatures.md` script-animation at mirror
  spawn; `quest_task_sync.md` PDA news share scope; weather FX relay). The note names them in one line,
  no detail.

### Fix 3 — for package I / W1 (not the mod note)

All four parts are in the tree:
- **(a) Membership by origin**: `xrr_item_rides_world_channel` (`sync/xrr_item_facts_host.cpp`): a
  parentless `CSE_ALifeItemExplosive` is a world-item member only when `m_tSpawnID == -1` (a script
  create). `MarkPlantedExplosive` / `s_planted_explosives` are gone (`lua_api.md` already lists the
  binding as removed). Changed shape vs the design: a saveable runtime mint now reaches peers as a
  creation row (`xrr_on_alife_object_added` → `WORLD_FIXTURE`), an unsaved one as `ITEM_SPAWN` at its
  online edge (`xrr_on_world_item_online`, which skips anything `xrr_rows_carry_root` holds).
  `JOIN_EXPLOSIVES_AUTH` no longer exists, so the design's join-auth skip is moot.
- **(b) Script `explode` refused on a peer** for a ground explosive item: `CScriptGameObject::explode`
  (`src/xrGame/script_game_object2.cpp`), `xrr_is_peer_session() && xrr_is_explosive_item(&object())`
  (`src/xrGame/ExplosiveItem.cpp`). Silent (see §4).
- **(c) `EXPLOSIVE_EXPLODE` waits for its object**: `xrr_handle_explosive_explode`
  (`sync/xrr_destroyable_sync.cpp`) queues `PendingExplosion{section, initiator, pos, normal}` when the
  peer's CSE is online without a client object or is a runtime mint (`m_tSpawnID == -1`);
  `xrr_tick_pending_explosions` drains via `xrr_drain_deferred` (`sync/xrr_item_facts.h`), 600 frames,
  dropping on a section mismatch. An offline all.spawn CSE, or none, stays a silent drop.
- **(d) Replay through the vanilla event**: `xrr_force_explode_object` (`ExplosiveItem.cpp`) builds the
  `GE_GRENADE_EXPLODE` packet and calls `CExplosive::OnEvent`, getting the `flExploding` guard and the
  `m_fExplodeDuration` reset; `replay_explosion` sets `s_peer_explosion_in_progress` around it.

## 3. Decisions worth keeping

- **D1 — the revenge is a real death, for a peer too** (user's call). Cost accepted: a peer's "load
  last save" makes the host load its last save, rewinding the party; with `xrr_allow_peer_save_load` off
  the peer stays dead until a host save-load. Rejected alternative for the peer arm: keep
  `set_health_ex(0)` (downed, rescuable) and `kill` only on the host.
- **D2 — 1b on GAMMA**: a peer's hit behaves as the host's, including damaging engine-invulnerable
  neutral stalkers through Ballistics Overhaul; story NPCs stay protected by GAMMA's own lists, and the
  mod registers Prometheus in `grok_bo.invincible_npcs_sections` (`z_nta_compatibility.script`).
- **D3 — fix 0's shape**: forward `TransferInfo` and `HasInfo` on the avatar, not bind its registry to
  id 0 (that leaves `OnReceiveInfo` on the avatar, so host `actor_on_info_callback` listeners miss a
  swapped give) and not redirect `TransferInfo` alone (leaves `has_info` under the swap reading the
  avatar). `engine/actor-avatar-npc.md` "Info portions" has the mechanism but **not** the two rejected
  shapes; they belong there (package E's file), not in the mod note.
- **Rejected for the finale shot**: forwarding it as a use-intent verb from the NTA patch — per-mod wire
  for something vanilla's hit path already does (1b instead).
- **Not restored, cosmetic**: the `zone_zhar` under a shooting peer (a peer cannot create; no request
  path). The kill and sounds still happen.
- **Fix 3 membership is by origin (`m_tSpawnID`)**, not a tag: any runtime explosive item rides,
  including one a player drops (`explo_metalcan_powder`).

## 4. Open items

| Item | Code check | In-game | Home |
|---|---|---|---|
| G2b soulslike: host respawns, second early shot punished, finale still works | latch clear is in place | never run | note known gaps, † |
| G3 peer kills a quest Sin stalker / poltergeist: no CTD, one `[srm] refused` line each | spawn guard in place | partial: four poltergeist deaths logged the `[srm]` line; Sin stalker not run | note, † |
| G5 peer shoots an unprovoked invulnerable neutral stalker | 1b in place | never run | note †; engine doc already states the rule |
| G8 peer joins while the ring is up | the cut keeps unsaved zones | never run | note †. Rephrase: "the joiner's cut carries `zone_zhar_tlf`" (no seed census any more) |
| G10/G11 all.spawn barrels, planted mines after the explosive change | — | never run | package I/W1 home for fix 3, † |
| G12 solo regression | paths gated | never run | note † |
| G13 dropped lootable explosive appears/moves/vanishes on the other machine; joiner keeps it | — | never run | fix 3 home, † |
| G14 ring re-spawned while the host returns to the level with the peer | rephrase: a cross-level transition makes no cut (`world_sync_overview.md` "When a cut is made"); the re-spawned ring leaves as a creation row, and `xrr_creation_rows_host_tick` clears its queue when no peer is world-reachable. Whether a still-loading peer counts is not settled here | never run | note known gaps, † |
| Saved runtime explosives in a host save reach a joiner (now as rows); whether they show as loose grenade models | not checked | not checked | fix 3 home / memory |
| `ITEM_STATE` before the explosive's spawn (one `[diag]` refusal each) | likely moot: a saveable mint now leaves as a creation row on the next host drain, and the peer merges an early state into a parked spawn (`merge_into_parked`, `sync/xrr_item_facts_peer.cpp`). Not re-run | — | memory: mark "probably gone, unverified" |
| Stale-tombstone follow-up | **moot**: no released-static replay to joiners exists | — | drop |
| Host exit crash (`Feel::Touch::~Touch` ← `~CCustomDetector` ← `OnGameEnd`), dump unanalysed | not on a changed path | seen once | memory (unchanged) |
| Review finding 1: an offline runtime mint far from the peer parks its replay 600 frames, then logs a drop | **still open**: the `m_tSpawnID == -1` arm queues regardless of online state; `xrr_drain_deferred` logs `dropped after N frames` | — | `code_issues_to_revalidate.md` (row CI-G-1) |
| Review finding 2: the share scope covers all of `check_task`, so a tip from a functor/condlist peers also run shows twice | **likely moot**: since the peer `check_task` cut, a peer nulls the status functor and (except local tasks) the condlists for the call (`xrr_patch_quests.script` `CGeneralTask:check_task`); the host wraps the whole call in `xrr_with_news_broadcast`. Residual: whatever else vanilla `check_task` does on the peer that raises news — not traced | — | memory: "likely moot after the check_task cut; residual untraced"; ask user |
| Review finding 3: peer runs the rest of a death effect; `destroy_with_explosion`'s release logs a `[srm] refused` line | **still true, by design** (spawn guard replaced the per-effect guards; the line is `printf`, not an error) | G3 saw the lines | close as accepted noise |
| Review finding 4: script `explode` on a peer returns silently, so a peer-only caller detonates nothing | **still open** (`CScriptGameObject::explode` returns with no log) | — | `code_issues_to_revalidate.md` (row CI-G-2, low) |
| Fix 3 has no guide home | — | — | report to orchestrator: package I (`item_sync.md` "Which items ride the channels" + a replay subsection) or W1 (`world_sync_objects.md` "Outside the rows") |
| `world_sync_objects.md` creation-row skip table says "an unsaved top or root" without the zone exemption | code exempts `CSE_ALifeCustomZone` (`sync/xrr_creation_rows.cpp`) | — | W1 guide, one-word fix |

## 5. Contradictions (also in `contradictions_G_1.md`)

| # | Doc says | Code does | Settled? |
|---|---|---|---|
| G1-L1 | header / README: status proposed | merged (PR 88, proto 116) | by history |
| G1-L2 | §2.5 wrapper: a skipped hit returns untouched | skipped hit: `shit.power = 0`, `npc:set_health_ex(1)` | by code |
| G1-L3 | §3.3: zones ride the seed (predicate change, `s_host_seeded` records saveable only, seed delta) | no seed: cut + creation rows carry unsaved zones; `s_host_seeded` gone | by code (W1) |
| G1-L4 | §3.3 item 2: `xrr_world_seed_forget` in the non-creature branch clears `s_host_seeded` | called before the creature test in `xrr_on_alife_entity_release` (`sync/xrr_alife_send.cpp`); clears only SE-mutation state (`s_se_dirty`, `s_se_last_sent`) | by code |
| G1-L5 | §3.3: tombstones replayed to joiners; follow-up commit owed | no released-static replay exists | by code (moot) |
| G1-L6 | §4.2(a): `ITEM_SPAWN` at net spawn carries the runtime explosive; `JOIN_EXPLOSIVES_AUTH` skips `m_tSpawnID == -1` | saveable mint → creation row; unsaved → `ITEM_SPAWN` at online edge; `JOIN_EXPLOSIVES_AUTH` gone | by code |
| G1-L7 | §1 / Mod: modlist lines 460 / 139 | lines 462 / 141 | by file (cite text) |
| G1-L8 | memory note body: "non-saved zones on the seed (2)" | no seed | by code |

## 6. Suspected code defects (rows for `code_issues_to_revalidate.md`)

| Issue | Where | Status | Found by |
|---|---|---|---|
| CI-G-1: a host explosion of a runtime-minted explosive whose peer copy is offline (far away) is queued for 600 frames and then logged as a drop: the runtime-mint arm queues regardless of online state, and nothing onlines a distant copy | `sync/xrr_destroyable_sync.cpp` `xrr_handle_explosive_explode`, `xrr_tick_pending_explosions` | confirmed in code; log noise only (PR 88 review finding) | G |
| CI-G-2: script `explode` on a peer returns silently for a ground explosive item; a peer-only caller detonates nothing and leaves no trace | `src/xrGame/script_game_object2.cpp` `CScriptGameObject::explode` | confirmed in code; no known peer-only caller. Low (PR 88 review finding) | G |
| CI-G-3: `xrr_item_rides_world_channel` still excludes all.spawn explosive items (spawn id set) on the ground "because the peer loaded those too", but the peer builds no static from all.spawn now; such an item rides the cut, yet its later item facts (state, take routing, rejects) are not on the item channel. Whether a host take of an all.spawn ground grenade leaves a stale copy on the peer is unchecked | `sync/xrr_item_facts_host.cpp` `xrr_item_rides_world_channel` and its callers | read in code only, low confidence; package I to judge | G |

## 7. Wrong code comments

- `sync/xrr_item_facts_host.cpp`, above `xrr_item_rides_world_channel`: was "Explosives are the one
  CSE_ALifeItem vanilla places loose in all.spawn; the peer loaded those too, so announcing one would
  mint a same-id duplicate there. A script create carries no spawn id." The middle clause no longer
  holds (the peer builds no static from all.spawn). Proposed: hold until CI-G-3 is judged — the comment
  and possibly the rule change together. Flag only.

## 8. Ask the user

- **D1 record disagrees across records**: the design §7 says "confirmed 2026-10-02: real death for the
  peer too"; §2.5 says the peer cost was "reopened". Code does real death for both. Confirm D1 stands.
- §6/§8 gates: the design says G0 standalone, G2b, G3 (Sin stalker), G5, G8, G10–G14 not run; the PR
  body says the same plus a "third run (review fixes) tested in-game". Have any of G2b, G5, G8,
  G10–G14 been run since 2026-10-02?
- Review finding 2 (share scope over `check_task`): treat as closed by the peer `check_task` cut?

## 9. Repoints (W1 close-out row, F10)

- §3.1 "precedent that the seed path carries zones … `world_sync_objects.md#anomaly-zones`" → the cut's
  "Unsaved zones are kept" (`world_sync_objects.md#what-goes-in`) and `#anomaly-zones`.
- §3.2 `xrr_static_world_seed.md:135-136` (peer-side mint convention, `flCanSave` read directly) →
  `engine/alife-objects-ids.md` (Saving).
- §3.3 transition rule → `world_sync_overview.md#a-join-end-to-end` ("When a cut is made").
- Inbound to this source: memory note `project-living-fire-peer-shot-and-explosions.md` (→
  `new_tasks_itheon.md`), `docs/README.md` row. The note's existing "Open" paragraph keeps its
  `particles_object` / `sound_object` gap.
