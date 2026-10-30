# Close-out G, part c: standing gamma docs + mod notes

Writer for `PEER_PERSISTENCE.md`, `HOOK_SURFACE.md`, `nito_pack_triage_2026-09-21.md` and
`gamma/mods/*.md` (except DAO, New Tasks, PDA taskboard). Sources: `gamma_docs_check.md` §3–§8, §10,
§11; `memory_G_mods.md`; `contradictions_G_3.md`, `contradictions_G_4.md`; closeout_G (h).

## (a) Files changed

| File | Change |
|---|---|
| `docs/gamma/PEER_PERSISTENCE.md` | Banner, "Why peers lose this state" and "The fix pattern" replaced by "How peer state persists now" (allowlist, PeerDb, manifest, Peer Var, MCM). PER_PLAYER summary cell reworded. Rows marked: 492 / 204 disabled in the profile; 163, 332, 76- Boomsticks dead writers (§7d reasons). PAW bridge cell → "None: switched off in co-op". Cross-mod #1 and #3 settled; #6 marks 492 disabled. "Suggested first wave" → "First wave: done" |
| `docs/gamma/HOOK_SURFACE.md` | Tier 6: `xrr_is_mirror_npc` → `xrr_peer_world()` / `xrr_is_npc_mirror(obj)`, mirrors include monsters; the hand list of injection files (with the wrong `Level_Bullet_Manager.cpp`) → "every engine file that includes `xrr_engine_bridge.h`" |
| `docs/gamma/nito_pack_triage_2026-09-21.md` | §3 gets "Since fixed: §3.1, §3.5 (held squads), §3.2 unload routing"; §3.1 body → **Fixed** (`host_owns` → `xrr_is_host_creature_se`) |
| `docs/gamma/mods/perk_based_artefacts.md` | §1 winning-mod cell without modlist lines; `momopate_pba_tweaks` role names the 15 assignments; "live body = last assigner" sentence; §2 `grok_bo.script` without line numbers; §4a pointer to 4c reworded; §4b heading drops "untested in-game" (tested per (h)), history paragraph → the load-order trap, "Check in-game" paragraph deleted; §4c rewritten as built (`dragon_eye_on_death` / `peer_death` / `pba:corpse` / `host_corpse` → `explode_corpse`); new §8 "Traps when reading this mod" |
| `docs/gamma/mods/mags_redux.md` | Header: all five magazine folders disabled, never run †. §4 `fresh_rejoin`. §5.1: four verbs (+`mags:eject_ground`), `host_settle`, `with_eject_timer_inline`. §5.2 rewritten (declared keys; superseded block and hand-rolled reasoning deleted). New §5.3 Starter magazines. §7: the `carried_mags` row → five suspected cases + own-key fix + test; `xrr_send_container_ready`; `actor_stash_patch` without line numbers; lazy mint from `xrr_send_container_ready`. §8 plan sentence dropped. §9: items 1 and 5 deleted, renumbered, intro "1, 2 and 5 confirmed" |
| `docs/gamma/mods/hideout_furniture.md` | Header names the retired `JOIN_WORLD_SEED` / `JOIN_OBJECTS_AUTH` and links `world_sync_objects.md`; §4 retitled "Coverage on 2026-08-08", marked retired, hex wire values dropped (`0xB1`, `0x61`, `0x0B`); the five `…cpp:NN` links → file link + function name; `WorldObjectAuth` marked a log line of that build |
| `docs/gamma/mods/3dss.md` | New "Shader swaps from NPC slot changes"; Open bullet for the unpinned peer reticle-pass CTD |
| `docs/gamma/mods/zcp.md` | Identity-swap link repointed from the design to `../../engine/actor-avatar-npc.md#the-identity-swap` (anchor exists today) |
| `docs/gamma/mods/mags_reloaded.md` | "Fix shape" naming the never-built `xrr_on_ammo_count_set` cut; the built `xrr_on_item_ammo_set` paragraph kept |
| `docs/gamma/mods/useful_idiots.md` | §3 intro: "a per-mod rewrite row, not a per-mod script" (optional nit) |
| `docs/gamma/mods/new_storylines.md` | New Open: Hidden Threat `red_location` / `green_location` spots need triage (from the Anomalous Stash memory note) |
| `docs/gamma/mods/experience_framework.md` | **New** (ledger §8 text; "Not run in-game †") |

