# Ledger: docs/designs/world/xrr_dao_coop_support.md

Package G, target **new mod note `docs/gamma/mods/dynamic_anomalies_overhaul.md`**. Paths are relative
to `src/xrGame/xrRazom/` unless stated. `PATCH` = `xrRazom/gamedata/scripts/xrr_patch_drx_da.script`;
`DAO` = `D:\GAMMA\mods\234- Dynamic Anomalies Overhaul - Demonized\gamedata\scripts\drx_da_main.script`
(read-only reference).

## 1. Verdict

**FOLD → `docs/gamma/mods/dynamic_anomalies_overhaul.md` — confirmed**, with most of the general-gap half
already written elsewhere:

- §5a (peer-side release/destroy ownership gate) — built, wider than designed; **already in**
  `world_sync_overview.md` ("The host decides what is the host's", `host_owns`),
  `engine/alife-objects-ids.md` (`xrr_peer_release_blocked_se`, `safe_release_manager`), `lua_api.md`
  (`xrr_is_host_owned`). The note points there; nothing to fold into a guide.
- §5b (host take callback for peer pickups) — built in a **different shape** (`xrr_on_peer_item_take`,
  not vanilla `npc_on_item_take`); **already in** `item_sync.md` (Takes), `modding_guide.md` §4.6,
  `lua_api.md`, `engine/alife-objects-ids.md`. Package I's `xrr_peer_item_take_seam.md` ledger owns the
  why. The note points there.
- §6 (the mod patch) — built; DAO-specific; this is what the note gets.
- §0/§2/§3/§4 engine-side zone story — superseded by the cut; W1 already folded `ZONE_STATE` into
  `world_sync_objects.md#anomaly-zones`. Do not duplicate.
- §1, §9, §9b, §9c, §10/§10a — history. Drop.

Profile: `+234- Dynamic Anomalies Overhaul - Demonized` (modlist line 591, enabled). The related
spawn-only zone minter: `+G.A.M.M.A. Radiation Dynamic Areas` (line 350).

## 2. Facts to fold (mod note)

**Header.** Mod, profile line, patch file. Patch registers from its own `on_game_start` (no
`xrr_callbacks` entry), guarded on `drx_da_main.anomalies_hit_functions` existing (`PATCH`
`on_game_start`). Log `[xrRazom][drx_da] patch applied: … 9 lifecycle functions are peer NOPs`.

