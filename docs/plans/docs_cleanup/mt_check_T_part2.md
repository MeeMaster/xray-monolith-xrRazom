# Package T, part 2 — docs/mt check against HEAD

Checked at `27ab18a62` (branch `docs/cleanup`, which contains `develop-mt` = `cc88cc3dd`).
Scope: `docs/mt/README.md`, `docs/mt/decisions.md`, `docs/mt/upstream/00_plan.md`, the
forward-looking claims of `01_…08_*.md`. `known_defects.md` is another agent's.
Contradictions are in `contradictions_T_4.md`; memory notes in `memory_T_notes.md`.

## Step 1 — decisions.md

| Claim | Verdict | Evidence (file + function) |
| --- | --- | --- |
| Dispatch pump `xrr_tick` in `CActor::UpdateCL`, main thread | confirmed | `Actor.cpp` `CActor::UpdateCL` is the only engine-side caller |
| Enforced by absence: nothing under `src/xrGame/xrRazom` reads/writes `g_mt_config`, `psDeviceFlags` or an `mt_*` variable | **wrong as worded** (intent holds) | no `g_mt_config`, no `mt_*`; but `net/xrr_perf_probe.cpp` `xrr_probe_frame` reads `psDeviceFlags` (`rsConstantFPS`, `rsStatistic`) and `net/xrr_net_manager.cpp` `xrr_force_always_active` / `xrr_restore_always_active` write `psDeviceFlags2` (`rsAlwaysActive`). None is a threading bit (`mtSound`/`mtPhysics`/`mtNetwork`/`mtParticles`, `defines.h`). Same sentence in `threads-timing.md` "Threading console variables". C1 |
| `mt_scheduler`, `mt_calc_bones` registered in shipped builds | confirmed | `console_commands.cpp`: unguarded `CMD4` rows |
| `mt_alife` (rest of `g_mt_config`) has no command outside `DEBUG` | confirmed in effect | registered under `#ifndef MASTER_GOLD`; `xrCore.h` defines `MASTER_GOLD` whenever `DEBUG` is undefined. Exception already stated in threads-timing: `mt_bullets` is a `g_mt_config` bit registered unconditionally — decisions' "the rest of the family" is slightly loose, harmless |
| HELLO fingerprint covers merged `pSettings`, not cvars | confirmed | `net/xrr_net_handshake.cpp` `xrr_local_config_fingerprint` |
| `CEnemyManager::useful` cache, per-entity TTL + ID jitter, `g_enemy_manager_useful_cache_time`, `-1` off | confirmed | `enemy_manager.cpp` `CEnemyManager::useful`; cvar range `-1..500`, default 200 |
| `a_star_inline.h` throws on recursive use | confirmed | `THROW2(!m_search_started, "Recursive graph engine usage is not allowed!")` |
| `ai_space.cpp` holds one engine | confirmed | single `m_graph_engine` member, re-created per level |
| Engine-edit rule / `creationGuard` lost by three-way merge | history, consistent with threads-timing "Merging the MT upstream" | — |
| "Recorded: upstream/00_plan.md §1–§5" (merge policy) | **will rot** if 00_plan is trimmed | policy text lives in 00_plan header + §3; §1 is a dated measurement. Point at §3 ("Mechanics per batch") after the trim |

Open, not scheduled — each still open:

| Item | Still open? | Evidence |
| --- | --- | --- |
| Debug owner-thread assertion at `XrrRpcDispatcher::dispatch_pending` / `CScriptEngine::lua()` | open | `net/xrr_net_rpc.cpp` `dispatch_pending` has only the queue mutex; no `GetCurrentThreadId`/thread-id check anywhere under `src/xrGame/xrRazom`. Nit: `lua()` is `CScriptStorage::lua()` (`script_storage_inline.h`), inherited by `CScriptEngine` |
| Session-start log of both machines' threading / authority cvars | open | no `mt_*` name anywhere under `src/xrGame/xrRazom` |
| Thread assertion in `ai/xrr_ai_broadcast.cpp` | open | only `static_assert`s in that file |
| Nameplates/tags via `LL_GetTransform_safed` | open | `ui/xrr_nameplates.cpp` `xrr_render_nameplates` and `ui/xrr_tag_render.cpp` both call plain `LL_GetTransform(head_bone)` |
| Raise `scheduler_batch_size` (default 256) | open; default confirmed | `xrSheduler.cpp` `SchedulerBatchSize = 256`, cvar `32..65536` |
| Clamp a-life switch distance in a session | open | no `set_switch_distance` / switch-distance clamp in xrRazom C++ or scripts. **Anchor fix:** the online-distance far plane is read in `CCustomMonster::update_range_fov` (reached from `eye_pp_s1` and `UpdateCamera`), not in `Exec_Visibility` itself. C2 |