One deliberate deviation from the ledger: `memory_G_mods.md`'s §5.2 text ended "that blob applies last
and would beat the live per-item channel". The S row in scope §6 says the peer m_data blob applies
first, at world create (`modding_guide.md` §5.2 now says so), so the new §5.2 gives the still-true
reason instead: the key is item-id-keyed and per-item state rides the item (§5.7).

Not changed: `fair_autocomplete_tasks.md` (already says disabled), `body_health_system.md`,
`dark_signal_footsteps.md`, `dynamic_reload_speeds.md`, `gamma_economy.md`, `immersive_sleep.md`,
`psy_rework.md`, `quick_action_wheel.md`, `warfare.md` (all names resolve).

## (b) README rows (`docs/README.md`)

New, `gamma/mods/` table:

`| [experience_framework.md](gamma/mods/experience_framework.md) | reference † | Experience Framework (tester mod, off in the profile): player XP and skills persist through sub-keyed m_data; NPC levels are rolled per machine |`

Rows made stale by these edits:

| Row | Now | Proposed |
|---|---|---|
| `HOOK_SURFACE.md` | `⚠ \| reference` | drop the ⚠ (the two drifted claims are fixed) |
| `PEER_PERSISTENCE.md` | `⚠ \| reference` | drop the ⚠ (model section rewritten; rows marked) |
| `perk_based_artefacts.md` | `reference \| … the undeclined GBO path` | `implemented \| Perk-Based Artefacts on GAMMA: Scar psy kill, host-only perks, the GBO path declined at process_artefacts, reading traps; Cell crash open` |
| `mags_redux.md` | `implemented` | `implemented † \| Anomaly Magazines Redux: peer crash, container verbs as use intents, per-item m_data riders; never run in-game (disabled in the profile); five carried-rider cases open` |
| `3dss.md` | `implemented † \| … the magnifier half untested` | append `; shader swaps from NPC slot changes and an unpinned peer reticle-pass CTD` |
| `hideout_furniture.md` | `implemented` | add ⚠ until W1 re-reads §4 (item d) |

## (c) Code-issue rows for `docs/plans/code_issues_to_revalidate.md`

Case 1 of the carried rider is already a row (found by I); add "G" to its Found-by column if wanted.

