# Package G phase 1: gamma docs check

Read-only check of the §6 G rows (`docs_cleanup_scope.md`) against the tree on `docs/cleanup`.
Columns: location | doc says | code does + anchor | proposed replacement. Script paths are
`xrRazom/gamedata/scripts/` unless stated; C++ paths are `src/xrGame/xrRazom/`. GAMMA sources were
read (never written) from `D:\GAMMA\mods\` and the profile `D:\GAMMA\profiles\G.A.M.M.A\modlist.txt`
(top line = highest priority; `+` enabled, `-` disabled); the winning file of a VFS collision was
confirmed in the flattened peer root `D:\Games\Anomaly GAMMA Peer` (`$XrrGammaPeerRoot`).
`†` = no record of in-game testing.

## 1. `docs/gamma/SUPPORT_STATUS.md`

### Already applied (no edit needed)

| Location | §6 claim | State in the doc now |
|---|---|---|
| SUPPORTED -- co-op-relevant, covered — `330- Personal Adjustable Waypoint - Catspaw` | "No PAW entry" (U) | Row exists and matches code: `xrr_patch_paw.script` `switch_off_in_session` calls `tasks_placeable_waypoints.unregister_all_callbacks()` plus `on_option_change` / `on_localization_change` when `XrrWillHost() or XrrIsConnected()`; `task_placeable_waypoint` declared local. Guide: `guides/coop_ui.md#paw-is-off-in-co-op`. Optional: append "How it works: [PAW is off in co-op](../guides/coop_ui.md#paw-is-off-in-co-op)." to its Notes |
| PARTIAL — `11- Preblowout Murder - Ethylia` | Link to the deleted emission design (W1) | Already links `../guides/world_sync_overview.md#world-wide-state`. But the row text is stale, see below |
| Follow-up findings #6 (YACS) | Save gate "still open", deleted design link (S) | Already current: links `session_lifecycle.md#saves`, says shipped and verified (v1.4), world-mode flags = issue 100 |
| Follow-up findings #11 | Mirrors carry no squad identity (W2) | Already replaced with closeout_W2 (c)'s text |

### Rows to change

