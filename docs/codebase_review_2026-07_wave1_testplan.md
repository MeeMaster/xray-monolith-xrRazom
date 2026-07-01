# Wave 1 (Stage 1 + Stage 2) — in-game test plan

Build: `.\build.ps1` (C++ touched — full build required, scripts deploy with it).

Logs:
- **Host:** `D:\Games\Anomaly xrRazom\appdata\logs\xray_riabk.log`
- **Peer (Sandboxie — canonical):** `C:\Sandbox\riabk\AnomalyClient\drive\D\Games\Anomaly xrRazom Peer\appdata\logs\xray_riabk.log`

The on-disk log flushes fully only on clean exit — quit the game before final greps.
Note: the connection-state log format changed: `on_connection_changed: A->B conn=N inbound=0|1`
(was `is_host=`) — update any saved grep habits.

Sidecar: `<save name>.xrr_peers` next to the host's save files.

---

## T1 — Torch toggle must not wipe PeerDb gear (fix 1.6)

Steps:
1. Host + peer in session, peer wearing an outfit + helmet, weapon in hand.
2. Peer toggles torch ON/OFF a few times; switch fire mode; toggle GL mode if available.
3. Host makes a hard save. Peer disconnects (menu), then rejoins from the save session (host quick-loads or peer reconnects and host restores from PeerDb).

