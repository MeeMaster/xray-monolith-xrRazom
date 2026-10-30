# Close-out: package G (`docs/gamma/`)

Status: phases 1–4 done; all review findings handled per (i). Shared edits below are proposals for the
governing session. Sections (e) and (f) each carry a **blocking** item that must land in the same commit as G.

Sources merged: `closeout_G_part_a.md` (DAO + Living Fire), `closeout_G_part_b.md` (taskboard, triages,
`SUPPORT_STATUS.md` / `INVESTIGATION_RESULTS.md`), `closeout_G_part_c.md` (standing gamma docs + mod
notes), `review_G_1.md`, `review_G_2.md`. The part files stay in the folder until the folder is deleted.

## (a) Files changed and deleted

Changed or created (all under `docs/gamma/` unless a path says otherwise):
- `mods/dynamic_anomalies_overhaul.md` — **new** (128 lines): DAO's host-only zone lifecycle (nine peer
  no-ops), flash-mine time jump, peer artefact pickups; † on "flash vs a monster with the peer adjacent".
- `mods/new_tasks_itheon.md` — new section "The Living Fire" (+ Decisions), Verification line, Open as a
  list with the Sin-stalker † item (63 → 131 lines). Fix 1a lives here.
- `mods/pda_taskboard.md` — **new**: the board, the xrRazom-proper pointer, our patch, Decisions, Known gaps.
- `mods/experience_framework.md` — **new** ("Not run in-game †").
- `mods/perk_based_artefacts.md` — §1, `momopate_pba_tweaks`, §2, §4a–§4c rewritten as built (§4b tested),
  new §8 "Traps when reading this mod".
- `mods/mags_redux.md` — header (all five magazine folders disabled, never run †), §4, §5.1–§5.3, §7, §8, §9.
- `mods/hideout_furniture.md` — header names the retired `JOIN_WORLD_SEED` / `JOIN_OBJECTS_AUTH`; §4 retitled
  and marked retired; hex wire values and `…cpp:NN` links dropped.
- `mods/3dss.md` — new "Shader swaps from NPC slot changes"; Open bullet for the unpinned reticle-pass CTD.
- `mods/zcp.md` — identity-swap link repointed to `../../engine/actor-avatar-npc.md#the-identity-swap`.
- `mods/mags_reloaded.md` — "Fix shape" naming the never-built `xrr_on_ammo_count_set` cut.
- `mods/useful_idiots.md` — §3 intro nit.
- `mods/new_storylines.md` — new Open: Hidden Threat `red_location` / `green_location` spots need triage.
- `SUPPORT_STATUS.md` — summary (after review_G_2 R2) SUPPORTED 393 rows / 417 mods; LIKELY 63; NEEDS
  VERIFICATION 90; PARTIAL 5; UNSUPPORTED 2; total 553 / 577. Rows:
  Cars Fixes UNSUPPORTED → SUPPORTED covered (the writer first set PARTIAL); Preblowout, G_FLAT IRC, 143, 203 → SUPPORTED covered; Vehicles in
  Darkscape / Vehicles Edits notes; follow-ups #2, #3, #9, Light Sources, DAO; NV notes (Oleh's, 471,
  Serious Workshop, 61 / 59, ZCP, Skill System Balance, Quick Release, Milspec); 478 / 293 / DAO / Snipers
  Remover / PAW covered; New Safe Zones LIKELY; Dux no-surface (UA add-on conflict, patch lost); new
  uncounted section "Tested add-ons outside the profile": The Anomalous Stash, SUPPORTED.
- `INVESTIGATION_RESULTS.md` — "Settled:" Rationale cells for 478, 293, Oleh's Misc Sounds, 471, Serious
  Workshop, PAW, G_FLAT IRC, Cars Fixes, ZCP, Vehicles in Darkscape, Snipers Remover, 329 Fair Fast Travel,
  DAO, 143, 61, 59; verdict column and counts untouched.
- `PEER_PERSISTENCE.md` — banner, "Why peers lose this state" and "The fix pattern" replaced by "How peer
  state persists now"; PER_PLAYER summary cell; 492 / 204 marked disabled; 163, 332, 76- Boomsticks dead
  writers; PAW bridge cell; cross-mod #1, #3, #6; "First wave: done".
- `HOOK_SURFACE.md` — Tier 6: `xrr_is_mirror_npc` → `xrr_peer_world()` / `xrr_is_npc_mirror(obj)`; the hand
  list of injection files → "every engine file that includes `xrr_engine_bridge.h`".
- `nito_pack_triage_2026-09-21.md` — §3 "Since fixed: §3.1, §3.5, §3.2 unload routing"; §3.1 body → Fixed.
- Code comments: see (g) (`src/xrGame/xrRazom/sync/xrr_entity_release.cpp`,
  `xrRazom/gamedata/scripts/xrr_patch_quests.script`).

Deviation from a ledger (part c): `modding_guide.md` §5.2 says the peer m_data blob applies first, at world
create, so the new Mags Redux §5.2 gives the still-true reason (the key is item-id-keyed; per-item state
rides the item, §5.7), not "that blob applies last".