| Location | Doc says | Code does + anchor | Proposed replacement |
|---|---|---|---|
| UNSUPPORTED (3) — `Darkasleif's Cars Fixes` | "Vehicles have no co-op support at all … no vehicle state replication exists" | Vehicle sync is built: `sync/xrr_vehicle_sync.cpp`, `sync/xrr_mounted_gun_sync.cpp` (seats, driving authority, damage, car guns, level-change carry). For this mod: `xrr_patch_level_change_cars.script` `on_game_start` wraps `_G.CALifeUpdateManager__on_before_change_level` when `levelchangecars` or `ish_campfire_saving` is loaded, so in a session every machine leaves its car (host also its avatars) before the transition; "No car is carried on GAMMA" (`guides/vehicle_sync.md#level-change-while-seated`). Mod is `+` in the profile ("+Darkasleif's Cars Fixes") | Move the row to PARTIAL. In-game: "Fixes cars so they persist correctly across level changes instead of being lost. In co-op, cars themselves are shared (seats, driving, damage), but everyone is put out of their car before a level change, so no car rides a transition on GAMMA." Notes: "The mod presses Use in `on_before_level_changing`, which only the accepting machine raises. `xrr_patch_level_change_cars.script` makes every machine leave its car first (the host also its avatars), so nobody is carried and nobody is stranded seated. Vanilla's car carry (`guides/vehicle_sync.md#level-change-while-seated`) is therefore unused on GAMMA. Fuel and repair are not synced (vehicle_sync known gaps)." † for the GAMMA eject (ask the user) |
| PARTIAL (7) — `G.A.M.M.A. Vehicles in Darkscape` | "vehicles are explicitly outside any xrRazom sync domain - no vehicle state (position, driving) replication exists" | Built (see above). Unbuilt per `guides/vehicle_sync.md#known-gaps`: fuel (neither replicated nor persisted), repair (script health raise fires no `ApplyDamage`), stationary guns (`CWeaponStatMgun`). Mod `+` ("+G.A.M.M.A. Vehicles in Darkscape"); its peer-side spawner callback `grok_vehicles_spawner.actor_on_first_update` is unregistered on a peer (`xrr_patch_peer_world_init.script` `CALLBACKS`) | Keep in PARTIAL; Notes: "Spawning runs on the host only (`grok_vehicles_spawner`'s first-update spawner is muted on a peer, `xrr_patch_peer_world_init.script`); peers receive the cars as world rows. Driving together is built: seats, driver-machine simulation with pose replay, damage and destruction, car guns ([vehicle_sync.md](../guides/vehicle_sync.md)). Known gaps: fuel is neither replicated nor persisted, script repairs never reach peers, stationary guns are not replicated." In-game: "Adds drivable vehicles scattered around the world. You can drive and ride them together; fuel and repairs are each player's own." Car-mod triage still owed (memory `project-vehicle-sync`) |
| SUPPORTED -- no co-op surface — `G.A.M.M.A. Vehicles Edits` | "data-only, vehicles aren't part of the co-op sync anyway" | Vehicles are synced (above); the mod is still data-only (ltx/models) | "Tweaks vehicle stats/models — data-only; the same config loads on every machine (the config fingerprint checks it)." |
| Follow-up findings #2 | "Corpse-loot generation chain unconfirmed as a class … is corpse-loot generation host-only?" | Host-only and lazy: a peer's `CONTAINER_OPEN` (kind corpse) → `handle_container_open` (`net/xrr_rpc_npc_trade.cpp`) → Lua `xrr_ensure_corpse_loot` (`xrr_net_client.script`) runs `death_manager.create_release_item` through the module field, so mod wrappers fire, with `_G.xrr_looting_for_peer` set; the reply waits a tick (`xrr_schedule_deferred_box_send`). On a peer only the item-minting leaves are muted (`xrr_patch_client.script`: `create_item`, `try_spawn_*`, `spawn_cosmetics`, …); `create_release_item` stays | "2. **Corpse-loot generation is host-only and lazy.** Loot is generated at the first open, on the host, by vanilla `death_manager.create_release_item`, called through the module field so every wrapper (417- New Extensible RF Sources, Momopate's Loot Stabilizer, 148- Outfit Drop Chance) runs there; the peer receives the resulting items with the container. On a peer only the item-minting leaves are muted. How it works: [corpse loot](../guides/item_sync.md#corpse-loot)." (The three rows citing #2 may then move up a class; not re-audited here) |
| Follow-up findings #3 | "`xrr_patch_workshop` captures its originals at file scope … load order … can silently drop one side. Candidate code fix: move the capture into `apply()`" | It captures no original. `xrr_patch_workshop.script` `gate_button(cls, control, method)` (called from `on_game_start`) wraps `cls.InitCallBacks` and re-adds the button's `BUTTON_CLICKED` callback after the original; the callback resolves `self[method]` at click time and on a peer runs it inside `run_peer_chain` (peer-chain window). Every GAMMA mod in the family reassigns the method at file scope (143 `zz_item_cooking_keep_crafting_window_open.script` `UICook.OnCook`, `zz_item_repair_…` `UIRepair.OnRepair`, `zz_ui_workshop_…` `UIWorkshopCraft.Craft` / `UIWorkshopRepair.Repair`; same in Craft From Stashes, Serious Workshop, Oleh's `zz_item_repair_sounds_oleh.script`); none rebinds a callback. Serious Workshop's winning `ui_workshop.script` keeps `UIWorkshopCraft:InitCallBacks` binding `"button_craft"` → `self.Craft` (and `button_repair` / `button_upgrade`), so every gate still lands | "3. **`xrr_patch_workshop` is load-order independent.** It wraps no craft/repair/cook method: `gate_button` re-binds each dialog's button after `InitCallBacks` and resolves `self[method]` at click time, so whichever mod chain wins (143- Keep Crafting Window Opened, Craft From Stashes, Serious Workshop, Oleh's repair sounds) runs whole, on a peer inside the peer-chain window." |
| NEEDS VERIFICATION — `143- Keep Crafting Window Opened - Demonized` | "xrr_patch_workshop captures its _orig at FILE SCOPE … Load order could silently drop one patch. Test: as a peer, cook/repair …" | As #3. User confirmed the window stays open on a peer (closeout_A) | Move to SUPPORTED -- co-op-relevant, covered. Notes: "The mod reassigns `UICook.OnCook`, `UIRepair.OnRepair`, `UIWorkshopCraft.Craft` and `UIWorkshopRepair.Repair` at file scope. `xrr_patch_workshop` binds the buttons after `InitCallBacks` and calls `self[method]` at click time, so the mod's version runs, on a peer inside the peer-chain window. Verified on a peer: the window stays open." |
| NEEDS VERIFICATION — `203- YACS Better Campfire Saves - Ishmaeel` | "co-op save gate F1-F3 implemented but uncommitted/untested — until that gate lands …, campfire-save mods stay a real crash risk on the peer" | Shipped: whatever reaches `CCC_ALifeSave::Execute` on a peer sends `PEER_QUICKSAVE_REQUEST` (`xrr_msg_table.h`); host `handle_peer_quicksave_request` (`net/xrr_net_rpc.cpp`) → `OnPeerQuicksaveRequest` (`xrr_net_server.script`) runs the host's `on_before_save_input` gate. The peer keeps `smart_terrain.nearest_to_actor_smart` for YACS' `is_within_friendly_base` (`xrr_patch_client.script`, `se_smart_terrain:update` replacement). `xrr_patch_level_change_cars.script` covers YACS's copy of the Cars Fixes eject. Follow-up #6 already says shipped and verified (v1.4) | Move to SUPPORTED -- co-op-relevant, covered. In-game: "Lets you save while sitting at a campfire. In co-op only the host saves: a peer's save is a request the host's own save rules (this mod's campfire check included) accept or refuse." Notes: "A peer save is forwarded to the host (`PEER_QUICKSAVE_REQUEST`), which runs its own `on_before_save_input` gate; the peer's smart terrains keep `nearest_to_actor_smart` for the mod's base check. Closed the peer campfire-save CTD; verified in-game (v1.4). Open: `IsCampfireMode()` and the other world-mode flags read the peer's own state ([issue 100](https://github.com/Riabkov/xray-monolith-xrRazom/issues/100)). How it works: [saves](../guides/session_lifecycle.md#saves)." |

### Stale claims tripped over (outside the §6 rows)

