# Plan 5 — Sender-side polling hygiene

Status: **implemented 2026-07-04 (uncommitted, awaiting live session)**, with
two deliberate deviations: (1) cheap-key-first compare SKIPPED — the 250 ms
throttle alone cuts the cost 15×, and a key pre-pass risks missing a trigger
for marginal gain (simplicity-first); (2) `flush_actor_shots` NOT peer-gated —
the flush also clears the shell accumulator, so skipping it while peerless
would bank shells and burst-replay them on the first join (comment at the
call site). Gated: `poll_equipped` + `xrr_player_sync_tick` on the host side.
Gate: none (each item is small and self-evidently wasteful); still verify
with the Plan-1 `xrr: player sync` zone if it lands first.

## Goal

Stop paying per-frame costs for human-timescale polling, and stop running
sender machinery on a peerless auto-hosting player (solo player with MCM
auto-host enabled — `is_session_active()` is true from world entry,
`xrr_net_manager.h:42`).

## Evidence / why

Audit items 4 and 6.

- `xrr_player_sync_poll_equipped` (`xrr_player_sync.cpp:954`) runs every tick
  from `xrr_net_manager.cpp:716` with no throttle: builds 6+ `xr_string`s
  (visual/outfit/helmet/weapon/detector/torch), `resolve_proxy_weapon`,
  2–3 `smart_cast`s — to detect changes that happen at human speed.
- Peerless host: `xrr_player_sync_tick` (`:539`) samples + serializes actor
  state at ~17 Hz and hands it to `send_rpc_all_unreliable` (empty loop);
  `flush_actor_shots` likewise; `poll_equipped` full cost. Broadcast family
  is correctly gated on peers; the PLAYER_* family is not.

## Design

### A. Throttle `poll_equipped` to 250 ms + cheap-compare first

- Add `u32 equipped_next_poll_ms` to `XrrPlayerSyncState`; early-return until
  `Device.dwTimeGlobal` passes it (same pattern as `update_connection_health`,
  `xrr_net_manager.cpp:853‑857`). 250 ms keeps worst-case equip-visual latency
  well under perception threshold for a *remote* avatar and matches the
  async slot/ActiveItem race guard already inside the function (:996‑1006).
- Reorder comparison: before building any strings, compare cheap keys —
  active item `object_id()`, slot ids from `ItemFromSlot(OUTFIT_SLOT/…)`
  (pointer/id compare), `GetAddonsState()`, fire mode, GL mode, torch bool.
  Only on a cheap-key change (or the 250 ms baseline-seed path) build the
  section strings and run the full existing compare+send. Visual
  (`cNameVisual`) is a `shared_str` — compare the pointer, not an
  `xr_string` copy.
- `xrr_player_quickslots_poll` (`:1174`): already allocation-free compares;
  fold under the same 250 ms gate for symmetry (it's peer-only).

### B. Gate PLAYER_* senders on peers actually existing

Host side only (peer side must keep sending to its host):

- In `update()` (`xrr_net_manager.cpp:777‑785`): for the host branch, add
  `&& !m_players.peers().empty()` to the `xrr_player_sync_tick` and
  `flush_actor_shots` conditions. (`send_up_or_fanout`/`send_rpc_all` on
  empty peers is a no-op loop, but the *sampling/serialization* above it is
  the cost being removed.)
- `poll_equipped` / quickslots calls (`:716‑717`): same guard for the host
  case (peer case unchanged — it reports upward regardless).
- Death edge safety: `xrr_player_sync_tick` owns the alive→dead PLAYER_DIED
  edge (`:567‑581`). If the host dies with zero peers and a peer joins later,
  join-time `xrr_player_sync_send_full` + the restore path already reseed
  state; verify PLAYER_DIED-while-empty is irrelevant (no receiver existed to
  miss it — a joining peer learns death state from the join snapshot). Test
  explicitly (validation 3).
- AFK counter / push-residual inside the tick (`:584‑603`): push residual can
  only be non-zero if a peer pushed us (requires peers); AFK matters only to
  peers. Gating the whole tick is safe; leave a comment.

### C. (Bundled trivial) counter for skipped polls

One Plan-1-style counter `equipped_polls_run / equipped_polls_skipped` for a
single session, then delete — confirms the throttle actually bites at 60+ fps
and that changes are still caught (baseline sanity).

## Steps

1. A + C in one commit. 2. B in a second commit.
2. Stan: in-game checks per validation; both commits after verification.

## Validation

1. Equip flow, host + peer: swap weapons rapidly, holster, PDA in hand,
   toggle torch, attach addons, change fire mode, GL mode, swap
   outfit/helmet — remote avatar reflects each within ~¼ s; no missed
   states after rapid A→B→A swaps (the baseline-compare design is
   last-state-wins, so A→B→A within 250 ms correctly resolves to A — i.e. no
   change on the wire; verify no desync).
2. Peerless-host: enable MCM auto-host, play solo 10 min — `xrr: player
   sync` zone ≈ 0; then have a peer join mid-session: full state arrives
   (equipped, quickslots, position) via the join path; then host dies with
   zero peers, peer joins: death state correct.
3. Peer side unchanged: peer→host reporting cadence identical.

## Risks / rollback

- Missed equip edge inside the throttle window resolving to a stale remote
  visual — the existing design is already poll-based (it can only ever see
  the latest state), so the throttle changes latency, not correctness.
- B's death-edge reasoning is the only subtle bit; validation 3 covers it.
  If a hole is found, keep the death-edge sub-block running unthrottled and
  gate only the sampling/serialization below it.
- Rollback: two independent commits.

## Done when

Validation passes; zone/counter numbers recorded below.

## Results

*(fill after A/B)*