Not changed (all names resolve): `fair_autocomplete_tasks.md`, `body_health_system.md`,
`dark_signal_footsteps.md`, `dynamic_reload_speeds.md`, `gamma_economy.md`, `immersive_sleep.md`,
`psy_rework.md`, `quick_action_wheel.md`, `warfare.md`.

Deleted (plain `rm`):
- `docs/designs/world/xrr_dao_coop_support.md`
- `docs/designs/world/xrr_living_fire_fixes.md` (deleted outright per the user, no TRIM remainder)
- `docs/designs/features/xrr_pda_taskboard_coop.md`
- `docs/audits/gamma_session_triage_2026-10-04.md`
- `docs/audits/gamma_session_triage_2026-10-13.md`

Ledgers (deleted with the scope doc after the governing session accepts G): `xrr_dao_coop_support.md`,
`xrr_living_fire_fixes.md`, `xrr_pda_taskboard_coop.md`, `gamma_session_triage_2026-10-04.md`,
`gamma_session_triage_2026-10-13.md` copies in `docs/plans/docs_cleanup/`; `memory_G_living_fire.md`,
`memory_G_triage.md`, `memory_G_mods.md`; `contradictions_G_1.md` … `contradictions_G_4.md`;
`gamma_docs_check.md`; `closeout_G_part_{a,b,c}.md`; `review_G_1.md`, `review_G_2.md`.

## (b) `docs/README.md` edits

**Remove** (grep-confirmed line numbers in the current README):
- line 36 and line 81: `designs/world/xrr_living_fire_fixes.md` (two rows)
- line 65: `designs/features/xrr_pda_taskboard_coop.md`
- line 78: `designs/world/xrr_dao_coop_support.md`
- line 89: `audits/gamma_session_triage_2026-10-04.md`
- line 90: `audits/gamma_session_triage_2026-10-13.md`

**Add** to the `gamma/mods/` table (status: parts proposed `reference`; existing mod-note rows use
`implemented`, governing session picks):

```
| [dynamic_anomalies_overhaul.md](gamma/mods/dynamic_anomalies_overhaul.md) | reference | DAO: the zone lifecycle runs on the host only (nine peer no-ops), the flash mine's time jump applies once on the host, peer artefact pickups reach DAO's tables |
| [pda_taskboard.md](gamma/mods/pda_taskboard.md) | reference | PDA Taskboard (478 over 293): a peer's board asks the host for each nearby NPC's tasks and renders the host's text; patch is thin glue over xrRazom's off-dialog availability and accept |
| [experience_framework.md](gamma/mods/experience_framework.md) | reference † | Experience Framework (tester mod, off in the profile): player XP and skills persist through sub-keyed m_data; NPC levels are rolled per machine |
```

**Change:**

| Row (line) | Now | Proposed |
|---|---|---|
| `new_tasks_itheon.md` (208) | `implemented \| … and the techniques the patch uses` | `New Tasks (iTheon): stage machines gated on the host's actor made party-aware, The Living Fire's revenge and finale split per machine, and the techniques the patch uses` |
| `HOOK_SURFACE.md` (190) | `⚠` | drop the ⚠ |
| `PEER_PERSISTENCE.md` (194) | `⚠` | drop the ⚠ |
| `perk_based_artefacts.md` (218) | `reference \| … the undeclined GBO path` | `implemented \| Perk-Based Artefacts on GAMMA: Scar psy kill, host-only perks, the GBO path declined at process_artefacts, reading traps; Cell crash open` |
| `mags_redux.md` (217) | `implemented` | `implemented † \| Anomaly Magazines Redux: peer crash, container verbs as use intents, per-item m_data riders; never run in-game (disabled in the profile); five carried-rider cases open` |
| `3dss.md` (212) | `… the magnifier half untested` | append `; shader swaps from NPC slot changes and an unpinned peer reticle-pass CTD` |
| `hideout_furniture.md` (203) | `implemented` | add ⚠ until W1 re-reads §4 (see (f)) |

## (c) Inbound links

Only `docs/README.md` linked the five deleted sources (checked by `git grep`); (b) covers it. The parts add:
- `zcp.md` already points at `../../engine/actor-avatar-npc.md#the-identity-swap`, so deleting
  `xrr_draftsman_identity_swap.md` (package E) breaks nothing in G.
- `pda_taskboard.md` links `quest_task_sync.md#offer` and `#accept`: those sections must carry the text in
  (f) (blocking).
- The memory notes' placeholders: `<fix-3 guide home>` in the Living Fire note (see (d), (f)); the 3DSS note's
  engine-doc pointers hold once package E lands its items (f).
- `docs/plans/docs_cleanup/xrr_dyn_anomaly_seed_migration.md` §4 routes "gate 9 / DAO flicker parity" to the
  DAO note; per (h) flicker parity is tested, so it is not a known gap there.

## (d) Memory edits (verbatim from the parts)

### Living Fire — rewrite `project-living-fire-peer-shot-and-explosions.md`

Review finding 2 closed (peer `check_task` cut); finding 3 closed as by design; all gates in (h) tested.
`<fix-3 guide home>` is a placeholder until fix 3 has a guide.