**What DAO gets from the general layers (pointers only, no re-derivation).**
- DAO zones are runtime-minted parentless `CSE_ALifeCustomZone`s; they reach a peer as rows (the cut,
  `build_cut`, and creation rows, `xrr_on_alife_object_added` → `xrr_creation_rows_host_tick`) and
  their state through `ZONE_STATE` → [anomaly zones](../../guides/world_sync_objects.md#anomaly-zones).
- A peer cannot create them: `xrr_gated_create` (`src/xrGame/alife_simulator_script.cpp`) blocks Lua
  `alife():create` on a peer (log `!XRR: alife():<sec> blocked on client`, `mirror/xrr_mirror_registry.cpp`).
- A peer cannot destroy them: every Lua-facing teardown door is gated by `host_owns`
  (`sync/xrr_entity_release.cpp`): `xrr_gated_release` (`alife():release`),
  `CScriptGameObject::DestroyObject` (`src/xrGame/script_game_object3.cpp`), `lua_gated_release_entity` /
  `lua_gated_force_destroy_object` (`net/xrr_net_script.cpp`; `_G.alife_release` reaches C++ through
  the former, `xrr_core.script`), and `safe_release_manager.release` (`xrr_patch_client.script` `apply`,
  checked at queue time because the drain's online arm switches the entity offline before any release).
  → `world_sync_overview.md` / `engine/alife-objects-ids.md`.
- DAO's behaviour queue (`register_anomalies_behaviour`, per-machine `time_active`/`time_cooldown`
  rolls from `generate_random_anomaly_properties`) runs on the peer too, but its `enable_anomaly` /
  `disable_anomaly` calls reach `CCustomZone::SwitchZoneState`, which returns on a peer. Inert by
  construction; skew is one RTT plus DAO's 5-per-tick queue slice (`process_queue(…, 5)`). Kept untouched.
- DAO's id classification on the peer falls back to its own `vanilla_anomaly_cache`; detection and
  notify features work off live objects (`DAO` `build_anomalies_pos_tree` on the peer). Taken from
  the design, not re-traced in this check: fold as one sentence only if the writer re-reads
  `DAO` `build_anomalies_pos_tree`, else drop.

**Peer half: nine lifecycle functions are no-ops on a peer** (`PATCH` `PEER_NOP` +
`gate_peer_lifecycle`, gated on `XrrIsConnected()`; a missing name logs
`![xrRazom][drx_da] <name> is gone from the mod — not gated`). Patched as module-table entries
because DAO's registered callbacks are captured at `on_game_start` but call these by name.

| `DAO` function | What it would do on a peer |
|---|---|
| `drx_da_update_dynamic_anomalies` | level-entry clean + artefact clean, then spawn (spawn half blocked; clean half is destructive) |
| `clean_dynamic_anomalies_on_level` | → `clean_dynamic_anomalies_on_level_func` → `remove_anomaly_obj` |
| `clean_old_dynamic_anomalies_on_level` | pstor-fed (`drx_da_anom_id_*` keys) → `remove_anomaly_obj` |
| `clean_dynamic_anomalies_global` | other-level `sim:release`, pstor arm, `clean_artefacts_on_level` |
| `force_clean_dynamic_anomalies_global` | MCM button: `sim:release` on every level, no restriction check |
| `clean_artefacts_on_level` | `safe_release_manager.release` on table ids, no parent check |
| `spawn_artefacts_on_level` | blocked by the create gate; noise only |
| `update_dynamic_anomalies_on_level_after_surge` | opens with `clean_dynamic_anomalies_global` |
| `remove_anomaly_obj` | `destroy_object` online, `alife():release` offline |

With the ownership gate in place these are **noise suppression and table hygiene, not crash
prevention**: every release they would reach is refused anyway. They stay because the gate refuses
loudly per frame (`blk_roll`, 3 named + a count) and because the peer's DAO tables would otherwise
drift from what it was told. (Decision §3 below.)

**Flash mine time travel — host-authoritative** (`PATCH`; `DAO` `anomalies_hit_functions.zone_mine_flash`
replaced in the table; DAO's `actor_on_before_hit` looks the function up by the draftsman's section at
call time, and only dispatches with a draftsman). † (never executed in-game).
- Solo/no session: `_orig_flash`, unchanged.
- In a session `flash_time_travel` rolls `3–8 h`, `1–59 min` once, then: peer
  (`XrrIsClient()`) → `xrr_use_intent.request{verb="drx_da:flash_time", obj_id=zone id, args="h:m"}`
  (fire-and-forget, `WORLD_USE_INTENT`); host → `host_apply_flash_time` directly. Local actor effects
  (health restore minus 0.01–0.04, sleep/thirst from the same roll, fatigue light) stay per machine.
- `host_apply_flash_time(zone_id, h, m)`: per-zone dedupe window `FLASH_DEDUPE_MS = 10000` (one blast
  hits each actor on its own machine, so co-located players report the same mine twice); then
  `level.change_game_time` (the engine broadcasts `TIME_SYNC` itself, `xrr_on_engine_time_advanced` in
  `src/xrGame/level_script.cpp`), weather reselect, `time_forwarded` on surge and psi managers,
  `XrrWorld():SendWeatherChanged(true)`. Logs `[xrRazom][drx_da] flash_time zone=… applying +h:m` /
  `… already applied — skipped`.
- Host handler `on_flash_time_intent` validates `^(%d+):(%d+)$`, `h ≤ 12`, `m ≤ 59`, else
  `![xrRazom][drx_da] flash_time from … bad args … — dropped`.
- Without the patch the peer's own `change_game_time` would be refused anyway by
  `xrr_time_advance_blocked` (`net/xrr_time_authority.cpp`); the patch's job is to make the jump happen
  once, on the host, for everyone.

**Flash vs monster.** DAO's `anomalies_monster_hit_functions.zone_mine_flash` queues the monster with
`safe_release_manager.release`. On a peer that queue entry is refused for any host-owned id
(`[xrRazom][srm] refused host-owned …`), so a mirror is never force-switched offline locally; the host's
release reaches the peer as the mirror's teardown. (Observed only host-side so far; see §4.)

**Avatars match none of DAO's hit dispatches.** DAO dispatches on `actor_on_before_hit` (`db.actor`),
`npc_on_before_hit`, `monster_on_before_hit`; the `CActor`-derived avatar is none of them, so a host-side
flash on an avatar runs no DAO handler and is never queued for release. Worth a check for any mod that
keys destructive behaviour off `npc_on_before_hit`.

**Peer pickups of DAO artefacts** (`PATCH` `on_peer_item_take`, registered on
`xrr_on_peer_item_take`). DAO forgets an artefact id only in its own `actor_on_item_take` /
`npc_on_item_take` (`DAO`), and `clean_artefacts_on_level` releases every remembered id without a
parent check. The host fires `xrr_on_peer_item_take` (from `xrr_peer_take_item`,
`sync/xrr_possession.cpp`, via `xrr_host_on_peer_item_take` in `xrr_net_server.script`) before the
transfer; the handler calls `drx_da_main.actor_on_item_take(obj)` and
`drx_da_main_artefacts_movement.actor_on_item_take(obj)` for an artefact. DAO's own log line
`taken created artefact …` (needs DAO `debug_mode`) proves it.

**MCM.** `xrr_mcm_authority.script` seed list: `declare("drx_da", "host")`, carved back to `local`:
`drx_da/debug_mode`, `drx_da/save_after_cleanup`, `drx_da/delete_dynamic_anomalies` (a command wearing
a checkbox). → `lua_api.md` (MCM authority) holds the mechanism.

**Debugging.** DAO's `printf` is gated on its MCM `debug_mode` (local key): turn it on for any run that
needs DAO's own lines.

## 3. Decisions worth keeping

- **Ownership, not class, decides a peer-side release** (`ID_Parent == 0` allow; other-parented block;
  parentless block only if a channel voiced it here). Creature-vs-world was the wrong axis; the
  parentless-means-host's reading was wrong too (a peer's own leftovers, e.g. a one-shot cleanup script
  like `release_restr_in_x16`, must still release). Already in the guides; the note links, one line.
