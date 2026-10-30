# Close-out: package G, part B (taskboard, triages, SUPPORT_STATUS / INVESTIGATION_RESULTS)

Writer's hand-off for the governing session. Ledgers applied: `xrr_pda_taskboard_coop.md`,
`gamma_session_triage_2026-10-04.md`, `gamma_session_triage_2026-10-13.md`, `memory_G_triage.md`,
`gamma_docs_check.md` (§1, §2), `xrr_dao_coop_support.md` (DAO rows), `memory_G_mods.md` (Dux, Milspec,
Quick Release, Anomalous Stash), `contradictions_G_{1..4}.md`, plus `closeout_G_part_c.md` (d) first bullet.
User answers from `closeout_G.md` (h) override every "untested" / "ask the user".

## (a) Files changed

| File | Change |
|---|---|
| `docs/gamma/mods/pda_taskboard.md` | **new** mod note (478 over 293): the board, xrRazom-proper pointer, our patch, Decisions, Known gaps |
| `docs/gamma/SUPPORT_STATUS.md` | rows and counts below |
| `docs/gamma/INVESTIGATION_RESULTS.md` | "Settled:" Rationale cells below; verdict column and counts untouched |
| `xrRazom/gamedata/scripts/xrr_patch_quests.script` | one comment (section (j)) |
| `docs/plans/docs_cleanup/closeout_G_part_b.md` | this file |

**`SUPPORT_STATUS.md`.** Summary: SUPPORTED 392 rows / 416 mods; LIKELY 63; NEEDS VERIFICATION 90;
PARTIAL 6; UNSUPPORTED 2; total 553 / 577 (section headings match; row counts re-checked by script).
- Darkasleif's Cars Fixes: UNSUPPORTED → PARTIAL (no car carried on GAMMA; eject verified; fuel/repair gaps).
- 11- Preblowout Murder: PARTIAL → SUPPORTED covered (per (h), not LIKELY as the ledger proposed).
- G_FLAT Individually Recruitable Companions: PARTIAL → SUPPORTED covered.
- 143- Keep Crafting Window Opened, 203- YACS: NEEDS VERIFICATION → SUPPORTED covered.
- Vehicles in Darkscape (PARTIAL), Vehicles Edits (no surface): notes rewritten.
- Follow-up #2 (corpse loot host-only and lazy), #3 (workshop load-order independent) rewritten; hex wire
  values dropped (#9 `NPC_COMMUNITY_CHANGE`, Light Sources `WORLD_USE_INTENT`, DAO `ZONE_STATE`).
- NV notes: Oleh's Misc Sounds, 471 Craft From Stashes, Serious Workshop (chain order settled; 471 keeps
  the stash question). Serious Workshop stays NV although its own test (peer craft/repair at a workbench)
  arguably ran with 143 — user call whether to promote it. 61 / 59 (empty in the profile), ZCP (peer
  first-run mutes), Skill System Balance (scavenging verified; hunting hook still open), Quick Release
  (`treasure_player` markers †), Milspec (squad markers verified; `squadmate_*_spot` needs triage).
- Covered rows: 478 (→ mod note, all gates verified), 293 (library for 478), DAO (→
  `mods/dynamic_anomalies_overhaul.md`, verified; the "baseline #5" claim gone), Snipers Remover (mute
  row owed), PAW (link). LIKELY: New Safe Zones (cube mute clause).
- No surface: Dux row — UA add-on conflict, patch lost, not fixed.
- New uncounted section "Tested add-ons outside the profile": The Anomalous Stash, SUPPORTED.

**`INVESTIGATION_RESULTS.md`** Rationale cells: 478, 293, Oleh's Misc Sounds, 471, Serious Workshop, PAW,
G_FLAT IRC, Cars Fixes, ZCP (append), Vehicles in Darkscape, Snipers Remover, 329 Fair Fast Travel, DAO,
143, 61, 59. (G_FLAT, Cars Fixes and Darkscape were not ledger rows for this file; they carried the same
stale vehicle / squad claims the SUPPORT_STATUS rows were corrected for.)