| Issue | Where | Status | Found by |
|---|---|---|---|
| Fair Fast Travel on a peer: `actor_on_first_update` sees `zone_spawn_version` nil (its `fast_travel_system` m_data key is not in the peer manifest) and runs `spawn_fast_travel_zones(true)` at every world entry; the creates are refused and `spawned_travel_zones` stays empty, so zone-restricted travel origins may be refused on a peer (`zone_mode` defaults to 1 for `ft`). Fix direction: split `fast_travel_system` (manifest sub-keys for the per-player cooldowns; the zone table as a world registry, `modding_guide.md` §5.6), not a plain `register` | GAMMA `329- Fair Fast Travel 2.7+` `game_fast_travel.script`; `xrr_patch_peer_world_init.script` (no row); `xrr_patch_fasttravel.script` | read in code, not run; medium | G |
| ZCP `game_setup.actor_on_first_update` on a peer: `bar_medic_remove_stuff` and `darkscape_remove_physics_objects` run at every world entry (unmuted; their releases are refused); the `item_removal_done` block's `treasure_manager.release_stash_by_id` edits the peer's own stash cache (ungated Lua) | winning `game_setup.script` (G.A.M.M.A. ZCP 1.4 Balanced Spawns); `xrr_patch_peer_world_init.script` `NOPS` | read in code; low (effect of the cache edit unknown) | G |
| Experience Framework damage system: a peer's hit on a mirror is probably never level-scaled (the avatar attacker has no `NPCs[]` entry on the host, so `Stalker_OnBeforeHit` returns unscaled) | GAMMA `experience_npcs.script` `Stalker_OnBeforeHit`; tester mod, off in the profile | read in code; low-medium | G |
| Mags Redux `carried_mags` case 2: the peer's reconcile vests a magazine that is not in its inventory (an entry the mod left behind arrives with a container capture) | `xrr_patch_mags_redux.script` `reconcile_carried_targets` | suspected, code reading; Mags Redux never run † | G |
| Mags Redux `carried_mags` case 3: a target that never matches (no room in the vest) is retried every 500 ms forever | `xrr_patch_mags_redux.script` `reconcile_carried_targets` | confirmed in code; harm = a toggle call per 500 ms | G |
| Mags Redux `carried_mags` case 4: a manual un-vest within 10 s of an inbound rider is reverted | `xrr_patch_mags_redux.script` `reconcile_carried_targets` (`achieved` / "regressed after landing") | confirmed in code; harm untested † | G |
| `s_mdata_hold_since` is not reset when the 30 s ceiling releases a join, so every later hold is skipped until a `ready` | `sync/xrr_item_se_data.cpp` `xrr_item_mdata_ready` | confirmed in code (`mags_redux.md` §9 item 1) | G |
| A failed host ground eject skips `MarkSeObjectDirty` on the weapon | `xrr_patch_mags_redux.script` `host_ground_eject` | confirmed in code (`mags_redux.md` §9 item 5) | G |
| "xrRazom UA Localization" add-on shadows `29- Dux's Innemurable Characters Kit`'s `character_desc_*.xml`: 22 NPC profiles missing (`sim_default_renegade_3_default_0..9`, `_4_default_0..9`, `sim_default_ecolog_4_default_8`, `_9`), a save holding one crashes on spawn in `CXML_IdToIndex<CSpecificCharacter>::GetById`; ships as an optional add-on in the GAMMA zip (`build_gamma.ps1 -Mod ua`). The 2026-08-23 patch is **lost** (user, closeout_G (h)): redo it, mapping to `human_ukr` only where a Ukrainian voice set ships (none for `bandit_4`) | `3rd party mods/UA localization/gamedata/configs/gameplay/character_desc_general_renegade.xml`, `…_general_ecolog.xml` (and the other 27 forks) | confirmed (ids absent, Dux defines them); still open | G |
| Shader registry resurrection race: `_CreateElement` / `_CreateShader` / `_CreatePass` return a registered entry under the lock without checking its refcount against a concurrent last `_dec` (upstream/MT) | `Layers/xrRender/ResourceManager.cpp` | suspected, from the 3DSS crash note; not re-traced | G |
| A shader swap frees the old `Shader` at once even while `g_bRendering` (draw lists hold raw `ShaderElement*`): candidate for the 3DSS reticle-pass UAF | `Layers/xrRender/FBasicVisual.cpp` `dxRender_Visual::SetShaderTexture` / `ResetShaderTexture` | suspected; trigger not pinned | G |

(Case 5 of the carried rider stays in the mod note only: too uncertain for a row.)

## (d) Items for other packages

- **G, `SUPPORT_STATUS.md` writer:** `29- Dux's Innemurable Characters Kit` notes cell — the UA add-on
  conflict text from `memory_G_mods.md` §3, ending "The patch was lost; not fixed in the repo." instead
  of "Not fixed in the repo."; `413- Milspec PDA` row — "A peer's squad map markers follow Milspec's
  faction rule (`xrr_patch_milspec_pda`), verified in-game"; Milspec `squadmate_*_spot` still needs
  triage; `G.A.M.M.A. Better Quick Release System` row — "`treasure_player` markers on the peer and its
  pickup cleanup unverified †"; Anomalous Stash supported per (h).
- **W1 (re-read):** `gamma/mods/hideout_furniture.md` §4 still describes the retired two-channel model.
  Needs the world-sync owner to rewrite the coverage table against world rows: which of I1 (entity),
  I2 (full CSE state) and I3 (`se_object` mdata) a world row carries for each furniture class (lamp
  `CSE_ALifeObjectHangingLamp`, prop `CSE_ALifeObjectPhysic`, crate `CSE_ALifeInventoryBox`), at join
  and at runtime, and whether S2 / S3 still hold. Also from `gamma_docs_check.md` §2: the
  `world_sync_overview.md` Decisions bullet on unmuted first-run mods (proposed text there;
  `TB_Remove_Bugged_Stashes` is empty in the G.A.M.M.A. profile; ZCP's `bar_medic_remove_stuff` /
  `darkscape_remove_physics_objects` run unmuted) — closed package, structure step.
