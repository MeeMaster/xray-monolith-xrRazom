# 103 — Dirty-merge sweep: upstream-MT code lost across the M2 merge

**Date:** 2026-07-07 · **Status:** COMPLETE — **no confirmed losses found** beyond the
already-fixed calibration case.

## 0. Question and refs

Archetype (doc 102 §9): our pre-merge commit `a7af67769` rewrote part of
`dx10ResourceManager_Scripting.cpp` from a non-MT reference copy and silently deleted two
`xrCriticalSectionGuard guard(creationGuard);` lines upstream had added; the M2 three-way
merge preserved the deletion without conflict (base had them, upstream hadn't touched them
since base, we deleted them → deletion wins). This sweep hunted **every other instance of
that class** — upstream-MT thread-safety / defensive / bugfix code that our commits removed
and the merge silently kept removed.

```
BASE   = 78d398f055211b4243d78e297d33edd597bd8bde   (M2 merge-base)
THEIRS = 29181062f2ff7ba64db20d35afd39fa38024aa47   (86d2113c7^2, upstream MT tip as merged)
OURS   = e9d07c0abfa00df3799c95ddd8a05e5a364c3b5e   (develop-gamma committed state)
MERGE  = 86d2113c7                                  (M2 merge commit)
```

The calibration case itself (`_lua_HasShader` / `_lua_Create` creationGuard, restored in the
working tree) is excluded per the task definition.

## 1. Method

1. **Scope:** `git diff --name-only THEIRS OURS -- src/` filtered to xrEngine, xrCore,
   xrGame (minus xrRazom/), Layers, xrPhysics, xrCDB, xrSound, xrNetServer, xrCPU_Pipe,
   plus luabind and luajit-2 → **161 files**.
2. **Triage (workflow, haiku ×21 batches):** per-file `git diff THEIRS OURS` for `-` lines +
   merge-base signature check. *Outcome: under-reported badly* — 6 benign findings, 0
   suspects, despite 72 files having real lost lines. **Superseded**, not trusted.
3. **Deterministic re-extraction (main session):** `git diff -U0 --numstat THEIRS OURS`
   per file → all lost (`-`-side) lines dumped and keyword-scanned
   (`xrCriticalSection|Guard|Lock|mutex|atomic|Interlocked|volatile|lua_|VERIFY|R_ASSERT|
   seqFrame|thread|mt_|ttapi|ppl`). 72 files had non-blank lost lines; 46 candidate
   constructs were carved out (every keyword hit + every multi-line loss + every lost
   guard/check; remainder was comments/whitespace/encoding noise, eyeballed directly).
4. **Verification (workflow, sonnet ×45 + 3 manual):** per candidate — re-verify the loss
   in diff context, merge-base signature check, `git log -S` attribution, `git show MERGE`
   conflict-resolution check, adversarial refutation pass (replacement exists / commit
   states intent / xrRazom marker / cosmetic). 42 completed in the workflow; 3
   (vampire-execute, controller psy-hit, PHDestroyable) hit an output-format retry cap and
   were verified manually in the main session with the same recipe.
5. **Merge-commit self-review (main session):** `git show --cc MERGE -- src/` (hunks
   differing from *both* parents = actual conflict resolutions), all 28 files inspected.

## 2. Confirmed findings

**None.** All 46 verified candidates were refuted. The only lost synchronization construct
in the entire THEIRS→OURS delta is the known calibration case. No lost lock, atomic,
Interlocked, seqFrame/seqRender registration, or lua_State guard was found anywhere else.

## 3. Refuted candidates (why each is not a loss)

Three disposition classes:

### 3a. Intentional xrRazom rewrites — logic preserved behind `xrr_*` gates

Every one of these re-checks out: the "lost" lines reappear on the `+` side of the same
diff, either verbatim inside an else/guard branch (vanilla path byte-identical) or
strengthened. Attribution went to marked xrRazom commits in each case.