Links: `../engine/threads-timing.md#xrrazom-code-on-worker-threads`, `#threading-console-variables`,
`#threads-and-what-runs-where` all resolve (headings "xrRazom code on worker threads", "Threading
console variables", "Threads and what runs where"). `upstream/00_plan.md`, `upstream/known_defects.md`
exist.

README.md (docs/mt): table and engine-doc links resolve; the `upstream/NN_<release>.md` row is
generic and fine. Nothing stale.

## Step 2 — 00_plan.md

Ground state: all eight batch docs' merges are ancestors of HEAD (`871e24912`, tag `2026.10.11` =
`c57fe5b9f` included); `develop-mt` is based on 2026.10.11; no `upstream/*` branch remains locally.
08's own "Procedure" section says "Same as 00_plan §3–§5", so 00_plan must stay the reusable
procedure; the 7.6→9.12 specifics are history.

| Section | Class | Notes |
| --- | --- | --- |
| Header "Implemented 2026-09-30 … Next release: 08" | **history / stale** | 08 is merged too. Replace with a one-line status: "Used for every merge since 2026.7.6; the last one is 2026.10.11 (`08_2026.10.11.md`)." |
| Goal paragraph (6.28 → 9.12) | history | generalise to "bring `develop-mt` to the newest MT release by merging…" |
| Line 13 audit link + "first MT merge M2" | history; link dies | see proposed wording below |
| "Agents never contact upstream" | keep (procedure) | duplicated in decisions.md — fine as a reminder |
| §1 Ground truth "measured 2026-09-29" | **history**, except two rules | Keep as procedure only: (a) release tags live on the ST branch, merge the same-day MT merge commit; (b) "no GAMMA mod uses X" means the local `D:\GAMMA`. (a) is already in decisions.md; 08 adds "review the net diff — ranges carry reverted pull-merges", worth one line here. The table, merge base `29181062f`, patch-id dedupe, wire/HELLO facts are 7.6–9.12 history |
| §2 Batches | history | drop or move to a short "Campaign 7.6 → 9.12" block |
| §3 Mechanics | **keep**; template it | branch name is hard-coded `upstream/modded-exes-2026.9.12`; 08 used `upstream/modded-exes-2026.10.11`. Write `upstream/modded-exes-<release>`, "after the last batch" → "after the user's test". Remote `themrdemonized` exists (`git remote -v`) |
| §4 README resolution | **keep** | verified: `README-modded-exes.md` equals `871e24912:README.md` modulo CRLF |
| §4 pseudo_gigant / LocatorAPI | history | contain line refs (`xrr_rpc_monster_ability.cpp:465`, `xrMemory.h:114-121`, `LocatorAPI.cpp:825/861/864`) — leave only in the batch docs 02/03 |
| §5 Checks | **keep** | verified: `check-cpp.ps1` exists; `src/engine.sln` exists, no `engine-vs2022.sln` in the tree (§5.10 correct); `build.ps1`, `build_gamma.ps1` exist; `docs/gamma/HOOK_SURFACE.md` exists; §5.8 `xrr_tick` still only in `CActor::UpdateCL`; anchor `threads-timing.md#xrrazom-code-on-worker-threads` resolves. §5.1 "`29181062f` for B1" is a 7.6-only example — fine as "e.g." |
| §6 Per-batch attention list | history (all done) | the per-batch smoke items live in each NN doc's test gate. The *generic* watch classes (single-viewer, frame-core, virtual signatures) are already §5.7–§5.9 |
| §7 Template | **keep** | 08 followed it (plus a "Must land with the merge" section — consider adding it to the template) |
| §8 After the last batch | **generalise; was skipped for 10.11** | `README.md` "Repo layout" still says "based on … 2026.9.12" (C4). Rewrite as "After each merge": flip the batch doc to implemented, update the base release in `README.md`, defects to `known_defects.md`. The "known so far" defect list is history (both items are in known_defects) |

Proposed replacement for line 13–16 (the deleted audit):

> The first attempt was a cherry-pick plan (2026-08-27, deleted; the decision is in
> [decisions.md](../decisions.md), "Upstream is merged release by release"). Its "do not take"
> list became the watch list in §5 and the batch docs, not something we skip.

(If §6 is dropped, say "the batch docs"; if kept, "§6".)

## Step 3 — 01–08 forward-looking claims

01–07 "Not yet exercised" / "Smoke still owed" lists are in-game items and cannot be settled from
the tree; they are history of each gate. Treated once here, not item by item.