```markdown
---
name: project-living-fire-peer-shot-and-explosions
description: "New Tasks' Living Fire: PR 88 merged (proto 116), all fixes in the tree and tested; open: two explosive review findings (code issues), G3's Sin-stalker half, an unanalysed exit crash"
metadata:
  node_type: memory
  type: project
---

GAMMA `403- New Tasks - iTheon`, The Living Fire. Merged as PR 88 (2026-10-02, proto 116). Mechanism:
`docs/gamma/mods/new_tasks_itheon.md` (the patch, D1), `engine/actor-avatar-npc.md` (info forwarding,
invulnerability on relayed hits), `world_sync_objects.md` (unsaved zones ride the cut), and
<fix-3 guide home> (runtime explosives).

Tested in-game (GAMMA, host + 1 peer): every gate, G2b, G5, G8 and G10–G14 included. D1 stands: the
revenge is a real death on host and peer.

Open:
- G3's Sin-stalker half (a peer kills a quest Sin stalker): not run; the poltergeist half passed.
- Review findings 1 and 4 → `docs/plans/code_issues_to_revalidate.md` (offline runtime explosive parks
  600 frames then logs a drop; peer `explode` refusal is silent). Finding 2 closed by the peer
  `check_task` cut; finding 3 is by design (one `[srm] refused` line per death).
- Host exit crash 2026-10-02 (`Feel::Touch::~Touch` ← `~CCustomDetector` ← `OnGameEnd`), dump in
  `xrr-logs\2026-10-02_living-fire-gates_gamma`, unanalysed, did not recur.
- Saved runtime explosives reach a joiner through the cut; whether they show as loose grenade models is
  unchecked.
- `ITEM_STATE` before the explosive's spawn (one `[diag]` refusal each): probably gone (creation rows +
  `merge_into_parked`), unverified.

Related: [[project-perk-based-artefacts-investigation]].
```

MEMORY.md line (replaces the current one):

```
- [Living Fire: peer-shot CTD, zones, explosives](project-living-fire-peer-shot-and-explosions.md) — PR 88 merged 2026-10-02 (proto 116), gates tested; open: review findings 1 + 4 (code issues), G3 Sin stalker, exit crash.
```

### Triage notes

**Delete** `project-gamma-triage-2026-10-09-fixes.md` (every item now has a home: code-issue rows in (e), the
CLAUDE.md exception in (f)). Remove its MEMORY.md line:
`- [GAMMA triage 2026-10-09 fixes](project-gamma-triage-2026-10-09-fixes.md) — 4 of 5 PASS in the 2026-10-13 run (44d06c8ef overflow not exercised); review findings open.`

**Cut `project-gamma-session-2026-10-14-triage.md` to a pointer** ("Zaton info oscillation" dropped per the user):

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

Alternative: with Zaton dropped nothing is left only in memory, so the note can be deleted outright — then
remove the line instead.

### Perk-Based Artefacts — `project-perk-based-artefacts-investigation.md`

Description:
`"PBA on GAMMA — a peer's own hit and death perks built and merged; mod facts in docs/gamma/mods/perk_based_artefacts.md; open: Cell crash, Scar re-down"`

Body:

> Perk-Based Artefacts on GAMMA: mod facts, live files, traps and open items in
> `docs/gamma/mods/perk_based_artefacts.md`; a peer's own perks (hit-scale trailer, `xrr_patch_pba`,
> `xrr_patch_skills`, verbs `pba:corpse` / `pba:bleed` / `skills:scavenge`) in
> `docs/guides/npc_mirror_sync.md` "Player-owned hit perks". All in-game checks run, §4b included
> (user, 2026-10-30).
>
> **Why:** testers reported Dragon's Eye / Miser's Skull host-only, Scar killing peers, and a Cell "grenade" crash.
>
> **How to apply — open follow-ups** (both in the mod note):
> 1. Cell crash (§5): needs tester steps and dumps.
> 2. Scar re-down after rescue (§3): ask the tester before touching the 0.3 psy revive floor in [[xrr-patch-arszi-psy]].
>
> Unexplained observation: GBO's per-hit damage `printf` wrote nothing in the GAMMA install although no
> enabled mod stubs `printf`, so a relayed factor leaves no log trace there.

