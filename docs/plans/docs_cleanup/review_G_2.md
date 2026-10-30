# Review G-2: standing gamma docs (phase 4)

Reviewer: independent, read the diffs against `HEAD`, the code, `D:\GAMMA\mods\` and the
`G.A.M.M.A` modlist. Files: `SUPPORT_STATUS.md`, `INVESTIGATION_RESULTS.md`, `PEER_PERSISTENCE.md`,
`HOOK_SURFACE.md`, `nito_pack_triage_2026-09-21.md`, `mods/{hideout_furniture,3dss,zcp,mags_reloaded,useful_idiots,new_storylines}.md`.

Format: file + section/row | type | doc says | code does + anchor | fix text.

## Findings

**R1** — `SUPPORT_STATUS.md`, SUPPORTED -- no co-op surface, `G.A.M.M.A. Vehicles Edits` | error
- Doc says: "data-only; the same config loads on every machine (the config fingerprint checks it)."
- Code does: the mod ships only `gamedata/configs/models/vehicles/*.ltx`, the car models' user-data
  inis. They are not in `pSettings`: `CKinematics::Load` (`Layers/xrRender/SkeletonCustom.cpp`) opens
  them as a per-visual `CInifile` from the OGF's `OGF_S_USERDATA` chunk. The HELLO fingerprint is
  `xrr_local_config_fingerprint()` (`net/xrr_net_handshake.cpp`) = CRC of `*pSettings` plus the
  rewrite files, so a difference in these files is not detected. (The ledger `gamma_docs_check.md` §1
  proposed the wrong sentence; the writer copied it.)
- Fix: "Tweaks vehicle stats/models — data-only (car model user data, read per machine). Every
  machine must run the same file; the config fingerprint does not cover it (it hashes `pSettings`
  only)."

**R2** — `SUPPORT_STATUS.md`, PARTIAL, `Darkasleif's Cars Fixes` (and the counts) | error
- Doc says: PARTIAL; "Fuel and repair are not synced."
- Code does: the mod (`LevelChangeCars.script`) does two things: press Use in
  `on_before_level_changing` when seated, and refuse a save while seated (`on_before_save_input`).
  `xrr_patch_level_change_cars.script` makes every machine leave its car before the transition, which
  is the mod's own outcome; closeout_G (h) lists "Darkasleif's Cars Fixes / YACS eject on GAMMA" as
  tested. Fuel and script repair are vanilla-car gaps (`vehicle_sync.md#known-gaps`), not this mod's
  feature, and the Vehicles in Darkscape row already carries them. Per (h) a tested row about the mod
  becomes SUPPORTED.
- Fix: move the row to "SUPPORTED -- co-op-relevant, covered", Notes ending "…is therefore unused on
  GAMMA. Verified on GAMMA." (drop the fuel/repair sentence). Counts: PARTIAL (5); SUPPORTED --
  co-op-relevant, covered (131); Summary SUPPORTED 393 / 417, PARTIAL 5 / 5, totals unchanged
  (553 / 577). If the user prefers PARTIAL, the Notes must name what of *this mod* is partial.

**R3** — `SUPPORT_STATUS.md`, NEEDS VERIFICATION, `61- Stash Overhaul TBFix - Grokitach` | error (stale text kept beside the new sentence)
- Doc says: "TB_Remove_Bugged_Stashes.script runs its own alife_create at on_game_load … not covered by
  B4 (which gates release/destroy, not create) … Test: … duplicate/ghost stash".
- Code does: `61-…/TB_Remove_Bugged_Stashes.script` `tb_release_bugged` creates nothing (its
  `alife_create_item` lines are commented out); it calls `treasure_manager.release_stash_by_id` and
  `safe_release_manager.release` — exactly the B4 class. The appended sentence is right; the old
  premise now contradicts it in the same cell.
- Fix (whole Notes cell): "`TB_Remove_Bugged_Stashes.script` `tb_release_bugged` runs once per save
  on `on_game_load` and releases nine bugged stashes (no creates). Moot in the `G.A.M.M.A` profile:
  G.A.M.M.A. Rare Stashes Balance overrides the script with an empty file. Outside it the script is
  unmuted on a peer: its releases hit the host-ownership refusal and
  `treasure_manager.release_stash_by_id` drops the peer's own cache entries." (Same for the 59 row if
  it repeats the create premise.)

**R4** — `PEER_PERSISTENCE.md`, PER_PLAYER row `163- Identification UI - CrookR` | nit
- Doc says: "(dead writer in the profile: `idtable` / `nametable`)" with no reason (the other two
  dead-writer labels give one; the ledger noted §7d gave none for 163).
- Code does: the winning `factionID_hud_mcm.script` is `G.A.M.M.A. Crook's Identification UI Fix`'s
  (`+`, ranked above 163); it keeps `idtable` / `nametable` as module locals and registers no
  `save_state` / `load_state`, so nothing is persisted even solo.
- Fix: "(dead writer in the profile: G.A.M.M.A. Crook's Identification UI Fix overrides
  `factionID_hud_mcm.script` without `save_state` / `load_state`)".

**R5** — `PEER_PERSISTENCE.md`, Summary PER_PLAYER cell + PER_PLAYER rows | error
- Doc says (Summary): "…disabled mods and dead writers are marked". Only 492 and 204 are marked.
- Profile (`D:\GAMMA\profiles\G.A.M.M.A\modlist.txt`): also `-` are the PER_PLAYER rows `137- Auto-Zoomed
  Out Scope Draw`, `208- Ironman Roguelite`, `214- New Item Highlight`, `265- NPCs Die in Emissions for
  Real`, `383- Headgear Animations` (and, outside PER_PLAYER, MIXED `216- Duty Expansion`, `231- More
  Aggressive NPC Looting`; WORLD `222- Warfare A Life overhaul`, `381- Mugging Squads`, `55- Mutants
  Bleeding`). The 265 row's in-game cell is also stale: "as a peer these read the HOST's values"; the
  drug-timer keys are not in the host allowlist (`is_essential`, `sync/xrr_pstor_essentials.cpp`: task
  ids, `_target_id`, six literals, `drx_sl_*` / `drx_df_*_relations`), so a peer reads its own.
- Fix: append "(disabled in the profile)" to the first cell of each row named above; and for the 265
  row add "(stale: the drug-timer keys are the player's; a peer reads and persists its own)". Or narrow
  the Summary cell to "…the two disabled mods G re-checked (492, 204) and the dead writers are marked".

**R6** — `mods/3dss.md`, "Shader swaps from NPC slot changes" | nit
- Doc says: "7 `actor_on_changed_slot` subscribers that swap shaders; only `magnifier_switch` filters out
  NPC emissions. `z_3dss_shader_switcher` `normalize_marker_shaders` calls `HudItemData()`".
- Mod does (`410- 3DSS for GAMMA …/gamedata/scripts`): 11 scripts register `actor_on_changed_slot`;
  `magnifier_switch` (the one with the NPC filter, `actor_owned_weapon`) calls no shader API itself, so
  it is not one of the shader-swappers. `normalize_marker_shaders` calls no `HudItemData()` directly; it
  reaches it through the engine: `CScriptGameObject::GetShaders` / `SetShaderTexture`
  (`script_game_object.cpp`) call `CHudItem::HudItemData()` when the HUD flag is set, and
  `HudItemData` (`HudItem.cpp`) builds the `attachable_hud_item` on first use.
- Fix: "GAMMA's 3DSS has 11 `actor_on_changed_slot` subscribers, most of which swap shaders; only
  `magnifier_switch` (no shader swap) filters out NPC emissions. `z_3dss_shader_switcher`
  `normalize_marker_shaders` reads and sets shaders with the HUD flag on NPC weapons, so the engine's
  `GetShaders` / `SetShaderTexture` call `HudItemData()`, which builds a HUD model."

**R7** — `INVESTIGATION_RESULTS.md` 329 Fair Fast Travel row; `mods/3dss.md` Open | loss (pending merge)
- Doc says: details are "in `docs/plans/code_issues_to_revalidate.md`".
- Tree: that file holds no Fair Fast Travel, shader-swap, `ResourceManager` race, ZCP `game_setup`,
  `hold_npc_sweep`, `debug_mode_flag_on` or UA/Dux row yet; they exist only in
  `closeout_G_part_b.md` (e) and `closeout_G_part_c.md` (c), which are deleted with the ledger folder.
- Fix: merge those (e)/(c) rows (deduped: FFT, ZCP, UA, DAO appear in both) into
  `code_issues_to_revalidate.md` before the G commit; no doc text change.

**R8** — `mods/mags_reloaded.md` §3.2 "A general gap this mod makes visible" | error (the edit made the section self-contradictory)
- Doc says, first paragraph (kept): "`CScriptGameObject::AmmoSetCount` (`script_game_object3.cpp:1589`)
  assigns `m_boxCurr` and nothing else; `CWeaponAmmo.cpp` has no xrRazom bridge … on a peer a Lua
  `ammo_set_count` on its own box is never voiced". The edit dropped "Since then," so the closing
  paragraph now states in the same tense that "`AmmoSetCount` calls `xrr_on_item_ammo_set`".
- Code does: `CScriptGameObject::AmmoSetCount` (`script_game_object3.cpp`) first refuses a peer's write
  to a host-owned box (`xrr_script_ammo_write_refused`, `sync/xrr_entity_release.cpp`), then sets
  `m_boxCurr` and calls `xrr_on_item_ammo_set` (`net/xrr_item_intent_send.cpp`), host-only.
- Fix, replace the first sentence: "`CScriptGameObject::AmmoSetCount` (`script_game_object3.cpp`)
  refuses a peer's write to a host-owned box (`xrr_script_ammo_write_refused`), sets `m_boxCurr`, and
  calls `xrr_on_item_ammo_set`, which acts on the host only (below). The channels that carry a peer's
  own box count are the reload bridge …" (rest unchanged; drop the `:1589` line number).

**R9** — `SUPPORT_STATUS.md` intro and rows citing the world seed | nit (outside the ledger rows)
- Doc says: intro "the static+runtime world seed"; rows still lean on "the world-seed mechanism"
  (`G.A.M.M.A. Agroprom Underground Remake`, `159- Extra level transitions`, `473- Hideout Cat`,
  `58- New Stashes Location`, `61-` "the deterministic game-start pattern the world seed targets").
- Code does: `JOIN_WORLD_SEED` is gone from `net/xrr_msg_table.h`; joins ship world rows
  (`sync/xrr_world_rows.cpp`), the same retirement `hideout_furniture.md`'s new header records.
- Fix: intro "…release/destroy (B4), the world seed (since replaced by world rows,
  [world_sync_objects.md](../guides/world_sync_objects.md)), …"; leave the row verdicts (their outcome,
  host-authoritative create seen by the peer, still holds) or flag them for the structure step.

## Coverage (check 2)

- §6 G rows aimed at these files: Darkasleif / Darkscape / Vehicles Edits (V), PAW (U, Q), YACS (S),
  workshop #3 + 143 + chain-order rows (A, I), corpse loot #2 (I), `xrr_is_mirror_npc` (W2), unmuted
  first-run mods (W1), PEER_PERSISTENCE body (S), useful_idiots §3 (P): all applied. 492 marked
  disabled. Experience Framework → new note (not my file). mags_redux §7 → other reviewer's file.
- closeout_G_part_c (d) items for SUPPORT_STATUS (Dux, Milspec, Quick Release †, Anomalous Stash):
  applied. part_b (a) list: applied (verified each row above; counts match).
- Deleted triage 2026-10-04: 2b → `engine/networking.md` sentence (part_b (d), package E); 2c →
  code-issue row (part_b (e)); 4d → New Safe Zones clause (applied). 2026-10-13: F1, F6, diagnostics,
  music → code-issue rows (part_b (e)); F3 → `player_sync.md` (part_b (d)); F7 → Snipers rows (applied,
  mute row owed as a code change); X10 → package T; F4 issue → (h)/part_b (h); F5 → optional S line.
  Nothing vanished, provided R7's merge happens; the "not exercised" commits keep their † in the
  owning packages (none is in these files).

## Counts (check 3)

Counted from the rows: UNSUPPORTED 2, PARTIAL 6, NEEDS VERIFICATION 90, LIKELY 63, SUPPORTED covered
130, no surface 262 → 392 rows / 416 mods (three 9-mod rows), total 553 / 577. Headings and Summary
match the rows as written (R2 would change them). Anchors checked and resolving:
`item_sync.md#corpse-loot`, `vehicle_sync.md#level-change-while-seated`, `#known-gaps`,
`coop_ui.md#paw-is-off-in-co-op`, `world_sync_overview.md#world-wide-state`,
`session_lifecycle.md#saves`, `#actor-pstor-and-m_data`, `modding_guide.md#51-…`, `#57-…`,
`engine/actor-avatar-npc.md#the-identity-swap`. No line numbers or session chronology added (the
hideout header's "as of 2026-08-08" dates the inventory, not a session).

## Corrections to the findings above (read after the first pass)

- **R2, the reason first:** closeout_G (h) lists "Darkasleif's Cars Fixes / YACS eject on GAMMA" as
  tested, and its rule makes a tested row about the mod SUPPORTED; that is the ground. The fuel/repair
  point only shows PARTIAL names no gap of this mod.
- **R3 extends to `INVESTIGATION_RESULTS.md`:** the 61 row's hook cell still reads
  "`TB_Remove_Bugged_Stashes.script` (`on_game_load` + `alife_create`)". Fix: "(`on_game_load` →
  `tb_release_bugged`: `treasure_manager.release_stash_by_id` + `safe_release_manager.release`; no
  creates)".
- **R5, add** PER_PLAYER `207- Anomaly Magazines (Disable G.A.M.M.A. Unjam Reload)` (`-` in the
  profile, like every magazine folder) to the rows to mark disabled.
- **R6, replace the fix text** (callback bodies read): of the 3DSS `actor_on_changed_slot` subscribers,
  four act on the callback's `new_obj` / `prev_obj` with no actor check and swap shaders
  (`z_3dss_shader_switcher`, `z_3dss_canted_t12_reticle_shader`, `z_3dss_drs_reticle_shader`,
  `z_3dss_thermal_reflex_passthrough`); `z_3dss_thermal_battery`, `z_3dss_gamma_camo_system`,
  `z_3dss_reticle_profiles` and `scripted_canted_irons` ignore the arguments and use the actor's own
  active weapon; `magnifier_switch` filters explicitly (`actor_owned_weapon`) and swaps no shader.
  Fix: "Four of GAMMA's 3DSS `actor_on_changed_slot` subscribers swap shaders on the objects the
  callback passes, NPC weapons included (`z_3dss_shader_switcher`, the canted-T12 and DRS reticle
  shaders, `z_3dss_thermal_reflex_passthrough`); the others use the actor's own weapon or filter
  (`magnifier_switch`). `z_3dss_shader_switcher` `normalize_marker_shaders` reads and sets shaders with
  the HUD flag, so the engine's `GetShaders` / `SetShaderTexture` call `HudItemData()`, which builds a
  HUD model for an NPC weapon. …" (the `mt_Scheduler` sentence unchanged).
- **R9, replace the fix text:** only the join-time seed (`JOIN_WORLD_SEED`) is gone; `sync/xrr_world_seed.cpp`
  keeps `xrr_is_static_world_seed_se` and the runtime `flush_se_mutations`. Intro: "…the world seed
  (its join half since replaced by world rows, [world_sync_objects.md](../guides/world_sync_objects.md)), …".
- **Checked, holds:** ZCP's `duty_medic_fix` / `darkscape_phys_fix` / `item_removal_done` are not in
  `xrr_peer_mdata.script`'s manifest, so the "every peer world entry" claims (SUPPORT_STATUS ZCP row,
  INVESTIGATION ZCP row, the part_b/part_c code-issue rows) are right.
- **R10** — `nito_pack_triage_2026-09-21.md` §3.2 table | nit: the release row still ends "One hole:
  §3.1" and carries `xrr_core.script:202`-style line numbers, now contradicted by §3.1 "Fixed". Fix:
  "Closed (B4) — `xrr_core.script` `alife_release`, `alife_simulator_script.cpp` `xrr_gated_release`,
  `script_game_object3.cpp` `destroy_object`; the corpse hole (§3.1) is fixed."

Totals: 5 errors (R1, R2, R3, R5, R8), 1 loss (R7), 4 nits (R4, R6, R9, R10).

## Applied

- R7: no doc change (merge into `code_issues_to_revalidate.md` is a separate step).
- R1: applied (mod ships only `configs/models/vehicles/*.ltx`; no `#include` of them in the base configs; fingerprint hashes `pSettings` + rewrites).
- R2: applied; row moved, fuel/repair sentence dropped. Recounted: UNSUPPORTED 2, PARTIAL 5, NEEDS VERIFICATION 90, LIKELY 63, covered 131, no surface 262 → SUPPORTED 393 / 417, total 553 / 577; headings and Summary match.
- R3: applied (SUPPORT_STATUS 61 Notes, INVESTIGATION_RESULTS 61 hook cell). The 59 row did not repeat the premise, but 59's own copy differs: its `alife_create_item(item, db.actor)` loop is live, not commented out. Its SUPPORT_STATUS Notes now say so instead of pointing at 61's (now closed) open question; INVESTIGATION_RESULTS' 59 "spawn question" is accurate for that copy and was left.
- R4: applied (checked: the Fix's `factionID_hud_mcm.script` has no `m_data` / `save_state`; its `grok_crooks_ui_data_remover.script` also clears old `idtable` / `nametable`).
- R5: applied — 137, 207, 208, 214, 265, 383 (PER_PLAYER), 216, 231 (MIXED), 222, 381, 55 (WORLD) all checked `-` in the profile's `modlist.txt` and marked; 265 stale note added (`is_essential` has no drug/surge key). The NONE row 207 Mags Redux (also `-`) was left unmarked, not in scope.
- R6: applied with the Corrections text, checked against the 11 handlers; `z_3dss_fire_mode_bones` (unlisted in Corrections) also filters with `actor_owned_weapon`, so it is named beside `magnifier_switch`.
- R8: applied (`AmmoSetCount` body checked: refusal, `m_boxCurr`, `xrr_on_item_ammo_set`).
- R9: applied with the Corrections text (intro only; no `SEED` row left in `xrr_msg_table.h`, `xrr_world_seed.cpp` still present). Row verdicts left as the finding allows; the 61 row's world-seed clause went with R3.
- R10: applied (anchors checked: `xrr_gated_release` in `alife_simulator_script.cpp`, the `destroy_object` gate in `CScriptGameObject::DestroyObject`).
