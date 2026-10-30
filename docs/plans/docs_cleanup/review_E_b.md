# Package E — phase-4 review (b)

Scope: the uncommitted diff of `docs/engine/{alife-objects-ids,vanilla-game-logic,render-physics-anim,ui-dxml-fonts,threads-timing}.md`, `docs/audits/deferred_state_timer_audit_2026-08-29.md`, `docs/guides/player_sync.md`. Every hunk traced to E's inputs (E_section6_rows, the deferred ledger + DRAFT, modding-book O1–O9, single-game-type pointer, isstalker-sweep link repoint); none skipped as foreign. Code read for every added fact.

Totals: 3 errors, 0 losses, 5 nits.

## Findings

### F1 — error — alife-objects-ids.md § Ids, stamp paragraph (wrong symbol)
Text: "Vanilla relies on this: the online branch of `CALifeSimulator__create` (`alife_simulator_script.cpp`) mints, `Spawn_Write`s, `FreeID(id, 0)`s, and `Process_spawn` re-reserves the exact id."
Code: `CALifeSimulator__create` is the `spawn_id` overload (`self->create(object, spawn, spawn_id)`); it has no online branch and no `FreeID`. The mint / `Spawn_Write` / `FreeID(id, 0)` / `Process_spawn` sequence is in `CALifeSimulator__spawn_item2` (online parent), with the same shape in `CALifeSimulator__spawn_ammo` and `reprocess_spawn`. The ledger (row 1) carries the same wrong name.
Fix: "…the online-parent branch of `CALifeSimulator__spawn_item2` (and likewise `CALifeSimulator__spawn_ammo` and `reprocess_spawn`, `alife_simulator_script.cpp`)…"

### F2 — error — same sentence ("Vanilla relies on this")
Code: `CSE_Abstract::Spawn_Write` writes `ID` (`xrServer_Object_Base.cpp`), and `Process_spawn`'s simple-spawn branch runs `E->ID = PerformIDgen(E->ID)` (`xrServer_process_spawn.cpp`). That is a reservation of a *named* id. It needs the id to be free again. It does not depend on the LIFO next-fresh-mint order the sentence before describes. The LIFO fact itself is correct (`vfFreeID` appends, `tfGetFromBlock` pops the end).
Fix: replace "Vanilla relies on this:" with "Vanilla uses `FreeID(id, 0)` to hand an id back for an immediate named re-reserve:" and end with "…and `Process_spawn` takes the same id back with `PerformIDgen(E->ID)`; a fresh mint between the two would get that id."

### F3 — error — ui-dxml-fonts.md § The PDA taskboard (wrong discriminator)
Text: "**xrRazom: no task-schema field tells a sim task; its section name does.** The discriminator is the section-name prefix, so `xrr_patch_pda_taskboard.script` adds the taskboard's sim sections (`ACTUALLY_IS_SIM`) to `_G.xrr_task_sim_overrides`…"
Code: `xrr_patch_quests.script` (`OnQuestListRequest` path) computes `is_sim` from the **task giver NPC's** section, `npc:section()`: an override hit, or `string.find(section, "sim_")` / `"simulation_"`. That is a substring match, not a prefix. `ACTUALLY_IS_SIM` lists NPC sections (`bar_arena_guard`, `mil_smart_terrain_7_7_freedom_bodyguard_stalker`, …), not task sections. The table's own comment says it "forces sim task generation off the sim_ naming".
Fix: "**xrRazom: whether a giver offers sim tasks is decided by the giver NPC's section name.** `xrr_patch_quests.script` treats an NPC as a sim giver when its section contains `sim_` or `simulation_` or is in `_G.xrr_task_sim_overrides`. `xrr_patch_pda_taskboard.script` adds the taskboard's own sim-giver NPC sections (`ACTUALLY_IS_SIM`, a copy of its module-local `actually_is_sim`)."

### F4 — nit (misleading) — alife-objects-ids.md § Release and destroy, `server_entity_on_unregister`
Text: "It is the only raise for those classes; `se_projector`, `se_stmgun` and `sim_squad_scripted` raise their own. The callback, like `server_entity_on_register` (sent from each `se_*.script` `on_register`), is observe-only…"
Code: every vanilla `se_*.script` `on_unregister` raises it too: `se_actor`, `se_artefact`, `se_car`, `se_heli`, every `se_item.*` class, and others. The three named are only the repo-root ones. The original book note said it "fires from every `se_*.script`".
Fix: "It is the only raise for those classes. Every `se_*.script` `on_unregister` raises its own (vanilla, and repo-root `se_projector`, `se_stmgun`, `sim_squad_scripted`), as each `on_register` raises `server_entity_on_register`. Both are observe-only: …"

### F5 — nit — alife-objects-ids.md § Online and offline, `keep_saved_data_anyway` call sites
Text: "`clear_client_data` (called from `switch_offline`, an off-level `on_register`, a failed switch-online and offline-adding children)".
Code: the list is not complete. Other callers: `CALifeSwitchManager::try_switch_online` (`alife_switch_manager.cpp`, gated on `keep_saved_data_anyway` itself), `alife_online_offline_group.cpp` (squad members) and `alife_trader_abstract.cpp` (children).
Fix: "called from, among others, `switch_offline`, …", or add the three.

