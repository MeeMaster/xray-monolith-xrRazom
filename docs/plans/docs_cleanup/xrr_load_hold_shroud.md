# Ledger: docs/designs/session/xrr_load_hold_shroud.md

Package S, targets `docs/guides/session_lifecycle.md` (the post-load hold as seen from the session) and
`docs/engine/threads-timing.md` "the peer's load screen outlives the load" (mechanism). `NM` =
`src/xrGame/xrRazom/net/xrr_net_manager.cpp`; engine paths relative to `src/xrGame/`.
Extra tags: **[in-engine-doc: <doc> <section>]** / **[missing-from-engine-doc]**; **(guide)** / **(engine)**
= which target the fact belongs in.

## 1. Verdict

**FOLD → `engine/threads-timing.md` (already nearly ABSORBED) + one paragraph and a link in
`session_lifecycle.md`.** Built in 3d05712c9 (2026-08-22, "fix(join): seal the peer player during the
load-screen hold"); later moved state into `XrrWorldEntry` (b4a39007f). The doc's own status line ("design
v3, awaiting sign-off. No code changed") is stale (ML6). `threads-timing.md` already states the hold, its
release condition, no timeout, the shroud's three effects, its two release points and the changer drop.
What the engine doc lacks is small (same-frame release, why per-tick, `g_god` untouched); what the guide
lacks is the hold itself — it never says the peer's "Press Any Key" waits for `JOIN_BULK_COMPLETE`.

## 2. Facts to fold

### The hold (engine, guide link)
- `CGamePersistent::game_loaded` (`GamePersistent.cpp`) returns at its first statement while
  `xrr_should_hold_load()` is true, leaving `m_intro_event` bound: the load image stays, no prompt
  sequencer is created, `FrameMove` keeps running. [in-engine-doc: threads-timing "the peer's load screen
  outlives the load"] / guide: [missing] — the guide has the *boot* hold (`CLevel::xrr_net_start_hold`)
  but not this one, and uses "load-screen hold" (Who starts a transition; log table) without defining it.
- `xrr_should_hold_load` (`mirror/xrr_mirror_registry.cpp`): false unless
  `xrr_world_entry().pending_world_sync()`; when `world_sync_ready()` (`NM`: `join_bulk_received() &&
  !m_mirrors.has_pending_spawns()`) it clears the flag and returns false. [in-engine-doc: threads-timing]
- Armed in `handle_load_level` (`net/xrr_rpc_join.cpp`) on each peer branch: fresh rejoin, pre-game boot,
  and the cross-level ChangeLevel **only after `lua_change_level` returned true** (a refused one never
  arms). Cleared by the release, by `XrrWorldEntry::reset_for_level` (`net/xrr_world_entry.h`, called
  from `XrrNetManager::reset_level_state`, `net/xrr_net_level_change.cpp`) and by `XrrWorldEntry::reset`
  at session end. [in-engine-doc: threads-timing] says "end_session clears it";
  the per-branch arming is [missing] (guide, one clause in the LOAD_LEVEL table's log lines — they already
  print "load-screen hold armed").
- No timeout; does not freeze `dwTimeGlobal`. [in-engine-doc: threads-timing]
- On a peer `on_loading_screen_dismissed` therefore fires only after release, so `scheduler_flush`
  spans the join bulk. [in-engine-doc: threads-timing "scheduler_flush"]

### The shroud (engine)
- `XrrNetManager::shroud_reconcile` (`NM`), called every `update` right after `dispatch_pending_join`,
  above the `game_live` gate: on a peer with `pending_world_sync()` it sets master volume 0
  (`::Sound->set_master_volume`), `g_bDisableAllInput = true`, `psActorFlags AF_GODMODE_RT`, and logs
  `hold shroud ON — input locked, god RT set, sound muted` on the edge (`XrrWorldEntry::shroud_on`);
  otherwise, if the shroud is on, `shroud_release("flag cleared")`. [in-engine-doc: threads-timing]
  (effects); the log line is [missing] (guide log table).
- **Re-asserted every tick, not once**, because `CRenderDevice` restores master volume to 1.0 when
  precache ends (`src/xrEngine/device.cpp`, the `dwPrecacheFrame` block) and a load-time script may call
  `show_indicators()`, which clears `AF_GODMODE_RT`. [missing-from-engine-doc] (engine)
- `shroud_release(reason)` (`NM`): idempotent on `shroud_on`; volume 1.0, `g_bDisableAllInput = false`,
  `AF_GODMODE_RT` cleared unconditionally (as `show_indicators()` does); logs `hold shroud OFF (<reason>)`.
  The user's `g_god` is `AF_GODMODE`, never touched. [in-engine-doc: threads-timing] (effects);
  `g_god` untouched + log line [missing-from-engine-doc].
- **Release points:** (1) `xrr_should_hold_load`'s ready branch calls `shroud_release("world ready")`
  inside the same `game_loaded()` call that then creates the prompt, so input is back on the prompt's
  frame; (2) `reset_session_flags` (from `end_session`) calls `shroud_release("session teardown")`,
  because `update` may never run again; (3) the per-tick reconcile catches any other clear.
  [in-engine-doc: threads-timing] says "when the hold clears or the session ends"; the same-frame detail
  is [missing-from-engine-doc] (one clause).
- Why input needed sealing: vanilla's prompt state always has a `CUISequencer` that `IR_Capture()`s
  (`ui/UIGameTutorial.cpp`); the hold suppresses the sequencer, so `CLevel` stayed the input receiver.
  The sequencer ignores `g_bDisableAllInput`, so the prompt works the frame the hold releases.
  [missing-from-engine-doc] (engine, the "why" in one sentence)
- `AF_GODMODE_RT` is vanilla's scripted-sequence invulnerability bit: `Actor.cpp` boots `psActorFlags`
  with it set, `CActorCondition::GodMode` (`ActorCondition.cpp`) tests `AF_GODMODE | AF_GODMODE_RT`.
  Not console-backed, so never persisted. [missing-from-engine-doc] (engine, optional)
- Host and solo never arm the flag; the reconcile tests `!m_is_host`. [missing] (guide: "peer only")

### Level-change guard (guide)
- `xrr_intercept_level_change` (`net/xrr_net_level_change.cpp`), peer-forward branch (inside
  `!host_directed_level_change()`): with `pending_world_sync()` it logs `! [xrRazom] PEER_LEVEL_REQUEST
  suppressed — load-screen hold active` and returns true (local transition aborted, nothing sent).
  Dropped, not deferred. [in-guide: Who starts a transition] / [in-engine-doc: threads-timing]; the log
  line is [missing] (guide log table).

### Neighbouring fact seen while checking (guide, source 3 territory)
- Other machines get a fade + `level.disable_input()` from `xrr_patch_common.script`
  `OnTransitionPending`, with a 15 s real-time backstop and `OnTransitionCancel` on a refusal. Recorded in
  the join-notify ledger.

## 3. Decisions worth keeping

None of these is stated in the guide or the engine doc.
- **No engine pause during the hold.** The release condition needs a running engine: the pump is
  `xrr_tick` from `CActor::UpdateCL`, `Device.Paused()` skips object updates, mirror spawns go through
  the live-frame spawn → online → `net_Spawn` pipeline and wait for `dwPrecacheFrame == 0`, and
  `CGamePersistent::CanBePaused` is already false with peers. A "pause all but the join machinery" would
  be a hand-rolled frame path. A running world also hands the player a caught-up world at the prompt.
  Target instead: the player is not an agent until the prompt. (engine doc or guide Decisions)
- **Shroud is derived state of `pending_world_sync`, not its own latch**: reconciled every tick, so it
  cannot outlive the flag by more than one tick; explicit release only where `update` may not run.
- **Mute via master volume, not `pause_emitters`**: emitters started during the hold would begin
  unpaused.
- **Changer contact during the hold is dropped, not deferred**: a queued request would fire a stale group
  transition at release; stepping back into the changer re-triggers.
- **Game time advancing during the hold is not a leak**: the peer's clock is host-authoritative
  (`TIME_SYNC`), so it converges, not drifts.

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed by the source | Home |
|---|---|---|---|
| Hold has no timeout: a stalled host keeps the peer on the load image (and shrouded) indefinitely | yes (no watchdog in `xrr_should_hold_load`) | — | guide known gaps (engine doc already says "no timeout") |
| Unconditional restore stomps a third party's `g_bDisableAllInput` / `AF_GODMODE_RT` / master volume at release | yes, by design | accepted trade-off | guide known gaps (accepted) or drop |
| The whole verification plan (6 steps) | — | design has no run record; README says `†` | ask user |

## 5. Contradictions

- **ML6 status.** Doc: "design v3, awaiting sign-off. No code changed." Code: built (3d05712c9). README:
  implemented †. Doc is stale.
- **ML7 "end_session's hold-state block calls `shroud_release()`".** Code: the call is in
  `XrrNetManager::reset_session_flags` (called from `end_session`), before `xrr_world_entry_reset()`.
  Same effect; doc anchor wrong. `m_shroud_on` is deliberately kept by `XrrWorldEntry::reset`, so the
  release must precede the reset — it does.
- **ML8 arming "on all three peer paths".** Doc: armed in `handle_load_level` on all three paths, with
  the OnLoadLevel-failure rollback leaving it clear. Code: the ChangeLevel branch arms only after
  `lua_change_level` returned true, so a refused ChangeLevel never arms at all (nothing to roll back).
  Code is consistent with the design's intent; the doc's mechanism is out of date.
- **ML9 location of state.** Doc: `m_pending_world_sync` on `XrrNetManager` (`xrr_net_manager.h:703`).
  Code: `XrrWorldEntry` (`net/xrr_world_entry.h`) via `xrr_world_entry()`. Stale anchors.

## 6. In-game test status (verbatim-ish)

- Header: "Status: design v3, awaiting sign-off. No code changed." (stale; no run recorded.)
- README row: "implemented †" (built, not tested in-game).
- Commit 3d05712c9 body: motivated by a tester who "shot a weapon mid-hold"; no verification stated.
- Verification plan steps 1–6 (input mash during hold; release completeness on normal, cross-level and
  host-save-load paths; restrictor guard log line; teardown mid-hold restores input/sound/vulnerability
  and menu music; damage immunity near a hazard or emission; solo sanity) — none recorded as run.
- Question for the user: since 2026-08-22, has a peer join been seen with input locked behind the load
  image and sound returning at the prompt (step 1–2)? Has the host quitting mid-hold (step 4) left the
  peer with working input/sound? If yes, the `†` drops.

## 7. Drop list

- Status block and the v1/v2/v3 revision narrative.
- Problem section's severity ranking (keep only the one-line "why input" fact).
- All line anchors (`GamePersistent.cpp:531/667/686`, `xrr_mirror_registry.cpp:472`,
  `xrr_rpc_join.cpp:436/464/527`, `xrr_net_level_change.cpp:88-93/272`, `xrr_net_manager.cpp:1796`,
  `xrr_net_manager.h:703`, `Actor.cpp:1132`, `xr_object_list.cpp:200`, `xrr_mirror_spawn.cpp:107`,
  `GamePersistent.cpp:998`, `level_script.cpp:587/609/701`, `device.cpp:117/133`,
  `SoundRender_CoreA.cpp:511`, `SoundRender_Emitter.cpp:43`, `console_commands.cpp:2815`,
  `xrr_patch_common.script:103`, `xrr_join_sync.cpp:447`, `xrr_net_manager_send.cpp:944`).
- "Process death mid-shroud leaves nothing behind" beyond "runtime-only state" (one clause, optional).
- Verification plan as a plan (unrun steps listed in §6).

## 8. Code findings

(a) Wrong code comments: none found. `GamePersistent.cpp` `game_loaded` comment ("Self-disarms when
ready → vanilla prompt path runs as normal") and the `NM` comments match the code.

(b) Suspected code defects: none found. One observation, not a defect: the shroud also mutes the peer's
own UI sounds on the load screen (master gain); intended.

## 9. Stale claims in other docs

- `docs/guides/session_lifecycle.md` "Who starts a transition" and the log table use "load-screen hold"
  for this post-load hold, while "Join" uses "boot hold" for `CLevel::xrr_net_start_hold`. Not wrong, but
  the guide never defines the former; the fold should name it once (it is in threads-timing.md).
- `docs/README.md` row 146: "Seal the peer player (input, god, level requests)" omits the mute; fine as a
  summary, and the row goes with the source.