(The note's `[[gotcha-worktree-build-needs-local-config-and-submodule]]` and Related line stay.)
MEMORY.md: `- [Perk-Based Artefacts investigation](project-perk-based-artefacts-investigation.md) — peer hit + death perks merged, all checks run; mod facts in gamma/mods/perk_based_artefacts.md; open: Cell crash, Scar re-down.`

### Mags Redux

**`project-mags-redux-carried-rider-open-cases.md`** — delete; its content is `mags_redux.md` §7 (cases,
fix, test) and code-issue rows (cases 1–4). Drop its MEMORY.md line.

**`project-mags-redux-support.md`** — description:
`"Mags Redux co-op patch shipped in v1.4; never run in-game (all magazine mods disabled in the GAMMA profile); open cases in mags_redux.md §7/§9"`

Body:

> Mags Redux co-op support: patch `xrRazom/gamedata/scripts/xrr_patch_mags_redux.script`; mod note,
> open cases and review findings `docs/gamma/mods/mags_redux.md`; item-state mechanism
> `docs/guides/item_sync.md` (Lua item data). **Never run in-game**: every magazine-overhaul folder is
> disabled in the `G.A.M.M.A` MO2 profile; enable one on both machines before testing. The
> carried-rider fix (f91b12996) shipped untested on the user's request; its test is in §7.

MEMORY.md: `- [Mags Redux support](project-mags-redux-support.md) — patch in v1.4; never run in-game (disabled in the GAMMA profile); open cases in gamma/mods/mags_redux.md.`

### UA localization — `project-ua-localization-shadows-gamma-profiles.md`

Description:
`"xrRazom UA Localization add-on shadows 22 Dux GAMMA NPC profiles (crash on spawn); the 2026-08-23 patch was lost — still open; recorded in SUPPORT_STATUS + code issues"`

Body:

> The "xrRazom UA Localization" MO2 add-on (`3rd party mods/UA localization/`) ships 29
> `character_desc_*.xml` forked from vanilla Anomaly (only change: `<snd_config>` →
> `characters_voice/human_ukr/`). They shadow `29- Dux's Innemurable Characters Kit` and drop 22 NPC
> profiles; a save holding one crashes on spawn. Recorded in `docs/gamma/SUPPORT_STATUS.md` (Dux row)
> and `docs/plans/code_issues_to_revalidate.md`.
> **Why:** a 2026-08-22 crash loading a late-game GAMMA save. Every other faction has ranks 0–4;
> renegade stopping at 2 is the tell, and the engine dumps the known-profile list right before the assert.
> **How to apply:** the patch written 2026-08-23 was **lost** (user, 2026-10-30): redo it before shipping
> the UA add-on to GAMMA (`build_gamma.ps1 -Mod ua`; the add-on is disabled in the `G.A.M.M.A` profile
> today). Copy the 22 blocks from Dux, mapping to `human_ukr` only where a Ukrainian voice set ships (none
> for `bandit_4`). Gotcha: MSYS `sed` strips CR from these CRLF files; use head/tail plus perl. Also
> unchecked: the add-on's `ui_options.script` outranks `G.A.M.M.A. UI`'s.

MEMORY.md: `- [UA add-on shadows Dux profiles](project-ua-localization-shadows-gamma-profiles.md) — 22 GAMMA NPC profiles dropped, crash on spawn; patch lost, still open; recorded in SUPPORT_STATUS.`

### 3DSS reticle CTD — `project-3dss-reticle-shader-uaf-crash.md`

Description:
`"Peer CTD 2026-10-05 (GAMMA): freed ShaderElement in the 3DSS reticle pass; trigger not pinned, nothing fixed; mechanisms in code issues + engine docs, 3DSS side in gamma/mods/3dss.md"`

Body:

> Peer crash 2026-10-05 03:20:13, exe PE ts 6AC2C1E9 (develop-mt, PoolLock fix 2455735d6 included). AV in
> `CBackend::set_Element` ← `r_dsgraph_render_ScopeSorted` ← `phase_3DSSReticle` (`r__3Dfakescope 1`),
> main thread; `item.pSE` points to freed memory; no xrRazom frames; the dump is stack-only. Archive:
> `D:\Playground\xrr-logs\2026-10-05_gamma-peer-ctd-3dss-reticle\`.
>
> Candidate mechanisms (none shown to free the lens shader at that moment): immediate shader swaps during
> a concurrent render, the shader-registry resurrection race, the case-3 `fl_hud` gap — rows in
> `docs/plans/code_issues_to_revalidate.md`; render and thread facts in `docs/engine/render-physics-anim.md`
> / `threads-timing.md`; the 3DSS subscribers in `docs/gamma/mods/3dss.md`.
>
> **Why:** second random render/pool CTD on this tester with `spawn_antifreeze 1`.
> **How to apply:** options offered: an instrumentation `Msg` for shader swaps made while `g_bRendering`;
> deferring the release of replaced shaders to `CRender::OnFrame`; fixing the registry race. All
> upstream/MT, each in its own commit. Needs a repro first.
> See [[project-modelpool-prefetch-race-crash]], [[reference-cdb-crashdump-tooling]].

MEMORY.md: `- [3DSS reticle shader UAF CTD](project-3dss-reticle-shader-uaf-crash.md) — 2026-10-05 peer: freed ShaderElement in the 3DSS reticle pass; mechanisms in docs/engine + code issues; trigger unpinned, nothing fixed.`
(The engine-doc pointers hold once package E lands its items in (f); until then the facts stay in this note.)

### Anomalous Stash — `project-anomalous-stash-and-map-spot-seams.md`

Description:
`"Anomalous Stash + Milspec squad-marker support verified in-game (2026-10-14); mechanism in item_sync / modding_guide; open items moved to SUPPORT_STATUS, new_storylines, coop_ui"`

Body:

> Anomalous Stash (open / place / pickup) and peer squad markers with a Milspec PDA: verified in-game
> 2026-10-14; hint-edit sync verified 2026-10-30. Patches `xrr_patch_anomalous_stash.script`,
> `xrr_patch_milspec_pda.script`. Mechanism: `docs/guides/item_sync.md` (stash reads),
> `modding_guide.md` §5.6 (`xrr_world_mdata.on_apply`), map spots (`XrrPda():RegisterMapSpot`,
> `_G.xrr_squad_pda_shows`) in `modding_guide.md` / `coop_ui.md`. Anomalous Stash is listed supported in
> `SUPPORT_STATUS.md` although disabled in today's `G.A.M.M.A` profile.
> Open items moved: GAMMA Quick Release `treasure_player` markers and Milspec `squadmate_*_spot` →
> `SUPPORT_STATUS.md` rows; Hidden Threat spots → `gamma/mods/new_storylines.md`;
> `map_remove_all_object_spots` unhooked → `coop_ui.md` known gaps.
> See luabind binding rules (nil matches an integer as 0) in `docs/engine/lua-script-env.md`.

MEMORY.md: `- [Anomalous Stash + map-spot seams](project-anomalous-stash-and-map-spot-seams.md) — stash + Milspec verified (2026-10-14); open items in SUPPORT_STATUS / new_storylines / coop_ui.`

No other memory note is in scope. The "Zaton info oscillation" drop is applied in the 10-14 pointer above.

## (e) Code-issue rows for `docs/plans/code_issues_to_revalidate.md` — **BLOCKING**

**Blocking:** these rows must land in the same commit as G. `3dss.md` Open, the `INVESTIGATION_RESULTS.md`
329 row and `mags_redux.md` §7 ("Cases 1–4 are rows in `code_issues_to_revalidate.md`", review_G_2 R7 /
review_G_1 R11) already point at them; today the file holds only Mags Redux case 1 (owner I; add "G" to its
Found-by column if wanted). Deduped: FFT, ZCP, UA, DAO appear in more than one part; the more precise row
is kept.

| Issue | Where | Status | Found by |
|---|---|---|---|
| DAO's flash-mine time jump is its own use-intent verb (`drx_da:flash_time`) beside the general `XrrWorld():ArmTimeForward` / `TIME_ADVANCE_REQUEST` path: two mechanisms do one job. Proposal: move it onto `ArmTimeForward` / `TIME_ADVANCE_REQUEST`; the per-zone dedupe (10 s) then needs a home there | `xrr_patch_drx_da.script` `flash_time_travel`, `host_apply_flash_time`; `net/xrr_time_authority.cpp` | confirmed in code, works as built; design debt (user's call: record, move later) | G |
| A host explosion of a runtime-minted explosive whose peer copy is offline (far away) is queued for 600 frames and then logged as a drop: the runtime-mint arm queues regardless of online state, and nothing onlines a distant copy | `sync/xrr_destroyable_sync.cpp` `xrr_handle_explosive_explode`, `xrr_tick_pending_explosions` | confirmed in code; log noise only (PR 88 review finding 1) | G |
| Script `explode` on a peer returns silently for a ground explosive item; a peer-only caller detonates nothing and leaves no trace | `src/xrGame/script_game_object2.cpp` `CScriptGameObject::explode` | confirmed in code; no known peer-only caller. Low (PR 88 review finding 4) | G |
| `xrr_item_rides_world_channel` still excludes all.spawn explosive items on the ground "because the peer loaded those too", but the peer builds no static from all.spawn now; such an item rides the cut, yet its later item facts (state, take routing, rejects) are not on the item channel. Whether a host take of an all.spawn ground grenade leaves a stale copy on the peer is unchecked | `sync/xrr_item_facts_host.cpp` `xrr_item_rides_world_channel` and its callers | read in code only, low confidence; package I to judge (CI-G-3) | G |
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
| Fair Fast Travel on a peer: `actor_on_first_update` sees `zone_spawn_version` nil (its `fast_travel_system` m_data key is not in the peer manifest) and runs `spawn_fast_travel_zones(true)` at every world entry; the creates are refused and `spawned_travel_zones` stays empty, so zone-restricted travel origins may be refused on a peer (`zone_mode` defaults to 1 for `ft`). Fix direction: split `fast_travel_system` (manifest sub-keys for the per-player cooldowns; the zone table as a world registry, `modding_guide.md` §5.6), not a plain `register` | GAMMA `329- Fair Fast Travel 2.7+` `game_fast_travel.script`; `xrr_patch_peer_world_init.script` (no row); `xrr_patch_fasttravel.script` | read in code, not run; medium | G |
| ZCP `game_setup.actor_on_first_update` on a peer: `bar_medic_remove_stuff` and `darkscape_remove_physics_objects` run at every world entry (unmuted; their releases are refused); the `item_removal_done` block's `treasure_manager.release_stash_by_id` edits the peer's own stash cache (ungated Lua) | winning `game_setup.script` (G.A.M.M.A. ZCP 1.4 Balanced Spawns); `xrr_patch_peer_world_init.script` `NOPS` | read in code; low (effect of the cache edit unknown) | G |
| The "xrRazom UA Localization" add-on shadows `29- Dux's Innemurable Characters Kit`'s `character_desc_*.xml`: 22 NPC profiles missing (`sim_default_renegade_3_default_0..9`, `_4_default_0..9`, `sim_default_ecolog_4_default_8`, `_9`), a save holding one crashes on spawn in `CXML_IdToIndex<CSpecificCharacter>::GetById`; ships as an optional add-on in the GAMMA zip (`build_gamma.ps1 -Mod ua`). The 2026-08-23 patch is **lost** (user, (h)): redo it, mapping to `human_ukr` only where a Ukrainian voice set ships (none for `bandit_4`) | `3rd party mods/UA localization/gamedata/configs/gameplay/character_desc_general_renegade.xml`, `…_general_ecolog.xml` (and the other 27 forks) | confirmed (ids absent, Dux defines them); still open | G |
| Experience Framework damage system: a peer's hit on a mirror is probably never level-scaled (the avatar attacker has no `NPCs[]` entry on the host, so `Stalker_OnBeforeHit` returns unscaled) | GAMMA `experience_npcs.script` `Stalker_OnBeforeHit`; tester mod, off in the profile | read in code; low-medium | G |
| Mags Redux `carried_mags` case 2: the peer's reconcile vests a magazine that is not in its inventory (an entry the mod left behind arrives with a container capture) | `xrr_patch_mags_redux.script` `reconcile_carried_targets` | suspected, code reading; Mags Redux never run † | G |
| Mags Redux `carried_mags` case 3: a target that never matches (no room in the vest) is retried every 500 ms forever | `xrr_patch_mags_redux.script` `reconcile_carried_targets` | confirmed in code; harm = a toggle call per 500 ms | G |
| Mags Redux `carried_mags` case 4: a manual un-vest within 10 s of an inbound rider is reverted | `xrr_patch_mags_redux.script` `reconcile_carried_targets` (`achieved` / "regressed after landing") | confirmed in code; harm untested † | G |
| `s_mdata_hold_since` is not reset when the 30 s ceiling releases a join, so every later hold is skipped until a `ready` | `sync/xrr_item_se_data.cpp` `xrr_item_mdata_ready` | confirmed in code (`mags_redux.md` §9 item 1) | G |
| A failed host ground eject skips `MarkSeObjectDirty` on the weapon | `xrr_patch_mags_redux.script` `host_ground_eject` | confirmed in code (`mags_redux.md` §9 item 5) | G |
| Shader registry resurrection race: `_CreateElement` / `_CreateShader` / `_CreatePass` return a registered entry under the lock without checking its refcount against a concurrent last `_dec` (upstream/MT) | `Layers/xrRender/ResourceManager.cpp` | suspected, from the 3DSS crash note; not re-traced | G |
| A shader swap frees the old `Shader` at once even while `g_bRendering` (draw lists hold raw `ShaderElement*`): candidate for the 3DSS reticle-pass UAF | `Layers/xrRender/FBasicVisual.cpp` `dxRender_Visual::SetShaderTexture` / `ResetShaderTexture` | suspected; trigger not pinned | G |

Case 5 of the Mags Redux carried rider stays in the mod note only (too uncertain for a row).

## (f) Items for other packages and stale claims

**Blocking (review_G_1 R5):** apply `closeout_G_part_b.md` (c) — the proposed text for
`docs/guides/quest_task_sync.md` (package Q, closed): Offer paragraphs "Off the dialog", "Host `is_sim`",
"Shared peer text helpers"; the Accept step-1 replacement (lock-first giver); the "While it runs" append
(6164fd803); four "Decisions that stand" bullets; the `xrr_quest_avail_full` known gap; and the
Info-portions bullet rewrite (`remove_outfits_hack` / `debug_mode_flag_on` replicate; code-issue row in (e)) —
before or with the G commit. `pda_taskboard.md` links `quest_task_sync.md#offer` and `#accept`, and without
the text those sections do not explain the mechanism.

**CLAUDE.md exception.** In "GAMMA mod-issue triage → Fix per class → Mod patch" append to the bullet:
> Exception: a mod's redundant world-init on the peer (a first-run spawner, a release sweep) is muted by
> one row in the shared `xrr_patch_peer_world_init.script`, not a file of its own.

**GitHub.** The 10-13 triage's issue on duplicate NPC container snapshots at save-load joins can be closed:
the seed snapshot queue is gone (fc4c07578), a live NPC's inventory rides its rows. No issue number is
recorded in any ledger (find it by title: duplicate NPC snapshots / save-load join); G touched no GitHub.

**G itself (standing docs):**
- `SUPPORT_STATUS.md` / `INVESTIGATION_RESULTS.md` DAO rows: "Dedicated support: `xrr_patch_drx_da` runs
  DAO's world-mutating lifecycle on the host only (peer no-ops + the release ownership gate; zone state
  rides `ZONE_STATE`) and applies the flash mine's time jump once on the host. Verified in-game.
  [Note](mods/dynamic_anomalies_overhaul.md)." Repoint both docs' DAO rows to the new note (the "baseline #5"
  claim goes).