- **U (closed, structure step):** `coop_ui.md` known gaps: `map_remove_all_object_spots` is unhooked.
- **E:** `engine/render-physics-anim.md` — draw-list items hold raw `ShaderElement*` from capture to
  draw; `model_Delete` is deferred while `g_bRendering`, a shader swap (`SetShaderTexture` /
  `ResetShaderTexture`, from Lua `set_shader` / `reset_shader` and the pool) is not.
  `engine/threads-timing.md` — with `mt_Scheduler` on, non-RT `shedule_Update` (NPC / mirror / item
  binders, NPC `CInventory::Update` → `_G.CActor_OnChangedSlot` → `actor_on_changed_slot`) runs on the
  worker during `Render()`; the actor is RT (check it is not already there). Upstream-defect list: the
  two shader rows above, plus the case-3 branch in `r__dsgraph_build.cpp` lacking an `fl_hud` check.
  When E deletes `xrr_draftsman_identity_swap.md`: `zcp.md` is already repointed.
- **M:** none new (`modding_guide.md` §5.4 is already "No pstor key is machine-local").
- **S:** none.

## (e) Memory rewrites

**`project-perk-based-artefacts-investigation.md`** — description:
`"PBA on GAMMA — a peer's own hit and death perks built and merged; mod facts in docs/gamma/mods/perk_based_artefacts.md; open: Cell crash, Scar re-down"`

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

**`project-mags-redux-carried-rider-open-cases.md`** — delete; its content is `mags_redux.md` §7
(cases, fix, test) and code-issue rows (cases 1–4). Drop its MEMORY.md line.

**`project-mags-redux-support.md`** — description:
`"Mags Redux co-op patch shipped in v1.4; never run in-game (all magazine mods disabled in the GAMMA profile); open cases in mags_redux.md §7/§9"`

> Mags Redux co-op support: patch `xrRazom/gamedata/scripts/xrr_patch_mags_redux.script`; mod note,
> open cases and review findings `docs/gamma/mods/mags_redux.md`; item-state mechanism
> `docs/guides/item_sync.md` (Lua item data). **Never run in-game**: every magazine-overhaul folder is
> disabled in the `G.A.M.M.A` MO2 profile; enable one on both machines before testing. The
> carried-rider fix (f91b12996) shipped untested on the user's request; its test is in §7.

MEMORY.md: `- [Mags Redux support](project-mags-redux-support.md) — patch in v1.4; never run in-game (disabled in the GAMMA profile); open cases in gamma/mods/mags_redux.md.`

**`project-ua-localization-shadows-gamma-profiles.md`** — description:
`"xrRazom UA Localization add-on shadows 22 Dux GAMMA NPC profiles (crash on spawn); the 2026-08-23 patch was lost — still open; recorded in SUPPORT_STATUS + code issues"`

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

**`project-3dss-reticle-shader-uaf-crash.md`** — description:
`"Peer CTD 2026-10-05 (GAMMA): freed ShaderElement in the 3DSS reticle pass; trigger not pinned, nothing fixed; mechanisms in code issues + engine docs, 3DSS side in gamma/mods/3dss.md"`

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
(The engine-doc pointers hold once E lands item (d); until then the facts stay in this note.)

**`project-anomalous-stash-and-map-spot-seams.md`** — description:
`"Anomalous Stash + Milspec squad-marker support verified in-game (2026-10-14); mechanism in item_sync / modding_guide; open items moved to SUPPORT_STATUS, new_storylines, coop_ui"`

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

**Stay as they are:** the "Zaton info oscillation" drop is another writer's (closeout_G (h)); no other
memory note is in this part's scope.

## (f) Code comments edited

None. The ledgers list no wrong code comment in the files they read (`xrr_patch_workshop`,
`xrr_patch_paw`, `xrr_patch_level_change_cars`, `xrr_patch_peer_world_init`,
`xrr_patch_experience_framework`, `xrr_entity_release.cpp` `host_owns`, `xrr_patch_mags_redux`,
`xrr_patch_pba`).
