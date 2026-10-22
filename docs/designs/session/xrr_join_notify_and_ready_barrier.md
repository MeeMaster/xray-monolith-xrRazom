# Join notifications + transition/save-load readiness barrier — investigation + design

Status: **implemented (A+B+C), tested in-game 2026-08-15, uncommitted**.
User-verified on both Anomaly and GAMMA installs: A notifications show correctly;
B gate holds (host transition/save-load refused while a peer is in flight); the
stranded-peer scenario (report 2, §1.2) no longer reproduces.
Still open from §5: A4 mismatched-config reject tip, A5 mid-join disconnect tip,
C2 forced-redirect gate (needs B temporarily disabled), C3 fake_start
kill-host-mid-rejoin gate. Static checks: `check-cpp.ps1` clean (7 TUs), luajit
parse clean, cp1251 round-trip byte-stable (97 ids × 3 locales).

Implementation deltas from this design (all deliberate, see the diff):
- `end_session` clears the fake_start latch when a rejoin is still *queued*
  (boot never issued → no build to report on; otherwise the next solo new game
  through fake_start would read as a lost session).
- C2 records the peer's wire frontier before the redirect send — the redirect's
  LOAD_LEVEL mints a lease, and an unrecorded frontier would fall back to the
  host's static watermark (id collision with the peer's own generator).
- C1 replay note: with a deferred queue of [SAVE_LOAD, TRANSITION], the
  SAVE_LOAD wins (only carrier of the save's inventory) — the peer lands one
  world behind and C2's redirect heals the level. C1 alone is not convergent
  for that ordering; don't test it with C2 disabled and call the result a bug.

Covers three field reports:

1. The host learns about a joining player only at the very end (avatar spawn);
   nothing is shown for connecting / rejected / character-creation phases.
2. Host loads faster than the peer after a group transition, immediately starts
   another transition or loads a save → peer stays on the previous level, and
   the host sees the peer's avatar spawn "somewhere far away".
3. Unreproduced reports: after a death + (auto)save load, a peer ends up in
   `fake_start`. No logs exist for this one.

All three trace to the same structural fact: **the host's world-changing
actions have no barrier against peers that are mid-flight, and the peer's join
flow is not re-entrant** — a LOAD_LEVEL that lands while the peer is still
booting the previous one falls into branches that assume a settled state.

---

## 1. What the code does today (evidence)

### 1.1 Join-phase visibility on the host

| Phase | Where | Host sees |
| --- | --- | --- |
| HELLO rejected (proto / config / task-ltx / world mismatch, session full, nickname taken, cloned install) | `xrr_on_hello_received`, `xrr_net_handshake.cpp:376-494` | **nothing** — C++ log only, no Lua call on any reject path |
| HELLO accepted | `OnPlayerConnected`, `xrr_net_server.script:22` | **nothing** — tip deliberately omitted (`give_game_news` for a pre-game peer can run inside MapManager::Update iteration and crash, per the comment at `:28`) |
| New peer on faction/loadout screen | `SendShowStart` branch `:41-52` | nothing |
| PEER_CHARACTER_SELECT (faction picked, peer starts loading) | `handle_peer_character_select`, `xrr_rpc_join.cpp:612` — C++ only, no Lua callback | nothing |
| CLIENT_READY (avatar spawns) | `OnClientReady`, `xrr_net_server.script:78` | "X joined the session" — **the only tip**, and it fires at the very last phase, matching report 1 |
| Disconnect before CLIENT_READY | `OnPlayerDisconnected:131` | **nothing** — "pre-game disconnects are silent" by design |

### 1.2 The mid-flight window (report 2)

Host side, `on_host_level_change` / `on_host_save_load`
(`xrr_net_level_change.cpp`) broadcast LOAD_LEVEL to **every** peer in
`m_players.peers()` unconditionally. There is a `m_level_change_in_flight` gate
against *duplicate changer requests*, and `m_players.clear_ready()` resets the
per-level ready set — but nothing stops the host from *initiating* a
transition or save load while a peer has not yet re-sent CLIENT_READY for the
current world.

Peer side, `handle_load_level` (`xrr_rpc_join.cpp:217`) has three branches
keyed on `was_in_game` / `fresh_rejoin`. A LOAD_LEVEL arriving **while the
peer's own world build is still in flight** (LOAD_LEVEL is on the
`is_join_flow_msg` list, so it drains during the build) lands in the
`!was_in_game` pre-game branch, where:

- `try_start_game` silently no-ops (no menu instance mid-load);
- `set_pending_join` overwrites the target that the in-flight boot may or may
  not have consumed yet (`xrr_override_actor_level` runs once per build and
  `clear_pending_join()`s after applying — whether the new target lands before
  or after that point is a race);
- on the `fresh_rejoin_in_flight` sub-branch, the lease/seed are applied into
  the generator of whatever world happens to be under construction.

Outcome variants, both matching the report:

- **Peer stranded**: peer completes its load of level B (host already left for
  C). If the mid-load LOAD_LEVEL(C) armed `pending_join` before the peer's
  actor net_Spawned, CLIENT_READY is suppressed by the
  `if (has_pending_join()) return;` guard in `on_local_actor_net_spawned`
  (`xrr_net_send_level.cpp:241`) — the peer holds its load screen / sits on B
  **silently, forever**; the host never hears from it.
- **Avatar far away**: if the peer's CLIENT_READY (for level B) was already in
  flight or fired before LOAD_LEVEL(C) arrived, the host — now on C —
  processes it without any level validation. `handle_client_ready`
  (`xrr_rpc_join.cpp:823`) takes the reported x/y/z/lvid/gvid at face value and
  spawns the avatar (`xrr_proxy_spawn`) with another level's vertex ids → the avatar appears at
  nonsense coordinates.

### 1.3 fake_start candidates (report 3 — no logs, static analysis)

The fresh-rejoin path (same-level reload or any save load) boots the peer as a
**new game from fake_start** with `pending_join` armed;
`xrr_override_actor_level` (`xrr_net_level_change.cpp:126`) graph-moves the
actor to the target before SLS_Default. Every way that override can fail to
run leaves the actor at fake_start. Concrete candidates:

- **C1 — end_session mid-boot.** `end_session` clears `pending_join` AND
  `m_pending_auto_rejoin` (`xrr_net_manager.cpp:1660,1671`). Order of events:
  menu tick consumes the auto-rejoin and issues StartGame → world build takes
  seconds → session drops in that window (host frozen in its own load, GNS
  timeout, or a `SESSION_RESET` — which is on the join-flow list and therefore
  **drains during the build**) → `pending_join` cleared → override no-ops →
  world completes at fake_start. Peer is now disconnected AND in fake_start.