- Dux row: UA add-on conflict text ending "The patch was lost; not fixed in the repo."; `413- Milspec PDA`:
  "A peer's squad map markers follow Milspec's faction rule (`xrr_patch_milspec_pda`), verified in-game";
  Milspec `squadmate_*_spot` still needs triage; `G.A.M.M.A. Better Quick Release System`:
  "`treasure_player` markers on the peer and its pickup cleanup unverified †"; Anomalous Stash supported per (h).
- Serious Workshop stays NEEDS VERIFICATION although its own test arguably ran with 143: user call whether
  to promote it.

**W1:**
- `guides/world_sync_overview.md` Decisions, bullet "The peer world-init mutes stay": replace "Three
  first-run mods are not muted yet: `TB_Remove_Bugged_Stashes`, …" by "Three first-run mods are not muted:
  `TB_Remove_Bugged_Stashes` (empty in the G.A.M.M.A. profile), Fair Fast Travel (`fft_restrictors_spawned`)
  and the release half of ZCP's `item_removal_done`; ZCP's `bar_medic_remove_stuff` and
  `darkscape_remove_physics_objects` run unmuted on every peer world entry. GAMMA Snipers Remover's
  `actor_on_update` sweep is also unmuted (B4 refuses its releases)."
- `guides/world_sync_objects.md` known gaps / logs: runtime `ZONE_STATE` is silent (`xrr_on_zone_state_switch`
  and the runtime `apply_state`, `sync/xrr_zone_state_sync.cpp`, log nothing); the creation-row skip table's
  "an unsaved top or root" row lacks the zone exemption (`sync/xrr_creation_rows.cpp` exempts
  `CSE_ALifeCustomZone`).
