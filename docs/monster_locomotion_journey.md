# Monster locomotion sync — iteration journey

## Why this doc

We spent ~4 sessions iterating on co-op mirror animation for monsters (pseudodogs
first, generalizable to all `CBaseMonster` derivatives). The space is bigger
than the originally-reported "180-turn freeze" — it touches the entire vanilla
animation pipeline, the override-vs-state-driven sync architecture, and
ownership of `eControlAnimation` capture across coms. This file records the
path so future-us doesn't re-derive the same wrong turns.

Companion to [`physics_push_sync_journey.md`](physics_push_sync_journey.md).

## The fundamental problem

Mirror NPCs on peers are full `CAI_Stalker` / `CBaseMonster` entities spawned
locally, with the `xrr_mirror_anim=true` flag suppressing local AI ownership of
animation decisions. The host's animation choices need to be reproduced on the
mirror.

Two architectural options:

| Approach | Pros | Cons |
| --- | --- | --- |
| **Stream the resolved output**: host sends `cur_anim` enum each tick, peer forces it via `set_override_animation` | Visually exact when network keeps up; trivial wire format | Sticky on mirrors (override-clear gated by mirror flag); one-shot anims park on final frame; bypasses vanilla `CheckReplacedAnim` / `SetTurnAnimation` / `SelectVelocities` |
| **Stream the inputs**: host sends `m_tAction`, `m_bRunTurnLeft/Right`, turn intent; peer feeds these to vanilla `SelectAnimation` | Vanilla pipeline runs naturally; blends transition properly; same anim durations as host | Requires solving every vanilla input dependency (path, yaw_target, enemy) since mirror has none of those |

We started with (1), hit a freeze, and migrated to (2). The journey is mostly
about what (2) needs to actually work.

## The fundamental asymmetry

Host has: AI, path builder, enemy memory, real velocity, real `yaw_target`,
captures of `eControlAnimation` by jump/attack/sequencer coms.

Mirror has: a synced position+yaw, the same monster class with its anim
storage, and whatever fields we sync. **It does not have AI, path, or enemy.**
Anything vanilla reads from those subsystems will return garbage on a mirror
unless we synthesise it or sidestep it.

This drove most of the later iterations.

## Iteration timeline

### 1. Original (pre-refactor) — override-based

`extract_monster_state` sampled `vtier = (u8)m->anim().GetCurAnim()` and
`apply_monster_locomotion` did `bm->anim().set_override_animation(anim)`.

**Symptoms reported by user**:
- Pseudodog "fast 180 turn" leaves the dog frozen on the final frame of the
  turn anim for a noticeable window before transitioning to run.
- Long-term: occasional perma-stuck poses on mirrors.

