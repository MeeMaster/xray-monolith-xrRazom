# Close-out: package T (`docs/mt/`)

Sources: `audits/upstream_contribution_candidates_2026-10-12.md` (MOVE part → `mt/decisions.md` +
`mt/upstream/00_plan.md` §5), `audits/upstream_delta_2026-08-27.md` (verdict changed: fully
superseded — every watch item is settled in code or already a `known_defects.md` row, so nothing
moved). Ledgers: `upstream_contribution_candidates_2026-10-12.md`, `upstream_delta_2026-08-27.md`,
`mt_check_T_part1.md` (known_defects rows), `mt_check_T_part2.md` (decisions, 00_plan, 01–08),
`memory_T_notes.md`, `contradictions_T_1..4.md`, `T_user_answers.md`, `review_T.md`.

## (a) Files changed and deleted

Changed:
- `docs/mt/upstream/known_defects.md` — every `file:line` replaced by file + function anchors (user
  answer 1), header re-dated 2026-10-30. X10 → "Not a defect / withdrawn" as retired, not fixed (the
  §6 text, with `976f8fa55` in place of the "creation rows" label; review R3). X12 reworded to
  agree with `engine/alife-objects-ids.md` (the reject is an independent vanilla line for an
  already-gone id; `_G.alife_release` prints the error, `alife_release_id` only wraps it). U28: fix
  `2455735d6` in the tree and run in many sessions (user answer 2), not proven; the `~CLevel` hole is
  wider than written (frees the queues unlocked, before signalling); keeps the upstream lock's
  function scope, the `Pool.erase` steady-state and the failed-load flag restore (R8, R9). New U30–U32
  (shader-registry resurrection race, immediate shader swap during a render — the Lua swapper only as
  concrete, R2 — lens cases 1–3 without `fl_hud`), U33 (burer tele both-null guard, from the delta
  audit, R5), U34 (`ForgetActiveWeaponCollision`, a gated fix of a vanilla-class UAF, R7), one line
  for 10.11's harmless leftovers (`PROF_EVENT` twice, `thread_spawn_ex` uncalled). "Not a defect" gains
  the car-gun bones-thread race (moot: frame order + `UCalc_Mutex`) and `6992a1bca` busyhands (the
  removed `--i; --n;` was the bug). Wording fixes from the row check: U1 (`GameThread` posts the Lua
  GC), U5 (`RemoveItem` also detaches), U16 (the `VERIFY` is in `~CUIWindow`), U18 (binds in
  `script_game_object_script3.cpp`), U25 (scratch-box `RemoveAll` vs U5), X2 (`apply_weapon_state_sync`
  is a third raw site), X4 (`new` tag dropped), X6 (`npc_relaxed_idle_mode` named), X8 (mechanism).
- `docs/mt/decisions.md` — new section "Engine edits that change single-player": accepted (relaxed
  stance / binocular slot, the `m_cur_scope` STATE byte + `SPAWN_VERSION` 129 per §6, CRC32, the
  name-translation map, the attachment tuner per user answer 3, branding + key actions) and owed
  L1–L7 (table) + the duplicate `bReady` guard; "Open, not scheduled" points at L1–L7. Fixes: the
  "enforced by absence" sentence names threading bits of `psDeviceFlags` (xrRazom reads/writes
  non-threading bits, C1); the far-plane anchor is `CCustomMonster::update_range_fov` (C2); the merge
  decision cites 00_plan §1–§3 and keeps the why-not of the cherry-pick round.
- `docs/mt/upstream/00_plan.md` — trimmed to a reusable procedure: §1 rules (MT merge commit, net
  diff, `D:\GAMMA` caveat), §2 releases merged (one paragraph), §3 mechanics with
  `upstream/modded-exes-<release>`, §4 README + three standing resolutions (`FS_Path::_set`,
  `CPseudoGigant::actor_dodges_stomp`, `SPAWN_VERSION` 129), §5 checks + new step 11 and the table of
  vanilla fixes we carry that upstream lacks (user answer 4; §A of the contribution audit, R1 LOD row
  dropped — removed by `c6fc54347`), §6 template (+ "Must land with the merge"), §7 "After each merge".
  Gone (history, in 01–07 / git): the 2026-09-29 measurements and table, the batch table, the per-batch
  attention list, the dead audit link.
- `docs/mt/upstream/07_2026.9.12.md` — the two "left for separate work" items marked fixed (C3).
- `docs/mt/upstream/08_2026.10.11.md` — F1 marked fixed (`42d25822f`), the `y04_pole` sentence
  settled by the gate's `+4 edges`, the GAMMA gate: run in many sessions per the user (C6).