Not applied, not my files (still owed — from `gamma_docs_check.md`): §3 `PEER_PERSISTENCE.md` (new
section + row edits), §4 `HOOK_SURFACE.md` Tier 6 (`xrr_is_mirror_npc`, `Level_Bullet_Manager.cpp`), §5
`nito_pack_triage_2026-09-21.md` §3.1, §6 `hideout_furniture.md`, §8 the proposed
`gamma/mods/experience_framework.md` note, §10 `mags_redux.md` §7 and PBA §4b heading (PBA §4b verified
per (h)). Check with the other G writer that each landed.

## (b) README row

`| [pda_taskboard.md](gamma/mods/pda_taskboard.md) | reference | PDA Taskboard (478 over 293): a peer's board asks the host for each nearby NPC's tasks and renders the host's text; patch is thin glue over xrRazom's off-dialog availability and accept |`

## (c) Proposed text for `guides/quest_task_sync.md` (package Q, closed)

**Offer, after step 1** (new paragraph):

> **Off the dialog.** A peer can ask without opening a dialog: `xrr_request_task_availability(ids,
> on_complete)` (`xrr_patch_quests.script`) sends one `QUEST_LIST_REQUEST` per NPC id and calls
> `on_complete` once every id is answered or after `AVAIL_REQ_TIMEOUT` (5 s); the host sends no reply for
> an id `level.object_by_id` cannot resolve or when the generation throws (`OnQuestListRequest`). A second
> call while a batch is in flight returns false; it is not queued. Progress is counted by wrapping the
> `_G.OnQuestListResponse` binding after assignment (the dispatcher resolves it by name on each call) →
> `avail_req_note_answer`; session cleanup drops the batch (`xrr_register_cleanup` in `apply()`). The PDA
> taskboard uses it ([pda_taskboard.md](../gamma/mods/pda_taskboard.md)).
>
> **Host `is_sim`.** `OnQuestListRequest` takes `is_sim` from `_G.xrr_task_sim_overrides[section]`
> (empty by default, filled by mod patches) or the `sim_` / `simulation_` name rule.
>
> **Shared peer text helpers.** `xrr_peer_task_offer_preview` (host capture, `UnpackI18nText` applied),
> `xrr_peer_task_long_description` (`task_manager.task_ini` `fetch_descr` + the synced `<tid>_fetch`, else
> `job_descr`) and `xrr_peer_render_fetch_preview` are exported; the dialog's `peer_task_text` and the
> taskboard both call them.

**Accept, step 1** — replace "with the NPC's host id" by:

> with the giver taken from the dialog lock (`xrr_pending_npc_lock_host_id`) first — on the dialog path
> `task_giver_id` is usually a squad id. With no lock held it falls back to `task_giver_id` when that is a
> number in (0, 65535) that `level.object_by_id` resolves (the `type()` test matters: a non-number giver
> from another mod would throw after the local give already ran); otherwise it logs `give_task PEER id=…
> no lock host_id, not sent`.

**While it runs** — append:

> After the original runs, the wrap returns when `self.t` is nil: a finished repeat-timeout record
> (stage 255) keeps its stale `current_target`, and the drift path would otherwise re-give the dead task
> to peers (6164fd803).

**Decisions that stand** — add:

> - **Off-dialog availability and accept are xrRazom proper**, not a mod patch: any mod that generates or
>   gives tasks off the dialog reuses them.
> - **No wire change for the board**: N × `QUEST_LIST_REQUEST`, not one batched request with a sentinel
>   completion. The peer needs a timeout anyway (the host may not reply), so a sentinel buys nothing and
>   a shape change would break old installs. Revisit only if a caller needs request counts where
>   head-of-line blocking matters.
> - **Lock-first giver precedence**: preferring the argument would send a squad id on the dialog path and
>   put the host's peer-dialog window on an id that resolves to nil.
> - **Completion via a post-assignment `_G` wrap** of `OnQuestListResponse`, not a registered callback or
>   a cached reference.

**Known gaps → Tasks** — add:

> - `_G.xrr_quest_avail_full` is cleared only on session cleanup; entries for NPCs long out of range
>   linger, so a stale dialog can offer a task the host has since given away. Each board refresh or
>   dialog open re-fetches.

