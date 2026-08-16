# PR #26 code-review findings — feat/player-netcode

Review of https://github.com/Riabkov/xray-monolith-xrRazom/pull/26 (branch
`feat/player-netcode` vs `develop`), run 2026-08-16 at high effort
(8 finder angles → dedup → verify). Commits under review:

- `bbd1cb3c0` fix(avatars): restore the CrPr interpolation blend window
  (`CLevel::UpdateDeltaUpd` made public, fed from
  `CXrrPeerAvatar::apply_player_state`)
- `af163140c` feat(debug): `xrr_net_sim` console command — GNS
  network-condition simulator
- `0b1220f50` fix(avatars): loss armor for the PLAYER_STATE delta stream
  (`mask |= AI_FLAGS` per packet + `change_linger` full-snapshot tail)

Overall verdict: nothing wrong on the **default config path** — the CrPr fix,
loss armor, and netsim command all check out as designed; conventions/CLAUDE.md
and altitude angles came back clean. The correctness findings cluster on the
non-default `net_cl_interpolation 0` adaptive branch, plus one cross-commit
interaction and dev-tool reliability items.

Verdicts: **CONFIRMED** = constructible from the code as written.
**PLAUSIBLE** = depends on realistic runtime state (concrete scenario given).

---

## Resolutions (2026-08-16, uncommitted on `feat/player-netcode`)

- **#1 FIXED** — co-op pins the default fixed window when `net_cl_interpolation`
  is 0 (`SetInterpolationSteps(iCeil(0.1/fixed_step))` after the UpdateDeltaUpd
  feed; the declared-but-undefined `CLevel::SetInterpolationSteps` got its
  one-line body). `>0` and `<0` behave vanilla.
- **#2 FIXED via #1** — the huge first-call delta is only consumed by the
  adaptive branch, which co-op no longer uses; the pin overwrites its output
  every packet. No engine-side seed change needed.
- **#3 FIXED** — status line now reads every value back via `GetConfigValue`
  (-1 = transport did not report); aggregated `Set*` return check warns on
  rejection. Shadow globals deleted.
- **#4 DEFERRED** — 3 stop-edge CrPr re-arms × ≤10 frozen-world character
  steps is µs-scale; the finding itself gates on measurement. Revisit with
  rs_stats numbers if avatar count or step cap grows.
- **#5 DEFERRED (won't-fix for now)** — per reviewer's own framing: trim only
  if the armor's byte budget ever matters (~120 B/s per sender today).
- **#6 FIXED** — two-sided clamp, lag ≤ 100 000 ms, reorder_ms ≤ 10 000.
- **#7 FIXED** — heartbeat mid-linger now decrements the tail (a heartbeat IS
  a full absolute) instead of pausing the drain.
- **#8 FIXED** — `off` maps to the all-defaults parse and rides the single
  clamp+apply path; the duplicate literals are gone (with the shadow globals).
- **#9 PARTLY FIXED via #1** — the flap source (adaptive mixing) is pinned
  away; the log line is once-per-value-change per process. The cross-session
  dedup staleness stands: within one process the earlier line is still in the
  (per-launch) log, so no reset was added.
- **#10 FIXED** — xrCore `clamp()`, `<algorithm>` include dropped.

---

## 1. Adaptive interp mode mixes all avatars into one window
**correctness · PLAUSIBLE** — `src/xrGame/xrRazom/player/xrr_peer_avatar.cpp:242`

With `net_cl_interpolation 0` (adaptive mode — a normal, player-facing console
var), every avatar's packet arrivals feed the single process-wide
`m_dwDeltaUpdate` accumulator (`Level.cpp:1631`). With 2+ peers streaming at
60 ms each, alternating arrivals measure ~30 ms, so
`ReculcInterpolationSteps` floors `lvInterpSteps` at 3 regardless of real
per-avatar cadence or `xrr_net_sim` lag — reintroducing the near-snap stutter
this PR fixes, for every avatar including well-connected ones. Four
independent review angles converged on this. The in-code comment calls the
mixing "acceptable", but the degraded case is concrete and has no log signal
naming the cvar.

Repro: `net_cl_interpolation 0`, 2 peers, `xrr_net_sim 150 5` — watch the
`[xrRazom][avatar-interp] lvInterpSteps=` line stay near 3 instead of scaling
toward the simulated latency.