- **C2 — override early-return.** `xrr_override_actor_level` returns without
  applying (and without clearing `pending_join`) if alife is absent or
  object(0) isn't the actor. Peer completes boot at fake_start **with
  pending_join still armed** → CLIENT_READY suppressed → connected but
  permanently silent (same stuck shape as 1.2's stranded variant).
- **C3 — double save-load.** Host loads save A, then quickly loads save B (die
  again → load again) while the peer is still booting A's target. The second
  DETACH lands mid-boot; `fresh_rejoin_in_flight` is still true, so the
  handler takes the "gear bundle for a detached rejoin — no second boot"
  branch (`xrr_rpc_join.cpp:462`): lease/seed applied into A's half-built
  world, no reboot toward B's target. Peer completes into a world the host
  discarded.

All three are members of the 1.2 class. The design below fixes the class, adds
loud diagnostics so the next field report is attributable, and makes the
fake_start outcome self-healing instead of hard-stuck.

---

## 2. Design

Three independent stages. A is pure UX, B is the barrier the user proposed,
C is re-entrancy hardening + self-healing for the races a barrier cannot
close (CLIENT_READY already in flight, GNS drops, scripted loads).

### A — Staged join notifications (host)

One deferral rule first: **every join-phase tip goes through
`CreateTimeEvent(0, key, 0, …)`** so `give_game_news` runs from the
time-event pump, never inside RPC dispatch. That retires the MapManager
reentrancy restriction that currently forces `OnPlayerConnected` to stay
silent (the existing `OnClientReady` tip keeps its direct call — it has been
safe in practice — or moves to the same shape for uniformity).

Stages, in join order:

| Stage | Trigger | Tip (localized, eng+rus+ukr) |
| --- | --- | --- |
| A1 connecting | `OnPlayerConnected` (Lua, exists) — branch already distinguishes returning vs new | returning: "X is joining — loading in…" / new: "X is joining — creating a character…" |
| A2 character picked | `handle_peer_character_select` (C++) → **new Lua notify** | "X picked <faction>, loading in…" |
| A3 avatar spawned | existing `OnClientReady` tip | "X joined the session" (unchanged) |
| A4 rejected | HELLO reject paths (C++) → **queued notice** | "X could not join: <reason>" |
| A5 dropped while joining | `OnPlayerDisconnected` with `was_ready == false` | "X disconnected while joining" (replaces today's silence) |

Mechanics:

- A2/A4 need a single new C++→Lua seam: `OnJoinNotice(nick, stage, arg)` — a
  global in `xrr_net_server.script`, called via `xrr_lua_call_safe`. For A4
  the reject paths run where Lua may be absent or the host may be at the
  menu; queue `(nick, reason_token)` in a small `m_pending_join_notices`
  vector on XrrNetManager, drained from `update()` when the level is live
  (dropped if the notice out-ages the session; nothing needs persistence).
- A4 reuses the **existing CloseConnection reason tokens**
  (`ui_xrr_version_mismatch`, `ui_xrr_mods_mismatch`, `ui_xrr_world_mismatch`,
  …) — the host tip is `nick .. ": " .. game.translate_string(token)`. No new
  reason strings except localizing the currently free-text ones ("session
  full", "nickname taken") if we want them translated on the host too.
- No wire changes anywhere in A — all notifications are host-local.

### B — Readiness barrier: no transition / save load with a peer in flight

**Definition — peer in flight**: connected, `has_character` in PeerDb, and
`!m_players.is_ready(netid)`. Peers still on the faction screen (no character)
do **not** block — `on_host_save_load` already resumes their join against the
new world correctly, and blocking on a player who is browsing loadouts could
hold the host hostage for minutes.

Gate points (all host-side):

1. **Host-initiated ChangeLevel** — in `xrr_intercept_level_change`'s host
   path, before `on_host_level_change`: if any peer is in flight, return
   `true` (abort the transition, same mechanism the peer path uses) and show
   "Waiting for X to finish loading" via the deferred-tip shape from A. The
   host walks into the changer again a few seconds later.
2. **Peer-forwarded changer** — `handle_peer_level_request` gets the same
   check next to its existing `m_level_change_in_flight` gate; the refusal
   goes back to the requesting peer via `PEER_SCREEN_MSG` (new `kind` value —
   it exists precisely as the generic host→one-peer screen-message carrier,
   see the save-gate plan §9.1).
3. **Host save load** — the `M_LOAD_GAME` / `M_RELOAD_GAME` seam in
   `Level_network_messages.cpp`, before `on_host_save_load`: refuse the load
   with the same waiting tip. This covers the menu load dialog, quickload,
   and the death-screen "load last save" (a peer's own death-screen load is
   already delegated to the host — `console_commands.cpp:1198` — so it funnels
   here too).

Policy decisions, stated:

- **Refuse, don't queue.** Latching the action and replaying it when the last
  CLIENT_READY arrives would execute a world change the host may no longer
  want, seconds later, with stale parameters. Refusal is simpler, and the
  actor repeating the action is the vanilla-aligned retry.
- **No timeout machinery.** The gate self-clears: a crashed peer's connection
  dies by GNS timeout, which removes it from `peers()`. A peer that loads
  slowly clears via its own CLIENT_READY. If field use shows a stuck-in-flight
  state that never resolves, that is a bug in C below, not a reason to add a
  force-override.
- **Accepted limitation**: a *scripted* host-side `change_level_now` (seam C
  silent changers) refused by gate 1 is dropped, not replayed — the scripted
  sequence may need the host to re-trigger it. Rare (requires a script
  transition inside a peer's load window), logged loudly when it happens.

### C — Peer re-entrancy + self-healing

**C1 — Defer LOAD_LEVEL across a world build (peer).**
Add a boot-in-flight predicate on XrrNetManager (armed when the peer issues
StartGame / ChangeLevel / auto-rejoin boot; cleared at `set_game_loaded(true)`
— the existing `fresh_rejoin_in_flight` + `pending_world_sync` flags nearly
cover this but neither spans all three boot shapes; implementation picks or
adds the flag that does). While armed, `handle_load_level` does **not**
process inline: the raw payload is queued (in arrival order — a DETACH and its
following bundle must replay as a pair) and replayed at world-ready, where
`was_in_game` is now true and the handler takes the correct in-game branch
(ChangeLevel or fresh rejoin toward the *new* target). This is what makes the
flow re-entrant: the peer lands on B, then follows to C, instead of
half-applying C into B's build.

**C2 — Validate CLIENT_READY's level (host).**
In `handle_client_ready`, resolve the reported gvid's level and compare with
the host's current level. On mismatch: do **not** spawn the proxy; re-send
LOAD_LEVEL to that peer (returning-peer shape — host's current level +
position, faction/health from PeerDb) and log
`! [xrRazom] CLIENT_READY from '<nick>' on level '<X>' but host is on '<Y>' — redirecting`.
Guard against loops with a small per-peer redirect counter (reset on a ready
CLIENT_READY; after ~3 redirects, stop and log — that state is a bug report,
not something to hide behind infinite retries). This single check converts
every "peer ended up in the wrong world" outcome — stranded peer, stale
CLIENT_READY, fake_start with a live connection — from a broken session into
a visible blip + automatic rejoin.

**C3 — fake_start guard (peer).**
At the actor's first update, if `level.name() == "fake_start"` while a session
is (or was) involved:

- still connected → log loudly and send CLIENT_READY **despite**
  `has_pending_join()` (relax the suppression in
  `on_local_actor_net_spawned` for exactly this case: pending target's level
  ≠ the level we actually spawned on and that level is fake_start). C2 then
  redirects, and the peer fresh-rejoins to the right place. This turns
  candidate C2 of §1.3 (override early-return, silent stuck peer) into a
  self-healing path.
- not connected (end_session ran mid-boot — candidate C1 of §1.3) → don't
  leave the player standing in the void: message box ("session was lost during
  loading") + return to main menu.

**C4 — Diagnostics.** Every deferred LOAD_LEVEL (C1), redirect (C2), and
fake_start detection (C3) logs one `[xrRazom]`-prefixed line with the levels
and kinds involved. Report 3 is unreproduced; if it survives this design, the
next log will name its mechanism.

---

## 3. Wire / protocol impact

- **No new XrrMsgType slots.** The only wire change is a new `kind` value on
  `PEER_SCREEN_MSG` (B2's refusal) — the message was generalized for exactly
  this. Whether that warrants a proto bump follows the standing rule: read
  `XRR_PROTOCOL_VERSION` at the source and the no-re-bump-on-unpublished
  policy at implementation time; a new enum value behind an existing `u8 kind`
  dispatch is inert to an older reader only if the reader ignores unknown
  kinds — check and, if it doesn't, make it (that is the forward-compatible
  shape a kind byte exists for).
- C2's redirect reuses `send_load_level` unchanged.
- A is entirely host-local; C1/C3 are peer-local.

## 4. What this deliberately does not do

- No queue-and-replay of refused host actions (see B policy).
- No blocking on faction-screen peers (see B definition).
- No attempt to make the peer's *own* ungated local load paths safe
  (`CCC_ALifeLoadFrom` quickload bypass) — that is the save-gate plan's open
  "load-side mirror defect" and stays there; C2 will at least catch and
  redirect the aftermath if a peer locally loads into a wrong world while
  connected.
- No change to the transition autosave / PeerDb lossy-window semantics
  (documented in `xrr_net_level_change.cpp:33-43`).

## 5. Staging and gates

Two machines suffice for all gates (three only for the multi-peer fan, not
required here).

| Stage | Scope | Gate |
| --- | --- | --- |
| A | notifications | fresh join: host sees A1→A2→A3 in order; returning join: A1(loading)→A3. Kill peer client mid-join → A5. Mismatched-config peer → A4 with the mods-mismatch reason. No crash with the host mid-combat during a join (the old MapManager reentrancy shape). |
| B | barrier | group transition; host finishes first, immediately touches another changer → refused with waiting tip; retry after peer's CLIENT_READY succeeds. Same for quickload and death-screen load. Peer-side changer touch while other peer loads → refusal reaches the requesting peer's screen. |
| C1 | defer | contrive the race (host transitions the instant its world is live, peer on slow storage / artificial delay): peer must arrive on the host's final level with inventory intact, no stranded load screen. |
| C2 | redirect | force a stale CLIENT_READY (e.g. temporarily disable B, repeat the B gate): host log shows the redirect line, peer lands on the host's level, exactly one avatar spawns. |
| C3 | fake_start | simulate by killing the host process while the peer is mid fresh-rejoin boot: peer must end at the main menu with the message, not standing in fake_start. |

Order: A ships alone (lowest risk, immediate user value). B next. C last —
it touches the join flow's core and wants the most careful gates. B and C are
independent; if scheduling forces a choice, B alone already removes the common
trigger, C alone already heals the aftermath.