### F6 — nit — threads-timing.md § Frame time during a join, new paragraph
Text: "Later frames of the join window stall too. On a GAMMA peer single frames of 30.4 s and 11.3 s have been measured (others 2.4–3.9 s), and 15.7 s from `JOIN_PRE_COMPLETE` to the first mirror spawn."
Source (`git show HEAD:` audit table): the 30410 ms frame ends at 01:05:12.354. That is before `JOIN_PRE_COMPLETE` (01:05:13.140), so it is most likely the load-covering first `dwTimeDelta` step described two paragraphs above, not a "later" stall. Only the 11335 ms frame and the 2.4–3.9 s frames fall inside the 15.7 s window. As written, the paragraph also reads against "about 4 s" for the apply frame.
Fix: "Frames after the apply stall too. On a GAMMA peer, the 15.7 s from `JOIN_PRE_COMPLETE` to the first mirror spawn held one 11.3 s frame and others of 2.4–3.9 s, and a 30.4 s step just before `JOIN_PRE_COMPLETE`." The deferred audit doc's "10–30 s" is then still fine.

### F7 — nit — vanilla-game-logic.md § Condlists, task condlists
Text: "`task_objects.script` and `task_manager.script` (`on_complete`) evaluate `on_init`, `on_complete`, `on_fail`, `on_reversed` and the reward condlists with `(db.actor, db.actor)`."
Code: `task_manager.script` evaluates `on_cancel` and `on_fail` with `(db.actor, db.actor)` too, not only `on_complete`. `task_objects.script` also evaluates the status condlists (`v` in the status loop) this way.
Fix: "`task_objects.script` and `task_manager.script` evaluate every task condlist (`on_init`, `on_complete`, `on_fail`, `on_cancel`, `on_reversed`, the status and reward condlists) with `(db.actor, db.actor)`."

### F8 — nit (optional) — alife-objects-ids.md § Deferred and id-keyed queues, frame-deadline rule
The ledger's A4 residual is not carried: 3600 frames is about 25 s at 144 fps, shorter at high fps, though a stall costs only one frame. Optional half-sentence after `PARENTED_WAIT_FRAMES` 3600: "(about 25 s at 144 fps)". Not required by any ledger decision.

### Out of scope, for the close-out
`docs/README.md` still lists the deleted `audits/anomaly_modding_book_notes.md`, `single_game_type_guard_audit_2026-10-12.md`, `vanilla_substitution_audit_2026-09-05.md` and `xrr_isstalker_avatar_sweep.md` (dead links). It also still describes the deferred audit as "Audit … with fixes for the worst ones", which no longer matches the rewritten "proposed" doc.

## Verified correct (briefly)

- **Id generator** (`id_generator.h`, `xrServer.h`):
  - 256 blocks; the tail block `0xFF00..0xFFFE` holds 255 ids (`tfInitialCount`).
  - `"Not enough IDs"` fires only for a fresh mint when `m_available_count` (the count of non-empty blocks) is 0.
  - `"Requesting ID has already been used!"` fires for a named id that is not in its block's free list, an empty block included.
  - Both are `R_ASSERT2`.
  - `operator<` skips empty blocks, and `min_element` keeps the lowest index among ties.
  - `entity_Destroy` stamps `TimerAsync()`; the `FreeID(id, 0)` caller list is complete.
  - `add_online` / `remove_online` free and re-take the id (`Perform_destroy` → `entity_Destroy`).