**Known gaps → Info portions** — the last bullet's sentence "The `remove_outfits_hack` and
`debug_mode_flag_on` latches at join are known noise" understates it (G2-B1). Replace by:

> `remove_outfits_hack` and `debug_mode_flag_on` from a `-dbg` peer replicate to the host
> (`net/xrr_info_filter.cpp` `kLocalInfoPortions` lists neither). Noise when both run `-dbg`; otherwise
> `debug_mode_flag_on` is written into the host's save and disqualifies a non-debug host's hardcore
> achievement (code-issue row in (e)).

## (d) Other-package items the ledgers name

- **T, `mt/upstream/known_defects.md` X10:** the scope's §6 W1 row already moves X10 to "Fixed since
  recorded". The 10-13 ledger's sentence (count 298 → 512, a 109-id burst seen nowhere else, 9 after a
  dropped queued mirror spawn) is history once X10 is retired; add it only if T keeps X10 open.
- **Level music has no guide.** `sync/xrr_level_music_sync.cpp` is documented nowhere; one unexplained
  missed follow (code-issue row in (e)). Flag for the structure step.
- **E, `engine/networking.md`** (orphan paragraph): add "C++ peer gates keyed on `xrr_is_peer_session()`
  (`mirror/xrr_mirror_registry.cpp`) go solo in those frames; creature-class gates use
  `xrr_peer_world()`, which holds until the level objects are removed."
- **P, `guides/player_sync.md` known gaps:** "PeerDb can drift from the peer's real inventory:
  `store_inventory` replaces the record while `on_item_add` / `on_item_remove` patch it silently
  (`player/xrr_peer_db.*`), and a save bakes the drift in. Not proven to lose items; to settle it, log
  section/id on add/remove and the id-level diff in `store_inventory`." Overlaps memory
  `project-peer-state-freshness-after-1-4`.
- **S, `guides/session_lifecycle.md` Decisions (optional):** "`PEER_LIVE` is not gated on
  `JOIN_PRE_COMPLETE` (`send_peer_live_if_settled`); the host handles it after it sent
  `JOIN_PRE_COMPLETE`, so the order is harmless." (user verdict: not a problem)
- **W1, `guides/world_sync_overview.md` Decisions** bullet "The peer world-init mutes stay": replace
  "Three first-run mods are not muted yet: `TB_Remove_Bugged_Stashes`, …" by "Three first-run mods are
  not muted: `TB_Remove_Bugged_Stashes` (empty in the G.A.M.M.A. profile), Fair Fast Travel
  (`fft_restrictors_spawned`) and the release half of ZCP's `item_removal_done`; ZCP's
  `bar_medic_remove_stuff` and `darkscape_remove_physics_objects` run unmuted on every peer world
  entry. GAMMA Snipers Remover's `actor_on_update` sweep is also unmuted (B4 refuses its releases)."
- **W1, `world_sync_objects.md` known gaps / logs:** runtime `ZONE_STATE` is silent
  (`xrr_on_zone_state_switch` and the runtime `apply_state` log nothing, `sync/xrr_zone_state_sync.cpp`).
- **Code (any):** `xrr_patch_peer_world_init.script` `CALLBACKS` owes `{ "grok_sniper_remover",
  "actor_on_update" }` (10-13 F7); a mod-patch commit, not docs.

## (e) Code-issue rows (`code_issues_to_revalidate.md`)