- Code comments: `src/xrGame/Weapon.cpp` `CWeapon::shedule_Scale`, `src/xrGame/map_manager.cpp`
  `CMapManager::Update` (see (g)).

Deleted: `docs/audits/upstream_contribution_candidates_2026-10-12.md`,
`docs/audits/upstream_delta_2026-08-27.md`.

`docs/mt/README.md`: checked, nothing stale, unchanged.

## (b) README edits (`docs/README.md`)

- `audits/` section: delete the two rows `upstream_contribution_candidates_2026-10-12.md` and
  `upstream_delta_2026-08-27.md`.
- `mt/` section:
  - `decisions.md`: `| reference | Standing decisions: MT defaults in co-op, unsynced cvars accepted, merges not cherry-picks, frozen develop, engine-edit fidelity and the ungated single-player edits (accepted / owed), multicore Lua a non-goal with reopen criteria; open unscheduled items |`
  - `upstream/00_plan.md`: `| reference | The merge procedure for every upstream MT release: rules, mechanics, standing conflict resolutions, the checks (incl. the vanilla fixes we carry), the release-doc template; used 2026.7.6 → 2026.10.11 |`
  - `upstream/08_2026.10.11.md`: drop the `†` (the user ran the build in many GAMMA sessions); the smoke list beyond the gate stays in the doc.
  - `upstream/known_defects.md`: `| reference | Upstream + xrRazom defects found across the 7.6 → 10.11 merges and later sessions, anchored by function, re-checked 2026-10-30: 42 hold, 13 fixed, 10 withdrawn |`

## (c) Inbound links to deleted sources (outside files T may edit)

- `docs/README.md` rows 77–78 — removed by (b).
- `docs/mt/upstream/00_plan.md` (old header) — done in (a).
- No other tracked file links either source (`git grep`, ledger folder excluded).
- Repo-root `README.md` "The engine is based on upstream Modded Exes MT release **2026.9.12**" →
  **2026.10.11** (00_plan §7 was not run for 10.11; C4). Not a link, but stale and outside T.

## (d) Memory edits

Full text and fact tables: `memory_T_notes.md`. With the user's answers applied:

1. `project-upstream-mt-release-merges.md` — rewrite. description:
   `"Upstream MT merges: develop-mt based on 2026.10.11 (91ae14ff9, pushed); next batch PRs 772/773"`.
   Body:
   ```
   develop-mt is based on upstream MT release 2026.10.11 (merge `91ae14ff9`, follow-ups through
   `7594083f7`, pushed); the build has run in many host + peer sessions, GAMMA included (user,
   2026-10-30). Procedure, release records and defects: `docs/mt/upstream/00_plan.md`,
   `NN_<release>.md`, `known_defects.md`. Next batch's head: PR 772 `f1e5557a1`, PR 773 `f768576c0`.

   Lesson the docs don't hold as a rule:
   - Before trusting a merge test log, confirm the companion gamedata reached the install (the 7.22
     and 8.9 runs used a stale companion pack, so their script side went untested).

   **Why:** user rejected cherry-picking; the decision is `docs/mt/decisions.md`, "Upstream is merged
   release by release".

   **How to apply:** don't argue for cherry-picking; follow 00_plan §1–§7 for the next release.
   See [[feedback-never-contact-upstream]], [[feedback-commit-directly-to-develop]].
   ```
   MEMORY.md line: `- [Upstream MT release merges](project-upstream-mt-release-merges.md) — develop-mt based on 2026.10.11 (91ae14ff9, pushed); next batch PRs 772/773.`
   The note no longer has an open item; it could also move to the project-history index.
2. `project-modelpool-prefetch-race-crash.md` — description:
   `"Peer CTD 2026-10-01 in CModelPool::Create on the spawn-antifreeze prefetch thread — upstream race, U28 in known_defects; PoolLock fix 2455735d6 has run in many sessions since, efficacy unproven"`.
   Replace the "Fix committed 2026-10-01 as 2455735d6 (not built, not run in-game; …)" sentence with:
   `Fix 2455735d6 (2026-10-01) has run in many sessions since 2026-10-05, GAMMA included (user, 2026-10-30); the crash is random, so that does not prove it. U29 (motions container) and the ~CLevel teardown are still open (U28 residuals).`
   Optional: cut the mechanism paragraph to a pointer at U28 (duplicated there); keep the
   `spawn_antifreeze 0` mitigation, the render-TU `cl /Zs` trick and the archive path (memory-only).
   MEMORY.md line: `- [ModelPool prefetch-thread race CTD](project-modelpool-prefetch-race-crash.md) — upstream U28; PoolLock fix 2455735d6 has run in many sessions, efficacy unproven; U29 + ~CLevel teardown open.`