Fix options: clamp/pin `g_cl_lvInterp` non-zero while a co-op session is
active, or track update spacing per-avatar instead of globally.

## 2. First UpdateDeltaUpd call seeds delta with time-since-level-start
**correctness · PLAUSIBLE** — `src/xrGame/Level.cpp:1633` (unchanged engine
code the PR newly exposes)

`m_dwLastNetUpdateTime` starts at 0, so the first call computes
`CurrentDelta = timeServer() - 0`. The smoothing guard only engages when
`CurrentDelta < m_dwDeltaUpdate` (~16 ms from the ctor,
`Level.cpp:251`), so the huge value is adopted outright. In adaptive mode
(`net_cl_interpolation 0`) `lvInterpSteps` pegs at the 60-step cap and the
10/11 smoothing decays it over ~70 packets (~4 s): a peer whose avatar first
streams minutes into a session renders with a ~1-second blend window
(visibly sluggish/rubber-banded) for its first several seconds. Default 0.1
config unaffected (that branch ignores `m_dwDeltaUpdate`).

Fix option: seed `m_dwLastNetUpdateTime` on the first call (skip the delta
computation when it is still 0).

## 3. xrr_net_sim prints requested values, not applied ones
**correctness · PLAUSIBLE** — `src/xrGame/xrRazom/net/xrr_transport.cpp:288`

All six `SetGlobalConfigValue*` calls return `bool` and are discarded; the
status line prints the module-static shadow globals. In `Mode::Steam`,
`utils()` is the installed Steam client's `SteamNetworkingUtils_SteamAPI()` —
independently versioned, and may not honor newer knobs like
`FakePacketReorder_Time`. A silently-failed Set still prints
"reorder=5.0% (+20 ms)" as confirmation, so a loss-armor test believed to run
under simulated reorder is actually testing a clean link.

