# Ledger: docs/audits/xrr_pr26_review_findings.md

Package P, cluster 2. Target `docs/guides/player_sync.md`, sections "The channels" (`PLAYER_STATE`),
"Movement and interpolation" and Known gaps. `PA` = `src/xrGame/xrRazom/player/xrr_peer_avatar.cpp`;
`PS` = `src/xrGame/xrRazom/player/xrr_player_sync.cpp`; `TR` = `src/xrGame/xrRazom/net/xrr_transport.cpp`.

## 1. Verdict

**HISTORY.** A review of PR 26 (CrPr blend window, `PLAYER_STATE` loss armor, `xrr_net_sim`). Every
finding is fixed, moot or a recorded won't-fix; one small diagnostic residue (#9) stays open. The
guide already describes the as-built mechanism (pinned window, `AI_FLAGS` every tick, `xrr_net_sim`)
— nothing to fold beyond two one-liners and one decision.

Per finding, checked against the tree:

| # | Finding | State now | Evidence |
|---|---|---|---|
| 1 | Adaptive `net_cl_interpolation 0` mixes all avatars into one window | **fixed** | `CXrrPeerAvatar::apply_player_state` (`PA`) pins `SetInterpolationSteps(iCeil(0.1/fixed_step))` when `g_cl_lvInterp == 0`; `CLevel::SetInterpolationSteps` has a body (`Level.cpp`) |
| 2 | First `UpdateDeltaUpd` seeds the delta with time since level start | **moot** | `CLevel::UpdateDeltaUpd` unchanged (still unseeded), but its output is consumed only by the adaptive branch, which the pin overwrites every packet |
| 3 | `xrr_net_sim` prints requested, not applied values | **fixed** | `xrr_net_sim_cmd` (`TR`) reads back through `netsim_read_i32` / `netsim_read_float` (`GetConfigValue`, −1 = not reported); aggregated `Set*` result warns "transport rejected one or more values" |
| 4 | Linger fulls re-arm CrPr physics per stop edge | **moot** | the change-linger tail was removed (761a80059: the unconditional pose mask made it unreachable); no `change_linger` in `PS` |
| 5 | Loss armor resends more than needed | **superseded** | linger gone; `AI_FLAGS` is now re-stated on every packet by design (`PS`, "Always re-stated (7 B) so a dropped movement edge heals") — the guide states the 7-byte cost |
| 6 | Unclamped lag overflows the RTT print | **fixed** | two-sided `clamp(lag, 0, 100000)`, `clamp(rtime, 0, 10000)` in `xrr_net_sim_cmd` |
| 7 | Heartbeat pauses the linger drain | **moot** | linger gone (as #4) |
| 8 | `off` duplicates the sscanf defaults | **fixed** | `"off"` skips the parse and falls through with the defaults to the single clamp + apply path |
| 9 | Interp diagnostic static persists across sessions | **open (minor)** | `s_logged_steps` in `apply_player_state` is a function static, never reset; a rejoin in the same process whose window matches logs nothing |
| 10 | `std::min/max` chains instead of `clamp()` | **fixed** | xrCore `clamp()` in `xrr_net_sim_cmd` |

## 2. Facts to fold

- Pinned window under adaptive interpolation; `SetInterpolationSteps` given a body. **[in-guide:
  Movement and interpolation]** (item 2).
- `UpdateDeltaUpd` fed from `apply_player_state` because vanilla's `M_CL_UPDATE` call sites
  (`Level_network_messages.cpp`) are gated on `OnClient()`, which is false on every xrRazom machine (each
  runs a local server). **[in-guide]** for "the RPC path bypasses that handler"; the `OnClient()`
  reason is **[missing]** (one clause; the general fact is in `engine/alife-objects-ids.md`).
- `AI_FLAGS` every tick (7 B). **[in-guide: The channels]**.
- `xrr_net_sim` prints the values read back from the transport, −1 where the transport does not
  report one, and warns when a `Set` is rejected; lag is clamped to 0..100000 ms and reorder time to
  0..10000 ms. **[missing]** (one line under "Testing under bad networks"; it is the honest answer to the
  guide's "whether the Steam transport honours it is not verified": the status line shows it).
- `xrr_net_sim` is a raw, non-persisted console command (`CCC_XrrNetSim`, `console_commands.cpp`), not
  an `xrr_settings.h` cvar. **[missing]** (decision, below).

## 3. Decisions worth keeping

- **`xrr_net_sim` is never persisted:** a raw debug command like `CCC_XrrSpikeMove` /
  `CCC_XrrWoundedDebug`; fake lag surviving a restart would be worse. Not in the guide.
- (Already in guide) "Do not remove the pin."

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| #9 `[avatar-interp]` line deduped by a process-lifetime static: a same-process rejoin with the same window logs nothing | yes (`s_logged_steps`, `apply_player_state`) | — | guide "Log lines" caveat (half a sentence) or drop as cosmetic |
| #2 `CLevel::UpdateDeltaUpd` first-call seed | vanilla, unreachable for avatars after #1 | — | drop |
| #4 / #5 / #7 | moot (linger removed) | — | drop |

## 5. Contradictions (prefix PR)

- **PR11 audit vs tree on the loss armor.** Audit: loss armor = `mask |= AI_FLAGS` per packet while
  dirty + `change_linger` full-snapshot tail (3 resends). Code: no linger (`PS`), `AI_FLAGS` always.
  Settled: the audit describes a removed mechanism (761a80059); the guide already describes the current
  one. Not a regression.

## 6. In-game test status (verbatim-ish)

- "Resolutions (2026-08-16, uncommitted on `feat/player-netcode`)" — all fixes since merged
  (0cfd591ab "pin the interp window in adaptive mode, drain linger on heartbeat").
- Guide's own Decisions: ladder facing "Tested, accepted"; nothing in this audit claims an in-game run.
- Question for the user: has anyone played with `net_cl_interpolation 0` and two or more peers since
  the pin (the `[avatar-interp] lvInterpSteps=10` line should hold)? Yes/no; low priority.

## 7. Drop list

- The whole audit body: finder angles, repro steps, fix options, line numbers.
- "Checked and ruled out" list, except the `OnClient()` reason and the netsim-not-persisted decision.
- Commit list of the PR.

## 8. Code findings

(a) Wrong code comments:
- `PS`, comment above `derive_player_mstate`: "Both PLAYER_STATE writers must use this, or a joiner
  loses the high-bit extensions until a delta happens to carry AI_FLAGS." — every packet now carries
  `AI_FLAGS`, so "until a delta happens to carry AI_FLAGS" is stale; the rule (both writers use it)
  holds. Suggested: "Both PLAYER_STATE writers use this, so the join seed carries the high-bit
  extensions too."
- No doc-path citations found in `PA` / `PS` / `TR` for this topic.

(b) Suspected defects: none.

## 9. Stale claims in other docs

- `docs/README.md` audits row ("Code-review findings for PR 26 …") — removed at close-out.
- None found in other docs about the linger mechanism (grep `change_linger` / `linger` in `docs/`
  outside this audit returned only this file's topic and the guide's "eFire lingers" unrelated phrase).
