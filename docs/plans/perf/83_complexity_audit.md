# 83 — Algorithmic-complexity audit (code-only sweep, 2026-08-18)

Three parallel doc-blind sweeps over the full xrRazom tree (`sync/`,
`net/`+`core/`, `ai/`+`mirror/`+`player/`), hunting cost that *scales* —
the class W6/W7 belonged to. Everything below is tree-verified with
file:line; no claim originates from a plan doc. Tiers are by when the cost
bites, not by elegance.

---

## Tier 1 — bites at CURRENT scale (2 players, GAMMA), never exercised by our captures

1. **`xrr_send_relation_sync` walks all of `Level().Objects` per connected
   peer bullet** — `sync/xrr_relation_sync.cpp:331`, called unconditionally
   from `xrr_handle_peer_npc_hit` (`net/xrr_rpc_npc_hit.cpp:173`).
   O(objects) smart_cast sweep + a reliable packet **per bullet that hits an
   NPC**. A peer on full-auto in a firefight = tens of full sweeps/second.
   The `pers_count < 128` guard does not bound the walk (it counts nonzero
   goodwill only). **Our W2 capture fired at a wall — no NPC hits — so this
   never showed.** The worst finding in the tree.
2. **`host_discovery_sweep` join freeze** — `sync/xrr_pda_stash.cpp:350`:
   entire a-life registry (no online filter) × 6 spot types ×
   `HasMapLocation` (itself a linear scan over all map locations), plus a
   `shared_str` per probe, all in ONE frame at first peer join; each hit
   additionally triggers the 8192-entry news-i18n copy+sort (finding 6).
   Multi-second host freeze on a mature save — likely a known-but-
   unattributed join hitch.
3. **`dispatch_pending` backlog bookkeeping is O(D²)** —
   `net/xrr_net_rpc.cpp:1011-1201`: ~8 full traversals + 2 moves of the
   whole deferred backlog per frame while only 4 ms of real dispatch runs;
   `m_deferred` is unbounded. A transient flood grows the very cost that
   prevents draining it — the exact spiral `DISPATCH_BUDGET_MS` exists to
   prevent.
4. **W8 latch escape hatch (regression in `499f8c205`-era work)** —
   `net/xrr_net_rpc.cpp:959-1005`: a world-gated `STATIC_LIVE_SET` re-arms
   `m_join_flow_pending` every frame for the whole peer world-build window,
   so `dispatch_pending_join` swap-and-resplices the entire (peaking) queue
   per frame exactly when it's least affordable — the early-out defeats
   itself. Fix shape: separate world-gated flag consulted with a cheap
   `ai().get_alife()` check before swapping.
5. **`broadcast_reliable` copies the payload once per peer** —
   `net/xrr_net_rpc.cpp:446-454`: per-connection `make_packet` alloc+copy;
   `broadcast_unreliable` already builds one packet outside the loop. Lands
   hardest on the big reliable join payloads. Mechanical fix.
6. **`disg_eval_proxy` full object walk per disguised peer at 4 Hz** —
   `sync/xrr_relation_sync.cpp:1336`, no distance cull, no early-out
   equivalent to `disg_unpin_allies`'s gate. Active whenever any peer wears
   a disguise (a normal GAMMA activity).
7. **`m_sent`/`m_peer_sent` leak on the Phase A.5 prune path** —
   `ai/xrr_ai_broadcast.cpp:1065-1066` erases only `m_alive_npcs`; the
   per-entity baseline (with an `xr_string`) and the whole per-peer map
   survive until level transition. One-line fix (erase all three).
8. **`mark_explosion_area` full object rescan per explosion** —
   `sync/xrr_physics_sync.cpp:535` — the one physics scan that never got
   the cursor treatment; a grenade volley stacks several full walks into
   one frame.

## Tier 2 — bites at scale (3+ peers, 50+ NPCs, warfare), structural