- `gamma/mods/hideout_furniture.md` §4 still describes the retired two-channel model (hence the ⚠ in (b)):
  rewrite the coverage table against world rows — which of I1 (entity), I2 (full CSE state), I3 (`se_object`
  mdata) a world row carries for each furniture class (lamp `CSE_ALifeObjectHangingLamp`, prop
  `CSE_ALifeObjectPhysic`, crate `CSE_ALifeInventoryBox`), at join and at runtime, and whether S2 / S3 still hold.

**I:** CI-G-3 and the held comment above `xrr_item_rides_world_channel` (g). **Fix 3 (runtime explosives)
has no guide home.** All four parts are built: membership by origin (`xrr_item_rides_world_channel`,
`m_tSpawnID == -1`; saveable mint → creation row, unsaved → `ITEM_SPAWN` at the online edge via
`xrr_on_world_item_online`), the peer `explode` refusal (`CScriptGameObject::explode` +
`xrr_is_explosive_item`), the `EXPLOSIVE_EXPLODE` wait (`xrr_handle_explosive_explode` → `PendingExplosion`,
`xrr_tick_pending_explosions` via `xrr_drain_deferred`, 600 frames), and replay through `GE_GRENADE_EXPLODE`
(`xrr_force_explode_object`, `replay_explosion`, `s_peer_explosion_in_progress`). Proposed home:
`item_sync.md` "Which items ride the channels" + a replay subsection. Once it lands, `new_tasks_itheon.md`
"The explosions ride the general runtime-explosive path" should link it and the Living Fire memory
placeholder gets the path. Decision to carry: membership is by origin, not a tag, so a player-dropped runtime
explosive (`explo_metalcan_powder`) rides too.