3. `project-3dss-reticle-shader-uaf-crash.md` — package G already rewrote it. Optional: "rows in
   `docs/plans/code_issues_to_revalidate.md`" → "U30–U32 in `docs/mt/upstream/known_defects.md` (also
   code-issue rows)".
4. `memory-index-project-history.md` line 10 — replace the dead `docs/mt/100`, `108`, `109` citation:
   ```
   How these work: `docs/guides/npc_mirror_sync.md` (the per-peer NPC stream, sim bubble and scope tier, fire/reload replay, hits both ways, player-owned hit perks, monster abilities, telekinesis, helis, meet/talk/wounded dialog, co-op companions, teardown; open items in its known gaps); the host's bones bubble around peers in `docs/engine/actor-avatar-npc.md`. The July MT A/B leftovers (bones near-tier shape, `monster_stuck_fix 1`) were not carried forward — `git log -- docs/mt/` before `883292e67`.
   ```
5. `feedback-never-contact-upstream.md`, `project-mounted-gun-sync.md` — valid, no change.

## (e) Suspected code defects (rows for `code_issues_to_revalidate.md`)

| Issue | Where | Status | Found by |
|---|---|---|---|
| A zone loaded disabled plays idle particles in solo and on the host: `\|\| !xrr_zone_state_is_remote()` is always true off-peer and undoes upstream's `034bcccb9` (merge `450270b66` kept the ST line). Restore plain `if (IsEnabled())` | `CustomZone.cpp` `CCustomZone::net_Spawn` | confirmed in code; regression vs upstream | T |
| Poltergeist telekinesis needs a registered enemy: with none it stops throwing, with an NPC enemy it throws at the NPC (vanilla: `Actor()`), in solo too | `poltergeist_telekinesis.cpp` `CPolterTele::update_schedule`, `tele_raise_objects`, `tele_fire_objects` | confirmed in code; visible impact medium | T |
| Override-animation terms change solo monster attack flow: attack does not early-return and `SelectVelocities()` is skipped while an override animation is set | `CControlAnimationBase::update`, `select_animation` | confirmed in code; impact per the old audit | T |
| `m_last_actor_pos` not refreshed during an ignore window, so the first speed sample after it spans the window | `poltergeist.cpp` `CPoltergeist::update_detection` | read in code; medium | T |
| L5–L7 (money only when 0, weapon schedule by owner, ini CRC on every load) — ungated solo changes, owed per `mt/decisions.md` | `CActor::net_Spawn`, `CWeapon::shedule_Scale`, `CInifile::record_loaded_file` | confirmed in code; low impact | T |
| `IGame_Level::Load` tests `bReady` twice with a duplicated comment | `xrEngine/IGame_Level.cpp` | confirmed; harmless | T |
| The burer tele guard `selected_object == smart_cast<CPhysicsShellHolder*>(object)` also matches when both are null (the nit the 08-27 audit asked to fix when taking `fedfc5f89`); U33 in known_defects | `CStateBurerAttackTele::remove_links` (`burer_state_attack_tele.h`) | confirmed in code; cosmetic | T |
| `CLevel::~CLevel` frees the prefetch queues without `prefetch_lock` and before signalling, never joins the thread; the thread can write into freed queues and read the destroyed level's `closeSignal` / `prefetch_lock` | `Level.cpp` `CLevel::~CLevel`, `CLevel::ProcessPrefetchEvents` | read in code; U28 residual, now recorded wider | T |

Status updates to existing rows:
- Car-gun bones-thread race (V) → `withdrawn: moot — CRenderDevice::on_idle runs FrameMove (→ CCarWeapon::UpdateCL) before posting CalculateBonesThread and joins it before the frame ends; CKinematics::CalculateBones holds UCalc_Mutex. Recorded under "Not a defect" in mt/upstream/known_defects.md` (T).
- Shader registry resurrection race (G) → append `; also U30 in mt/upstream/known_defects.md, mechanism confirmed in code (T)`.
- Immediate shader swap while `g_bRendering` (G) → append `; also U31 in known_defects.md; two concrete swappers during a render: scheduler Lua (3DSS shader switcher) and the prefetch thread's DeleteInternal (T)`.
- New row for the lens-case gap if G did not add one: `Scope-lens cases 1–3 queue a visual into the HUD / scope lists without testing fl_hud | r__dsgraph_build.cpp CDSGraphManager::r_dsgraph_insert_dynamic | confirmed in code; whether a world visual carries a lens shader is unchecked; U32 | T`.

## (f) Stale claims in docs other packages own