9. **The broadcast amortization cap starves the LOD design** —
   `ai/xrr_ai_broadcast.h:25` + `.cpp:1085-1151`: actual per-NPC rate is
   `tick_rate × 20 / eligible`; at 100 eligible NPCs a NEAR-band NPC gets
   12 Hz instead of 60, the positional cursor makes rotation unfair, and no
   priority ordering exists. Failure mode is "peers look choppy", invisible
   in host frame stats. Compounding design flaw: `target_period_ms` keys
   its load metric off ALL registered NPCs, not eligible ones
   (`:930-936` vs `:1040`) — a big map double-penalizes exactly the NPCs
   peers watch. Fixing the metric is prerequisite to fixing the cap.
10. **Phase A.5 eligibility is an uncapped O(NPCs × peers) floor per 16 ms
    tick** (`ai/xrr_ai_broadcast.cpp:1023-1063`) and **the crow rebuild runs
    the same geometry per FRAME** (`mirror/xrr_mirror_registry.cpp:661-729`)
    — ~2× more often than the 60 Hz consumer, for a set that changes only on
    peer view/NPC movement. Dirty-flag or coarse spatial hash territory.
11. **Per-NPC reliable edges are un-batched** — planner/control/weapon edges
    each pay the per-peer packet copy (finding 5) per NPC per state change;
    up to ~1200 reliable sends/s in a big firefight. NPC_SHOTS already
    batches per tick — the pattern exists.
12. **`warfare_visible` is O(squads²) every 500 ms on the peer**
    (`sync/xrr_squad_sync.cpp:690`) — fine at 50 squads, catastrophic at
    1000 (warfare).
13. **News i18n decompile copies+sorts the 8192-entry name map per news
    line** (`sync/xrr_news_i18n.cpp:443`) — continuous under warfare.
14. **Host ingest capped at 64 msgs/frame while relay is O(P²)**
    (`net/xrr_net_manager.cpp:580-605`) — the first hard ceiling as peer
    count rises. **33+ peers is release-build UB** (u32 masks,
    `ai/xrr_ai_broadcast.cpp:1014`) — clamp costs nothing.
15. **Join-path id-space scans** — `host_lease_owner_of` O(peers × 2048)
    per promotion with no reverse index; `host_mint_possession_id` re-walks
    the block table per minted item (`core/xrr_id_space.cpp:435-521`).
    ~3M+ comparisons per joining peer; invisible in steady state.

## Tier 3 — hygiene: allocation churn, linear scans, unbounded growth

- Per-tick function-local scaffolds that should be capacity-retaining
  members: AI broadcast tx/eligible (`ai/xrr_ai_broadcast.cpp:974-1018`,
  ~400-900 allocs/s), physics/corpse tick vectors
  (`sync/xrr_physics_sync.cpp:690`, `xrr_corpse_sync.cpp:148`), per-fanout
  `conns` vectors (`net/xrr_net_manager_send.cpp:99-131`).
- Per-message string churn: `XrrPeerDb::find` 2 allocs per lookup on the
  PLAYER_STATE path (`player/xrr_peer_db.cpp:15-33`); pstor 5 s full rescan
  (`sync/xrr_peer_pstor.cpp:352`); party-HUD O(P²) accessors with
  `std::advance` over an unordered_set (`net/xrr_net_script.cpp:247`).
- Hot-path helpers: `xrr_is_mirror_npc` hashed ~10-12×/mirror/frame from
  engine UpdateCL sites (cache a bool on the object);
  `xrr_find_nearest_proxy` re-resolves instead of using the per-frame view
  cache (`mirror/xrr_mirror_registry.cpp:514`); nameplates run
  `CalculateBones` before the off-screen cull (`ui/xrr_nameplates.cpp:140`);
  kinematic interp runs 4 dynamic_casts before its epsilon gate
  (`sync/xrr_physics_sync.cpp:398`).
- Burst-quadratic queue dedups: corpse-broadcast/npc-snapshot/parts-resync
  pending scans (O(k²) on a squad wipe), `XrrNpcInventoryQueue` mid-vector
  erase + linear `has_pending`.