| File | Lost construct | Disposition |
| --- | --- | --- |
| `ai/stalker/ai_stalker.cpp` | try/catch around `sight().update()`, `VERIFY(!m_pPhysicsShell)`, profiling | Present verbatim, wrapped in `!xrr_is_mirror_npc && !xrr_is_player_dummy` branch; existed at BASE too |
| `InventoryOwner.cpp` | 5 Lua item callbacks (eOnItemTake/Drop/ToBelt/ToRuck/ToSlot) | Gated `!xrr_is_mirror_npc` (mirrors have no Lua state mgr); commit `c4bc33ffe` |
| `ai/monsters/controller/controller_psy_hit.cpp` | `VERIFY(!ce)`, demonized eye-bone camera fix, psy-immunity-camera disable, ApplyImpulse, HUD/effector pairing | All preserved in the non-proxy `else` branch (`m_target_is_proxy` split); merge resolution even upgraded `LL_GetTransform` → `LL_GetTransform_safed` to match upstream. Teardown (SetRenderable(true)/RemoveCamEffector/release) verified at lines 511–519 |
| `ai/monsters/bloodsucker/bloodsucker_vampire_execute_inline.h` + `_vampire_inline.h` | vertex/melee/face-target checks, `input_external_handler_installed`, `VERIFY(actor)`, install/release, HUD | All checks survive, restructured actor-vs-proxy; `VERIFY(actor)` subsumed by the `is_actor` branch whose cast is checked |
| `ai/monsters/poltergeist/poltergeist.cpp` | 30-line detection-level model | Rewritten per-observer (host + each peer) in `3029e05a5`; all math/effects reappear |
| `ai/monsters/poltergeist/poltergeist_telekinesis.cpp` | distance gate, quest-item exclusion, head trace, fire_time | Retargeted `Actor()` → `EnemyMan.get_enemy()` in `150863434`/`6c6721c50`; all guards survive |
| `ai/monsters/burer/burer.cpp` | `if (!pA) return` gravi-particle guards | Became `if (pA) {...} else if (xrr_is_player_dummy...)`; null-safety kept (`17f7d3036`) |
| `ai/monsters/burer/burer_state_attack_tele_inline.h` | `IsQuestItem()` exclusion | Still first OR-clause; joined by session-gated artefact exclusion |
| `ai/monsters/pseudodog/psy_dog.cpp` | phantom VERIFY/register/setVisible/destroy_me | Survive in non-mirror `else`; destroy_me condition kept + peer-dummy case |
| `ai/monsters/basemonster/base_monster.cpp` | `update_pos_by_grouping_behaviour()`, `control().update_frame()` | Re-added one line below inside mirror-suppression gates |
| `ai/monsters/control_animation_base*.cpp` | `m_state_attack` guards, `SelectVelocities()` | Extended with `m_override_animation`/`xrr_mirror_anim` conditions only (`f91c15cdf`) |
| `ai/monsters/control_rotation_jump.cpp` | `VERIFY(ctrl_data_dir)`, 4× `notify(eventRotationJumpEnd)` | Wrapped in `notify_end()` (still notifies + broadcasts); VERIFY→commented null-check for mirrors (`41b3dbb68`) |
| `ai/monsters/control_threaten.cpp` | subscribe/notify FSM wiring | Relocated host-path + `notify_end()` relay (`91336fd82`) |
| `ai/monsters/monster_enemy_manager.cpp` | CCustomMonster visibility fallback | Present below a new `xrr_is_player_dummy` early-return |
| `CustomMonster.cpp` | Remote()/Local() gating, trajectory code | `f47e6f3ec` mirror NET-deque work, message documents each gate; trajectory code intact |
| `enemy_manager.cpp` | `smart_cast<CActor>` enemy checks | Extended with `xrr_is_player_dummy` OR-clauses |
| `NET_Queue.h` | `void import` / `E.import(P)` | The shipped bounds-guard rework (`17577c849`, tested T1–T14): import returns bool + corrupt-packet guard |
| `PHDestroyable.cpp` | `if (IsGameTypeSingle())` | Extended `&& !peer_skip_debris` with full comment; solo path unchanged |
| `Inventory.cpp` | `if (OnServer())` | Strengthened to `OnServer() && H_Parent()` (`36c399cc7`, peer trader-UI CTD fix) |
| `ActorInput.cpp` | `PHCaptureObject` + `bCaptured` | In else-branch of `xrr_corpse_drag_capture` interception |
| `Actor_Network.cpp` | `set_money(pTA->m_dwMoney, false)` | Rewritten `if (get_money() == 0) set_money(...)` with comment (starting-money fix) |
| `Artefact.cpp` | `SetVisible(false)` | Inside `if (!xrr_is_remote_reveal(...))` (artifact-reveal sync) |
| `ai/trader/ai_trader.cpp` | `UpdateInventoryOwner(dt)` | Gated `!xrr_is_mirror_npc` (`b8fbdf529`) |
| `script_game_object_inventory_owner.cpp` | GE_TRADE_SELL/BUY event gen | Args hoisted into locals for trade-sync hooks; events unchanged |
| `GameObject.cpp` | `if (!g_dedicated_server)` | Extended with mirror/dummy predicates, commented |
| `HangingLamp.cpp` | `TurnOff()` on death | Present, reformatted + `xrr_on_destroyable_destroyed` broadcast |
| `Explosive.cpp/.h` | impulse guard, `private: Explode()` | `0029a4e34` destroyable sync: Explode() made public for bridge hook; guard refactored, kept |
| `map_location.cpp` | offline-visibility guards | Null-guard `m_owner_se_object &&` added with `// xrRazom` comment; guards intact |
| `object_handler.cpp` / `stalker_animation_torso.cpp` | strapped_mode planner logic | `d4961a5c2` mirror branch; vanilla path byte-identical |
| `Level_network_messages.cpp` | M_LOAD_GAME saved_name block | Rewrapped to add M_RELOAD_GAME + `xrr_on_host_save_load` |
| `MainMenu.cpp` | `Device.Pause("mm_activate1")`, flActive/seqFrame guards | All present, wrapped in session-active guards (the shipped menu-join double-Add CTD fix) |
| `relation_registry_actions.cpp` | FIGHT_HELP Action + team-mate logic | `50870bdd1` generalized actor → actor-or-proxy |
| `ParticlesPlayer.cpp` | `VERIFY(m_self_object)` | `f32d720af0`: VERIFY → if-return **plus** SEH wrapper + ps null-check (strictly more defensive) |
| `Weapon.cpp` | `VERIFY(V)` | `9a008ec94`: became `if (!V \|\| !V->LL_Bones()) return;` (stronger) |
| `script_game_object2.cpp` | `if (m) sa->PlayCycle(...)` | Braced block + mirror anim replication; null check kept |