**E:**
- `engine/actor-avatar-npc.md` "Info portions": fix 0's two rejected shapes — binding the avatar's registry
  to id 0 (leaves `OnReceiveInfo` on the avatar, so host `actor_on_info_callback` listeners miss a swapped
  give) and redirecting `TransferInfo` alone (leaves `has_info` under the swap reading the avatar).
- `engine/networking.md` (orphan paragraph): "C++ peer gates keyed on `xrr_is_peer_session()`
  (`mirror/xrr_mirror_registry.cpp`) go solo in those frames; creature-class gates use `xrr_peer_world()`,
  which holds until the level objects are removed."
- `engine/render-physics-anim.md`: draw-list items hold raw `ShaderElement*` from capture to draw;
  `model_Delete` is deferred while `g_bRendering`, a shader swap (`SetShaderTexture` / `ResetShaderTexture`,
  from Lua `set_shader` / `reset_shader` and the pool) is not.
- `engine/threads-timing.md`: with `mt_Scheduler` on, non-RT `shedule_Update` (NPC / mirror / item binders,
  NPC `CInventory::Update` → `_G.CActor_OnChangedSlot` → `actor_on_changed_slot`) runs on the worker during
  `Render()`; the actor is RT (check it is not already there). Upstream-defect list: the two shader rows in
  (e), plus the case-3 branch in `r__dsgraph_build.cpp` lacking an `fl_hud` check.
- When E deletes `xrr_draftsman_identity_swap.md`: `zcp.md` is already repointed.

**T:** `mt/upstream/known_defects.md` X10 — the scope's §6 W1 row already moves X10 to "Fixed since
recorded"; the 10-13 ledger's sentence (count 298 → 512, a 109-id burst seen nowhere else, 9 after a dropped
queued mirror spawn) is history once X10 is retired; add it only if T keeps X10 open.

**U (closed, structure step):** `coop_ui.md` known gaps: `map_remove_all_object_spots` is unhooked.

**P:** `guides/player_sync.md` known gaps: "PeerDb can drift from the peer's real inventory:
`store_inventory` replaces the record while `on_item_add` / `on_item_remove` patch it silently
(`player/xrr_peer_db.*`), and a save bakes the drift in. Not proven to lose items; to settle it, log
section/id on add/remove and the id-level diff in `store_inventory`." Overlaps memory
`project-peer-state-freshness-after-1-4`.

**S (optional):** `guides/session_lifecycle.md` Decisions: "`PEER_LIVE` is not gated on `JOIN_PRE_COMPLETE`
(`send_peer_live_if_settled`); the host handles it after it sent `JOIN_PRE_COMPLETE`, so the order is
harmless." (user verdict: not a problem)

**M, S:** none new.

**Structure step:** level music (`sync/xrr_level_music_sync.cpp`) is documented in no guide.