| Doc | Stale claim → what the code does |
|---|---|
| `docs/engine/threads-timing.md` "Threading console variables" | Same "nothing reads or writes `psDeviceFlags`" sentence as decisions.md → xrRazom reads `psDeviceFlags` in `xrr_probe_frame` (`net/xrr_perf_probe.cpp`) and writes `psDeviceFlags2` in `xrr_force_always_active` / `xrr_restore_always_active` (`net/xrr_net_manager.cpp`); none is a threading bit. Proposed: "…`g_mt_config`, an `mt_*` variable or a threading bit of `psDeviceFlags` (`mtSound`, `mtPhysics`, `mtNetwork`, `mtParticles`)." (E closed: structure step) |
| `README.md` (repo root) | Based on 2026.9.12 → 2026.10.11 (C4). |
| `docs/engine/alife-objects-ids.md` (ids, spawning) or `networking.md` | Missing engine fact (it lived only in the retired X10 row; review R4): `CLevel::PostponedSpawn` (`Level.cpp`) searches only `prefetch_events` and `spawn_events->queue`, so it misses the batch `CLevel::ProcessPrefetchEvents` has swapped out (`saved_prefetch_events.swap`) and M_SPAWNs still in `game_events` — it cannot answer "is this id's spawn pending". `docs/guides/world_sync_objects.md` claim step 4 (`xrr_client_slots_clear`) relies on it as a pending-spawn test: check that use against this. E and W1 closed: structure step. |
| `docs/guides/npc_mirror_sync.md` known gaps (or wherever xrRazom gaps live) | 08's "Later gaps" have no home outside 08 and are all still open: aura-params sync (`set_monster_aura_params`), melee-strike mirroring, the `dynamic_items_by_level` fallback, the peer corpse weapon under `npc_dont_drop_weapons_on_death`, SSRS `ReloadMagazine` / `AddCartridge` never calling `xrr_on_weapon_reload` (only `WeaponMagazined.cpp` calls it). N closed: structure step. |
| `xrr_patch_client.script` | The three dead peer NOP lines (`xr_logic.create_items`, `bind_anomaly_field.load_state`, `pda.npc_on_net_spawn`) "can go" — a code cleanup, not done here. |

## (g) Code comments fixed

- `src/xrGame/Weapon.cpp` `CWeapon::shedule_Scale` — the comment said the `-1` sentinel keeps
  peer / single-player "on the exact vanilla distance/200 path"; the code measures from the owner on
  every machine (vanilla uses the weapon's own position) and only the peer term is gated. Rewritten to
  3 lines saying that.
- `src/xrGame/map_manager.cpp` `CMapManager::Update` — the comment said `CMapLocation::Update`
  asserts it runs at most once per frame; it early-returns instead (`m_cached.m_updatedFrame`). Now
  tagged xrRazom, names `GameThread` (no `mt_Thread` exists) and says the guard runs the location
  pass once per frame.

## (h) User's answers about in-game status

From `T_user_answers.md` (2026-10-30):
1. Convert every `known_defects.md` row to function anchors.
2. "Many sessions were made since then, so executed many times": the PoolLock fix and the 10.11
   build have run in many sessions, GAMMA included. Written as "run", not as "the crash is fixed".
3. L8 (CRC32), L9 (TranslateName map), L10 (attachment tuner) accepted; L1–L7 owed.
4. Keep §A as a bare merge-aid table in 00_plan §5.

## (i) Review (phase 4)

Independent Opus reviewer, code-reading (`review_T.md`): 14 findings, all applied except R13
(`docs/README.md` rows, handed over in (b)) and R4 (handed over in (f)).
- R1: the `SPAWN_VERSION` "tripwire" was wrong — an upstream bump to 129 merges silently past the
  `static_assert`; 00_plan §4 now says to renumber above upstream and read the file every merge.
- R2: U31's prefetch swapper reduced to the unordered `g_bRendering` path, normally a no-op.
- R3: X10 moved from "Fixed" to withdrawn/retired.
- R5, R7: U33 (burer guard), U34 (`ForgetActiveWeaponCollision`) added.
- R6: † on the §5 fixes `059b4ab01` (no MT run) and `bf3e15315` (gate not run).
- R8, R9: U28 kept the failed-load flag restore, the function-scoped upstream lock, the `Pool.erase`
  steady state.
- R10: 08's smoke list no longer lists the GAMMA session. R11: map_manager comment. R12: the
  `strapped_mode` clause and the modular-scope save/load claim corrected. R14: U30–U32 repro line.
Checked fine by the reviewer: every SHA, L1–L7 and the accepted list against `871e24912`, the U28
fix and residuals, U30–U32, X12, the car-gun and busyhands entries, the §5 table functions, every
link and anchor, the `shedule_Scale` comment.