### 3b. Whitespace / diff-noise false positives

`x_ray.cpp` (mutex block fully intact — trailing-space trim only; CreateMutex/CloseHandle
verified present at both sites), `Weapon.h` (all 18 `Set_PDM_*` setters present — trailing
space after `float val)` trimmed; `git diff -w` empty), `Missile.cpp`
(`m_pPhysicsShell->Activate` present — trailing-space), `Actor.cpp` (SetSVPActive /
removeFPCam trailing-space; tip_text check extended intentionally),
`ai_stalker_fire.cpp`, `control_manager_custom.cpp`, `WeaponMagazined.cpp` (`case eFire:`)
— same pattern. Plus pure comment/encoding losses in ShootingObject.cpp,
actor_communication.cpp, inventory_owner_info.cpp (debug Msg dump), GamePersistent.cpp,
stalker_animation_script.cpp, UIActorMenuDeadBodySearch.cpp, mezz_stringbuffer.cpp.

### 3c. Documented build-flag change

`3rd party/luajit-2/src/msvcbuild.bat`: `/GL` + `/LTCG` removed by `828255463`
("fix: remove /GL and /LTCG from LuaJIT msvcbuild to fix LTCG toolchain mismatch") —
intentional, message states intent.

## 4. Merge-commit self-review (the second failure mode)

