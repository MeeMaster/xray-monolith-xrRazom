# Peer load-screen hold: sealing the player during the false hold

**Status: design v3, awaiting sign-off. No code changed.**
v1 (mute-only) treated the audible leak as the defect; wrong. v2 identified
the real defect — player agency during the hold. v3 per review: god flag is a
committed component, sound is demoted to minor, and the release guarantee is
specified explicitly.

## Problem

While a peer sits in the extended load-screen hold (no "Press Any Key" prompt
until the host's join bulk + mirror spawns land), its world is fully live
behind the load image and the player is a live agent in it, ranked by
severity:

1. **Input agency.** In vanilla, the prompt state always has a `CUISequencer`
   that does `IR_Capture()` (`UIGameTutorial.cpp:182`) — every key goes to the
   sequencer, not the game. Our hold suppresses the sequencer's creation but
   leaves `CLevel` as the current input receiver, so movement/fire input flows
   straight to the actor for the whole hold. This is the root of "I managed to
   shoot".
2. **Outbound gameplay triggers.** A peer-side level-changer contact (walked
   into, or spawned inside/near one) routes `CALifeUpdateManager::change_level`
   → `xrr_intercept_level_change` → `send_peer_level_request`
   (`xrr_net_level_change.cpp:88-93`) — a group-transition request fired at the
   host while this peer is still joining the previous one.
3. **Actor exposure.** The blind actor can be hurt (anomaly at the spawn spot,
   emission tick) with no ability to react — made strictly worse once input is
   locked.
4. **Audio** (minor). The world is audible behind the load image.

What is **not** a leak: game time advancing. Peer time is host-authoritative
(`TIME_SYNC` — seeded per-join in `xrr_join_sync.cpp:447`, periodic resync in
`xrr_net_manager_send.cpp:944`), and the host's clock never pauses during a
peer's join — the peer's clock running during the hold is convergence toward
the host, not drift. Likewise passive scheme/condition ticking behind the load
image is vanilla's own prompt-state behaviour; with leaks 1–3 sealed the actor
is a passive object like any NPC: peer natives are blocked from going online
(`xrr_peer_blocks_online`), and all content is host-authoritative.

## How the hold works (verified in-tree)

- `CGamePersistent::game_loaded()` is bound to `m_intro_event` at
  `dwPrecacheFrame == 5` (`GamePersistent.cpp:667`) and invoked every frame
  from `CGamePersistent::OnFrame` (`GamePersistent.cpp:686`).
- The hold is the early return at `GamePersistent.cpp:531`: while
  `xrr_should_hold_load()` is true, the prompt sequencer is never created and
  the load image stays up, while FrameMove keeps ticking so the bulk applies.
- `xrr_should_hold_load()` (`xrr_mirror_registry.cpp:472`) holds while
  `m_pending_world_sync` is armed; releases (self-disarming) once
  `world_sync_ready()` = `JOIN_BULK_COMPLETE` received **and** the mirror
  spawn queue has drained (`xrr_net_manager.h:703`).
- `m_pending_world_sync` is armed in `handle_load_level` on all three peer
  paths (`xrr_rpc_join.cpp:436/464/527`); cleared by the release, by
  `reset_level_state` (`xrr_net_level_change.cpp:272`, immediately re-armed by
  the LOAD_LEVEL that triggered it — except the OnLoadLevel-failure rollback,
  where it stays clear), and by session teardown (`xrr_net_manager.cpp:1796`).

## Why a true engine pause stays rejected

The hold's release condition can only be satisfied by a running engine:

1. The RPC pump is `xrr_tick` from `CActor::UpdateCL` (`Actor.cpp:1132`);
   `Device.Paused()` skips all object updates (`xr_object_list.cpp:200`) — a
   paused peer never processes `JOIN_BULK_COMPLETE`.
2. Mirror materialisation is a live-frame pipeline: drain inside
   `XrrNetManager::update` → peer's own alife `spawn_item` → switch-online →
   M_SPAWN game event → `CLevel::ProcessGameEvents` → client `net_Spawn`.
3. Mirrors need real rendered frames — the drain waits for
   `Device.dwPrecacheFrame == 0` (`xrr_mirror_spawn.cpp:107`) because objects
   onlined without rendering never register with the renderer.
4. The engine already fences pause out of co-op (`CanBePaused()` false with
   active peers, `GamePersistent.cpp:998`; `OnAppActivate/Deactivate` skip
   pause-toggling in sessions).

A "pause everything except the join machinery" means force-driving alife, the
spawn queue, object onlining and the pump underneath `Device.Paused()` — a
parallel hand-rolled frame path (the architectural-mismatch smell). And the
ticking world is what hands the player a *caught-up* world at the prompt —
mirrors already at the host's current positions — instead of unpausing seconds
behind and eating the correction.

So the design target is not "stop the world"; it is **"the player does not
exist as an agent until the prompt appears"** — the property vanilla's
sequencer gives the prompt state, extended backward over our hold.

## Design: the hold shroud

One peer-side derived state ("shroud") with four effects, asserted while
`m_pending_world_sync` is armed and released on its falling edge.

### 1. Input lock

Set `g_bDisableAllInput = true` (the flag behind `level.disable_input()`,
`level_script.cpp:701`, checked by every `CLevel::IR_*` handler in
`Level_input.cpp`). This is the same idiom the transition seam already applies
to the *other* machines (`xrr_patch_common.script:103` — fade + input lock
until their LOAD_LEVEL lands); the transitioning peer itself is the one
machine that never got the treatment.

The prompt is immune by construction: `CUISequencer` captures its own input
receiver (`IR_Capture()`, `UIGameTutorial.cpp:182`) and its
`IR_OnKeyboardPress` never consults `g_bDisableAllInput` — so even the frame
where the hold releases and the prompt spawns needs no ordering care.

### 2. Level-change request guard

In `xrr_intercept_level_change`'s peer-forward branch
(`xrr_net_level_change.cpp:88`), **inside** the existing
`!host_directed_level_change()` condition (so the host-directed transition the
hold belongs to passes untouched):

- if `pending_world_sync()` → log loudly, do **not** send
  `PEER_LEVEL_REQUEST`, return true (abort the local transition).

This is the single chokepoint for the whole class — walked-into changers,
spawn-inside-restrictor, script `change_level_now`, dialog accepts — all route
through `CALifeUpdateManager::change_level`. Drop (not defer) is correct: a
mid-join peer has no legitimate transition intent; if the player is genuinely
standing in a changer after release, stepping out and back in re-triggers it.

### 3. God flag

Set `psActorFlags.set(AF_GODMODE_RT, TRUE)` while shrouded, clear at release.
`AF_GODMODE_RT` is vanilla's own scripted-sequence invulnerability channel —
`hide_indicators()`/`show_indicators()` set/clear it around cutscenes
(`level_script.cpp:587/609`), `GodMode()` tests it alongside the user's
`g_god` bit (`ActorCondition.cpp:29`), and the actor even *boots* with it set
(`Actor.cpp:117` default flags) until game-start scripts hand control over.
The shroud is semantically the same state — "the game is not yet the
player's" — so setting RT over the window and clearing it at release is the
vanilla mechanism, not a new one. The user's `AF_GODMODE` (`g_god`) is never
touched. Per-tick re-assert (below) also absorbs any load-time script calling
`show_indicators()` mid-shroud; the unconditional clear at release matches
what `show_indicators()` itself would do at the hand-over moment.

### 4. Sound mute (minor)

Extend vanilla's own precache mute across the hold: the engine holds master
volume at 0 during precache and restores 1.0 at its end (`device.cpp:117/133`;
`set_master_volume` = `alListenerf(AL_GAIN, f)`, `SoundRender_CoreA.cpp:511` —
silences existing *and* future emitters). Our audible window is exactly
`[precache end → hold release]`; the shroud keeps gain at 0 over it. Kept
because it is two lines inside the same assert/release pair.
(`pause_emitters` rejected: emitters started during the hold begin unpaused,
`SoundRender_Emitter.cpp:43`.)

## Release guarantee

The user-facing invariant: **the moment the peer is allowed to advance, every
shroud effect is gone.** Enforced by construction, not by hoping each exit
path remembers:

- **The shroud is derived state, not an independent latch.** A single
  `shroud_reconcile()` runs every `XrrNetManager::update` tick (peer side):
  `m_pending_world_sync` set → assert all four effects; clear while the shroud
  latch is on → `shroud_release()`. There is no code path that can leave the
  shroud on while the flag is off for longer than one tick, because the same
  pump that applies the join bulk is the one reconciling the shroud.
- `shroud_release()` is idempotent: gain 1.0, `g_bDisableAllInput = false`,
  `AF_GODMODE_RT` cleared, latch off.
- **Normal release, same frame:** `xrr_should_hold_load()`'s ready branch
  (where it already self-disarms) calls `shroud_release()` directly — this
  runs *inside* the `game_loaded()` call that then proceeds to create the
  prompt, so the peer reaches "Press Any Key" with input, damage and sound
  already restored in that very frame, not a tick later.
- **Rollback paths** (OnLoadLevel failure leaves the flag cleared without a
  re-arm): caught by the per-tick reconcile — release within one tick of the
  world continuing.
- **Session teardown** (host death / disconnect mid-hold): `update()` may
  never run again for this session, so `end_session`'s hold-state block
  (`xrr_net_manager.cpp:1796`) calls `shroud_release()` explicitly — the peer
  lands on the prompt or the main menu with input, sound and vulnerability
  restored. This is the silent-dead-menu / stuck-input regression guard.
- **`reset_level_state` needs no release call:** mid-transition the clear is
  immediately followed by a re-arm; the not-re-armed case is the rollback
  path, caught by reconcile.
- **Process death mid-shroud leaves nothing behind:** all three effects are
  runtime-only state — `g_bDisableAllInput` is a plain global,
  `AF_GODMODE_RT` is not console-backed (only `g_god`/`AF_GODMODE` is,
  `console_commands.cpp:2815`) so it is never persisted, and the AL listener
  gain resets with the process.
- The shroud engages at LOAD_LEVEL arrival — a beat before the old world
  tears down. The departing world going dark/locked early matches the fade
  treatment the other machines already get from the transition seam.
- A hold that never completes (host alive but stalled) keeps the shroud up as
  long as the load screen is up — the shroud tracks the hold by construction
  and adds no new stuck state beyond what the hold itself already has. If a
  hold watchdog is ever added, the shroud inherits it for free via the flag.

**Vanilla behaviour untouched:** solo / host / no session — the flag is never
armed, the reconcile never asserts, zero new code on any vanilla path. Known
trade-off of stomping the shared `g_bDisableAllInput` / `AF_GODMODE_RT` on
release: unconditional restore is the established idiom (the transition seam's
timeout and `show_indicators()` do the same), and during the shroud no script
path can legitimately hold them under us — the player has no agency to
trigger one.

## Verification plan

Two-instance run, host + peer:

1. Fresh join: during the hold, mash movement/fire — no shots, no movement in
   the host's view of the avatar, no sound; prompt appears, keypress works.
2. **Release completeness, normal path:** immediately after dismissing the
   prompt — walk (input), take a hit or stand in a campfire (god flag off,
   damage registers with `g_god` off), sounds audible. Repeat for the
   cross-level transition and the host save-load (fresh-rejoin) paths.
3. Restrictor guard: transition the peer via a changer whose exit is near the
   reciprocal changer; peer log shows the new drop line during the hold, host
   log shows no `Received PEER_LEVEL_REQUEST` in the peer's join window.
   After release, walking into a changer normally still sends the request.
4. **Release completeness, teardown path:** host quits while the peer is
   mid-hold — peer lands (prompt or menu) with input, sound and vulnerability
   restored; menu music audible.
5. Damage immunity during the hold: arrange a spawn near a hazard (or trigger
   an emission on the host mid-join) — peer health untouched until release.
6. Solo sanity: single-player load on the same build — no xrr log lines,
   prompt timing, audio and damage behaviour byte-for-byte vanilla; `g_god`
   console toggle unaffected.
