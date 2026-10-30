# Ledger: upstream_contribution_candidates_2026-10-12.md

Source: `docs/audits/upstream_contribution_candidates_2026-10-12.md` (93 lines). Package T.
Checked against HEAD `27ab18a62` (branch `docs/cleanup`). Upstream baseline: `871e24912` (upstream
MT head, now an ancestor of HEAD via merge `91ae14ff9`; `git merge-base HEAD 871e24912` = `871e24912`),
so every "upstream has" below is `git show 871e24912:<path>` and every "ours" is
`git diff 871e24912 HEAD -- <path>`.

## Verdict

**MOVE (part), confirmed.** §B ("Ungated edits that change single-player") → `docs/mt/decisions.md`
(new section; suggested title "Engine edits that change single-player" — the rows are standing
exceptions/defects to the CLAUDE.md behavioural rule, so decisions.md holds what is decided (L11,
L12) and its "Open, not scheduled" list holds what is not). §A's contribution
ranking is dropped (we never contact upstream). The §A bare fact table (below, once written) is a
candidate merge-time aid; the user decides whether it survives.

## §B facts to fold (all verified at HEAD)

Each row: still ungated / since gated / restored / changed. None of L1–L11 has been gated or
restored since 2026-10-12.

**L1 — still ungated.** `CControlAnimationBase::update` (`ai/monsters/control_animation_base_update.cpp`):
upstream `if (m_state_attack) return;` + unconditional `SelectVelocities();`; ours early-returns only
when `m_override_animation == eAnimUndefined && !m_object->xrr_mirror_anim`, and calls
`SelectVelocities()` only under the same condition. `CControlAnimationBase::select_animation`
(`control_animation_base.cpp`): the `m_state_attack && !anim_end` early-return carries the same two
extra terms. The `xrr_mirror_anim` half is mirror-only; the `m_override_animation` half applies in solo
(any monster with an override animation set: burer gravi/shield/tele, chimera, controller,
bloodsucker sleep, attack-on-run). Commits: `fafbefdb5` (SelectVelocities skip), `f91c15cdf`
(attack early-return terms); `9c52e88cc` (the doc's third) is a wip commit that touched
`select_animation` (mirror diagnostics), per `git log -L`. Also ungated in
the same file: `SelectAnimation` writes `m_object->xrr_turn = 0;` every pass (a co-op field, no
visible solo effect). Fix stays: gate the override term on `xrr_mirror_anim`.

**L2 — still ungated (regression vs upstream MT).** `CCustomZone::net_Spawn` (`CustomZone.cpp`):
ours `if (IsEnabled() || !xrr_zone_state_is_remote()) PlayIdleParticles();`; upstream MT has plain
`if (IsEnabled())`, added upstream by `034bcccb9` "Fix playing particles in disabled anomalies with game
loading". Mechanism: `fdddf4c77` was written on ST develop, where vanilla was an unconditional
`PlayIdleParticles();` — there the `|| !remote` term kept solo/host byte-identical. Merge `450270b66`
(develop → develop-mt) kept our line over upstream's, so on MT the term re-enables the leak upstream
fixed, in solo and on the host. On a peer the line reduces to `IsEnabled()`, which is the intended fix.
Fix stays: restore plain `if (IsEnabled())` (the peer case is then still covered).

**L3 — still ungated.** `CPolterTele` (`ai/monsters/poltergeist/poltergeist_telekinesis.cpp`, commit
`150863434`): `update_schedule`, `tele_raise_objects` and `tele_fire_objects` take
`m_object->EnemyMan.get_enemy()` and return when it is null; only `tele_find_objects` falls back to
`Actor()`. Upstream targets `Actor()` in all four. Solo effect: a detection-triggered polter with no
registered enemy stops throwing; and when the enemy is an NPC, telekinesis now aims at that NPC rather
than the actor (doc does not say this half). Gated, not drift: the artefact exclusion in
`tele_find_objects` is behind `xrr_session_active()`; `trace_object`'s peer-dummy hit is class-gated.
The writers `xrr_tele_on_activate` / `xrr_tele_on_fire_t` (`sync/xrr_telekinesis_sync.cpp`) called
from `tele_raise_objects` / `tele_fire_objects` self-gate (`is_host() && has_active_peers()`).
Fix stays: fall back to `Actor()` at the other three sites.

**L4 — still present (drift).**
- `CPoltergeist::update_detection` (`poltergeist.cpp`, commit `3029e05a5`): `m_last_actor_pos` is
  refreshed only inside the `!get_actor_ignore() && 0 < dt < 2 s` branch (or when `dt >= 2 s`);
  upstream refreshed it whenever `dt != 0`, so after an ignore window the first speed sample spans the
  whole window. PP threshold: upstream `m_current_detection_level > 0.01f`, ours
  `factor > 0.001f` plus `Actor() && Actor()->g_Alive()` (`apply_local_detection_effect`).
  `get_post_process_factor` reads `m_pp_factor` (= `m_det_local / m_detection_success_level`), equal to
  upstream's value in solo since no proxy contributes. `check_work_condition` / `UpdateCL` add
  `Actor()` null checks plus proxy fallbacks (inert in solo).
- `CControllerPsyHit` (`controller_psy_hit.cpp`) and `CController::net_Relcase` (`controller.cpp`):
  commit `17f7d3036` (not `3029e05a5` — the doc's "and follow-ups"). `check_start_conditions` now
  requires `Actor()->g_Alive()` for the actor target; `CController::net_Relcase` calls
  `m_psy_hit->on_target_relcase(O)`, which deactivates an active psy-hit when its target is released;
  in `death_glide_start` `draw_fire_particles()` and `set_sound_state(eStart)` are reordered.
  `deactivate` calls `xrr_send_monster_psy_hit_end` whenever not a mirror — reaches
  `xrr_send_monster_control_edge` (`mirror/xrr_mirror_apply.cpp`), self-gating
  (`is_host() && is_session_active()`). `xrr_find_nearest_proxy` (`mirror/xrr_mirror_registry.cpp`)
  returns null when `dummies().host_ids()` is empty, so the proxy fallbacks are inert in solo.
  The poltergeist `Actor()` null checks here (`check_work_condition`, `UpdateCL`) are the same hunk
  that §A row 19 lists under `53c875c4c` — one change, seen from two sides.
Fix stays: review against upstream.

**L5 — still ungated.** `CActor::net_Spawn` (`Actor_Network.cpp`, commit `9e5571a32`):
`if (get_money() == 0) set_money(pTA->m_dwMoney, false);` — upstream sets unconditionally. Solo
effect: a non-zero balance Lua gave before this point (nested `on_game_load`) beats the saved one.

**L6 — still ungated.** `CWeapon::shedule_Scale` (`Weapon.cpp`, commit `e71553f5d`): any weapon with
an `H_Parent()` returns `dist(camera, owner)/200`; vanilla `CObject::shedule_Scale` (`xrEngine/xr_object.h`)
is `dist(camera, Position())/200`. Only the peer-distance substitution is gated by
`xrr_nearest_peer_dist_sq() >= 0`. Its own comment claims the `-1` sentinel keeps single-player "on the
exact vanilla distance/200 path" — false (see contradictions). `CWeapon::AlwaysTheCrow` beside it is
genuinely inert off-session (`xrr_peer_wants_crow_id`, empty set).

**L7 — still ungated.** `CInifile::record_loaded_file` (`xrCore/Xr_ini.cpp`, commit `9c5fdf4fe`):
called from `CInifile::loadFile` (every include) and `CInifile::Load` (when `m_file_name` is set);
CRC over the whole file (CR bytes skipped) and an insert into `m_loaded_files`, no session gate.

**L8 — still ungated.** `crc32(const void*, u32)` and `crc32(const void*, u32, u32)`
(`xrCore/crc32.cpp`, commit `80fccc934`): the `_CPU_FEATURE_SSE4_2` dispatch to `crc32_sse42` is
removed; `crc32_sse42` stays as `[[maybe_unused]]`. The code comment gives the reason: the SSE4.2 path
computes CRC-32C (different polynomial, no final inversion), so results differed across CPUs. That means
upstream's own `crc32` result is CPU-dependent; ours is the table result everywhere.

**L9 — still ungated, deliberately.** `TranslateName` (`xrServerEntities/xrServer_Objects_ALife_Monsters.cpp`,
commit `bca999231`) calls `xrr_note_name_translation` at both returns. `xrr_note_name_translation`
(`sync/xrr_news_i18n.cpp`) takes `s_name_lock` and writes `s_name_map` (capped at `NAME_MAP_MAX` = 8192)
whenever `XrrNetManager::get()` is non-null, and says why it has no gate: "names translate at NPC load,
often before the session starts". The doc's fix "Gate on session" conflicts with that rationale
(see contradictions). Its sibling `xrr_note_translation` (called ungated from `CStringTable::translate`,
`string_table.cpp`) IS gated (`is_host() && is_session_active()`). Whether `XrrNetManager` exists in a
pure solo run (`instance()` is lazy) not traced statically.

**L10 — still present.** Commit `ddea217ee`: `UIGameSP.cpp` declares and calls
`attach_adjust_mode_keyb(dik)` outside `#ifdef DEBUG` and keeps the `Render` override in release
(`attach_draw_adjust_mode`); `attachable_item.cpp` keeps `m_dbgItem` and the tuner in release;
`console_commands.cpp` keeps `dbg_adjust_attachable_item` in release (`#endif // DEBUG (xrRazom: keep
dbg_adjust_attachable_item compiled in release)`). Inert until armed. Decision stays "accept or
re-hide" (memory `tool_ingame_attachment_tuner` says it ships release-enabled by design).

**L11 — still ungated, decided.** `CActor::g_SetAnimation` (`ActorAnimation.cpp`): binocular torso slot
`xrr_binoc_anim_slot = 13` whenever the active item is `CWeaponBinoculars` (commit `9bb4c2e4c`); relaxed
`norm_*_1` overlays via `xrr_relaxed_torso_motion` / `xrr_relaxed_legs_motion` (commit `f0539eac1`, plus
the relaxed-safemode overlay `fa63c5331` the doc does not list). Also in the same function, ungated for
the local actor's body: a strapped (`strapped_mode()`) active weapon poses as unarmed. Spin/shoulder
callbacks read `xrr_torso_pitch_active()` (`Actor.h`: `!m_xrr_gesture_playing`, false only during an
xrRazom gesture). User decision 2026-07-09 — keep as a decision.

**"Minor, no material effect" — all still present.**
- `IGame_Level::Load` (`xrEngine/IGame_Level.cpp`): `if (bReady) return TRUE;` appears twice (before and
  after `prefetch_task.wait()`), with the same comment duplicated. Upstream has only the first. The
  second came with the sequencer fix (`ec0bed52f` on ST / `059b4ab01`), which "ports develop-mt's Load
  re-entry guard" — on MT it duplicates the existing one. Delete one copy.
- `CMapManager::Update` (`map_manager.cpp`, commit `5592e77ac`): `m_updatedFrame == Device.dwFrame`
  guard whose comment says "CMapLocation::Update asserts it is called at most once per frame" — no such
  assert: `CMapLocation::Update` (`map_location.cpp`) early-returns `true` on the same frame. Confirmed.
  Not in the doc: the same file adds `id == u16(-1)` early-returns to `RemoveMapLocation`,
  `RemoveAllMapLocationsById`, `RemoveMapLocationByObjectID`, `GetMapLocation` (point spots); solo
  effect only on an object-id-65535 spot, which does not exist.
- `CStringTable::Init` (`string_table.cpp`): appends " - xrRazom v<xrr_mod_version()>" to
  `ui_st_game_version` and `ls_header`, unconditional by design ("branding the build").
- `xr_level_controller.h` `EGameActions`: `kXRR_TAG`, `kXRR_CHAT` before `kLASTACTION`, so
  `kLASTACTION` shifts by 2; `xr_level_controller.cpp` `actions[]` gains `xrr_tag` / `xrr_chat`.
- Whitespace-only churn confirmed in all four files (`CustomMonster.cpp`, `GamePersistent.cpp`,
  `ShootingObject.cpp`, `script_game_object2.cpp`: `git diff` vs `git diff -w` line counts differ);
  their non-whitespace changes are gated (`SendHitAllowed` via `xrr_is_remote_authored_or_corpse`,
  `explode` via `xrr_is_peer_session`, `play_cycle` via a self-gating writer).

## Extra row for decisions.md (user-signed-off): the modular-scope STATE byte

**L12 — ungated, save-format change.** Commit `af1ec8f78` ("A modular weapon's optic is carried on the
server entity and beside every addon bitfield").
- `CSE_ALifeItemWeapon` (`xrServerEntities/xrServer_Objects_ALife_Items.h/.cpp`): new field `u8 m_cur_scope`,
  zeroed in the constructor. `STATE_Write` appends `w_u8(m_cur_scope)` after the grenade byte
  unconditionally. `STATE_Read` reads it only when `m_wVersion > 128 && tNetPacket.r_elapsed() > 0` — the
  `r_elapsed` term because `utils_stpk.set_weapon_data` (Lua) feeds a script-built packet ending at the
  grenade byte.
- `SPAWN_VERSION` (`xrServerEntities/xrServer_Objects.h`) = `u16(129)` at HEAD; upstream `871e24912` =
  `u16(128)`. The byte is gated by version 129 (`> 128`). The 2026.10.11 merge fix lives in
  `spawn_packs.cpp`: `PEEKED_SPAWN_VERSION` stays 128, the `static_assert` now pins
  `SPAWN_VERSION == 129`, and `peek_graph_vertex` accepts `128 <= version <= SPAWN_VERSION` (was
  `== 128`) — safe because 129 only appends a weapon STATE byte past what the peek reads
  (`docs/mt/upstream/08_2026.10.11.md`, `spawn_packs.cpp` bullet).
- `CWeapon::net_Spawn` (`Weapon.cpp`): for a modular weapon with the scope bit and `m_cur_scope == 0`,
  takes `E->m_cur_scope` when `0 < E->m_cur_scope < m_scopes.size()`, else the vanilla
  `Random.randI(1, m_scopes.size())` roll; then, for any modular weapon,
  `sync_cur_scope_to_server()` writes the client index back into the alife server entity.
  `CWeapon::set_cur_scope`, `CWeaponMagazined::Attach` and `CWeaponMagazined::DetachScope` also call
  `sync_cur_scope_to_server()`.
- Gating: none — no `xrr_*` predicate on any of these (the co-op wire half,
  `xrr_on_weapon_addon_change` in `CWeapon::OnEvent`, is separate and self-gates on
  `is_session_active()`, `net/xrr_item_intent_send.cpp`).
- Solo effect: a modular (`m_modular_attachments`) weapon keeps its optic across offline/online
  switches and save/load instead of re-rolling a random scope each time it comes online. Every save
  this build writes stamps spawn version 129. Pre-129 saves load (the byte is skipped, `m_cur_scope`
  stays 0, one roll). Whether an upstream (128) exe reads a 129 save without error was **not verified
  statically** (depends on how the STATE chunk size is consumed on the upstream side).
- Decision to record: a deliberate, ungated vanilla-behaviour change (a fix) that carries a
  save-format bump; any future upstream `SPAWN_VERSION` bump collides with our 129 and must be merged
  by renumbering, and `spawn_packs.cpp`'s `static_assert` is the tripwire.

## §A — bare fact table (no ranking; candidate merge-time aid, user decides whether it survives)

All 30 commits named in the doc exist (`git cat-file -e`), are ancestors of HEAD
(`git merge-base --is-ancestor`), and none is an ancestor of upstream `871e24912`. "Upstream" = whether
`871e24912` has an identical or equivalent fix (from `git diff 871e24912 HEAD` at the site plus the
upstream log).

| # | Fix — anchor | Commit | Still in code at HEAD | Upstream `871e24912` |
| --- | --- | --- | --- | --- |
| 1 | `Layers/xrRender/ModelPool.cpp` `PoolLock` around `Pool`/`Registry`/`ModelsToDelete` | `2455735d6` | yes | no — only `ModelsLock` (`6e9b4041c`) + `deffered_del_lock`; its Pool lock `ae249aca5` was reverted by `c4e70f846`. Test status: "not yet built or run" per `known_defects.md` U28 — not re-verified here |
| 2 | `xrCore/LocatorAPI_defs.cpp` `FS_Path::_set` publish without free | `8c21404f6` | yes | no |
| 3 | `xrServer_process_event_destroy.cpp` `append_packed` flush before 16 KB | `17577c849` | yes | no |
| 4 | `xrGame/NET_Queue.h` `NET_Event::import` returns `bool`, rejects unknown ID | `17577c849` | yes | no |
| 5 | `CUIDialogWnd` dtor → `m_pParentHolder->RemoveDialogToRender`; `CDialogHolder` clears `m_dialogsToRender_new` | `bae7a52a3` | yes | game-UI half only (`0220b8515`) |
| 6 | `CUIWindow::DetachChild` releases keyboard capture (`ui/UIWindow.cpp`) | `1b081e0fe` | yes | no |
| 7 | `xr_effgamma.cpp` `GetContainingOutput` failure → return | `f4f1c5d87` | yes | no |
| 8 | `fs_registrator_script.cpp` `FS_file_list::Size()` null `m_p` → 0 | `0c1fcdb4f` | yes | no |
| 9 | `CUISequencer::ForwardTarget` + `CInput::ReceiverBelow` (`ui/UIGameTutorial.cpp`, `xrEngine/Xr_input.cpp`) | `059b4ab01` (cherry-pick of ST `ec0bed52f`) | yes | no |
| 10 | `CDialogHolder` mouse path sends `WINDOW_KEYBOARD_CAPTURE_LOST` to the focus; `CUIWindow::GetKeyboardFocus` | `dcacad3ac` | yes | no |
| 11 | `xrEngine/device.cpp` load-end pause skipped when `always_active()` (and in a session) | `9bd968234` | yes | no |
| 12 | `xrEngine/xr_ioc_cmd.cpp` `CCC_Start` returns while `KERNEL:quit` is queued | `bf3e15315` | yes | no |
| 13 | `CEnemyManager` ctor inits `m_hit_redirect_max/falloff` (moved out of `set_visible_enemy_bias`) | `8f0b48544` | yes | no |
| 14 | `m_cur_scope` persisted (see L12) | `af1ec8f78` | yes | no (`SPAWN_VERSION` 128) |
| 15 | `CScriptEngine` no-file cache as `xr_set m_no_files` (`xrServerEntities/script_engine.*`) | `b99d05f98` | yes | no |
| 16 | `ui/UIMotionIcon.cpp` drops `#include "../actor.cpp"`, declares `GetActorVisibility()` | `8f0b48544` | yes | no (still includes `actor.cpp`) |
| 17 | `CActor::lock_accel_from_monster_hit` (`Actor.h`) clamps `max(time,0)` before `u32` | `0fbaa748c` | yes | no |
| 18 | `CAI_Stalker` best-item cache: `m_best_ammo`, `m_best_found_*` cleared (`ai_stalker_fire.cpp`) | `46937320f` | yes | no |
| 19 | null guards: `CWeapon::UpdateXForm` (`9a008ec94`), `Torch.cpp` defensive detach (`26d061aac`), `ai_trader.cpp` reject `!Obj` (`97f29d5c8`), `xr_time.cpp` game-time fallback (`8385f8992`), `map_location.cpp` `m_owner_se_object` (`fefa0a6e8`), poltergeist `Actor()` null checks (`53c875c4c`), `client_spawn_manager.cpp` `no_warning` (`5857c05f8`) | as listed | yes, all | no |
| 20 | R1 `CRender::level_Unload` LOD clear (`Layers/xrRenderPC_R1/FStaticRender_Loader.cpp`) | `c57a6324c` | **no** — removed by `c6fc54347` (2026-08-28): the containers no longer exist on MT; `GMBase.clear()` → `RGraph.clear()` → `clear_lods()` already empties `mapLOD` | equivalent by construction (the render-graph rework); not a candidate |

## Remaining paragraphs

- **`ForgetActiveWeaponCollision`** — confirmed: `CCharacterPhysicsSupport::ForgetActiveWeaponCollision`
  (`CharacterPhysicsSupport.cpp`) called from `CEntityAlive::net_Relcase` (`entity_alive.cpp`) only
  under `xrr_session_active()`; commit `d776bdf93`; upstream has no such function. Vanilla trigger
  still undemonstrated.
- **Not candidates** — confirmed: `crc32` (`80fccc934`) is the same change as L8; the four
  `m_man->data()` guard commits exist; the guards are commented as the host-driven-edge race on a
  mirror (e.g. `CControlJump` `select_next_anim_state`-area guard in `control_jump.cpp`). "Only a mirror
  reaches the null" is the commits' claim, not re-proven.
- **"Before anything goes upstream"** and the U-rows "reportable as issues" sentence — drop (no
  upstream contact).

## Decisions worth keeping (for decisions.md)

- L11 (relaxed stance + binocular slot) — deliberately ungated, user decision 2026-07-09.
- L12 — the `m_cur_scope` STATE byte and spawn version 129, deliberate, ungated.
- L9 — `xrr_note_name_translation` deliberately ungated (names translate before the session starts);
  record the reason. Whether the audit's "gate on session" fix is dropped or replaced is the user's
  call (contradiction 5) — proposal only.
- L10 — attachment tuner in release; the audit leaves "accept or re-hide" open. Memory
  (`tool_ingame_attachment_tuner`) says it ships release-enabled by design — evidence, not a recorded
  decision; the user confirms.
- Branding in `CStringTable::Init` and the `kXRR_TAG`/`kXRR_CHAT` action slots — unconditional by design.

## Open items + where each goes

| Item | Goes to |
| --- | --- |
| L2 restore plain `if (IsEnabled())` in `CCustomZone::net_Spawn` | decisions.md "Open, not scheduled" (a defect; candidate for a fix commit) |
| L1 gate the override term on `xrr_mirror_anim` | same |
| L3 `Actor()` fallback at three `CPolterTele` sites | same |
| L4 review poltergeist/controller drift against upstream | same |
| L5 gate the `get_money() == 0` test on session | same |
| L6 owner path only when a peer is near; fix the false comment | same |
| L7 gate or make `record_loaded_file` lazy | same |
| L8 audit's fix "separate deterministic CRC for co-op" — still open; note the `crc32.cpp` comment says upstream's SSE4.2 path computes CRC-32C (a different function), so upstream's own result was CPU-dependent, which may make restoring it undesirable. User decides fix vs accepted cost | same |
| L10 accept or re-hide the tuner | same, or a decision if the user confirms |
| `IGame_Level::Load` duplicate `bReady` guard; `CMapManager::Update` false comment | same (one line, "minor") |
| L12 upstream-exe compatibility of a 129 save | not verifiable statically; open in decisions.md beside L12 |
| §A table | user decides: keep as a merge-time aid (e.g. under `docs/mt/upstream/`) or drop |

## Suspected code defects (listed, not fixed)

| Location | Defect | Confidence |
| --- | --- | --- |
| `CCustomZone::net_Spawn` (`CustomZone.cpp`) | solo/host regression vs upstream `034bcccb9` (L2) | high |
| `CWeapon::shedule_Scale` (`Weapon.cpp`) | comment claims solo unchanged; it is not (L6) | high (comment); behaviour effect low |
| `CMapManager::Update` (`map_manager.cpp`) | comment cites a non-existent assert | high (comment only) |
| `IGame_Level::Load` (`xrEngine/IGame_Level.cpp`) | duplicate `bReady` guard + duplicate comment | high, harmless |
| `CPolterTele::update_schedule` / `tele_raise_objects` / `tele_fire_objects` | no `Actor()` fallback; NPC enemy now targeted in solo | high (code), medium (visible impact) |
| `CPoltergeist::update_detection` | `m_last_actor_pos` stale after an ignore window → speed spike | medium |
| `CControlAnimationBase::update` / `select_animation` | override term changes solo monster attack/velocity flow | high (code), impact per the audit |

## Contradictions (doc says / code does)

See `contradictions_T_1.md`.
