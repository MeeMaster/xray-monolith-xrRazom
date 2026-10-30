# Ledger: docs/designs/session/xrr_join_notify_and_ready_barrier.md

Package S, target `docs/guides/session_lifecycle.md` ("Who starts a transition" / "Nothing moves while a
peer is still loading", plus the host's join tips). `LC` = `src/xrGame/xrRazom/net/xrr_net_level_change.cpp`,
`RJ` = `src/xrGame/xrRazom/net/xrr_rpc_join.cpp`, `NM` = `src/xrGame/xrRazom/net/xrr_net_manager.cpp`,
`SV` = `xrRazom/gamedata/scripts/xrr_net_server.script`. Extra tag **[in-engine-doc: <doc> <section>]**
for facts `docs/engine/networking.md` already holds.

## 1. Verdict

**FOLD → `session_lifecycle.md`.** All three stages are built (A notifications, B barrier, C1–C3
re-entrancy), and the readiness barrier has since moved from the `CLIENT_READY` ready set to
`PEER_LIVE` (`is_live`). B and C2 are already in `networking.md` "Gates around a transition" and the
guide's "Nothing moves while a peer is still loading"; C1 is half in `networking.md`. What is missing is
stage A (host join tips) entirely, C1's superseded-boot abort, C3 (fake_start), and the barrier's
`has_character` exemption.

## 2. Facts to fold

### A — Host join tips (guide; all [missing])
- Every join tip goes through `deferred_tip` (`SV`): `CreateTimeEvent(0, "xrr_join_tip_<key>_<seq>", 0,
  …)` → `news_manager.send_tip` via `xrr_with_news_broadcast`. Reason: `give_game_news` from RPC dispatch
  can run inside `MapManager::Update`'s iteration and crash. The sequence counter keeps a second tip from
  replacing a pending first.
- **Connecting.** `OnPlayerConnected` (`SV`), only when the host is in a level (not `fake_start`):
  `ui_xrr_join_loading` for a known nickname (`HasPeerData`), `ui_xrr_join_creating` for a new one.
- **Character picked.** `handle_peer_character_select` (`RJ`) calls Lua `OnJoinNotice(nick, "char",
  faction)` directly (no queue) after the `LOAD_LEVEL` goes out → `ui_xrr_join_char_picked`.
- **Joined.** `OnClientReady` (`SV`) → `ui_xrr_join_joined`, only on the first ready of a session
  (`player_ready[netid]` already set = a level transition, no tip).
- **Rejected.** Every HELLO reject in `xrr_on_hello_received` (`net/xrr_net_handshake.cpp`) calls
  `queue_join_notice(nick, "reject", <reason token>)` (`"player"` when the nick is not yet read); the
  token is the same `ui_xrr_*` close reason the peer sees. `ui_xrr_join_rejected` formats nick + the
  translated token.
- **Left / left while joining.** `OnPlayerDisconnected` (`SV`): `ui_xrr_join_left` (10 s) if the peer was
  ready, else `ui_xrr_join_left_early`.
- **Waiting.** The barrier's refusals queue `queue_join_notice(nick, "waiting", nick)` →
  `ui_xrr_waiting_for_player`.
- **Queue.** `XrrNetManager::queue_join_notice` stores `(nick, stage, arg)` in
  `m_pending_join_notices`; `fire_pending_join_notices` (`NM`) drains it into `OnJoinNotice` from
  `update` under `game_live`; `reset_session_flags` clears it. Strings only cross luabind (no netid as a
  number). All nine strings exist in eng/rus/ukr (checked `configs/text/*/`).

### B — The readiness barrier (guide + engine)
- In flight = `xrr_level_any_peer_in_flight` (`LC`): a connected peer whose PeerDb record has
  `has_character` and that is not `is_live` (`PEER_LIVE`). [in-engine-doc: networking "Gates around a
  transition"]; the **`has_character` exemption** (faction-screen peers never block) is
  [guide-wrong: Nothing moves while a peer is still loading] in wording only: guide says "refused until
  every peer is live"; code skips peers without a character. Suggested: "every peer that has a
  character". Also [missing-from-engine-doc]: networking.md "Gates around a transition" names
  `xrr_level_any_peer_in_flight` but not the exemption.
- Host ChangeLevel: `CALifeUpdateManager::change_level` (`alife_update_manager.cpp`) calls
  `xrr_level_change_refused()` (`LC`) first, before the `_G.CALifeUpdateManager__on_before_change_level`
  hook; on refusal it logs `transition blocked — waiting for '…'`, queues the waiting notice, retracts an
  already-sent transition notice (`xrr_join_notify_transition_cancel`) and aborts the host transition.
  [in-engine-doc: networking "Gates around a transition"] / [in-guide: Nothing moves …]
- Host save load: `Level_network_messages.cpp` `M_LOAD_GAME` / `M_RELOAD_GAME` → `xrr_block_host_save_load`
  (`LC`), before `xrr_on_host_save_load`; logs `save load blocked — waiting for '…'`. Covers the load
  dialog, quickload and the death-screen load, and a peer's delegated load. [in-engine-doc] / [in-guide]
- Peer changer: `xrr_level_handle_peer_request` (`LC`) refuses after the `in_flight()` duplicate check;
  logs `PEER_LEVEL_REQUEST: transition blocked — waiting for '…'`; sends `PEER_SCREEN_MSG` kind 2 with the
  waiting nick to the requester (`xrr_world_send_peer_screen_msg`, `net/xrr_rpc_world.cpp`); the peer's
  `_G.OnPeerScreenMsg` (`xrr_net_client.script`) shows `st_xrr_transition_waiting` in its own locale and
  ignores other kinds. [in-guide: Nothing moves …] (screen message); kind 2 + composed peer-side is
  [missing] (one clause).
- Refuse, not queue; no timeout (a dead peer leaves `peers()` by GNS timeout). A refused scripted
  `change_level_now` is lost. [in-engine-doc: networking] (the lost scripted change); the policy is a
  decision (§3).

### C — Peer re-entrancy and self-healing
- **C1 defer.** `dispatch_typed` (`net/xrr_net_rpc.cpp`): on a peer with `boot_in_flight()`, a
  `LOAD_LEVEL` is held (`defer_load_level`), and so are the `WORLD_CREATE` / `WORLD_ROWS` and actor-state
  messages behind it; logs `deferring LOAD_LEVEL (boot in flight)`. `arm_boot_in_flight` is set on every
  boot branch of `handle_load_level` (`RJ`); `XrrNetManager::set_game_loaded(true)` (`NM`) calls
  `clear_boot_latches`, so from then a save load's second `LOAD_LEVEL` (the gear bundle) is not a boot
  request. At world-live
  `replay_deferred_load_level` (`NM`) runs **only the newest held `LOAD_LEVEL` and what followed it**,
  dropping earlier ones (log `replaying deferred LOAD_LEVEL #i of n held … superseded entries dropped`).
  [in-engine-doc: networking "The inbound queue and the dispatch pumps"] ("A boot in flight also holds a
  newer LOAD_LEVEL…") — the newest-only rule is [missing] there and in the guide.
- **C1b superseded boot (not in the design).** A boot still awaiting its cut when a newer `LOAD_LEVEL`
  is held aborts (`boot_abort_superseded`, `LC`, from `xrr_await_world_cut`): it requeues the newest held
  `LOAD_LEVEL` + followers (`requeue_superseded_boot`), clears boot latches, drops held actor state and
  the pending cut/seed, and returns to the menu, whose join pump starts the newer boot. [missing] (guide
  boot section)
- **C2 redirect.** `handle_client_ready` (`RJ`): a `CLIENT_READY` whose gvid's level ≠ the host's gets a
  `LOAD_LEVEL` `XRR_LOAD_TRANSITION` at the host actor's position, no bundle, no seed, PeerDb faction and
  health, logged `CLIENT_READY from '…' on level '…' but host is on '…' — redirect #N`; at most 3
  (`XrrHostTransition::redirects`), only for a peer with a character; otherwise logs `NOT redirecting` and
  handles it as-is. A matching ready clears the count. [in-engine-doc: networking "Gates around a
  transition"]; log lines [missing] (guide log table).
- **C3 fake_start, connected.** `on_local_actor_net_spawned` (`net/xrr_net_send_level.cpp`) normally
  suppresses `CLIENT_READY` while `pending_join` is armed; it sends anyway when the actor spawned on
  `fake_start` and the pending target is not `fake_start` (log `actor spawned on fake_start with pending
  join to '…' — override failed, sending CLIENT_READY for redirect`), so C2 redirects. [missing]
- **C3 fake_start, session gone.** `check_coop_boot_landing` (`NM`, first thing under `game_live`):
  consumes the co-op boot latch; if not connected and the level is `fake_start`, logs and calls
  `OnCoopBootLost` (`xrr_net_client.script`): `ui_xrr_session_lost_during_load`, session cleanup,
  `disconnect` to the menu. `XrrWorldEntry::reset` drops the latch when an auto-rejoin was only queued
  (never booted), so a later solo new game through fake_start does not read as a lost session. [missing]

## 3. Decisions worth keeping

Not in the guide yet.
- **Refuse, don't queue** a host transition or save load while a peer is in flight: a replay seconds
  later would run a world change the host may no longer want, with stale parameters. Repeating the
  action is the retry.
- **No timeout / no force override** on the barrier: it self-clears (`PEER_LIVE` or GNS timeout). A
  never-clearing in-flight state is a bug to fix, not a reason for an override.
- **Faction-screen peers do not block**: blocking on a player browsing loadouts would hold the host
  hostage; `on_host_save_load` already resumes their join against the new world.
- **Tips are deferred one time-event tick**, never fired from RPC dispatch (`MapManager::Update`
  reentrancy).
- **The peer refusal reuses `PEER_SCREEN_MSG` with a kind byte, composed in the peer's locale** — no new
  slot (the general-mechanism rule).
- **Redirect bound of 3**: beyond that it is a bug report, not something to hide behind retries.

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed by the source | Home |
|---|---|---|---|
| A refused scripted host `change_level_now` is lost, not replayed | yes (`xrr_level_change_refused` returns false to `change_level`, nothing queued) | accepted | guide known gaps (networking.md already says it) |
| A peer's own ungated local load (`CCC_ALifeLoadFrom` quickload bypass) | not re-checked here; save-gate source owns it | — | save-gate ledger |
| Report 3 (peer ends in fake_start after death + autosave load) unreproduced; C3 only heals it | n/a | unreproduced | memory / guide known gap if still open |
| Gates A4 (mismatched-config reject tip), A5 (mid-join disconnect tip), C2 (forced redirect, needs B disabled), C3 (kill host mid-rejoin) | n/a | "Still open" per status | ask user |

## 5. Contradictions

- **ML10 in-flight definition.** Doc §2 B: in flight = connected, `has_character`, `!m_players.is_ready`
  (CLIENT_READY). Code: `!is_live` (`PEER_LIVE`, sent once past the load screen and settled)
  (`xrr_level_any_peer_in_flight`, `LC`). Superseded by a later change; networking.md has the current
  rule. Fold only the code.
- **ML11 gate 1 location.** Doc: in `xrr_intercept_level_change`'s host path, before
  `on_host_level_change`. Code: `xrr_level_change_refused()` is the first check in
  `CALifeUpdateManager::change_level` (`alife_update_manager.cpp`), before the Lua before-change hook.
- **ML12 C1 replay order.** Doc delta: "with a deferred queue of [SAVE_LOAD, TRANSITION], the SAVE_LOAD
  wins … C2's redirect heals the level"; §2 C1: queued "in arrival order … replay as a pair". Code:
  `replay_deferred_load_level` replays only the newest held `LOAD_LEVEL` and what followed it; earlier
  ones are dropped. So in that example the TRANSITION wins. Code is newer; whether a dropped earlier
  SAVE_LOAD loses that save's inventory (the doc's reason for SAVE_LOAD winning) I cannot tell from the
  tree alone — the newer LOAD_LEVEL carries its own `WORLD_CREATE` bundle on a fresh rejoin, but a
  cross-level TRANSITION carries none. Flag for the user / reviewer, do not guess.
- **ML13 C2 "records the peer's wire frontier before the redirect".** Doc delta. Code: no frontier
  anywhere in `src/xrGame/xrRazom` (`grep frontier` only hits a comment); the redirect sends
  `with_seed=false`, no bundle. Superseded by the lease id model.
- **ML15 status "uncommitted".** Doc says implemented, tested 2026-08-15, uncommitted; it is committed
  (the gates are in the tree). Drop.

## 6. In-game test status (verbatim-ish)

- Status: "implemented (A+B+C), tested in-game 2026-08-15 … User-verified on both Anomaly and GAMMA
  installs: A notifications show correctly; B gate holds (host transition/save-load refused while a peer
  is in flight); the stranded-peer scenario (report 2, §1.2) no longer reproduces."
- Status: "Still open from §5: A4 mismatched-config reject tip, A5 mid-join disconnect tip, C2
  forced-redirect gate (needs B temporarily disabled), C3 fake_start kill-host-mid-rejoin gate."
- Status: static checks clean (check-cpp 7 TUs, luajit parse, cp1251 round-trip 97 ids × 3 locales).
- §5 gate table (A, B, C1, C2, C3) — only A and B recorded as passed; C1 implied by "stranded-peer no
  longer reproduces".
- Note: the barrier was tested on the `CLIENT_READY` definition; the current `PEER_LIVE` definition
  (ML10) was presumably tested with its own change — ask.
- Questions for the user: were A4/A5/C2/C3 ever run? Has the barrier been seen holding since the move to
  `PEER_LIVE`?

## 7. Drop list

- Status block, implementation-delta notes (stale: ML12, ML13), three field-report narratives.
- §1 "What the code does today" (all pre-fix: the per-phase silence table, the mid-flight race analysis,
  the fake_start candidate list C1–C3 of §1.3) — keep one sentence for why the barrier exists.
- All line anchors (`xrr_net_handshake.cpp:376-494`, `xrr_net_server.script:22/28/41-52/78/131`,
  `xrr_rpc_join.cpp:217/462/612/823`, `xrr_net_send_level.cpp:241`, `xrr_net_level_change.cpp:33-43/126`,
  `xrr_net_manager.cpp:1660/1671`, `console_commands.cpp:1198`).
- §2 C3's "at the actor's first update … message box" wording: the code's disconnected case runs from
  `update` under `game_live` (`check_coop_boot_landing`) and shows a news tip + `disconnect`; fold the
  code's shape only. (ML14 retired: not a contradiction.)
- §3 wire/protocol-bump discussion; §4 "deliberately does not do" except as decisions; §5 staging order.

## 8. Code findings

(a) Wrong code comments: none found in the touched code. (`replay_deferred_load_level` and
`boot_abort_superseded` comments match their code.)

(b) Suspected code defects:
- ML12: dropping an earlier held `XRR_LOAD_SAVE_LOAD_DETACH` in favour of a newer `XRR_LOAD_TRANSITION`
  may leave the peer without the gear bundle the DETACH's stream carried. Unsure — needs a reviewer who
  traces what the newer TRANSITION's stream carries for a peer whose last world was discarded.
  Low–medium confidence that it is a real gap; it needs host save load + immediate host transition while
  the peer boots, which the barrier now mostly prevents.

## 9. Stale claims in other docs

- `docs/guides/session_lifecycle.md` "Nothing moves while a peer is still loading": "refused until every
  peer is live" — should be "every peer that has a character" (faction-screen peers are exempt).
- `docs/engine/networking.md` "The inbound queue …": "A boot in flight also holds a newer `LOAD_LEVEL`, and
  what follows it, until the world is ready. `replay_deferred_load_level` then runs that `LOAD_LEVEL`."
  Correct but incomplete: only the newest held one replays; a boot still awaiting its cut aborts instead
  (`boot_abort_superseded`).