- Unbounded session growth: `s_destroyed_ids` (grows the JOIN payload
  monotonically — the one that matters), talkable maps, `m_culled`,
  `s_synced_containers` (TTL only on lookup), `s_se_last_crc`, `XrrPeerDb`
  (nickname-keyed, remote-extensible), HELLO manifest accepts 65535
  wire-controlled string allocs pre-auth (`net/xrr_net_handshake.cpp:156`).
- Diagnostics perturbing measurement: `s_rpc_out_stats.maybe_log()` per
  send per peer (`net/xrr_net_rpc.cpp:429`) — belongs at frame boundary.

## Verified clean

`xrr_buf` growth policy, lua_call helpers, perf-stats struct, handler
dispatch O(1), single inbound copy per message, sched peer-view refresh,
tombstone pruning, the join/world-entry one-shot registry walks (intended),
and every early-out-on-empty queue drain in `sync/`.

---

**Method note:** all three sweeps were instructed to ignore `docs/` entirely
— every claim above was read from the tree. This audit exists because two
stale-doc incidents and one wrong-recommendation incident (ladder 81) showed
doc-derived claims can't be trusted un-grepped.

---

## Verification addendum (2026-08-18, claim-by-claim re-audit before fixing)

Every claim above was independently re-verified against the tree before any
fix landed. Confirmed as written: 1, 2, 3, 5, 6, 7, 8, 9, 11, 12, 13, 15,
T3-a/b/c. Corrections to the record:

- **Item 2:** the copied+sorted 8192-entry structure is the *name journal*
  (`s_name_map`, `NAME_MAP_MAX=8192`); the template ring journal touched by
  the same `decompile()` is 512 entries. Cost as claimed, attribution refined.
- **Item 3:** "~8 full traversals" holds only with `g_xrr_rpc_stats` /
  `g_xrr_perf_probe` enabled; the default release path was 6 traversals +
  2 moves. The O(D)-bookkeeping-per-frame spiral was real either way.
- **Item 7:** worse than claimed — not just a leak. A stale `m_sent` /
  `m_peer_sent` baseline surviving id reuse produced wrong first deltas and
  suppressed/spurious weapon-change edges.
- **Item 10: partly DEBUNKED.** The crow rebuild's per-frame cadence is
  deliberate design, not overrun: its consumer (`AlwaysTheCrow` via
  `xrr_peer_wants_crow_id`) runs per engine frame too, and
  `xrr_mirror_registry.cpp` (crow-set comment block) documents the inversion
  that made each consumer call O(1) at the price of one per-frame rebuild.
  There is no 60 Hz consumer to be "2× faster than". The Phase A.5
  O(NPCs × peers) eligibility floor is real, but a dirty-check can't help
  (detecting a position change costs the same distance math) and throttling
  the crow cadence changes host-side simulation fidelity — no behaviour-safe
  fix exists inside this item; left as-is.
- **Item 14: DEBUNKED in practice.** The handshake already hard-rejects
  joins at `max_players` (`xrr_net_handshake.cpp`, `ui_xrr_session_full`),
  and `xrr_max_players` is console-clamped to [1,4]
  (`console_commands.cpp`) — the 33-peer u32-mask UB is unreachable. A
  one-line release clamp was still added next to the `VERIFY` in
  `xrr_ai_broadcast.cpp` as insurance against a future cap raise. The
  64/frame host ingest cap and O(P²) relay are inherent star-topology
  properties, not defects.
- **Item 15:** the dominant cost is `host_lease_owner_of` (O(peers × 2048)
  per promoted item, all session long, not join-only); the
  `host_mint_possession_id` block walk is O(≤256) (block table), not ~2048 —
  that constant belongs to `LEASE_INITIAL`.
- **T3-e:** "4 dynamic_casts" overstated — 1 `smart_cast` + 3 virtual
  accessor calls before the epsilon gate. The hoist was still safe and done.
- **T3-d** (`xrr_is_mirror_npc` per-frame hashing from engine UpdateCL
  sites): mechanism plausible but the per-mirror-per-frame count was not run
  to ground; needs its own engine-side pass before caching a bool on the
  object. Not fixed in this round.