**Root cause**: one-shot anims (turn anims with `StopAtEnd=true` in OMF) hit
final frame and parked. The override stuck, so when host transitioned to a new
anim the peer briefly held the previous turn's end pose. The `eventAnimationEnd
→ select_animation(true)` auto-restart that vanilla uses to loop one-shots was
defeated by the override-on-mirror semantics.

### 2. State-driven refactor — v1

[Initial plan](../C:/Users/riabk/.claude/plans/plan-and-implement-mutants-memoized-hejlsberg.md)
captured the design. Implemented:

- **Wire format**: monster `vtier` byte repurposed as `[3:0] m_tAction | [5:4] turn_state | [6] stand_turn_right | [7] reserved`.
- **Host extract** (`xrr_ai_broadcast.cpp::extract_monster_state`): pack action + turn state.
- **Peer apply** (`xrr_mirror_apply.cpp::apply_monster_locomotion`): write `m_tAction`, `m_bRunTurnLeft/Right`, drop the `set_override_animation` call.
- **Engine touch 1**: `xrr_force_clear_override_animation` helper in `control_animation_base_update.cpp` bypassing the `xrr_mirror_anim` guard. Called from locomotion apply to clear stale overrides left by the old code path.
- **Engine touch 2**: `post_fsm_update` (`base_monster_think.cpp:62`) early-out on mirrors so vanilla's `m_bRunTurnLeft = m_bRunTurnRight = false` reset doesn't erase our synced flags between apply ticks.

**Result**: arc-run-turn (`eAnimRunTurnLeft/Right`) head-tilt anims fired
correctly. Stand-180 freeze still present. **New symptom**: monster "sliding"
— moves but feet don't animate in sync with motion.

### 3. Stand-turn mirror-aware + SelectVelocities skip — v2

Stand-turn freeze caused by my own oversight: `bm->SetTurnAnimation(!sr)` from
apply got stomped one tick later when vanilla `SelectAnimation` re-ran
`set_motion(m_tMotions[m_tAction].anim)` and then vanilla's `SetTurnAnimation`
read stale `yaw_target` from a direction subsystem the mirror doesn't populate.

Sliding feel caused by `SelectVelocities` now running on mirrors (was skipped
when override was set under v1's old code). It calls
`move().set_velocity(anim_vel.linear)` based on the anim, but the mirror's
position is driven by NET deque interp — velocity and position drives don't
agree, step manager misphases foot-plants.

Fixed both:
- **Engine touch 3**: new `u8 xrr_turn_sync` field on `CBaseMonster`, written by `apply_monster_locomotion` (0=none, 1=left, 2=right).
- **Engine touch 4**: `CControlAnimationBase::SetTurnAnimation()` gains a mirror branch at top — if `xrr_mirror_anim`, read `xrr_turn_sync` and call `m_object->SetTurnAnimation(turn_left)` accordingly, returning. Re-asserts each `SelectAnimation` pass, same persistence model as `m_bRunTurnLeft/Right`.
- **Engine touch 5**: `SelectVelocities` guard at `control_animation_base_update.cpp:232` now `&& !m_object->xrr_mirror_anim`.
- **Engine touch 6**: `ProcessScripts` (`base_monster_script.cpp:476`) defensive `xrr_mirror_anim` early-out so its `m_bRunTurnLeft/Right` reset can't run on mirrors.

**Result**: sliding gone. Run-arc head-tilt clean. Stand-180 still buggy, plus
**new perma-freeze** — pseudodog gets stuck completely after some attack
sequences.

### 4. Resolved action via `GetActionFromPath` — v3

Major bug discovered: `m_tAction` is only the *baseline* action, set by
script-driven setters (`base_monster_script.cpp:145-366`) and a handful of
inline state headers. For a normal chasing dog, **`m_tAction` stays at
`ACT_STAND_IDLE` the entire pursuit** — the actual running action comes from
`GetActionFromPath()` reading path velocity. My broadcast was sampling
`m_tAction` directly, so the peer was always told "dog is standing idle" even
when host was running it.

This single bug explained:
- Persistent stand-pose freeze (peer plays StandIdle while host runs)
- Missing run-arc head-tilt (CheckReplacedAnim swaps `eAnimRun → eAnimRunTurnLeft`, and peer's motion was `eAnimStandIdle`, never `eAnimRun`)

Fix: mirror vanilla `SelectAnimation`'s resolution logic in extract:
```cpp
EAction act = m->anim().m_tAction;
if (m->control().path_builder().is_moving_on_path() && m->path().enabled())
    act = m->anim().GetActionFromPath();
```

- **Engine touch 7**: `GetActionFromPath()` moved from `protected` to `public` in `control_animation_base.h`.

**Result**: persistent freeze gone. Stand-180 freeze still present but shorter.
"Run-slow-180-turn then run" still produces brief transient freeze in the
transition window.

### 5. Always-run locomotion — v4

Logs traced the residual freeze to `apply_monster_flags`'s early-return cascade
during jumps/abilities. When `apply_monster_jump` returned true (FLAG_MONSTER_JUMP
set on host) or `apply_monster_ability` returned true (any non-NONE ability),
`apply_monster_locomotion` was skipped — so `m_tAction`, `m_bRunTurnLeft/Right`,
`xrr_turn_sync` went stale. Pseudodog attack-spam (each attack triggers
`eControlJump`) keeps the mirror in jump-FSM territory almost constantly →
locomotion fields frozen in whatever state they had before the first attack →
"frozen in turn pose" because that turn was active when attacks started.

Restructured `apply_monster_flags`:
- Removed early-returns from jump/ability paths.
- `apply_monster_locomotion` always runs.
- Added `clear_override` boolean parameter — only true when no ability is active. Override stays sticky during abilities (Burer shield etc. still work).

**Result**: locomotion fields stay fresh during jumps. **But new regression**:
the rotation jump ability (`MA_ROTATION_JUMP_L/R`, played via `IKinematicsAnimated::PlayCycle("stand_jump_right_0")`) now gets immediately clobbered by the next frame's `SelectAnimation` starting a fresh blend for the synced `m_tAction`. Pseudodog "fast deceleration + 90° turn" becomes "regular turn in place" on peer. Visual fidelity loss but no freeze.

### 6. Jump FSM disabled + diagnostic capture — v5 (current)

Despite v4's locomotion-state fix, perma-freeze returned. Added focused
diagnostics:
- `[xrRazom][mirror-upd]` heartbeat every ~60 frames per mirror in `update()`
- `[xrRazom][turn-NOOP]` fires when `xrr_turn_sync != 0` but `SetCurAnim` didn't move motion
- `[xrRazom][select-anim]` every ~30 frames per mirror inside `select_animation()` lowercase, including `ctrl_data` pointer value

**Smoking gun** in peer log:
```
[xrRazom][select-anim] id=34643 frame=7224 motion=4 anim_end=0
    ctrl_data=0000000000000000 m_state_atk=0 override=-1