`git show --cc 86d2113c7 -- src/` → **28 files** with hunks differing from both parents.
All inspected; the resolutions are coherent and consistently *keep* upstream MT constructs
while layering xrRazom on top:

- `device.cpp`: upstream's `secondary_tasks.wait()` / thread model kept (old
  `mt_csEnter`-based secondary thread correctly dropped with upstream).
- `HUDManager.cpp`: upstream's `xrCriticalSectionGuard guard(&ui_lock)` around
  `pUIGame->Render()` kept.
- `ai_stalker.cpp`: upstream's removal of the `mtObjectHandler` seqParallel path in favor
  of direct `update_object_handler()` kept.
- `stalker_animation_manager.h`: upstream `xr_delegate` migration kept alongside our
  mirror fields.
- `controller_psy_hit.cpp`: resolution picked upstream's `LL_GetTransform_safed` inside
  our proxy-branch rewrite — the *opposite* of the archetype (safety kept, not dropped).
- Remaining files: include/vcxproj plumbing, PROF_EVENT additions, particle API
  (`Particles::Details`) adaptation of our own new files. Nothing suspicious.

**One cosmetic artifact:** `map_location.cpp` — the resolution left a redundant
`if (!m_owner_se_object) return;` *inside* a branch already guarded by
`m_owner_se_object &&` in its condition. Dead code, harmless; remove opportunistically
next time the file is touched (no dedicated fix needed).

## 5. Behavior-drift findings (non-safety)

None that aren't intentional, attributed xrRazom work. Specifically checked and cleared:
the demonized fixes in controller_psy_hit (eye-bone target, psy-immunity camera disable
staying disabled), the poltergeist detection model, monster control FSM notifications,
trade/inventory Lua event visibility, and the MainMenu pause path. Flag-only note: the
LuaJIT `/LTCG` removal (§3c) changes luajit codegen vs upstream — intentional, but worth
remembering if a luajit-perf question ever comes up.

## 6. Coverage statement

- **Files in scope:** 161 (of 316 raw `src/` diffs; excluded: `src/xrGame/xrRazom/**`,
  project files, `3rd party/**` except luabind + luajit-2, docs).
- **Files with any lost (`-`-side, non-blank) lines:** 72. The other 89 differ by pure
  additions (xrRazom injections) — out of scope by definition.
- **Candidates individually verified:** 46 (42 by sonnet workflow agents, 3 manually after
  agent output-format failures, 1 — luajit flags — manually). Every keyword hit and every
  lost hunk ≥2 substantive lines is covered; sub-2-line remainders were read directly in
  the extraction dump and are comment/whitespace/encoding noise.
- **Merge-commit conflict resolutions inspected:** 28/28.
- **Not covered:** luabind/luajit *content* changes appear only in the merge-commit
  first-parent diff (upstream modernization we took wholesale — no `-`-side loss vs
  THEIRS, so nothing to sweep); the initial haiku triage pass was discarded as unreliable
  and replaced by the deterministic extraction, so no file's disposition rests on it.
- **Caveat:** OURS is the *committed* state (`e9d07c0ab`). Uncommitted working-tree
  changes (think-rate instrumentation in CustomMonster/ai_stalker, the restored
  creationGuard lines, doc files) were read where relevant but are not themselves swept.

## 7. Conclusion

The dx10ResourceManager_Scripting.cpp creationGuard deletion appears to be a **one-off**,
not the visible instance of a systemic class. The pattern that produced it — rewriting an
engine file from a non-MT reference copy — does not recur anywhere else in the
THEIRS→OURS delta: every other divergence is either an attributed, gated xrRazom rewrite
that preserves the vanilla/upstream path, a strictly-stronger defensive replacement, or
whitespace noise. No restoration diffs are proposed because nothing needs restoring.