- **Gate the door, not the room**: wrap the Lua-facing thunks, leave C++ `xrr_release_entity` ungated
  for host-directed applies; `xrr_release_direct` is the ungated alias for peer-local entities. Already
  in the guides.
- **Keep all nine NOPs even under the gate** — existence/world mutation, not zone state; `ZONE_STATE`
  owns none of it.
- **No per-zone behaviour-property sync**: per-machine clock schedules can't stay aligned;
  `ZONE_STATE` syncs the outcome.
- **Dedupe the flash on the host**, keyed by zone id, 10 s: losing a legitimate second jump from the
  same mine inside 10 s is not worth preserving.
- **Peer solo-continue orphans accepted**: zones a peer's save carries are unknown to its DAO tables,
  so its cleanup never removes them; harmless, reconcile on rejoin. (A peer save is not a supported
  load anyway.)
- **NPC-parented releases from a peer are refused** (accepted consequence of the ownership rule;
  companion-inventory mods acting from the peer silently do nothing).

Rejected: §7's "MCM parity deferred, no code" — superseded by host-authored MCM (`xrr_mcm_authority`);
drop that bullet, state the declares.

## 4. Open items

| Item | Code says | In-game | Home |
|---|---|---|---|
| Flicker parity at a DAO cluster (gate 1) | inert by construction (`SwitchZoneState` returns on a peer) | never run | mod note known gaps, † |
| Flash vs peer actor (gate 3), incl. co-located dedupe | built | **never executed** | mod note †; ask user |
| Emission halves: artefact refresh after a peer pickup (gate 4b), post-emission peer silence (gate 5b) | built | never had an emission in a test run | mod note known gaps, † |
| Flash vs monster with the peer adjacent: does the peer ever run DAO's monster hit for a mirror? | srm refusal is in place regardless | observed host-side only | mod note, one line |
| Artefact movement drift (#8): host moves artefacts by script, item channels don't re-send position | unchanged | cosmetic, self-corrects on pickup | mod note known gaps |
| Rare peer-only anomaly visuals with players co-located (§9b) | not separable from logs | seen once, unresolved | mod note known gaps (one line) |
| **Runtime `ZONE_STATE` is silent**: `xrr_on_zone_state_switch` and the runtime `apply_state` log nothing (only join bulk, queued, crc mismatch, on-spawn apply log). Whether a peer's zone ever blows out for a peer standing in it alone is unobserved | confirmed: no `Msg` on those paths (`sync/xrr_zone_state_sync.cpp`) | never instrumented | **W1's `world_sync_objects.md` known gaps / logs section** (not DAO) |
| Flash time travel predates the general `XrrWorld():ArmTimeForward` / `TIME_ADVANCE_REQUEST` path (`net/xrr_time_authority.cpp`, used by `xrr_patch_fasttravel` / `xrr_patch_wait`; host side `OnTimeAdvanced` in `xrr_patch_weather.script` already sets `time_forwarded`). Two mechanisms for one concept; the flash path additionally needs the per-zone dedupe the general path lacks. Record, don't resolve | — | — | mod note "Decisions / open" + ask user |

## 5. Contradictions (also in `contradictions_G_1.md`)

| # | Doc says | Code does | Settled? |
|---|---|---|---|
| G1-D1 | §0: DAO zones are world-seed cargo, ride the join walk, runtime delta | seed retired: zones ride the cut and creation rows (`build_cut` keeps unsaved zones; `xrr_rows_carry_root`) | by code (W1) |
| G1-D2 | §3: `destroy_object` has no xrRazom gate | `CScriptGameObject::DestroyObject` returns on `xrr_peer_release_blocked(…, "destroy_object")` | by code |
| G1-D3 | §5a: srm fix sits in the queue callback (drain) | the gate sits in `safe_release_manager.release` (queue entry); comment: the drain's online arm switches offline first | by code |
| G1-D4 | §5a parentless arm: `seed_se ∥ mirror_npc ∥ player_dummy` | `host_owns`: `xrr_is_static_world_seed_se ∥ xrr_world_rows_peer_owns ∥ xrr_is_host_creature_se ∥ xrr_is_host_squad_se ∥ xrr_is_player_dummy` | by code (wider) |
| G1-D5 | §5b: host fires vanilla `npc_on_item_take(avatar, item)` from C++; every mod gets peer pickups free | host fires xrRazom's own `xrr_on_peer_item_take(avatar_id, item_id)` from Lua, before the transfer; each consumer needs its handler (6 patches register it) | by code; why → package I `xrr_peer_item_take_seam.md` |
| G1-D6 | §6.2: dedupe falls back to a global window when the draftsman is nil | no fallback; `s_hit.draftsman:id()` unguarded — safe because DAO's `actor_on_before_hit` returns early without a draftsman | by code (no defect) |
| G1-D7 | §7: MCM parity deferred, no code | `xrr_mcm_authority.script` declares `drx_da` host (+3 local keys) | by code |
| G1-D8 | `_G.alife_release` refuses every host-owned id | it forwards a non-creature, non-squad host-owned release as `RequestEntityDespawn` inside `XrrNet():PeerChainWindow()` (`xrr_core.script`) | by code; not DAO-relevant, note only |
| G1-D9 | §10/`WORLD_USE_INTENT (0xB2)`, `ZONE_STATE (0xB3)` in SUPPORT_STATUS | rows carry no wire value (`net/xrr_msg_table.h`) | cite names only |
| G1-D10 | `docs/gamma/SUPPORT_STATUS.md` DAO row: "makes the lifecycle host-only via ZONE_STATE (0xB3); user-verified per baseline #5" | the lifecycle is host-only via the patch's NOPs + ownership gate; `ZONE_STATE` carries zone state | fix the row when the note lands (package G) |

## 6. Suspected code defects

None found. (G1-D6 checked: not a defect.)

## 7. Wrong code comments

- `sync/xrr_entity_release.cpp`, `host_owns`, on the `xrr_is_static_world_seed_se` arm: was "host world
  fixtures (seed cargo)". Proposed: "host world fixtures (script-created, parentless)". The seed is
  retired; the predicate keeps its name.

## 8. Ask the user

- §8 gates 1, 3, 4 (emission half), 5 (post-emission half), 6: the design's last record (2026-08-10)
  says unrun/parked. Has any of them been run since? If not, the note carries † on the flash section
  and those known gaps.
- `SUPPORT_STATUS.md` says DAO support is "user-verified per baseline #5" — which baseline, and what
  did it cover? It conflicts with the design's "gate 1 never run" for flicker parity.
- Should the flash path move onto `ArmTimeForward` (losing nothing but the dedupe, which would then
  need a home there), or stay as a mod verb?

## 9. Inbound links to repoint at close-out

- `docs/gamma/INVESTIGATION_RESULTS.md` DAO row, `docs/gamma/SUPPORT_STATUS.md` DAO row → the new note.
- `docs/designs/avatar/xrr_draftsman_identity_swap.md` mentions `xrr_patch_drx_da` (package E source;
  no link to this doc).
- `docs/plans/docs_cleanup/xrr_dyn_anomaly_seed_migration.md` §4 routes "gate 9 / DAO flicker parity"
  here → now the note's known gaps.
- `docs/README.md` row.