Fix option: read back via `GetConfigValue`
(`3rd party/gns/include/steam/isteamnetworkingutils.h:322`) for the print —
this also eliminates the shadow globals (finding 8's twin).

## 4. Linger fulls re-arm CrPr physics passes per stop edge
**efficiency · PLAUSIBLE** — `src/xrGame/xrRazom/player/xrr_player_sync.cpp:719`

Change-linger snapshots always include `PLAYER_PHYS`, so each of the 3
post-stop resends re-enters the receiver's `have_phys && (mask & AI_POS)`
branch (`xrr_peer_avatar.cpp:207`) — re-arming `SetNumCrSteps`/CrPr and
running `make_NetCorrectionPrediction`, whose forward-lead loop now iterates
`lvInterpSteps` (≥3, up to 60) `physics_world()->Step()` calls per re-arm for
zero net displacement. Before commit 1 that loop was a no-op
(`lvInterpSteps == 0`); this is the interaction between commit 1 and commit 3
that neither sees alone. Every avatar stop edge (footstep pause, aim stop)
pays it, on the host and on every peer rendering that avatar.

Fix options: linger only recently-dirty fields, or omit `PLAYER_PHYS` from
linger resends when position hasn't changed. Measure with `rs_stats` or a
step counter, walk-stop-walk with 2+ peers vs `develop`.

## 5. Loss armor resends more fields than the dropped delta needs
**efficiency · PLAUSIBLE** — `src/xrGame/xrRazom/player/xrr_player_sync.cpp:705`

`AI_FLAGS` (7 bytes) is OR'd into every non-empty packet for the entire
duration any field is dirty (+9% on steady movement packets, +50% on
lean-only packets, ~+119 B/s per sender, ×N on host fanout), and the linger
tail sends the maximal full mask (~105 bytes incl. the 40-byte `PLAYER_PHYS`)
even when only lean or health settled (3×105 bytes for a settle that used to
cost 0). Same protection, cheaper: track the recently-dirty mask, or a short
AI_FLAGS-scoped linger armed by the real comparison at line 362. Low absolute
cost — this is the trim if the armor's byte budget ever matters.

## 6. Unclamped lag overflows the RTT print
**correctness · CONFIRMED** — `src/xrGame/xrRazom/net/xrr_transport.cpp:299`

`g_sim_lag_ms` is clamped only from below (`std::max(lag, 0)`, unlike the
percent fields' two-sided clamp), so `g_sim_lag_ms * 2` in the status Msg is
a signed int multiply that overflows (UB) for lag > INT_MAX/2:
`xrr_net_sim 2000000000` prints negative garbage and passes the raw ~23-day
lag to GNS. Dev-only, cosmetic. Fix: two-sided clamp (e.g. 100000 ms).

## 7. Heartbeat tick pauses the change_linger drain
**correctness · CONFIRMED** — `src/xrGame/xrRazom/player/xrr_player_sync.cpp:711`

A heartbeat landing mid-linger takes the `mask != 0` branch (heartbeats force
a full mask) but neither decrements nor resets `change_linger`, so the drain
pauses and resumes for its full remaining count — up to 4-5 trailing full
snapshots around a heartbeat boundary instead of the documented 3. One
redundant ~105-byte packet per 1-in-8 stop edge; bandwidth-only and arguably
conservative. Fix if wanted: decrement the linger on heartbeat sends too (the
heartbeat IS a full absolute).

## 8. 'off' branch duplicates the sscanf default literals
**simplification · CONFIRMED** — `src/xrGame/xrRazom/net/xrr_transport.cpp:271`

The `off` branch hand-assigns 0/0/0/20 directly to the globals; the numeric
branch declares the same four values again as sscanf defaults and routes
through the clamp. A future default change updated in one place silently
desyncs `off` from all-zeros. Simpler: map `"off"` to args `"0"` and fall
through to the single parse+clamp+apply path.

## 9. Interp diagnostic static persists across sessions
**diagnostics · CONFIRMED** — `src/xrGame/xrRazom/player/xrr_peer_avatar.cpp:244`

`s_logged_steps` is process-lifetime and shared across all avatars: never
reset on session end, so a fresh join whose converged value matches the
previous session logs nothing (in a log that truncates on launch).
Conversely, under `net_cl_interpolation 0` with 2+ peers plus `xrr_net_sim`
jitter — exactly this PR's test conditions — the step count flaps
tick-to-tick, defeats the dedup, and Msg fires at receive rate. Fix: reset
the static on session start, or log once at join.

## 10. std::min/max chains instead of xrCore clamp()
**reuse · CONFIRMED** — `src/xrGame/xrRazom/net/xrr_transport.cpp:283`

The four `std::min(std::max(...))` chains (plus the new `<algorithm>`
include) duplicate xrCore's `clamp()`/`clampr()` templates — the established
idiom in adjacent xrRazom net code (`xrr_rpc_monster_ability.cpp:420`,
`xrr_rpc_npc_hit.cpp:316`). One-line `clamp(loss, 0.f, 100.f)` calls drop the
include and match convention.

---

## Checked and ruled out (do not re-investigate)

- `XRR_PLAYER_FULL_STATE_MASK` is bit-for-bit identical to the inline
  expression it replaced; `send_full`'s separate mask (+AI_WEAPON_STATE,
  −PLAYER_PHYS) is deliberate and matches its comment.
- Linger ordering vs baseline update: the forced full snapshot serializes
  current values and baselines update from those same values — consistent.
- No dual-writer race on `UpdateDeltaUpd`: vanilla's own call sites
  (`Level_network_messages.cpp:156/191`) are dead in xrRazom topology
  (`OnClient()` false — every machine runs a local SP server).
- The `Level().UpdateDeltaUpd(timeServer())` call signature is byte-for-byte
  what vanilla M_CL_UPDATE uses — right altitude, not a bandaid.
- The `mask |= AI_FLAGS` OR does NOT make the line-362 flags comparison dead:
  that comparison still decides whether a send happens at all when only
  flags/slot/vtier/mstate changed.
- Receive-side idempotency of repeated AI_FLAGS holds
  (`apply_strap_transition` state guards, slot-compare before Activate).
- `CCC_XrrNetSim` as a raw non-persisted debug command (not an
  `xrr_settings.h` cvar) matches precedent (`CCC_XrrSpikeMove`,
  `CCC_XrrWoundedDebug`) and is the right shape — persisting fake lag across
  restarts would be worse.
- `UpdateDeltaUpd` private→public is visibility-only; no vanilla behavior
  change. No CLAUDE.md violations anywhere in the diff (comment blocks are
  mechanism/constraint documentation, not chronology).
- Phys-less hard-place branch (`xrr_peer_avatar.cpp:271`) correctly does not
  feed `UpdateDeltaUpd`.