Expected:
- Peer comes back with outfit WORN (not in ruck), helmet worn, same weapon/slot.
- `.xrr_peers` sidecar contains the real outfit section (open in a text viewer — it's line-based).

Log greps (host):
- `capture_equipped nick=` — the `armor=` field must show the outfit section on every
  torch/fire-mode toggle, never empty. An empty `armor=` after a toggle = regression.

## T2 — Level transition with peer (fix 1.6 send path + 2.3 gates)

Steps:
1. Host + peer, peer torch ON, cross a level changer together (host initiates or peer walks in → PEER_LEVEL_REQUEST).
2. After arrival, peer opens inventory.

Expected:
- Peer arrives with gear intact, outfit worn; proxy on host shows outfit visual.
- Peer's load screen holds until world populated (existing behaviour, now ack-gated).

Log greps:
- Peer: `LOAD_LEVEL | cross-level transition — load-screen hold armed` — must appear
  (proves the ack global was read back true; fix 2.5).
- Peer: `! [xrRazom] LOAD_LEVEL | OnLoadLevel did NOT issue ChangeLevel` — must NOT appear.
- Host: `Sent PEER_LEVEL_REQUEST` / `Received PEER_LEVEL_REQUEST` as usual;
  `! [xrRazom] PEER_LEVEL_REQUEST: invalid gvid=` must NOT appear (fix 1.2).

## T3 — Peer disconnect mid-join, then rejoin (fixes 1.1, 2.2, 1.5a)

Steps:
1. Host in-game. Peer connects and, **while the join bulk is streaming** (world still loading / "Connecting"), kill the peer process (Sandboxie terminate — simulates a hard drop).
2. Wait ~10 s (GNS timeout), confirm host logs the disconnect.
3. Restart peer, rejoin the same host.

Expected:
- Rejoin fully populates the world (NPCs, items, tasks). No infinite load screen.
- No crash on host at drop time (poll-thread race fix 1.5a).

Log greps (host):
- `Peer disconnected: netid=` (or `conn=N (unregistered)` if it dropped pre-HELLO).
- On rejoin: a fresh join bulk runs (`sync_join_all` / `emit_join_sync_to` activity,
  proxy spawn). If the world comes up empty, grep for
  `HOST: dropping deferred CLIENT_READY from stale conn=` — its presence with a
  correct rejoin is the fix working; an empty world without it is a regression.
- After any session end: next session must show NO handlers firing for old-session
  messages right after start (fix 1.1 — deferred queue cleared). Watch the first
  seconds after `end_session:` for out-of-place ALIFE/INV/container handler spam.

## T4 — Host quick-load with connected peer (fixes 2.2, 2.3)

Steps:
1. Host + peer in session, both in-game, peer has data in the save's sidecar.
2. Host quick-loads (F9 → same-level save).
3. Repeat once more immediately (back-to-back quick-loads).

Expected:
- Peer receives LOAD_LEVEL (same-level reload → disconnect + auto-rejoin) and comes back in.
- No stale CLIENT_READY replay against the pre-load world; broadcast resumes normally
  (no permanently-frozen NPC sync after the load — fix: `m_broadcast_resume_at` reset).

Log greps (host):
- `on_host_save_load: state reset complete`
- `HOST: replaying N deferred CLIENT_READY` — only for peers still connected.
- No `dropping deferred CLIENT_READY` unless a peer actually dropped mid-window.

## T5 — Host quits to menu with peer connected; then solo new game (fixes 2.1, K-HIGH scope)

Note: per design review, the host cannot reach New Game with a live session — quitting
to the main menu (`OnMessageQuitGame`) already runs `xrr_end_session_safe()`. This test
verifies that assumption AND the session-state clears behind it.

Steps:
1. Host + peer in co-op session (peer joined with a non-actor faction, e.g. bandit).
2. Host: ESC → quit game to main menu. Peer should get kicked/session-lost.
3. Host: start a SOLO new game, faction "Loner" (default).
4. **Peer machine:** after the kick, also start a SOLO new game.

Expected:
- Step 2: peer sees session-lost message (with reason).
- Step 3: host solo game starts as chosen faction, no xrRazom session residue.
- Step 4: **peer's solo character is community "actor"/chosen faction — NOT the co-op
  faction** (fix: pending faction cleared in end_session + `XrrIsConnected` gate).

Log greps (peer):
- `end_session:` fired at kick.
- On the solo new game: `on_game_load(xrr): applied pending faction=` must NOT appear.

## T6 — Join-reject shows the real fingerprint reason (fix 2.6a)

Steps:
1. On the peer install, temporarily add/enable any small addon (or edit a config value)
   so the merged `pSettings` CRC differs. Restart peer.
2. Peer joins the host by IP.

Expected:
- Peer's dialog shows the mods-mismatch message **localized to the game locale**
  (ukr: "Ваші моди не збігаються з модами хоста…") — NOT the generic
  "connection failed" text. (Close reasons now travel as string-table tokens —
  ui_xrr_mods_mismatch / ui_xrr_version_mismatch — translated on the peer.)

Log greps:
- Host: `HELLO rejected: config mismatch (peer=XXXXXXXX host=YYYYYYYY)`
- Peer: `Disconnected from host: ui_xrr_mods_mismatch` (token appears raw in the log)

Cleanup: revert the addon/config change on the peer.

## T7 — Nickname change + reconnect (fix 1.5c) and connect storm (fix 1.5b)

Steps:
1. Peer: change player name in MCM while at the main menu, immediately join host by IP.
2. Repeat join/cancel (ESC on the connecting box → EndSession) 3–4 times in quick
   succession, then join for real.
3. If a second peer install is handy: have both connect at the same moment.

Expected:
- No crash/hang on either side at connect time (nickname snapshot + deferred accept).
- Host sees the NEW nickname in HELLO logging / peer list.

Log greps (host):
- `Host accepted incoming conn=N: AcceptConnection=1 poll_group_set=1` — now logged
  from the main-thread drain; must still appear once per incoming peer.
- Peer: `Connected to host, HELLO sent`.

## T8 — Peer rejoin after death/reload: stats & condition not zeroed (fix 2.1)

Steps:
1. Host + peer play a bit (peer earns a kill/stat, gets somewhat hungry/thirsty).
2. Peer disconnects cleanly (menu), rejoins.
3. After rejoin + a minute of play, host saves; inspect sidecar / peer PDA stats.

Expected:
- Peer's PDA statistics and satiety/thirst/sleep survive the rejoin — not reset to
  fresh-character defaults (fix: stats/condition reporters re-armed in end_session,
  so the peer waits for the host RESTORE before reporting).

Log greps (host): no zeroed-blob PEER_STATS/PEER_CONDITION persisted right after the
rejoin (hard to grep directly — verify via PDA stats screen on rejoin instead).

## T9 — Solo smoke (baseline unchanged)

Steps:
1. Pure solo (no hosting, no MCM auto-host): new game, run around, toggle torch,
   save/load, cross a level changer.

Expected:
- Zero behavioural difference; no `[xrRazom]` session activity beyond init lines.
- No `capture_equipped`, no PLAYER_EQUIPPED sends (session-gated).

---

### Code-review-only items (no in-game scenario)

- 1.2/1.3/1.4 malformed-packet resilience (gvid bounds, artifact-paths truncation,
  r_str_raw wrap) — defensive; exercised only by corrupt/hostile packets.
- 2.3 `m_join_complete` reset in reset_level_state — `is_join_complete()` currently
  has zero callers; the reset just de-mines it for future consumers.
- 2.6b lost-OnConnected (`L==nullptr` consume) — timing-dependent; covered incidentally by T7.

### Known behavioural trade-off (accepted)

Genuine outfit UNEQUIP no longer clears `pd->armor_section` in PeerDb (the `[0]`-guard
treats "" as "unknown", not "unequipped"). Restore may re-equip an outfit the peer had
moved to the ruck at disconnect. Item place is still tracked via INV_ITEM_OP mutates.