- **`HOST_ID_RESERVE`**: 1024, `host_free_id_count`, and both log strings match; the sentinels `0xFFFD` / `0xFFFE` exist and are linked below.
- **Every peer mint draws the lease**: `PerformIDgen` → `xrr_lease_draw` (only in a peer session, falling back when the pool is dry); `mint_local_bolt`, `xrr_create_task_shadow` and `ensure_beacon` all go through `spawn_item` → fresh mint.
- **`! ERROR on rejecting`**: `Process_event_reject` logs the line and returns false. Its callers are `GE_OWNERSHIP_REJECT`, `GE_TRADE_SELL` and `GE_LAUNCH_ROCKET`; `Perform_transfer` is MP game types only. `CALifeSimulator__release` sends `GE_DESTROY`, and the inline reject in `Process_event_destroy` passes an entity it has just found. The X12 row exists, and E-S2 is honestly left unsettled.
- **`keep_saved_data_anyway` class list**: C++ base false, `CSE_ALifeAnomalousZone` true, `CZoneCampfire` ↔ that class. The luabind virtual is real. The script returns are true in vanilla `se_car`, `se_heli`, `se_item.se_physic` / `se_lamp` / `se_eatable`, `se_stalker.se_trader` and `se_zones.se_restrictor`, and in repo-root `se_projector` / `se_stmgun`; the `class_registrator` registrations match.
- **Zones never switch offline.**
- **`_ALIFE_UNREGISTER` → `alife_release` raise**: verified. The known gap is real: the `_G.alife_release` in `xrr_core.script` never raises the callback. Its consumers (`axr_main`, `xrr_item_mdata`, `patch_combat_ignore_proxy_bypass`) exist.
- **`m_cur_scope` STATE byte**: it is the last `STATE_Write` byte. `STATE_Read` reads it under `m_wVersion > 128 && r_elapsed() > 0`, `SPAWN_VERSION` is 129, and it is not in `UPDATE_*`. The `sync_cur_scope_to_server` sites are `Attach`, `DetachScope`, `set_cur_scope` and the end of `net_Spawn`; the `(0, size)` rule matches.
- **Smart-terrain STATE, static pstor and `se_actor` STATE callbacks**: match the ledger (`smart_terrain.script`, `_g.script`, `alife_storage_manager.script`).
- **Deferred queues**:
  - `XrrDeferred` uses `dwFrame` for queued and deadline. `PendingParentedSpawn` is 3600 frames, with `drop_parked_spawn`, `retarget_parked_spawn`, `xrr_release_bolts_of` and the "never landed" log.
  - `PendingMirrorSetup` has no deadline field. `push_mirror_setup` keeps one entry per id, newest wins. `drop_pending_setup` runs in `xrr_offline_mirror` and `teardown_registered`, and clears the 254 avatar's deferred state. `begin_level_teardown` clears the queue. `has_pending_spawns` is the load-hold. Only `drain_pending_mirror_spawns` and `reonline_mirror` push.
  - `PendingWeaponChange`: `cancel_pending_arm` runs unconditionally in `teardown_registered`, in `remove_client` and in `xrr_offline_mirror`. The reliable-stream comment on `xrr_teardown_mirror` exists.
  - Item props: `xrr_defer_item_props` defaults to 2000 ms. `HOLDER_ONLINE_PROPS_DEADLINE_MS` is 120000 when the holder is `awaiting_online`; a distance-offline holder is baked into the CSE; `xrr_pending_restore` passes a literal 120000. A peer re-defer keeps the later deadline. A missing CSE drops the entry, and the EXPIRED / DROPPED logs match. `s_pending_props` has no clear.
  - `dwTimeGlobal` is wall-clock (`TimerGlobal`), so the stall premise holds.
  - The † on the A1 join-stall clause matches E_user_answers.md item 3.
- **TRIM remainder table**, every row checked:
  - `MATERIALIZE_TIMEOUT_MS` 15000, with the "cosmetic avatar" log.
  - Grenade 500 ms at both stamp sites, `peer_activate_throw`.
  - `PENDING_ROLE_TTL_MS` 30000; the deadline is tested before resolution in `drain_pending`; `append_role_to_join_bulk` and `role_host_added` both exist.
  - `PARK_MS` 10000 in `creationrows::peer_tick`.
  - `MIRROR_CLAIM_RETRY_MS` 5000 in `keep_retrying` ("entry dropped").
  - `PARK_ESCAPE_MS` 5000 in `squadrows::peer_tick`.
  - The A7 "never remove the bound" decision is kept, and the order line matches the ledger.
- **Condlists**: `extract_conditions` types 1–5 and converts with `tonumber(p) or p`. `~N` fails when `N < math.random(100)`, so N % is correct and the book's "inverted" claim is rightly dropped. The task condlist args are `(db.actor, db.actor)`.
- **Sympathy**: `set_squad_sympathy` sets the value on online members directly and through `db.goodwill.sympathy` for the rest; `xr_motivator` applies it; `sympathy = 1` appears in the marsh, jupiter and zaton squad descriptions; `Sympathy()` scales the change in `relation_registry_actions.cpp`.
- **DLTX** (`Xr_ini.cpp`): `!!` delete, `!` / `@` override and create, `!key` delete, `>` / `<` via `insert_item`, parent changes via `MergeParentSet`, the fatal-duplicate message, the `mod_<name>_*.ltx` scan gated on `bIsRootFile`, and wildcard `#include` through `file_list`.
- **String tables**: one `m_StringTable`, the `VERIFY3` duplicate check, and `eng` loaded first.
- **Map spot**: the `CalcPosition` / `Update` server-object fallback.
- **Live-window registry**: `Register_UI` / `_GUIsInstances`.
- **HUD**: `StopHudMotion` → `StopScriptAnim`; `StopBlendAnm` / `StopAllBlendAnms`; `[hud_movement_layers]` read in `player_hud::player_hud()`; `custom_ui_func` read in `CHudItem::Load`. `SetParentBone` is used in `xrr_avatar_prop.cpp` and `xrr_avatar_detector.cpp`.
- **Anchors**: `networking.md#the-game-type-stays-single`, `threads-timing.md#frame-time-during-a-join`, `world_sync_creatures.md#records-not-rows` and `#the-engine-facts-squads-rest-on`, `actor-avatar-npc.md#class-tests` and `#meet-talk-and-conditions` all resolve.
- **Rules**: no line numbers, no session chronology and no commit refs in the added text. Each fact has one home: the threads-timing paragraph and the alife rule link each other rather than repeat.
- **Routing**: O3, O10 and O11 are routed elsewhere, as the writer report records.