**Code (not docs):** `xrr_patch_peer_world_init.script` `CALLBACKS` owes `{ "grok_sniper_remover",
"actor_on_update" }` (10-13 F7); a mod-patch commit.

## (g) Code comments fixed

| File | Site | Was | Now |
|---|---|---|---|
| `src/xrGame/xrRazom/sync/xrr_entity_release.cpp` | `host_owns`, the `xrr_is_static_world_seed_se` arm | `// host world fixtures (seed cargo)` | `// runtime-minted parentless world objects (not all.spawn)` (first edit was "script-created, parentless"; review_G_1 R9 corrected it) |
| `xrRazom/gamedata/scripts/xrr_patch_quests.script` | `apply()`, above the peer `axr_task_manager.generate_available_tasks` override | `-- The peer filters the host's snapshot, refreshed only on dialog (re)open.` | `-- The peer filters the host's snapshot, refreshed by each` / `-- QUEST_LIST_RESPONSE (dialog open or a board refresh).` (two lines, review_G_1 R10) |

Held, not edited: `sync/xrr_item_facts_host.cpp`, above `xrr_item_rides_world_channel` — "the peer loaded those
too, so announcing one would mint a same-id duplicate there" no longer holds; change it together with the rule
once CI-G-3 is judged (package I).

## (h) User's answers (2026-10-30, one batch)

**Tested in-game, all of them** (so no † for these in the gamma docs): the DAO gates (flicker parity, the
flash time jump, the post-emission half); the Living Fire gates G2b, G5, G8, G10–G14; the full taskboard
gates (fetch-row item name, host + solo regression, Refresh spam, timeout); the Haruka scavenging fix
(83aa8d12b); Darkasleif's Cars Fixes / YACS eject on GAMMA; the Preblowout crow countdown on a GAMMA peer;
PBA §4b (host Dragon's Eye / Miser's Skull, peer kills); 143 Keep Crafting Window Opened with Serious
Workshop and Craft From Stashes enabled; the G_FLAT recruit from a peer; the visual-only commits (news
1cd7d3fdb, laser 55292b526, host-clock playback, loot panel 1867cd57f); Sidorovich / Forester on a peer's
taskboard. **Anomalous Stash:** list it in `SUPPORT_STATUS.md` as supported (verified 2026-10-14) although
it is disabled in today's `G.A.M.M.A` profile.

**Decisions.**
- Living Fire: **delete the design outright** (no TRIM remainder). Fix 1a → `gamma/mods/new_tasks_itheon.md`;
  the still-open review findings → code-issue rows.
- Living Fire D1 **stands**: real death for the levitating NPC on host and peer.
- DAO flash time jump: document as built; add a **code-issue row** proposing it move onto the general
  `ArmTimeForward` / `TIME_ADVANCE_REQUEST` path.
- Memory: drop "Zaton info oscillation"; record the 22-profile UA localization patch as **lost, still open**.
- The GitHub issue on duplicate NPC snapshots at save-load joins **can be closed** (the queue is gone) — the
  governing session or the user closes it; G touched no GitHub.
- Propose a CLAUDE.md exception for the shared peer world-init mute file (text in (f)).

## (i) Review

**review_G_1** (DAO, taskboard, Experience Framework, New Tasks, PBA, Mags Redux notes + two comments):
2 errors, 2 losses, 7 nits.
- Applied by the governing G session: R1 (DAO zones are saveable, not `flCanSave` off), R2 (DAO dispatches on
  `actor_on_before_hit` and `monster_on_before_hit` only), R3 (`clean_dynamic_anomalies_global` row), R4, R6
  (sim sections fill `_G.xrr_task_sim_overrides` on every machine, the host reads it), R7 (`last_ctime` is copy
  class too), R8 (line numbers dropped in `mags_redux.md`), R9 and R10 (comments in (g)).
- R4 added two † known gaps to the DAO note: a forced DAO clean on the peer, and an emission artefact refresh
  after a peer pickup — gate 6 and gate 4's emission half were not in the user's answers.
- R5 and R11 are the blocking hand-offs: R5 → the `quest_task_sync.md` text in (f); R11 → the code-issue
  rows in (e) (otherwise `mags_redux.md` §7 should say case 1 is a row and cases 2–4 are proposed).

**review_G_2** (standing gamma docs): 5 errors, 1 loss, 4 nits (R1, R2, R3, R5, R8 errors; R7 loss; R4, R6,
R9, R10 nits). All applied (review_G_2.md "## Applied"): R1 (Vehicles Edits: car model user data is not in
`pSettings`, the fingerprint does not cover it); R2 (Cars Fixes moved to SUPPORTED covered; rows recount to
PARTIAL 5, SUPPORTED 393 / 417, total 553 / 577); R3 (61 row and the `INVESTIGATION_RESULTS.md` 61 cell: no
creates; 59's own script copy still creates, its row says so); R4 (163 dead-writer reason); R5 (disabled
PER_PLAYER / MIXED / WORLD rows marked, 265 stale note); R6 (3DSS subscriber split, `z_3dss_fire_mode_bones`
also filters); R8 (`mags_reloaded.md` §3.2 consistent); R9 (world seed intro); R10 (nito §3.2 release row).
R7 needs no doc change: the merge into `code_issues_to_revalidate.md` is the blocking item in (e).