```

`ctrl_data` is **NULL**. `m_man->data(this, ControlCom::eControlAnimation)`
returns the slot data only if `this` is the current captured owner. When some
other com captures `eControlAnimation` (and never releases on mirror —
investigation pending), `data()` returns NULL and `select_animation()`
early-returns at `control_animation_base.cpp:206` before calling `LL_PlayCycle`.
Our `SetCurAnim` writes `cur_anim_info.motion` fine, but the actual visible
blend is never restarted. Dog parks on whatever blend was last actually played.

Workaround applied: `XRR_MIRROR_DISABLE_JUMP_FSM = true` toggle in
`control_animation_base_update.cpp` short-circuits our custom 6-phase jump FSM
entirely. With it off, no com captures `eControlAnimation` on the mirror,
`ctrl_data` is always non-null, locomotion sync works cleanly, no freeze.

**Cost**: mirrors don't play jump anims during host attacks. Pseudodog's
rotation-jump-driven dynamic moves render as plain turns on peer.

### 7. Vanilla `CControlJump` on mirror — v6 (shipped 2026-05-26, commit `fe7178a2`)

Research agent unblocked the v5 deadlock by correcting the capture-leak diagnosis: `CBaseMonster::shedule_Update` and `UpdateCL` already skip `control().update_schedule/frame()` on mirrors, so AI coms cannot fire there. The capture leak was self-inflicted — the custom FSM was writing `ctrl_data->global.set_motion()` through a slot the FSM itself never captured. **Going through the proper capture/activate chain eliminates the whole class of failure.**

Architecture: instead of imitating jump phases, run vanilla `CControlJump` directly on the mirror with three surgical short-circuits.

- `CControlJump::activate()` short-circuits when `m_data.mirror_entry_cur != 0xFF` — skips `start_jump`'s path-builder/physics/target work; just seeds the anim state machine and calls `select_next_anim_state()`. Engine fires `eventAnimationEnd` from the kinematics callback, advancing prepare→glide automatically.
- `on_event(eventAnimationStart)` `xrr_mirror_anim` guard skips the physics `Jump()` impulse (would launch mirror through geometry relative to NET-interpolated position).
- `grounding()` mirror short-circuit + host-side broadcast hook.
- `stop()` host-side broadcast hook for every termination path.

Wire: three reliable messages.

- `MONSTER_JUMP_BEGIN = 0x76` — `(u16 host_id, u8 entry_state)` where entry_state is the **pre-call** `(cur, prev)` of `EStateAnimJump`. Cached in `CControlJump::m_xrr_entry_cur/prev` written in `start_jump` right before `select_next_anim_state` — post-call values would skip the prepare motion (e.g. snork's windup).
- `MONSTER_JUMP_GROUND = 0x77` — host's `CControlJump::grounding()` chokepoint. Replaces the `FLAG_MONSTER_JUMP_GROUND` bit on `ALIFE_NPC_STATE_BULK` which was unreliable + distance-throttled and frequently missed the sub-second ground window.
- `MONSTER_JUMP_END = 0x78` — host's `CControlJump::stop()` chokepoint. Catches the termination paths that bypass `grounding()` (velocity bounce while airborne, ePrepareSkip with no glide, ground motion invalid). Without this the mirror parks in the glide loop indefinitely.

Mirror activation goes through `CControlManagerCustom::mirror_jump(u8 cur, u8 prev)` (sibling to vanilla `jump()`, bypasses `check_start_conditions`/`GetScriptControl`). Uses `m_man->capture(eControlJump) + activate(eControlJump)` — so the existing `on_start_control(eControlJump)` → `eventJumpEnd` subscription chain handles cleanup automatically. No new release plumbing needed.

**4 bug-fix iterations during testing** (lessons captured below):

1. Used `xrr_resolve_host_id` to resolve the mirror — wrong! That helper is for items / world-objects (`xrr_mirror_map`). NPC mirrors live in `MirrorRegistry`, resolved via `mgr->mirrors().client_id(host_id)` (same as `ALIFE_NPC_STATE_BULK`).
2. Wire shipped **post-call** entry state. Broadcast tick samples `jc->get_anim_state_*()` after `start_jump` ran and `select_next_anim_state` already advanced. Snork: pre-call `(Prepare=0, None=4)` → wire `0x04` (windup); post-call `(Glide=2, Prepare=0)` → wire `0x20` (skipped windup). Fixed by caching pre-call state in `start_jump`.
3. `FLAG_MONSTER_JUMP_GROUND` rising edge missed entirely for half of test jumps — host's ground state completed within ONE broadcast skip window. Added the reliable `MONSTER_JUMP_GROUND` signal.
4. Even with reliable ground signal, perma-glide on terminations that bypass `grounding()` — velocity bounce while airborne fires `stop()` directly. Added reliable `MONSTER_JUMP_END` from `stop()` chokepoint.

Tested: snork + pseudodog with 0 freezes across multiple jump cycles through all four termination paths. Deleted: XRR_JP_* 6-phase FSM block (control_animation_base_update.cpp:128-253), `XRR_MIRROR_DISABLE_JUMP_FSM` toggle, `xrr_mirror_jump/_t/_ground_seen` fields on `CBaseMonster`.

### 8. Vanilla `CControlRotationJump` on mirror — v7 (shipped 2026-05-26, commit `41b3dbb6`)

Same playbook applied to the original "180-turn freeze" from iteration 1 — finally fixed cleanly by the engine-driven architecture. Single-pass implementation, first-try success, no bug-fix iterations (playbook was now established).

- Two reliable messages: `MONSTER_ROTATION_JUMP_BEGIN = 0x79` `(u16 host_id, u8 flags)` where flags pack `right_side|eStopAtOnce|eRotateOnce`, and `MONSTER_ROTATION_JUMP_END = 0x7A` `(u16 host_id)`.
- `CControlRotationJump` has no `stop()` chokepoint — it fires `notify(eventRotationJumpEnd, 0)` directly at 4 sites. Added a `notify_end()` helper that wraps the notify + sends `MONSTER_ROTATION_JUMP_END` (mirror-gated to avoid loopback). Replaced all 4 inline sites with the helper.
- `CControlRotationJump::activate()` mirror short-circuit skips EnemyMan deref + path_stop/move_stop + build_path_line.
- `on_event(eventAnimationEnd)` mirror branch writes `anim_run_*s` motion directly instead of `build_line_second`'s path-build work.
- Rising-edge detection on `xrr_action == eControlRotationJump` via new `AiSentState::last_xrr_action u8` field — no FLAG_ byte expansion needed. Handles chain transitions (Jump→RotationJump in one tick) correctly because comparison is against the *value*.
- Deleted: `MA_ROTATION_JUMP_L/R` direct-PlayCycle cases in `apply_monster_ability` + mapping in `derive_monster_ability`. Enum entries retained but unused.

Tested in-game: full decel-turn animation plays on peer mirror, locomotion doesn't clobber, mirror returns to normal locomotion cleanly.

### 9. Vanilla `CControllerPsyHit` on mirror — v8 (shipped 2026-05-26, commit `7a34b669`)

Same playbook applied to the controller's 4-stage psy attack. Twist: `CControllerPsyHit` is **not** in `CControlManagerCustom` — it lives on `CController` directly, registered at the `eComCustom1` slot (`controller.cpp:72`) and accessed as `controller->m_psy_hit`. So the mirror-side activation method goes on the com itself (`CControllerPsyHit::mirror_activate()`) rather than on com_man.

- Two reliable messages: `MONSTER_PSY_HIT_BEGIN = 0x7B` `(u16 host_id)` (no params — the 4-stage `psy_attack_0..3` progression is internal to the com via `eventAnimationEnd`) and `MONSTER_PSY_HIT_END = 0x7C` `(u16 host_id)`.
- **Engine touch**: `CControl_Manager::activate()` gate extended to set `xrr_action` for `eComCustom1` (was only tracking `[eControlJump..eControlMeleeJump]` 3rd-level range). Without this, psy-hit activation was invisible to the broadcast tick.
- `CControllerPsyHit::activate()` mirror short-circuit skips path/move stop, `ctrl_dir` target-angle (needs `m_target`), and `set_sound_state(ePrepare)`. Just seeds `m_current_index = 0` + plays `psy_attack_0` + sets `xrr_ability = MA_CONTROLLER_PSY_0`.
- `on_event(eventAnimationEnd)` mirror branch advances `m_current_index` + plays next stage but skips the host-side `death_glide_start/hit/death_glide_end` calls (those touch Actor()/camera/weapon-block/damage; actor-side damage flows separately via `MONSTER_ABILITY_EFFECT 0x32`).
- `deactivate()` is the single chokepoint — called for both natural 4-stage completion AND every early-exit path (`on_event` overflow, `on_death`, `on_target_relcase`, `check_conditions_final`). One bridge call at the top, mirror-gated; skips `m_blocked` weapon-unblock + proxy ability-effect on mirror.

Stripped: the existing `MA_CONTROLLER_PSY_0..3` PlayCycle cases in `apply_monster_ability`. Also stripped: the noisy `[xrRazom][ctrl-mgr] ACTIVATE/DEACTIVATE` `Msg()` lines that lived alongside `xrr_action` gating since 2026-05-02 (fired per com activate/deactivate × all monsters → log file bloat → slow shutdown). Plus per-frame `[xrRazom][monster-apply]` (flipped `XRR_TRACE_MONSTER_APPLY` to false) and `[xrRazom][select-anim]` (deleted the diagnostic block entirely).

### 10. Attack-on-run override-poll — v9 (shipped 2026-05-26, commit `66fd9e07`)

The pivot iteration. User reported "boar/bloodsucker attack-while-chasing not replicating on peer." Spent the first ~30 minutes implementing the full vanilla-on-mirror playbook for `CControlRunAttack` (mirror_run_attack delegate, BEGIN/END wire messages, notify_end chokepoint, short-circuited activate). **Then the diagnostic logs revealed `CControlRunAttack::activate()` literally never fires** — its `check_start_conditions` are too strict (enemy faced within 30°, exact run-speed match, distance band, cooldown). The vanilla refactor was correct but pointed at dead code.

The actual driver is `CStateMonsterAttackOnRun::update_attack()` ([monster_state_attack_on_run_inline.h:553](src/xrGame/ai/monsters/states/monster_state_attack_on_run_inline.h#L553)) firing `set_override_animation(eAnimAttackOnRun{L|R})`. Different engine path entirely (state machine → override animation, not com → captured slot).

Reverted the `CControlRunAttack` refactor in full (engine surgery, com_man wrapper, bridge + enum + dispatch + broadcast + peer handlers all gone). Replaced with the **override-poll sister pattern** — same shape as the long-standing `MA_THREATEN_ANIM` (`cur_anim == eAnimThreaten`) check:

- `xrr_ai_flags.h` — `MA_ATTACK_ON_RUN_L = 0x12`, `MA_ATTACK_ON_RUN_R = 0x13`.
- `derive_monster_ability` — poll `get_override_animation()` for `eAnimAttackOnRunLeft/Right`, return new MA values.
- `apply_monster_ability` — `set_override_animation(eAnimAttackOnRun{Left|Right})`. Same wire as MA_CHIMERA_THREATEN-family.
- `MA_RUN_ATTACK` mapping in `derive_monster_ability` + PlayCycle case in `apply_monster_ability` removed (both dead code, would conflict with override path).

**Also fixed**: `m_tAction == ACT_ATTACK` was being clobbered by `GetActionFromPath()` in `extract_monster_state` whenever the monster was moving on a path. `CStateMonsterAttackMelee::execute` calls `set_action(ACT_ATTACK)` → `m_tAction = ACT_ATTACK` briefly mid-chase; the vanilla path-sampler overwrote it with `ACT_RUN/ACT_WALK` so peer never saw the swing. Tiny tweak: prefer `ACT_ATTACK` when present, fall back to path-derived action otherwise. Preserves chase locomotion + makes melee state visible.

### 11. Vanilla `CControlThreaten` on mirror + snork bonus fix — v10 (shipped 2026-05-26, commit `91336fd8`)

Diagnostic-first this time per v9's lesson: dropped a `Msg` in `CControlThreaten::activate()` before doing the refactor. Pseudogigant test showed 7 activations in one session (vs zero for `CControlRunAttack`). Vanilla-on-mirror is correct here — proceeded with the full refactor.

- Two reliable messages: `MONSTER_THREATEN_BEGIN = 0x7D` `(u16 host_id)` (no params — peer pulls per-monster `m_threaten_anim`/`m_threaten_time` from its own com_man, populated by each monster init's `set_threaten_data()`) and `MONSTER_THREATEN_END = 0x7E` `(u16 host_id)`.
- `CControlThreaten::activate()` mirror short-circuit skips path/move stop, `ctrl_dir` EnemyMan deref, and `add_anim_event` (which would re-fire `on_threaten_execute` on the mirror — host-only damage/sound side effects).
- `on_event(eventAnimationEnd)` → `notify_end()` chokepoint replacing the inline `m_man->notify(eventThreatenEnd, 0)` site.
- `CControlManagerCustom::mirror_threaten()` copies `m_threaten_anim`/`m_threaten_time` into the data struct + sets `mirror_entry_flags = 1`.

**Bonus fix**: the old `MA_GIGANT_STOMP` apply hardcoded `PlayCycle("stand_kick_0")` — pseudogigant-specific. **Silently broken for snork** (snork's threaten anim is `stand_threaten_0`; PlayCycle no-op on the wrong motion ID). The vanilla com automatically pulls each monster's own `m_threaten_anim`, so snork now plays its growl on peer correctly. Pseudogigant stomp damage + sound flow via `on_threaten_execute` on host + standard NPC sound replication (no ad-hoc peer playback needed — also stripped the old `sound_threaten_start` create+play from the deleted apply case).

Stripped: `MA_GIGANT_STOMP` PlayCycle case + ad-hoc sound playback in `apply_monster_ability`; `xrr_action == eControlThreaten → MA_GIGANT_STOMP` mapping in `derive_monster_ability`. Enum value retained for wire-format backward compat but no longer emitted or consumed.

### 12. Task 4 skipped + `MA_CHIMERA_THREATEN` rename — v11 (shipped 2026-05-26)

Task 4 was originally framed as "implement `CControlMeleeJump` vanilla-on-mirror sync for chimera/bloodsucker close-range pounce." Investigation showed the com is **doubly dead**:

- `add_ability(eControlMeleeJump)` — only [dog.cpp:35](src/xrGame/ai/monsters/dog/dog.cpp#L35), **commented out**.
- `add_melee_jump_data("...", "...")` — only [dog.cpp:219,221](src/xrGame/ai/monsters/dog/dog.cpp#L219), **also commented out** (so `m_data.anim_ls/anim_rs` would be invalid MotionIDs even if it fired).
- No `eAnimMeleeJump` EMotionAnim exists in the engine.

Visible close-range chimera/bloodsucker lunge animation is already covered by iteration 10's `MA_ATTACK_ON_RUN_L/R` (state machine `CStateMonsterAttackOnRun` is what fires when monster faces enemy at close range). Skipped Task 4 — added a `NOTE (xrRazom)` comment block to `control_melee_jump.h` documenting the dead state and how to revive it if a future content patch enables the dog config.

Also renamed `MA_CHIMERA_THREATEN` → `MA_THREATEN_ANIM` (`xrr_ai_flags.h`, `xrr_ai_broadcast.cpp`, `xrr_mirror_apply.cpp`). The old name was misleading — chimera doesn't trigger it (its `SetCurAnim(eAnimThreaten)` is commented out). Active consumers are bloodsucker/dog/pseudodog/flesh direct `SetCurAnim(eAnimThreaten)` paths. Pure rename, no semantic change.

## Current state (post-iteration 12)

### Code
- State-driven locomotion sync (action + turn flags + turn intent via `xrr_turn_sync`).
- `m_tAction == ACT_ATTACK` wins over `GetActionFromPath()` (catches `CStateMonsterAttackMelee` swings on chasing monsters).
- Mirror-aware `SetTurnAnimation` reads `xrr_turn_sync`.
- `SelectVelocities` skipped on mirrors.
- `post_fsm_update` and `ProcessScripts` guarded against mirror state stomping.
- `GetActionFromPath` sampled at broadcast time (public).
- Apply always reaches locomotion (no early-returns).
- Override-clear gated on `!in_ability`.
- **Vanilla `CControlJump` runs on mirror** via `CControlManagerCustom::mirror_jump`, driven by reliable BEGIN/GROUND/END messages.
- **Vanilla `CControlRotationJump` runs on mirror** via `CControlManagerCustom::mirror_rotation_jump`, driven by reliable BEGIN/END messages.
- **Vanilla `CControllerPsyHit` runs on mirror** via `CControllerPsyHit::mirror_activate`, driven by reliable BEGIN/END messages. `CControl_Manager::activate` gate extended to track `eComCustom1` (psy_hit slot) on `xrr_action`.
- **Vanilla `CControlThreaten` runs on mirror** via `CControlManagerCustom::mirror_threaten`, driven by reliable BEGIN/END messages. Per-monster animation correctness (snork: `stand_threaten_0`, pseudogigant: `stand_kick_0`) via mirror's own `m_threaten_anim`.
- **`MA_ATTACK_ON_RUN_L/R` override-poll** catches `CStateMonsterAttackOnRun::set_override_animation(eAnimAttackOnRun{L|R})` — same sister pattern as the long-standing `MA_THREATEN_ANIM` `cur_anim == eAnimThreaten` poll. Override-clear automatic via locomotion `clear_override` pipeline.
- **`MA_CHIMERA_THREATEN` renamed to `MA_THREATEN_ANIM`** — name was misleading; active consumers are bloodsucker/dog/pseudodog/flesh direct `SetCurAnim(eAnimThreaten)`.
- **`CControlMeleeJump` documented dead** — no monster registers `add_ability(eControlMeleeJump)` or `add_melee_jump_data()`; no `eAnimMeleeJump` exists. The close-range melee animation is delivered by `MA_ATTACK_ON_RUN_L/R` instead.

### Diagnostics (still enabled, low-volume)

- `XRR_TRACE_MONSTER_LOCO` (host broadcast)
- `XRR_TRACE_MONSTER_APPLY` (peer apply — useful for ts/ability transitions)
- `[xrRazom][turn-NOOP]` detector inside `SetTurnAnimation`

Stripped: per-jump diagnostics (`[xrr][jump-send/recv/act]`, `[xrr][mirror_jump]`, `[xrr][anim-end]`), the `XRR_MIRROR_DISABLE_JUMP_FSM` toggle, the `XRR_TRACE_MIRROR_UPDATE` heartbeat, the `[xrRazom][select-anim]` tracer.

### Engine files now touched (cumulative)

- `basemonster/base_monster.h` / `_startup.cpp` / `_think.cpp` / `_script.cpp` — `xrr_turn_sync` field + mirror early-outs.
- `control_animation_base.h` / `_base_update.cpp` / `_animation.cpp` — public `GetActionFromPath`, mirror branch in `SetTurnAnimation`, `SelectVelocities` mirror guard, force-clear helper. (XRR_JP_* FSM block deleted in iteration 7.)
- `control_jump.h` / `.cpp` — `SControlJumpData::mirror_entry_cur/prev` sentinel, `m_xrr_entry_cur/prev` pre-call cache, mirror short-circuit in `activate()`, `xrr_mirror_anim` guards in `on_event` + `update_frame`, public `grounding()`, host-side broadcast hooks in `grounding()` + `stop()`.
- `control_rotation_jump.h` / `.cpp` — `SControlRotationJumpData::mirror_entry_flags` sentinel, mirror short-circuit in `activate()` + `on_event`, public `notify_end()` helper consolidating 4 notify sites.
- `control_manager_custom.h` / `.cpp` — `mirror_jump()`, `mirror_rotation_jump()`, `get_rotation_jump_control()`.

### xrRazom files

- `xrr_net_rpc.h` / `.cpp` — nine new `XrrMsgType` entries (`0x76-0x7E`) + dispatch.
- `xrr_engine_bridge.h` — five new send declarations.
- `xrr_ai_broadcast.cpp` / `.h` — rising-edge dispatcher for four BEGIN messages (jump, rotation-jump, psy-hit, threaten); override-poll detection for `MA_ATTACK_ON_RUN_L/R`; `m_tAction == ACT_ATTACK` prioritization; `AiSentState::last_xrr_action` field; `MA_GIGANT_STOMP`/`MA_RUN_ATTACK`/`MA_ROTATION_JUMP_L/R` mappings removed.
- `xrr_mirror_apply.cpp` — nine new handlers (jump-begin/ground/end, rot-jump-begin/end, psy-hit-begin/end, threaten-begin/end); `apply_monster_jump` reduced to one-liner; `MA_CONTROLLER_PSY_0..3` / `MA_RUN_ATTACK` / `MA_ROTATION_JUMP_L/R` / `MA_GIGANT_STOMP` PlayCycle cases removed; `MA_ATTACK_ON_RUN_L/R` apply cases added; `MA_THREATEN_ANIM` (renamed) retained.
- `xrr_ai_flags.h` — `MA_ATTACK_ON_RUN_L/R = 0x12/0x13`; `MA_CHIMERA_THREATEN → MA_THREATEN_ANIM` rename. Retired enum values retained for wire-format backward compat.

## Open issues

1. **1-frame visual stutter** between prepare blend ending and glide motion starting on the mirror. Vanilla host masks this with physics flight; mirror has NET-interpolated position so the gap shows as brief still pose. Perceptual, would need subframe blending to truly eliminate.

2. **Snork threaten not user-verified yet** — fix is mechanically guaranteed (same code path as pseudogigant, the mirror just picks up snork's `m_threaten_anim` value `stand_threaten_0` instead of pseudogigant's `stand_kick_0`). Confirm next time snork is encountered in-game.

3. **`CControlMeleeJump` dead-code state documented but not removed** — Conservative call: kept the com class + allocation as-is so future content patches that re-enable the dog config (or add `add_ability(eControlMeleeJump)` to another monster) can wire in via the established vanilla-on-mirror playbook directly. Comment block in `control_melee_jump.h` explains the state.

## Lessons (in order of bite)

1. **The override-based sync hid more than it solved.** Streaming the resolved output looked simpler but bypassed every input-validation pass vanilla does. Streaming inputs is more code but matches vanilla semantics — same blends, durations, transitions.

2. **`m_tAction` is a baseline, not the truth.** Always sample what vanilla `SelectAnimation` actually uses — `GetActionFromPath` on the host. We lost a session to this.

3. **Early-returns in apply cascades silently strand state.** "Skip the rest because we already handled this" works for visible-anim handlers (jump FSM, ability) but breaks downstream data writers. Default to "always run, gate the side effects" instead.

4. **Diagnostics earn their keep.** Three hypotheses (mirror not updating, SetCurAnim no-op, ctrl_data null) all looked equally likely from static reading. One log line resolved it. Add diagnostics earlier next time.

5. **Mirrors are not host monsters with the AI stub'd out.** They lack path, enemy, yaw_target, direction subsystem state. Every vanilla function that reads those returns garbage. When porting vanilla behavior to mirrors, ask first: "what inputs does this function actually consume, and which of them does the mirror have?"

6. **Vanilla coms ARE the replication primitive.** Iteration 7's key insight: don't imitate `CControlJump`'s state machine with our own FSM — activate vanilla `CControlJump` itself on the mirror with surgical short-circuits. The engine's existing capture/release plumbing, `eventAnimationEnd` advance, and `on_release` cleanup all work for free. The custom FSM tried to imitate this and silently failed via a self-inflicted capture-confusion race that took 3 sessions to even understand.

7. **Reliable signals beat unreliable bulk for sub-second events.** The `FLAG_MONSTER_JUMP_GROUND` bit on `ALIFE_NPC_STATE_BULK` (unreliable + distance-throttled) missed the ground window entirely in half of test jumps — host's ground state completed within one broadcast skip. Any event with a sub-second host-side window needs a dedicated reliable RPC, not a bit on the per-tick bulk.

8. **Single termination chokepoint > distributed notify sites.** `CControlRotationJump` had 4 inline `m_man->notify(eventRotationJumpEnd, 0)` sites — easy to broadcast from one, miss the other three. Wrapping in a `notify_end()` helper made the wire-send hook trivially correct.

9. **Use the right mirror-resolution helper.** `xrr_resolve_host_id` is for items / world-objects (backed by `xrr_mirror_map`). NPC mirrors are in a separate registry, resolved via `mgr->mirrors().client_id(host_id)` (same path as `ALIFE_NPC_STATE_BULK` apply). Wrong helper = silent no-op.

10. **Sample pre-call state for replication, not post-call.** When mirroring a state machine that mutates+advances in `start_jump`/equivalent, the broadcast tick fires after the state already advanced. The replicated value is the **resolved post-advance state** unless you cache the pre-call values explicitly. We caught this in jump refactor bug #2 (snork shipped post-call → mirror skipped windup).

11. **Verify the com actually fires on host before refactoring it.** Iteration 10 burned ~30 minutes of vanilla-on-mirror plumbing for `CControlRunAttack` (full BEGIN/END wire, chokepoint, sentinel, delegate) before a one-line diagnostic at `activate()` revealed the com never runs in vanilla — `check_start_conditions` is too strict. Drop a `Msg` in the com's `activate()` BEFORE writing the plumbing. Cheap insurance.

12. **`CControlXxx` is not the only animation primitive.** Some monster animations are driven by state machines (`CStateMonsterAttackOnRun`, `CStateMonsterAttackMelee`) calling `set_override_animation` or `set_action(ACT_ATTACK)` directly — never through a control com. For those, the `MA_xxx` override-poll pattern (matching the long-standing `MA_THREATEN_ANIM` `cur_anim == eAnimThreaten` check) is the right tool, not vanilla-on-mirror. Decision tree:
    - Com's `activate()` fires in practice → vanilla-on-mirror refactor (jump / rotation-jump / psy-hit / threaten).
    - Com doesn't fire, animation comes from state-machine override → MA_xxx override-poll (attack-on-run).
    - Animation comes from state-machine `set_action` → host already sends `m_tAction` in vtier, just make sure it survives the `GetActionFromPath` clobber (the iter-10 tweak).

13. **The `slot` byte in AI_FLAGS is the existing override-poll channel.** Burer shield, anti-aim, controller psy (legacy), bloodsucker vampire, threaten, attack-on-run — all polled host-side and broadcast as 1 byte. Zero bandwidth cost (rides existing delta mask). Use this for any "host plays animation X, peer replicates" case where there's no obvious chokepoint event.

14. **Names rot when the underlying mechanism shifts.** `MA_CHIMERA_THREATEN` actually serves bloodsucker/dog/pseudodog/flesh because chimera's `SetCurAnim(eAnimThreaten)` was commented out at some point. Rename when the mechanism changes — future-you reading "chimera" will follow the wrong lead.
