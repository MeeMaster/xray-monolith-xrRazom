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

## Current state (this commit)

### Code
- State-driven locomotion sync (action + turn flags + turn intent via `xrr_turn_sync`).
- Mirror-aware `SetTurnAnimation` reads `xrr_turn_sync`.
- `SelectVelocities` skipped on mirrors.
- `post_fsm_update` and `ProcessScripts` guarded against mirror state stomping.
- `GetActionFromPath` sampled at broadcast time (made public).
- Apply always reaches locomotion (no early-returns for jump/ability).
- Override-clear gated on `!in_ability`.
- Custom jump FSM disabled via `XRR_MIRROR_DISABLE_JUMP_FSM` toggle.

### Diagnostics (enabled, will be stripped before merge)
- `XRR_TRACE_MONSTER_LOCO = true` (host broadcast)
- `XRR_TRACE_MONSTER_APPLY = true` (peer apply)
- `XRR_TRACE_MIRROR_UPDATE = true` (mirror update heartbeat)
- `[xrRazom][turn-NOOP]` detector inside `SetTurnAnimation`
- `[xrRazom][select-anim]` tracer inside `select_animation()` lowercase

### Files touched (engine — 6 files, all minimal)
- `src/xrGame/ai/monsters/basemonster/base_monster.h` — `xrr_turn_sync` field
- `src/xrGame/ai/monsters/basemonster/base_monster_startup.cpp` — init field to 0
- `src/xrGame/ai/monsters/basemonster/base_monster_think.cpp` — `xrr_mirror_anim` early-out in `post_fsm_update`
- `src/xrGame/ai/monsters/basemonster/base_monster_script.cpp` — same early-out in `ProcessScripts`
- `src/xrGame/ai/monsters/control_animation_base.h` — public `GetActionFromPath`, new `xrr_clear_override_animation_force` method
- `src/xrGame/ai/monsters/control_animation_base.cpp` — `select-anim` diagnostic
- `src/xrGame/ai/monsters/control_animation_base_update.cpp` — force-clear impl, mirror branch in `SetTurnAnimation`, `SelectVelocities` mirror guard, jump-FSM disable toggle, mirror-update heartbeat, turn-NOOP detector

### Files touched (xrRazom)
- `src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp` — packed-vtier extract, `GetActionFromPath` sampling, host-side trace
- `src/xrGame/xrRazom/core/xrr_engine_bridge.h` — `xrr_force_clear_override_animation` declaration
- `src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp` — decoded apply, always-run locomotion, peer-side trace

## Open issues

1. **Lost dynamic jump anims on mirrors** — rotation-jump-based "fast decel + turn" and proper jump-attack visuals are gone because the FSM is disabled. Tactical fix is to lock `SelectAnimation` against clobbering ability cycles for the cycle's duration. Strategic fix needs the next item.

2. **`eControlAnimation` capture/release on mirrors not understood** — our custom FSM tries to write `ctrl_data->global.set_motion()` directly without going through the vanilla capture/release dance. Some other com captures the slot and never releases on the mirror (no AI to drive the release), leaving `data()` returning NULL for our class. Pending research agent investigation.

3. **No vanilla-style jump animation on peer** — host's `CControlJump` activation flow (`activate()` capturing `eControlAnimation` and orchestrating prepare→glide→ground) is the canonical way; we sidestepped it. Worth understanding whether we can drive vanilla `CControlJump::activate` from the mirror directly with synthesised inputs.

## Path forward

Spawn a research agent to:
1. Read `CControlJump`, `CControlRotationJump`, the control manager's capture/release, and our custom FSM.
2. Identify who's holding `eControlAnimation` captured on the mirror.
3. Recommend whether to fix the capture story (option A), drive vanilla `CControlJump` directly on mirrors (option B), or replace the FSM with cycle-lock-extended ability sync (option C).

Research prompt prepared in conversation — not yet executed. Branch this work.

## Lessons (in order of bite)

1. **The override-based sync hid more than it solved.** Streaming the resolved output looked simpler but bypassed every input-validation pass vanilla does. Streaming inputs is more code but matches vanilla semantics — same blends, durations, transitions.

2. **`m_tAction` is a baseline, not the truth.** Always sample what vanilla `SelectAnimation` actually uses — `GetActionFromPath` on the host. We lost a session to this.

3. **Early-returns in apply cascades silently strand state.** "Skip the rest because we already handled this" works for visible-anim handlers (jump FSM, ability) but breaks downstream data writers. Default to "always run, gate the side effects" instead.

4. **Diagnostics earn their keep.** Three hypotheses (mirror not updating, SetCurAnim no-op, ctrl_data null) all looked equally likely from static reading. One log line resolved it. Add diagnostics earlier next time.

5. **Mirrors are not host monsters with the AI stub'd out.** They lack path, enemy, yaw_target, direction subsystem state. Every vanilla function that reads those returns garbage. When porting vanilla behavior to mirrors, ask first: "what inputs does this function actually consume, and which of them does the mirror have?"