| Issue | Where | Status | Found by |
|---|---|---|---|
| The peer's taskboard body for a `*mechanic_task*` uses `fetch_descr`; the mod's own `get_long_task_description` uses `job_descr`, so host and peer boards show different text for the same row (the peer matches the dialog text) | `xrr_patch_quests.script` `xrr_peer_task_long_description`; 478 `pda_taskboard.script` `get_long_task_description` | confirmed in code; cosmetic | G |
| The availability callback can fire up to 5 s later, after the PDA closed; `self:DrawCategoryList()` then runs on a hidden tab (pcall'd, at worst a log line) | `xrr_patch_pda_taskboard.script` `on_refresh_clicked`; `xrr_patch_quests.script` `avail_req_finish` | read only; low | G |
| The peer's emission kill-sweep hold tests `XrrIsConnected()`, false in the orphaned frames after a host drop, so the peer's own sweep can run on mirrors then | `xrr_patch_weather.script` `hold_npc_sweep` | read only; low (a few frames, only during an emission) | G |
| A `-dbg` peer's `debug_mode_flag_on` (GAMMA Economy `game_statistics.on_game_load`) replicates to the host and is saved there, disqualifying a non-debug host's hardcore achievement; `remove_outfits_hack` replicates too (harmless). Fix shape: both names into the per-machine latches | `net/xrr_info_filter.cpp` `kLocalInfoPortions` | confirmed in code (names absent); consequence from the triage, not re-run | G |
| The avatar weapon arm counts a gear reservation as "coming" but not a parked parented item fact, so a section-changing craft warns `found no inventory item` and waits for the 6 s retry | `mirror/xrr_mirror_weapon.cpp` `drain_pending_slot_activations`; `sync/xrr_item_facts_peer.cpp` `s_pending_parented` | confirmed in code; minor visible | G |
| `PLAYER_STATE: no avatar for peer=…` logged once per packet until the avatar registers (hundreds per join) | `net/xrr_rpc_player_sync.cpp` `resolve_dummy_object` | confirmed in code; log spam | G |
| `RELIABLE SEND FAILED … res=8` to a leaver; whether `drain_pending_disconnects` still sends to the leaver not re-checked | `net/xrr_net_rpc.cpp` `XrrRpcDispatcher::send_reliable_pkt` | read only; low | G |
| `inbound queue: dropped N messages that preceded LOAD_LEVEL` logs a count only | `net/xrr_net_rpc.cpp` (both drop sites) | confirmed in code; low | G |
| `avatar N drops money_* — transferred` carries the wrong label | `sync/xrr_possession.cpp` `release_avatar_item` `kReason` | confirmed in code; cosmetic | G |
| The level-music peer handler has silent early returns (offset past the end, resend of the playing track); one host track start had no peer follow and no log | `sync/xrr_level_music_sync.cpp` | one observed miss, unexplained; low | G |
| The take hook's "release in flight" guard sees only xrRazom's own releases: a Lua take callback calling raw `alife():release` leaves the id unmarked, so the peer still sends ADD after REMOVE | `net/xrr_item_intent_send.cpp` `xrr_on_actor_item_take`; `sync/xrr_entity_release.cpp` `xrr_release_in_flight`; `alife_simulator_script.cpp` `CALifeSimulator__release` | unmarked path confirmed; reachability not traced (`xrr_gated_release` may refuse a just-taken host-owned id first). Review finding from eddfb1eab, never applied | G |
| A peer crashed when GAMMA's inventory context-menu "Use" ran on an already consumed item (nil into `actor_on_item_before_use`); guard decision open | GAMMA inventory UI → `itms_manager.actor_on_item_before_use`; `gamedata/scripts/aaaa_script_fixes_mp.script` | from a 2026-10-09 log; call site not re-located | G |
| Fair Fast Travel on a peer runs `spawn_fast_travel_zones(true)` at every world entry (its m_data key is not in the manifest); creates refused, `spawned_travel_zones` stays empty, so zone-restricted travel origins may be refused. Fix direction: split the per-player cooldowns (manifest sub-keys) from the zone table (world registry) | GAMMA `329-` `game_fast_travel.script`; `xrr_patch_peer_world_init.script`; `xrr_patch_fasttravel.script` | read in code, not run; medium | G |
| ZCP `game_setup.actor_on_first_update` on a peer: `bar_medic_remove_stuff` / `darkscape_remove_physics_objects` run every world entry (releases refused); `item_removal_done`'s `treasure_manager.release_stash_by_id` edits the peer's own stash cache | winning `game_setup.script` (G.A.M.M.A. ZCP 1.4 Balanced Spawns); `xrr_patch_peer_world_init.script` `NOPS` | read in code; low | G |
| The UA localization add-on shadows Dux's `character_desc_*.xml`: 22 NPC profiles missing, a save holding one crashes on spawn; ships as an optional add-on in the GAMMA zip; the earlier patch was lost | `3rd party mods/UA localization/gamedata/configs/gameplay/character_desc_general_renegade.xml`, `…_general_ecolog.xml` | confirmed (ids absent) | G |
| DAO's flash time jump is a second mechanism for time advance beside `ArmTimeForward` / `TIME_ADVANCE_REQUEST`; proposal: move it onto the general path (the per-zone dedupe would need a home there) | `xrr_patch_drx_da.script`; `net/xrr_time_authority.cpp` | design debt, per (h) | G |

(The last FFT / ZCP / UA / DAO rows may also be in other G close-out parts; dedupe at merge.)

## (f) Memory rewrites (`memory_G_triage.md`)

**Delete** `project-gamma-triage-2026-10-09-fixes.md` (every item now has a home: code-issue rows above,
the CLAUDE.md exception in (g)). Remove its MEMORY.md line:
`- [GAMMA triage 2026-10-09 fixes](project-gamma-triage-2026-10-09-fixes.md) — 4 of 5 PASS in the 2026-10-13 run (44d06c8ef overflow not exercised); review findings open.`

**Cut `project-gamma-session-2026-10-14-triage.md` to a pointer** ("Zaton info oscillation" dropped per
the user):

```
---
name: project-gamma-session-2026-10-14-triage
description: "GAMMA session 2026-10-14 triage — fixes shipped (6164fd803, c97bd10a6, 4e40508cb); open items moved to docs"
metadata:
  node_type: memory
  type: project
---
Fixed: stale stage-255 task rebroadcast (6164fd803, `docs/guides/quest_task_sync.md` "While it runs"),
bolt lease collision (c97bd10a6, `docs/guides/item_sync.md` "Bolts"), mod-spawner mutes (4e40508cb,
[[feedback-peer-mutes-share-one-patch]]).
Open items live in docs: ZCP `bar_medic_remove_stuff` / `darkscape_remove_physics_objects` mutes →
`docs/gamma/SUPPORT_STATUS.md` ZCP row and `docs/plans/code_issues_to_revalidate.md`; peer `-dbg`
`debug_mode_flag_on` leak → `code_issues_to_revalidate.md`.
```

MEMORY.md: replace the 10-14 line by
`- [GAMMA session 2026-10-14 triage](project-gamma-session-2026-10-14-triage.md) — fixes shipped (6164fd803, c97bd10a6, 4e40508cb); open items moved to SUPPORT_STATUS / code_issues.`

Alternative: with Zaton dropped nothing is left only in memory, so the note can be deleted outright (the
ledger's own suggestion) — then remove the line instead.

## (g) CLAUDE.md exception (GAMMA mod-issue triage → Fix per class → Mod patch)

Append to the "Mod patch" bullet:

> Exception: a mod's redundant world-init on the peer (a first-run spawner, a release sweep) is muted by
> one row in the shared `xrr_patch_peer_world_init.script`, not a file of its own.

## (h) GitHub issue

The 10-13 triage's issue on duplicate NPC container snapshots at save-load joins can be closed: the seed
snapshot queue is gone (fc4c07578), a live NPC's inventory rides its rows. **No ledger records the issue
number**; find it by title (duplicate NPC snapshots / save-load join). G touched no GitHub.

## (i) Ledger items settled by (h), no doc beyond the rows above

G2-T7 (taskboard gates — all verified), taskboard ask 2 (Sidorovich / Forester appear), G1-D10 (DAO —
verified; the row now links the note), GC1 / GC6 / GC7 / GC4 (Cars Fixes, Preblowout, G_FLAT, 143 —
verified), Haruka scavenging (verified), G4-16 (Anomalous Stash listed), G4-1 (UA patch lost),
G2-M1 (CLAUDE.md exception proposed in (g)).

## (j) Comment edits

| File | Site | Was | Now |
|---|---|---|---|
| `xrRazom/gamedata/scripts/xrr_patch_quests.script` | `apply()`, above the peer `axr_task_manager.generate_available_tasks` override | `-- The peer filters the host's snapshot, refreshed only on dialog (re)open.` | `-- The peer filters the host's snapshot, refreshed by each QUEST_LIST_RESPONSE (dialog open or a board refresh).` |

Not touched (not taskboard/triage): the DAO ledger's `sync/xrr_entity_release.cpp` `host_owns` comment
("seed cargo" → "script-created, parentless") — owed by the DAO writer if not done.