## 8. POST-MORTEM (2026-07-07): audit-category gap analysis
> **CORRECTION (same day):** the CalculateBones LOD cited below as the first category-(b)
> instance was RETRACTED — the whole block is dead code (`OPTIMIZE_CALCULATE_BONES` is
> commented out in device.h:25, on our branch and upstream alike). So category (b) has
> **zero confirmed instances** so far; the LSVM guard (category a) remains the only
> confirmed dirty-merge bite. The category-(b) gap and the process rule below still
> stand conceptually — and this correction adds a THIRD audit failure mode to guard
> against: **flagging code without verifying it is compiled in and enabled** (#ifdefs,
> project defines, cvar defaults, actually-reached). Doc-105 carries the follow-up.

The peer-far NPC dullness root cause (doc-100 §9.8 — `OPTIMIZE_CALCULATE_BONES` in
SkeletonRigid.cpp freezing bone matrices for objects the HOST camera doesn't look at)
shipped **through** this audit unflagged. That is not a failure of §1–§7's execution —
it is a boundary of the question asked. This sweep audited exactly one failure
category:

- **Category (a) — merge losses:** upstream constructs OUR commits deleted and the
  merge silently kept deleted (the LSVM archetype). Direction: THEIRS→OURS `-` lines.
  §7's "no further losses" conclusion REMAINS VALID — the bones LOD was not lost, it
  was **faithfully adopted**. (§4 even looked straight at this family —
  `LL_GetTransform_safed` in controller_psy_hit — and correctly judged the merge kept
  upstream. Under category (a)'s criterion, keeping upstream IS the pass condition.)

- **Category (b) — adopted upstream features whose SINGLE-VIEWER ASSUMPTION co-op
  invalidates** — was never anyone's audit question. The bones LOD is correct
  single-player engineering ("bones nobody sees don't matter"); it becomes wrong only
  in composition with a second player the camera doesn't follow. No textual or
  merge-mechanics review can flag it; it requires reading upstream FEATURES against
  the co-op invariant "there are viewers other than the host camera / actors other
  than db.actor" (the doc-104 three-class model).

The M2 smoke tests could not catch it either: the symptom needs peer>~250 m separation
plus close observation of AI quality — outside every test scenario run at merge time.

**Trust statement:** category (a) is swept and clean (this doc). Category (b) has now
produced its first confirmed instance and has NEVER been swept. Scoping grep
(BASE→THEIRS `+` lines matching
`vCameraPosition|CalcSSA|GetPerceivedDist|ViewBase|listener_position|OPTIMIZE_CALCULATE|IK_CALC`):
**~63 added lines across ~25–30 files**, the majority in pure render-output code
(rain, sun, glow, scissor, dsgraph — host-screen-only by construction, no AI/game
state feeds from them). The suspect subset = sites whose computed state is CONSUMED by
game logic: SkeletonRigid/SkeletonCustom (bones — FOUND, fixed), EngineThreading.cpp
(bones pre-warm + SoundEvent_Dispatch placement), CharacterPhysicsSupport/IKLimbs
(IK — cosmetic unless something reads foot bones), device.h GetPerceivedDist/CalcSSA
consumers outside render, Rain.cpp (ambient only). A category-(b) sweep = classify
that subset + the modded-exes feature-cvar list (`r__optimize_*`, `ik_*`, `mt_*`,
sound distance-delay) for game-state consumers. Small, enumerable, one session.

**Process rule going forward:** every future upstream merge gets BOTH audits — (a)
loss sweep (this doc's §1 method) AND (b) single-viewer-assumption review of adopted
features (doc-104 rubric: camera / actor-singleton / actor-type classes) — plus the
far-peer AI-quality scenario (peer 400 m+, watch an NPC fight) added to the post-merge
co-op test matrix, since silent behavior degradation produces no crash for
crash-triage to catch.