| Doc | Claim | Settled? |
| --- | --- | --- |
| 01 | "Note for later": `npc_on_combat_action_switch` as a GAMMA tuning seam | idea, no tracking needed |
| 01 | texture eviction off by default, keep off in GAMMA presets until the dtor race is checked | defect row U1 in known_defects (other agent) |
| 02 | `CAR_NEW` cars never distance-culled — "note for later" | still true in tree (not re-measured); a note, not a task |
| 03 | `npc_on_weapon_reload_*` unpaired `_stop` on mirrors — note for later | recorded as X2 in known_defects / HOOK_SURFACE |
| 03 | Restrictor evasion gated on host camera | recorded as X5 in known_defects |
| 04 | "Note for later" PDA tab; `check_scope` stale stash | idea / upstream defect in known_defects |
| 06 | follow-up `8f0b48544` | landed (ancestor) |
| 07 | follow-up `0fbaa748c` | landed (ancestor) |
| 07 | "left for separate work": `add_cam_effector` drops return value; knife hit locks a peer | **both fixed**: `74771081c` (wrapper returns `length`, `xrr_patch_effects.script`), `892ce8213` (`xrr_rpc_npc_hit.cpp` `CBaseMonster` attacker gate). Fov-only relay still holds (X1). 07 text is stale (C3) |
| 08 | "Worth using": "Our wrapper currently swallows it — F1" | fixed `42d25822f`; "currently" is stale wording (history doc, optional fix) |
| 08 | `create_on_level` could replace hand-rolled gvid lookup at `xrr_net_script.cpp:633` | still hand-rolled (`lua_send_load_level` uses `cross_table().vertex(lvid).game_vertex_id()`); open idea |
| 08 | Must-land 1 — SSRS `SyncRockets` mirror guard | landed `c7d582ea6`: `WeaponSSRS.cpp` `CWeaponSSRS::UpdateCL` resync condition ends `&& !xrr_is_npc_mirror(H_Parent())` |
| 08 | step_manager stale `b_play` | landed **inside the merge commit** `91ae14ff9` (conflict resolution): `step_manager.cpp` now has only `b_play_sound`, peer bubble via `xrr_nearest_peer_dist_sq`, avatar relay `xrr_is_player_dummy` |
| 08 | Must-land 2 — spawn fingerprint over overlays/packs | landed `e16586e58` (`xrr_net_handshake.cpp` `xrr_spawn_assembly_crc`); proto bump `f6713460f`, `XRR_PROTOCOL_VERSION = 145` |
| 08 | Must-land 3 — `xrr_callbacks` `callback_set` arg forwarding | landed `42d25822f`: `axr_main.callback_set = function(name, func_or_userdata, before_funcs, after_funcs, ...)` |
| 08 | Must-land 4 — `control_melee_jump.h` note | landed `94dcc7ef9`; no "unreachable" / date left in the header |
| 08 | test `81886cb97`, batch close `1dfb6e873`, `7594083f7` | all ancestors; `7594083f7` is an ancestor of the local `origin/develop-mt` ref (pushed) |
| 08 | "Unverified that the vanilla graph has the `y04_pole` vertices: check `[spawn_overlays] … +N edges`" | settled by 08's own test gate (`+4 edges`, 5345 vertices) — stale sentence in "Behaviour touching xrRazom" |
| 08 | "Later gaps": aura-params sync, melee-strike mirroring, `dynamic_items_by_level` fallback, peer corpse weapon under `npc_dont_drop_weapons_on_death`, SSRS reload never calling `xrr_on_weapon_reload` | all **still open**: no `set_monster_aura_params` / `melee_strike` handling in xrRazom; no `dynamic_items_by_level` patch in `xrr_patch_game_setup.script`; no `npc_dont_drop_weapons_on_death` handling; `xrr_on_weapon_reload` is called from `WeaponMagazined.cpp` only, not `WeaponSSRS.cpp`. Candidate gap list — no other doc tracks them (check whether `npc_mirror_sync.md` known gaps should carry the first two and the corpse weapon) |
| 08 | Test gate "Not exercised: … a GAMMA session" | **ran, outcome unconfirmed.** GAMMA host log `D:\Anomaly\appdata\logs\xray_riabk.log` (cwd `D:\Anomaly\bin`) shows `mod v1.4, protocol 145` and `HELLO accepted: … nick=pes` at 03:05 on 2026-10-30; the archived `xray_riabk - Copy (5).log` (2026-10-29) also protocol 145 with two accepted connections; local GAMMA peer log (`D:\Games\Anomaly GAMMA Peer`) protocol 145. Protocol 145 exists only after the merge, so the GAMMA build carried 10.11. Whether the gate passed is the user's call — do not flip it from logs |
| 08 | "Smoke still open" list (RG6/SSRS, footsteps, PDA arrows, chimera jumps…) | in-game; unsettleable from the tree |
| 08 | Out of scope: PR 772 `f1e5557a1`, PR 773 `f768576c0` = next batch | both present locally, neither an ancestor of HEAD — still the next batch's head (no fetch done, so newer upstream state unknown) |

No suspected code defects found in this pass beyond the already-tracked rows.