| Location | Doc says | Code does + anchor | Proposed replacement |
|---|---|---|---|
| PARTIAL — `11- Preblowout Murder - Ethylia` | "xrRazom replicates only the emission's start/end edges and `inited_time`, so the peer runs a private randomized schedule … On a peer you get no warning" | The schedule is mirrored: on a peer vanilla's own `_delta` and `last_surge_time` / `last_psi_storm_time` hold the host's values (`EMISSION` / `EMISSION_SYNC_WITH`, `core/xrr_emission_wire.h`, host `sched_host_push`, peer `sched_peer_tick`); the guide names Preblowout Murder's crows as a reader it fixes (`guides/world_sync_overview.md#world-wide-state`) | Move to LIKELY SUPPORTED. In-game: "Warns you an emission is coming: crows call from further and further away over the last minute before it hits. A peer hears the same countdown as the host." Notes: "The mod reads the countdown (`_delta` + `last_surge_time`). The host's schedule is mirrored into vanilla's own fields on a peer, so the mod, the PDA forecast and psi-storm deconfliction read the host's numbers. How it works: [world-wide state](../guides/world_sync_overview.md#world-wide-state)." † on GAMMA (ask the user; W1 SD15 also open) |
| PARTIAL — `G_FLAT's Individualy Recruitable Companions` | "On a peer the extra dialog option never appears … `get_object_squad(npc)` … nil on a mirror … clone is refused by the create gate" | Squad records exist for held squads (Follow-up #11), and `xrr_patch_individually_recruitable_companions.script` forwards the recruit (and the paid variant's days) to the host, which clones and recruits with the peer as leader and skips the reopen | Move to SUPPORTED -- co-op-relevant, covered. In-game: "Lets you recruit individual squad members as companions through dialog. A peer recruits the same way; the host carries it out." Notes: "The option's precondition reads the mirror's squad, which a peer now holds (Follow-up #11). `xrr_patch_individually_recruitable_companions.script` forwards the recruit to the host, which clones the NPC and recruits the clone with the peer as leader." Test record: memory `project-peer-real-squads-feasibility` says G_FLAT recruit from the peer verified in-game; W2 SR1 still asks — ask the user |

### Count changes if every move above is applied

UNSUPPORTED 3 → 2; PARTIAL 7 → 6 (+Cars Fixes, −Preblowout, −G_FLAT IRC); NEEDS VERIFICATION
92 → 90; LIKELY SUPPORTED 63 → 64; SUPPORTED -- co-op-relevant, covered 126 → 129. Summary table:
SUPPORTED 391 rows / 415 mods; LIKELY 64 / 64; NEEDS VERIFICATION 90 / 90; PARTIAL 6 / 6; UNSUPPORTED
2 / 2; total unchanged (553 / 577). Section headings carry the same numbers.

## 2. `docs/gamma/INVESTIGATION_RESULTS.md`

An inventory (2026-07-02); the rows keep their verdict column. Proposal: replace only the
"Rationale / follow-up" cell, prefixed "Settled:".

| Location | Doc says | Code does + anchor | Proposed Rationale cell |
|---|---|---|---|
| REVIEW — `330- Personal Adjustable Waypoint - Catspaw` | "Custom task type (serialize coverage?) + spawned waypoint objects + death callbacks fire on mirrors" | `xrr_patch_paw.script` `switch_off_in_session` unregisters all of PAW's callbacks (death callbacks, reticle UI, save hook) in a session; `task_placeable_waypoint` is declared local (`_G.xrr_local_tasks`), so a saved waypoint task stays dormant | "Settled: moot in co-op. PAW is switched off in every session (`xrr_patch_paw.script` `switch_off_in_session` unregisters all its callbacks, death callbacks and reticle included); its waypoint task is declared local. See [PAW is off in co-op](../guides/coop_ui.md#paw-is-off-in-co-op)." |
| REVIEW — `143- Keep Crafting Window Opened - Demonized` | "Overwrites the exact functions xrr_patch_workshop patches — who-wraps-whom + does it call original" | See §1 #3 | "Settled: no collision. `xrr_patch_workshop` patches no craft/repair/cook method; `gate_button` re-binds the buttons after `InitCallBacks` and calls `self[method]` at click time, so this mod's version runs. Verified on a peer (window stays open)." |
| REVIEW — `471- Craft From Stashes - tetrider` | "Wraps the exact functions xrr_patch_workshop wraps (chain order) + consumes items from stash containers (container-sync path)" | Chain order: as above (its `zz_ui_workshop_keep_crafting_window_open.script` reassigns `Craft` / `Repair`). Stash consumption: not re-checked here | "Chain order settled: `xrr_patch_workshop` wraps none of these methods (it re-binds the buttons and resolves the method at click time). Open: consumes items from stash containers (container-sync path)." |
| REVIEW — `Serious Workshop optimization` | "Tier 2 module replaced (targets exist :876/:1982); chain order vs xrr_patch_workshop" | Its `ui_workshop.script` wins on the peer root (byte-identical); `UIWorkshopCraft:InitCallBacks` binds `"button_craft"` → `self.Craft`, `UIWorkshopRepair` `"button_repair"`, `UIWorkshopUpgrade` `"button_upgrade"` — the names `gate_button` re-binds | "Settled: its `ui_workshop.script` keeps the `InitCallBacks` and button names `xrr_patch_workshop` re-binds (`button_craft`, `button_repair`, `button_upgrade`), and the patch resolves `Craft` / `Repair` at click time, so its re-patches run." |
| REVIEW — `Oleh's Miscellaneous Sound Improvements` | "Monkey-patches the same function we patch — chain-order compat note needed" | `zz_item_repair_sounds_oleh.script` reassigns `item_repair.UIRepair.OnRepair` at file scope; resolved at click time | "Settled for `OnRepair`: `xrr_patch_workshop` does not wrap it (re-binds the button, resolves the method at click time). `LMode_TakeAll/PutAll` not re-checked." |
| REVIEW — `61- Stash Overhaul TBFix - Grokitach`, `59- Fixes bugged stashes - Tweaki_Breeki` | "World mutation runs on both sides at load — peer-side duplicate/ghost stashes?" | Not muted in xrRazom (`xrr_patch_peer_world_init.script` has no row). But in the G.A.M.M.A. profile the winning `TB_Remove_Bugged_Stashes.script` is the 0-byte file from `G.A.M.M.A. Rare Stashes Balance` (modlist line "+G.A.M.M.A. Rare Stashes Balance" ranks above "+61- Stash Overhaul TBFix - Grokitach" and "+59- Fixes bugged stashes - Tweaki_Breeki"; the peer root's copy is 0 bytes) | "Settled for G.A.M.M.A.: G.A.M.M.A. Rare Stashes Balance overrides the script with an empty file, so it never runs. Outside that profile it is unmuted on a peer: its `alife_object` releases hit the host-ownership refusal and `treasure_manager.release_stash_by_id` drops the peer's own cache entries." |
| REVIEW — `329- Fair Fast Travel 2.7+ - Catspaw` | "peer-initiated travel vs host authority" | Travel: `xrr_patch_fasttravel.script` makes fast travel a group action (gathered party, initiator's move drags everyone, time cost once on the host; wraps `pda.property_box_clicked` and FFT's `advance_trip_time`). First run: unmuted on a peer. FFT's `actor_on_first_update` sees `zone_spawn_version` nil (FFT's m_data key is not in the peer manifest), so `spawn_fast_travel_zones(true)` runs: its `alife_create` loop is refused by the peer create gate; `spawned_travel_zones` stays empty | "Travel settled: `xrr_patch_fasttravel.script` (gathered party, the initiator's move drags everyone, time cost applied once on the host). Open: first-run zone spawning is unmuted on a peer — `spawn_fast_travel_zones` runs every peer world entry and its creates are refused; the peer's `spawned_travel_zones` stays empty, so zone-restricted travel origins may be refused on a peer (`docs/plans/code_issues_to_revalidate.md`)." |
| REVIEW — `G.A.M.M.A. ZCP 1.4 Balanced Spawns` | "Multiple patched modules replaced … + core alife spawn rewrite" | `game_setup.script` (ZCP copy wins on the peer root): `actor_on_first_update` runs `freedom_medic_fix` (muted on a peer, `xrr_patch_peer_world_init.script` `NOPS`), `bar_medic_remove_stuff` and `darkscape_remove_physics_objects` (not muted; `alife():release`, every world entry), then the `item_removal_done` block (m_data flag, empty on a peer): `alife_release` / `safe_release_manager.release` (refused for host-owned objects) and `treasure_manager.release_stash_by_id` (plain Lua table edit, ungated). `try_spawn_world_item` is NOP on a peer (`xrr_patch_client.script`) | Append to the cell: "Peer first run: the spawn half of `game_setup`'s `item_removal_done` block is muted (`try_spawn_world_item`), the release half is not — its releases are refused, and `treasure_manager.release_stash_by_id` drops the peer's own stash-cache entries for the boxes it lists. `bar_medic_remove_stuff` and `darkscape_remove_physics_objects` also run on every peer world entry, unmuted." |

Stale claim tripped over, in a doc G does not own: `guides/world_sync_overview.md` "Decisions"
bullet "The peer world-init mutes stay" — "Three first-run mods are not muted yet:
`TB_Remove_Bugged_Stashes`, …". Proposed: "Three first-run mods are not muted:
`TB_Remove_Bugged_Stashes` (empty in the G.A.M.M.A. profile), Fair Fast Travel
(`fft_restrictors_spawned`) and the release half of ZCP's `item_removal_done`; ZCP's
`bar_medic_remove_stuff` and `darkscape_remove_physics_objects` run unmuted on every peer world entry."

## 3. `docs/gamma/PEER_PERSISTENCE.md`

The banner is accurate but cites the deleted design by implication and keeps the stale body below
it. Proposal: replace the banner, "Why peers lose this state" and "The fix pattern" with one short
section; mark three later items done.

| Location | Doc says | Code does + anchor | Proposed replacement |
|---|---|---|---|
| Banner "STALE MECHANISM NOTE (2026-08-21)" | Predates the pstor ownership work; classification columns still valid | Accurate, but the per-mod classifications over-count (below) and the body still states the old mechanism | Delete the banner (folded into the new section below) |
| "Why peers lose this state" #1 | "`m_data` is EMPTY at every peer join … Skill XP, wheel layouts, favourite marks -- gone every session" | Keys listed in `xrr_peer_mdata.script` `manifest` (plus `xrr_peer_mdata.register` calls: `haru_qaw`, `beltMemory`, `experience_framework_savedata`, wearable-device keys) are swept to the host every 5 s (`sync/xrr_peer_mdata.cpp` `xrr_peer_mdata_tick`), stored in PeerDb and delivered back in `WORLD_CREATE` (`xrr_peer_mdata_apply`). Unlisted keys are still lost at every fresh boot | see the new section |
| "Why peers lose this state" #2 | "The actor pstor replicates host->peer (`JOIN_ACTOR_PSTOR` + live refresh) … continuously clobbered mid-session" | Host → peer is an allowlist (`is_essential`, `sync/xrr_pstor_essentials.cpp`): task-id keys (merged field by field), `_target_id` keys, six literals, `drx_sl_*` / `drx_df_*_relations`; at join (`XrrJoinSync::actor_pstor`) and per task in `TASK_UPDATE`. Every other key is the player's, reported as `PEER_PSTOR` `DELTA` every 5 s and restored from PeerDb (`sync/xrr_peer_pstor.cpp`). `JOIN_ACTOR_PSTOR` still exists but carries only the allowlist (`xrr_msg_table.h`, sent by `sync/xrr_join_sync.cpp`); there is no "live refresh" beyond the `TASK_UPDATE` rider | see the new section |
| "The fix pattern" | "the Bar-arena deposit bridge in `xrr_patch_common.script` (~line 520) is the shipped exemplar" | The arena bridge (`xrr_patch_common.script`, `_arena_deposit`: peer `SetPeerVar("arena_deposit", csv)`, host `save_var(db.actor, "xrr_local_arena_deposit", csv)`) stays as a special case (session_lifecycle "Decisions that stand"), not the pattern | see the new section |
| "The fix pattern" | "`xrr_local_` pstor prefix for the HOST's own per-machine keys (stripped from both sync paths)" | On the host a non-allowlisted key never goes down whatever its name; a peer's own `xrr_local_` key goes into PeerDb like any other (no prefix filter in `sync/xrr_peer_pstor.cpp`). The prefix only filters the NPC pstor snapshot on `NPC_LOCK_RESULT` (`pstor_strip_key`, `sync/xrr_pstor_serialize.cpp`) | see the new section |
| "The fix pattern" | "Item-id-keyed tables are bridgeable as-is" | Item-id-keyed tables must not go in the manifest; they ride the item (`xrr_item_mdata`, `se_save_var`) — `guides/modding_guide.md` §5.2 "It must not be keyed by item id", §5.7 | see the new section |
| "The fix pattern" | PeerVar value ≤ 4096 bytes | Correct: `XRR_PEER_VAR_VALUE_MAX = 4096` (`sync/xrr_peer_report.h`); `SetPeerVarOf` host-only (`net/xrr_net_script.cpp`) | kept in the new section |
| Summary / PER_PLAYER (71) heading | 71 PER_PLAYER mods "need the PeerVar bridge" | Over-counts. Disabled in the profile: `492- Fair Autocomplete Tasks Enhanced` ("-492- Fair Autocomplete Tasks Enhanced - Priler"), `204- Limited Fast Travel` ("-204- Limited Fast Travel (walking is good for your health) - Demonized"). The deleted design (`git show ba7a00aff^:docs/designs/session/xrr_actor_pstor_ownership.md`, §7d) lists the dead writers and why: all seven Fair Autocomplete keys and `ftl_next_travel` (mods disabled), `idtable` / `nametable` (163; reason not given there), `cb_note_given` (332; "broken on both the write and the read side"), `saved_lasers` (shadowed by an id-keyed variant). G re-checked only the two disabled mods; 163 and 332 are `+`. Pstor-only rows need nothing now; manifest-registered keys are done | Summary "Meaning" cell for PER_PLAYER: "per-player state (surveyed 2026-08-13; counts mods, not live writers). Pstor-only rows now persist with no work; rows whose key is in the `xrr_peer_mdata` manifest are done; disabled mods are marked." Add "(disabled in the profile)" to the 492 and 204 rows; add "(dead writer: …)" to 163, 332 and the `saved_lasers` row with §7d's reasons |
| PER_PLAYER — `330- Personal Adjustable Waypoint - Catspaw` | "Bridge … `data.pawsys` and `data.pawdata` through `SetPeerVar`" | Moot: PAW is switched off in every session (`xrr_patch_paw.script` `switch_off_in_session`); its save hook never runs, so `m_data.pawsys` round-trips untouched for solo | Replace the "Bridge point" cell: "None: PAW is switched off in co-op ([PAW is off in co-op](../guides/coop_ui.md#paw-is-off-in-co-op)); solo keeps its pins." |
| Cross-mod findings #1 | "a peer's OWN `save_var(db.actor, task_id, ...)` write is silently overwritten by the next host pstor refresh" | Under a task-id key a host table merges: host fields overwrite, peer-only fields survive (`xrr_pstor_apply_host_value`, `sync/xrr_peer_pstor.cpp`); the peer's own fields are reported and restored. A scalar under a task-id key is replaced by the host's | "1. **Task-id pstor: settled for tables.** A host table under a task-id key merges field by field, and the peer's own fields persist in PeerDb; a scalar under a task-id key is the host's ([actor pstor and m_data](../guides/session_lifecycle.md#actor-pstor-and-m_data))." |
| Cross-mod findings #3 | BHS limb keys "stomped by the host's every refresh" | `health.*` / `timedhp.*` are outside the allowlist, so the host's never reach a peer; the peer's own persist in PeerDb. `head_tbl` is in the manifest | "3. **184- Body Health System: settled.** Its limb pstor keys are the player's (outside the host allowlist) and persist in PeerDb; `head_tbl` rides the m_data manifest." |
| Suggested first wave | Skill System, Quick Action Wheel, SortingPlus as first bridges | Done: `skills_levels`, `rax_favorite_itms`, `rax_junk_itms` in `manifest`; `haru_qaw` registered in `xrr_patch_haru_quick_action_wheel.script` | "Done: `skills_levels`, `haru_qaw`, `rax_favorite_itms` / `rax_junk_itms` all ride the m_data manifest." |

**Proposed new section** (replaces the banner, "Why peers lose this state" and "The fix pattern"):

> ## How peer state persists now
>
> This survey (2026-08-13) predates the current model; read it for its per-mod classification
> (which keys are per-player, which are world), not its fixes. The model:
> [actor pstor and m_data](../guides/session_lifecycle.md#actor-pstor-and-m_data); the per-mod
> recipe: [modding_guide.md §5](../guides/modding_guide.md#51-why-peers-lose-your-mods-data).
>
> - **Actor pstor:** a peer's own keys persist with no work, in the host's PeerDb. Only an
>   allowlist of host keys (task ids, `_target_id`, a few story families) reaches a peer. The
>   `xrr_local_` prefix does not keep a peer key off the host.
> - **m_data:** a top-level, per-player, plain-data key persists once it is in the
>   `xrr_peer_mdata` manifest (`xrr_peer_mdata.register(key)` from the mod's patch). Not for
>   tables keyed by item id: those ride the item (§5.7).
> - **Module-local state:** a Peer Var (`XrrPlayers():SetPeerVar` / `GetPeerVar`, 4 KB per value).
>   The Bar-arena deposit in `xrr_patch_common.script` is a kept special case, not the pattern.
> - **MCM / `axr_options.ltx`** is per machine; the host's settings push is an overlay, never a write.

Stale claim tripped over, owned by M: `guides/modding_guide.md` §5.4 "Keys in that namespace never
cross the wire in either direction" — a peer's `xrr_local_` key goes into PeerDb
(`session_lifecycle.md`); same fault as the §6 M row for `lua_api.md`.

## 4. `docs/gamma/HOOK_SURFACE.md`

| Location | Doc says | Code does + anchor | Proposed replacement |
|---|---|---|---|
| Tier 6, "Mirror-brain containment (AI mods)" | "peer-side mirrors are local `CAI_Stalker` clones … Investigate how mirrors suppress vanilla scheme activation (mirror/ + `xrr_is_mirror_npc` guards)" | `xrr_is_mirror_npc` is gone (no hit in `src/`). There is no mirror set: on a peer every `CCustomMonster` and `CAI_Crow` is the host's (`xrr_peer_world()`, `xrr_is_npc_mirror(const CObject*)`, `core/xrr_engine_bridge.h`); mirrors include monsters, not only stalkers | "peer-side mirrors are local clones of the host's creatures (stalkers and monsters), driven by host state … Investigate how mirrors suppress vanilla scheme activation (`xrr_peer_world()` inside creature classes, `xrr_is_npc_mirror(obj)` in generic code; `core/xrr_engine_bridge.h`) and whether …" |
| Tier 6, "Engine files with xrRazom injection points" | Lists `Level_Bullet_Manager.cpp` | No xrRazom call or include in `src/xrGame/Level_Bullet_Manager.cpp` (no `xrr` match). The others match: `Level_start.cpp`, `Actor.cpp`, `Actor_Network.cpp`, `CustomMonster.cpp`, `entity_alive.cpp`, `alife_update_manager.cpp`, `alife_storage_manager.cpp`; `CGameObject::net_Spawn` → `xrr_on_object_net_spawn` (`GameObject.cpp`); `CSoundPlayer::play()` → `xrr_on_npc_sound_play` (`sound_player.cpp`) | Drop `Level_Bullet_Manager.cpp`. Better: replace the list with "every engine file that includes `xrRazom/core/xrr_engine_bridge.h` (grep it); a GAMMA engine-feature diff must preserve those calls" — a hand list rots |
| `se_save_var` row (Tier 2) and the take-callback paragraph (Tier 5) | (closeout_I: cite deleted designs) | Already repointed: `docs/guides/item_sync.md#the-runtime-voice-of-se-data`, `docs/guides/item_sync.md#takes`; both anchors exist | none |

Name sweep (every backticked script, function and file in the doc): all exist —
the 28 `xrr_patch_*.script` named, `xrr_quest_reward.script`, `xrr_quest_serialize.script`,
`xrr_net_server.script`, `xrr_callbacks.script`, `XrrIsClient` / `XrrIsConnected` / `XrrIsHosted` /
`XrrWillHost`, `XrrAnyPlayerWithin` (`xrr_patch_common.script`, `xrr_trader_autoinject.ltx`),
`xrr_host_box_open_for_peer` (`xrr_net_server.script`), `xrr_on_peer_item_take`,
`xrr_register_cleanup`, `xrr_is_player_dummy`, `xrr_local_config_fingerprint`
(`net/xrr_net_handshake.cpp`), `CONTAINER_OPEN`. Gone: `xrr_is_mirror_npc` only. All link targets and
anchors exist.

## 5. `docs/gamma/nito_pack_triage_2026-09-21.md`

A dated audit; only the named rows checked.

| Location | Doc says | Code does + anchor | Proposed replacement |
|---|---|---|---|
| §3.1 "Dead-mirror hole in the peer release gate" | "`host_owns()` … tests `xrr_is_mirror_npc(u16(se->ID))`, which goes false the moment the mirror dies … `xrr_is_mirror_or_corpse` exists … a peer-side raw `alife():release` on a host NPC's corpse is not blocked" | Fixed. `host_owns` (`sync/xrr_entity_release.cpp`) tests `xrr_is_host_creature_se(se)` (`mirror/xrr_mirror_registry.cpp`: peer world + mirrored creature class, not a task shadow), a class rule with no liveness term, so a corpse stays the host's. `xrr_is_mirror_npc` and `xrr_is_mirror_or_corpse` are both gone | Replace the section body with: "**Fixed.** `host_owns()` (`sync/xrr_entity_release.cpp`) asks `xrr_is_host_creature_se(se)`, a class rule (any mirrored creature record in a peer world, task shadows excepted) with no liveness term, so a peer's raw `alife():release` on a host corpse is refused like one on a live NPC. The predicates this section named (`xrr_is_mirror_npc`, `xrr_is_mirror_or_corpse`) no longer exist." |
| §4.10 Item Drop Model Relay | (closeout_W1: cites the deleted `peer_local_minting_audit_2026-09-13.md`) | Already repointed to `docs/guides/world_sync_objects.md#the-claim` (anchor exists) | none |
| Goodwill (§4.11), literal ids, silent kills | (closeout_P / N cites) | Already repointed: `player_sync.md#goodwill-and-relations`, `player_sync.md#literal-player-ids`, `npc_mirror_sync.md#gamma-before-hit-consumers`; no `designs/` or `audits/` path left in the file | none |

Stale claims tripped over (list only): §3.5 "Mirror NPCs carry no squad identity" — held squads now
have records (`SUPPORT_STATUS.md` Follow-up #11, `guides/world_sync_creatures.md#squads`); §3.2's
mutate row ("`force_unload_magazine` … not [voiced]") — routed on a peer (`xrr_route_weapon_unload`,
called from `script_game_object_inventory_owner.cpp`). Proposed: one line under the §3 heading, "Since fixed: §3.1, §3.5 (held
squads), §3.2 unload routing", rather than rewriting the audit.

## 6. `docs/gamma/mods/hideout_furniture.md`

| Location | Doc says | Code does + anchor | Proposed replacement |
|---|---|---|---|
| Header ("Inventory + root causes only. How it works now: …") | (closeout_W1: links deleted `xrr_runtime_world_seed.md`) | Already repointed to `docs/guides/peer_world_actions.md#hideout-furniture`; heading "## Hideout Furniture" exists | none |
| §4 table "World seed `JOIN_WORLD_SEED` 0xB1 vs World objects `WORLD_OBJECT_SPAWN` 0x61" | Names `JOIN_WORLD_SEED` with a wire value | `JOIN_WORLD_SEED` no longer exists in `net/xrr_msg_table.h`; `WORLD_OBJECT_SPAWN` exists but rows carry no wire value; joins ship world rows (`sync/xrr_world_rows.cpp`). `xrr_is_static_world_seed_se` / `xrr_is_world_object_se` still exist | Extend the header line: "Inventory + root causes only, as of 2026-08-08: the world seed it names (`JOIN_WORLD_SEED`) has since been replaced by world rows ([world_sync_objects.md](../../guides/world_sync_objects.md)). How it works now: …" |

## 7. `492- Fair Autocomplete Tasks Enhanced` listed as active

Profile: `modlist.txt` line 409 reads `-492- Fair Autocomplete Tasks Enhanced - Priler` (disabled).

| Location | Doc says | Proposed |
|---|---|---|
| `gamma/mods/fair_autocomplete_tasks.md` | Already "**disabled** in the `G.A.M.M.A` profile"; the fix ("capture inside `apply()`") matches `xrr_patch_quests.script` (`_orig_task_callback` inside `apply()`, behind `_installed`) | none |
| `gamma/HOOK_SURFACE.md` "Capture timing audit" | Names it as the one exposure, links the note; does not call it active | none |
| `gamma/PEER_PERSISTENCE.md` PER_PLAYER row `492- …` and Cross-mod findings #6 (chunking) | Listed as live work | Append "(disabled in the G.A.M.M.A profile)" to the row's first cell and to its mention in #6 |
| `SUPPORT_STATUS.md`, `INVESTIGATION_RESULTS.md` | No row | none |

## 8. Experience Framework: proposed `docs/gamma/mods/experience_framework.md`

Profile: `modlist.txt` line 29 reads `-Experience Framework v2.1 Update 2 - Orleon` (present,
disabled; a tester mod). No gamma doc mentions it; `session_lifecycle.md` and `modding_guide.md`
cite the patch as the sub-key example. Proposed note:

> # Mod notes — Experience Framework (Orleon)
>
> `Experience Framework v2.1 Update 2 - Orleon` is **disabled** in the `G.A.M.M.A` profile; testers
> run it on their own. Patch: `xrRazom/gamedata/scripts/xrr_patch_experience_framework.script`.
>
> ## The player's progression persists
>
> The mod keeps its state in one m_data key, `experience_framework_savedata`. The patch registers it
> with a sub-key list (`xrr_peer_mdata.register`): `XP`, `skills_savedata`, `traits_savedata`,
> `tasks_manager` (the mod's own XP tasks, not quest tasks) and `potion_xp_buff`. Those subs ride
> the peer m_data channel and merge into the live table at world create
> ([the peer's m_data](../../guides/session_lifecycle.md#the-peers-m_data)). `traits_savedata` is
> copy class: fresh only at session boundaries.
>
> ## NPC levels differ per machine
>
> `nls_storage` (the per-NPC level table, `experience_npcs.script`) is left out on purpose. Each
> machine registers an NPC at `npc_on_net_spawn` / `monster_on_net_spawn` and rolls its level with
> `GetBaseNPCLevel()` (`math.random` between the level's MCM bounds) plus a random XP. A peer does
> this for every mirror, so its levels disagree with the host's; carrying the host's table would only
> persist the disagreement. On a peer this touches:
> - the target HUD's level and fake health;
> - `GetDifferenceEXPMultiplier` and NPC-vs-NPC level-ups in `process_killing_npcs`;
> - with the damage system on (`NLS/ENABLE_DMG_SYS`), `Actor_OnBeforeHit` / `Stalker_OnBeforeHit`
>   scale hit power by the level difference, from the table of whichever machine runs the callback.
>
> ## Open
>
> - Not checked: whether the damage-system scaling of a peer's hit on a mirror lands anywhere. The
>   peer's copy of the hit is discarded; on the host the attacker is an avatar, which has no `NPCs[]`
>   entry, so `Stalker_OnBeforeHit` returns unscaled. Not in the
>   [before-hit consumer table](../../guides/npc_mirror_sync.md#gamma-before-hit-consumers).
> - Not checked: whether a peer's own kill XP reads the victim's level from its own table.
> - In-game: †.

Index row for `docs/README.md` (gamma/mods table): "| [experience_framework.md](gamma/mods/experience_framework.md) | reference † | Experience Framework (tester mod, off in the profile): player XP and skills persist through sub-keyed m_data; NPC levels are rolled per machine |".

## 9. Links from `docs/gamma` to `designs/` / `audits/`

`git grep -n -E "designs/|audits/" docs/gamma` → two hits, both targets still tracked:

| Location | Link | Exists? | Proposed |
|---|---|---|---|
| `SUPPORT_STATUS.md` Follow-up findings #11 | `../designs/world/xrr_squad_rows.md` (scope B, unbuilt) | yes | keep |
| `gamma/mods/zcp.md` "How box-open listeners are contained" | `../../designs/avatar/xrr_draftsman_identity_swap.md` | yes | keep; if package E retires the design, repoint to whichever doc keeps the scoped `db.actor` swap |

No bare-name citation of a deleted doc remains: the other `xrr_*.md` name in `docs/gamma`
(`journeys/xrr_mirror_story_identity.md`, twice) exists. All relative links in `docs/gamma` resolve,
anchors included.

## 10. Other §6 G rows (not in this check's target list)

| Row | State |
|---|---|
| `gamma/mods/mags_redux.md` §7 (I) | Still stale. "`carried_mags` (vest loadout) is lost on a peer reload" → declared in `xrr_patch_mags_redux.script` (`xrr_item_mdata.declare("carried_mags", …)`): delete the bullet (open cases: memory `project-mags-redux-carried-rider-open-cases`). "Containers the host has offline" cites `xrr_send_container_snapshot` (`xrr_container_sync.cpp:1846-1852`): the function is gone (no hit in `src/`). Proposed: "Containers the host has offline: `host_resolve` needs `level.object_by_id`; whether a peer can still reach a box the host holds offline was not re-checked." |
| `gamma/mods/useful_idiots.md` §3 (P) | Settled: §3's fix 1 already names the `xrr_rewrites/xrr_useful_idiots.ltx` load-time rewrite |
| `gamma/mods/perk_based_artefacts.md` (A, N) | No `designs/` link left. Heading "4b. The host's perks fire for the peer's hits (mod-patch class — fixed, untested in-game)" still says untested; closeout_N (h) says the user confirmed every check — ask the user whether 4b was among them |

## 11. Suspected code defects (Found by = G)

| Issue | Where | Status | Found by |
|---|---|---|---|
| Fair Fast Travel on a peer: `actor_on_first_update` sees `zone_spawn_version` nil (its `fast_travel_system` m_data key is not in the peer manifest) and runs `spawn_fast_travel_zones(true)` at every world entry; the creates are refused and `spawned_travel_zones` stays empty, so the travel-zone check (`for k,v in pairs(spawned_travel_zones)`) finds no zone and zone-restricted travel origins may be refused on a peer (`zone_mode` defaults to 1 for `ft`, `catsy_fftd_mcm.script`). Fix direction: `fast_travel_system` mixes per-player cooldowns with the world table `spawned_travel_zones`, so a split (manifest sub-keys for the cooldowns; the zone table as a world registry, `modding_guide.md` §5.6), not a plain `register` | GAMMA `329- Fair Fast Travel 2.7+` `game_fast_travel.script`; `xrr_patch_peer_world_init.script` (no row); `xrr_patch_fasttravel.script` | read in code, not run; medium | G |
| ZCP `game_setup.actor_on_first_update` on a peer: `bar_medic_remove_stuff` and `darkscape_remove_physics_objects` run at every world entry (unmuted; releases refused); the `item_removal_done` block's `treasure_manager.release_stash_by_id` edits the peer's own stash cache (ungated Lua) | winning `game_setup.script` (G.A.M.M.A. ZCP 1.4 Balanced Spawns); `xrr_patch_peer_world_init.script` `NOPS` | read in code; low (effect of the cache edit unknown) | G |
| Experience Framework damage system: a peer's hit on a mirror is probably never level-scaled (the avatar attacker has no `NPCs[]` entry on the host) | GAMMA `experience_npcs.script` `Stalker_OnBeforeHit`; tester mod, off in the profile | read in code; low-medium | G |

No wrong code comment found in the files read (`xrr_patch_workshop.script`, `xrr_patch_paw.script`,
`xrr_patch_level_change_cars.script`, `xrr_patch_peer_world_init.script`,
`xrr_patch_experience_framework.script`, `sync/xrr_entity_release.cpp` `host_owns`).

## 12. Ask the user

1. Darkasleif's Cars Fixes / YACS eject (`xrr_patch_level_change_cars.script`): run in a GAMMA
   session? `vehicle_sync.md` carries no †; memory `project-vehicle-sync` says GAMMA car-mod triage is
   open.
2. Preblowout Murder: have peers heard the host's crow countdown on GAMMA? (LIKELY SUPPORTED vs
   SUPPORTED; W1 SD15 asks the same of the forecast.)
3. G_FLAT Individually Recruitable Companions: memory says recruit from a peer verified in-game; W2
   SR1 still asks. Confirm, so the row can go SUPPORTED.
4. 143- Keep Crafting Window Opened: closeout_A records the window staying open on a peer — was
   that with Serious Workshop and Craft From Stashes also enabled (both `+`)?
5. Perk-Based Artefacts §4b "fixed, untested in-game": covered by the checks confirmed in closeout_N (h)?
