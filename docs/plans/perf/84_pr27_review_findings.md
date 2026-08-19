# 84 — PR #27 review findings (8-angle sweep + per-candidate verification, 2026-08-18)

Review of `develop...perf/host-optimization` (PR #27, proto 78). Eight parallel
finder angles (line-by-line, removed-behavior, cross-file, reuse,
simplification, efficiency, altitude, conventions) produced ~45 candidates,
deduplicated to 17; each survivor got an independent verifier with a
CONFIRMED / PLAUSIBLE / REFUTED verdict. Everything below is tree-verified
with file:line. Refuted candidates are recorded at the bottom so the next
round doesn't re-litigate them.

---

## Correctness — confirmed

1. **NPC_EDGE_BATCH inverts reliable wire order vs shots/death** —
   `net/xrr_net_manager.cpp:1074/1079`. Weapon-change / control-edge /
   planner-edge messages used to ship at event time on the reliable stream;
   now they sit in `m_edge_buf` until `flush_edges`, which runs *after*
   `flush_npc_shots`. Same-tick swap+fire: the peer replays shots via the
   mirror's live `ActiveItem` (`mirror/xrr_mirror_apply.cpp:279`) — the old
   weapon. Worse: an edge queued for an NPC that dies the same frame arrives
   after the immediately-sent `NPC_DIED`; `apply_weapon_change` resolves
   corpses (`is_mirror_or_corpse`) and `ensure_weapon`
   (`mirror/xrr_mirror_weapon.cpp:319-396`) has no alive guard, so a late
   edge re-populates `m_weapons` for a corpse that `move_to_dead`
   (`mirror/xrr_mirror_registry.cpp:126-165`) just cleared — breaking its
   weapon-released-exactly-once invariant.

2. **Clean-check anchor parks NPCs; rising edges lost or late** —
   `ai/xrr_ai_broadcast.cpp:1119/1194`. The due-gate moved from
   `last_sent_tick` to `last_checked_tick`, which now advances on clean
   checks — an unchanged NPC leaves the eligible set for a full band interval
   (out-of-cone skip 12 ≈ 0.8 s at the 66 ms overload period). The monster
   `xrr_action` rising edges and stalker planner edges are detected only
   inside `extract_and_dispatch_global` (`:894-947`, `:950-961`); a rise+fall
   completing inside the parked window loses the BEGIN entirely, the
   chokepoint END hits the peer's capturer guard
   (`mirror/xrr_mirror_apply.cpp:1275`) and is dropped — the mirror never
   plays the ability. Old code left unchanged NPCs due every tick. Also
   shaves the cone leave-grace (`last_in_tick` refresh only on due checks).

3. **Eligible-count load metric defeats the crowd throttle** —
   `ai/xrr_ai_broadcast.cpp:987`. `target_period_ms` now feeds on
   `m_eligible_count` (≈ population/skip) instead of `m_npc_count`; on a
   400-NPC / 2-peer map the old load 800 → 66 ms period, the new eligible
   union routinely undercuts the 300 threshold → period pins at 16 ms. The
   Phase A.5 walk (`:1084-1124`) is an unconditional per-tick scan of all
   `m_alive_npcs` (net_Find + per-peer `relevance_skip` geometry) — ~4× CPU
   on exactly the dense-map case the throttle protected. Doc 83's own item 10
   documents that walk as an uncapped O(NPCs × peers) floor; item 9's metric
   switch never weighed against it.

4. **PEER_PROGRESS_DELTA baseline windows drop cascade credit** —
   `sync/xrr_relation_sync.cpp:724` + `player/xrr_peer_proxy.cpp:657`. Two
   ≤500 ms loss windows: (a) adoption — cascade rank/rep landing on the proxy
   between `spawn_peer_proxy` (`fwd_base_valid = false`) and the first
   `forward_progress_delta` is folded into the adopted baseline and never
   forwarded; the peer's PEER_PROGRESS echo then resets the proxy, erasing it
   host-side. (b) teardown — `release_player_dummy`
   (`net/xrr_net_manager.cpp:1395-1411`) does no flush, so drift earned in
   the final ≤500 ms is lost and the respawn re-seed uses the pre-kill
   `pd->rank`. Fix shape: flush in release while the connection is up +
   adopt the baseline from `pd->rank` at spawn instead of lazily.

5. **ARTIFACT_POS delta gate ignores patrol-vertex changes** —
   `sync/xrr_artifact_sync.cpp:139`. `ArtSentState` holds only `pos` +
   `last_ms` (`:35`); `GetPatrolVertexId()` (`:149`) is serialized but never
   compared, so a vertex re-bind with <5 cm movement is withheld until the
   2 s keepalive. Peers simulate artifacts locally (physics shells +
   `FollowByPath`), so a peer-side displaced copy sits wrong up to 2 s — and
   the keepalive is one unreliable datagram, so a single loss stretches it to
   ~4 s. Fix shape: add the vertex id to the sent-state compare.

## Correctness — plausible

6. **W5 frame guard cuts join-burst dispatch capacity ~4×, untested** —
   `net/xrr_net_manager.cpp:645`. Pre-guard, host actor + each peer avatar's
   `UpdateCL` each ran `dispatch_pending` with its own
   `DISPATCH_BUDGET_MS = 4` (≈16 ms/frame drain on a 3-peer host); now 4 ms
   total. Combined with the persistent `m_deferred` backlog, a multi-peer
   join flood can grow the backlog for seconds, starving pass-3b traffic.
   W5's verification (plan 81) was steady-state only. The dt-inflation half
   of the original candidate is *refuted* — that was the documented bug W5
   deliberately fixed, with measured before/after.

## Cleanup — confirmed

7. **Kill stats suppress + reimplement vanilla's classifier** (altitude) —
   `net/xrr_rpc_npc_hit.cpp:183` +
   `xrRazom/gamedata/scripts/xrr_patch_common.script:2822-2837`.
   `patch_game_statistics_avatar_killer` unconditionally returns for avatar
   kills while C++ hard-codes `rel >= 1000 / <= -1000` — the tree's *third*
   restatement of the faction thresholds (`sync/xrr_squad_sync.cpp:127-128`,
   `sync/xrr_relation_sync.cpp:1238`, no shared constant). On GAMMA any mod
   overriding `game_relations` thresholds or the classifier silently
   diverges for peer kills only. The established idiom is in the same file:
   `patch_heli_kill_attribution` (`:325-354`) computes credit inside the
   wrapped Lua callback and forwards via `XrrAlife():SendStatIncrement` —
   vanilla (modded) logic stays the single source.

8. **Edge batch pays per-edge alloc + double buffer copy** (efficiency) —
   `ai/xrr_ai_broadcast.cpp:585-599/604-616`. `queue_edge` builds a fresh
   `XrrWriter` (bare `xr_vector<u8>`; first write mallocs) per edge then
   insert-copies into `m_edge_buf`; `flush_edges` copies up to 32 KB into
   another fresh writer just to prepend the u16 count — under exactly the
   busy-tick load the message was minted to cheapen, on top of the caller's
   own per-edge payload writer. Fix shape: seed `m_edge_buf` as an
   `XrrWriter` with a 2-byte count placeholder patched at flush (the
   `xrr_artifact_sync.cpp:163` / `pstor_patch_u16` idiom) — identical wire
   bytes, zero per-edge allocations, one less full copy.

9. **`broadcast_reliable` duplicates `send_reliable`'s body** (reuse) —
   `net/xrr_net_rpc.cpp:460-476` vs `:417-436`. Invalid-conn check, stats
   record, reliable send, and the "RELIABLE SEND FAILED … receiver will
   desync" logging are copied verbatim; the drop-not-retry policy comment
   has already drifted. Fix shape: private
   `send_reliable_pkt(conn, type, pkt)` taking the pre-built packet — keeps
   the single-build fan-out optimization with one copy of the semantics.

10. **`XrrPeerDb::find`: linear scan + duplicate case-fold**
    (simplification) — `player/xrr_peer_db.cpp:22-50`. O(1)
    `unordered_map` lookup replaced by a linear scan with a hand-rolled
    `xrr_key_matches_ci`; all ~25 callers now pay O(entries × strlen) while
    the allocation it saves survives anyway (hot caller still builds
    `xr_string nick` by value, `net/xrr_rpc_player_sync.cpp:97`; SSO covers
    short nicknames). If `to_lower` (`:7-13`) and the comparator's fold
    (`:28`) ever diverge, `find` misses entries the map holds and `ensure`
    mints duplicate peer records. Fix shape: fixed stack-buffer lowercase +
    `m_db.find` — one fold, hash lookup kept.

## Cut by the 10-finding cap (confirmed, lower severity)

- **Ready-conns loop pasted three times, fourth copy unfixed** —
  `net/xrr_net_manager_send.cpp:99-133` got three per-function static
  scratches over the same peers→conns loop; `send_rpc_all_except`
  (`net/xrr_net_manager.cpp:1498-1511`) still allocates fresh per call
  (event-driven callers only, so low heat). One
  `ready_conns(exclude, include_joining)` helper covers all four.
- **Session measurements baked into comments** —
  `sync/xrr_squad_sync.cpp:276/854` carry "measured ~8 ms per hit" — the
  user-global CLAUDE.md no-session-chronology rule; the number belongs in
  plan 81 (already cited there).

## Refuted candidates (do not re-raise without new evidence)

> Two more rounds ran after this sweep (both recorded below). Everything they
> refuted is folded into this section as well, so this list stays the one place
> to check before re-raising anything. Entries tagged **[R1]** were refuted by
> the validation round, **[R2]** by the review of that round.

- **[R1] Finding 1's corpse half — a late edge re-populating `m_weapons` for a
  corpse.** Unreachable: `queue_edge` and `flush_edges` are adjacent inside a
  single `XrrNetManager::update()`, and Phase A.5 skips `!g_Alive()` NPCs, so no
  `ALIFE_NPC_WEAPON_CHANGE` can survive a `NPC_DIED`. The chokepoint `*_END`
  edges that *can* straddle a frame are all capturer-guarded on the peer
  (`mirror/xrr_mirror_apply.cpp`). No guard was added — it would guard a state
  that cannot occur. The *ordering* half of finding 1 was real and is fixed.
- **[R1] Finding 2's lost-edge half — band-parked NPCs losing ability BEGINs.**
  By design, not a defect. `due_mask` is a UNION over peers, so an entity is
  extracted at the *fastest* interested peer's band; NEAR is `XRR_SKIP_NEAR == 1`
  and never parks. An entity parked for a full window is one that every peer is
  >50 m from or has out of cone — and the peer's capturer guard then correctly
  ignores the trailing END, because no capture was started. The *leave-grace*
  half was real and is fixed.
- **[R1] Finding 4(a)'s fix shape — "adopt the baseline from `pd->rank` at
  spawn".** The window is real; the fix is unsound and must not be re-attempted.
  See the Corrections section below for the `NO_RANK` mechanism. Adoption stays
  lazy.
- **[R1] Finding 7's premise — `increment_npc_statistic` writing npc-table
  rank/rep onto the proxy.** Stale, from the retired `CProxyStalker` era. It
  gates on `IsStalker`, whose clsid list excludes `CLSID_XRR_PEER_AVATAR`
  (`clsid_game.h:26`), so it already declines an avatar — as does
  `bind_monster`'s NPC-killer branch, on the same gate. A guard for either would
  be dead code.
- **[R2] "Flushing edges before shots newly breaks fire-then-swap."** Refuted as
  *newly*: on develop the weapon change was sent from inside `on_host_tick`,
  which runs earlier in `update()` than `flush_npc_shots`, so develop's order was
  already change-then-shots. The PR inverted it; the fix restored it. The
  underlying observation stands as a **pre-existing limitation** —
  `m_pending_shots` is `host_id -> count` with no intra-tick ordering, so
  fire-then-swap within one tick is unrepresentable in either order. Removing the
  ambiguity needs a sequence number on the shell batch (or folding shots into
  `NPC_EDGE_BATCH`), which is its own item.

- **`m_pending_explosions` unbounded growth on peerless host** — the only
  caller chain is already peer-gated one frame up
  (`sync/xrr_destroyable_sync.cpp:93-95`, `has_active_peers()`), and
  `XrrPhysBroadcast::reset()` clears the vector on transition/teardown
  (`sync/xrr_physics_sync.cpp:610`).
- **Stale pre-join edges delivered to a new peer** — `flush_edges` clears
  unconditionally and `send_rpc_all` filters on `is_ready`; a joiner enters
  `peers()` at HELLO (opening the flush gate, discarding solo-accumulated
  edges) thousands of ticks before readiness. Residual: bounded ≤32 KB idle
  buffer during solo auto-host; a peers-empty early-out in `queue_edge`
  would be cosmetic.
- **Squad amortized pass resumes stale after peerless gap** — the freeze is
  only reachable with zero connected peers, stale completions have no ready
  recipient, and `sync_join_all` runs `host_scan()` (fresh synchronous
  collect) before the joiner's catch-up payload is built.
- **`s_rel_sync_slots` never cleared across sessions** — flush tick runs
  under `game_live` (not session-active), so slots self-erase one window
  after expiry; a raced survivor is O(1)-gated in `xrr_send_relation_sync`
  (`:280-284`) unless the id is a live proxy — worst case one redundant,
  correctly-owned packet.
- **PLAYER_STATE coalesced-husk replay in pass 3b** — real defect (stale PS
  re-dispatched after the newest; no sequence guard in
  `handle_player_state`), but byte-identical on develop; this PR changed
  nothing observable. Worth its own fix: clear skipped husks in pass 3a.
  One PR-introduced nit: the comment at `net/xrr_net_rpc.cpp:1103-1104`
  ("PLAYER_STATE … never defer") is inaccurate for coalesced-away husks.

---

## Validation round (2026-08-19) — verdicts + fixes

Every finding above re-checked against the tree. Working tree only; **not built,
not run in-game**.

### Fixed

| # | Verdict on re-check | Fix |
| - | - | - |
| 1 | Half confirmed. The swap-then-fire inversion is real: `on_host_tick` ran before `flush_npc_shots` on develop, so weapon changes led their shells; the batch put them behind. The corpse half is **not reachable** — `queue_edge` and `flush_edges` are adjacent inside one `update()`, and Phase A.5 skips `!g_Alive()` NPCs, so no weapon-change edge can survive a `NPC_DIED`. The chokepoint `*_END` edges that *can* straddle a frame are all capturer-guarded on the peer. | `flush_edges` now runs before `flush_npc_shots`. No corpse guard added — it would guard an unreachable state. |
| 2 | Half confirmed. The leave-grace shave is real: `last_in_tick` was stamped only on the due path, so a band-parked NPC aged out of a grace window it was geometrically inside the whole time. The lost-edge half is **by design and coherent** — `due_mask` is a union, so an entity is extracted at the *fastest* interested peer's band; NEAR is `skip == 1` (never parked), and an entity parked for the full window is one every peer is >50 m from or has out of cone. | `last_in_tick` moved to Phase A.5, where the cone verdict is already computed for every NPC every tick. Phase C keeps it only to seed a create-on-miss entry. Band-gated edge detection left alone. |
| 3 | Confirmed. | Load metric back to `m_npc_count`. The period gates the whole tick and Phase A.5 is population-driven and uncapped, so the due set is the wrong meter. `m_eligible_count` deleted (the stats line reads `eligible.size()` directly). |
| 4 | Teardown (b) confirmed, and it loses more than the finding says: `xrr_snapshot_proxy_relations` captures goodwill only, so the drift is persisted nowhere. Adoption (a) confirmed as a window but its **proposed fix shape is unsound** — see below. | Release calls the new `xrr_absorb_proxy_progress_drift`, which folds the drift into `pd->rank/reputation`; persisting beats forwarding to a peer that is leaving. Adoption left lazy. |
| 5 | Confirmed. Receiver acts on the vertex (`SyncPatrolVertex` + `ForceTransform`); sender never compared it. | Vertex added to `ArtSentState` and to the gate. |
| 7 | Confirmed in substance (line numbers in the finding were stale — the function is at `:870`). | Classification moved into the wrapped Lua callback via `xr_conditions` over `game_relations`' thresholds; C++ keeps `killed_monsters` only. Two tree facts changed the shape from what the finding proposed — see *Corrections* below. |
| 8 | Confirmed. | `m_edge_buf` is an `XrrWriter` seeded with a u16 placeholder patched at flush. Identical wire bytes, no per-edge writer, one less full copy. |
| 9 | Confirmed. | Private `send_reliable_pkt(conn, type, pkt, payload_bytes)`; both paths call it. Fan-out still builds the packet once. |
| 10 | Confirmed. | Back to `m_db.find(to_lower(...))`. One fold, hash lookup, no comparator to drift. |
| 11 | Confirmed. | `XrrNetManager::ready_conns(exclude, include_joining)`; all four call sites use it. An invalid `exclude` means "no exclusion", so an invalid peer conn still reaches the fan-out and is still reported as a failed send. |
| 12 | Weak — a cost magnitude is a legitimate *why*, not session chronology. But it was stated twice. | Reworded to a property of the walk, stated once; the second site references it. |

### Not changed

- **6 (W5 dispatch budget).** The guard restores the budget `DISPATCH_BUDGET_MS`
  already documents as per-frame; running it once per `UpdateCL` was the bug.
  Raising the budget would be tuning without evidence — it needs a measured
  multi-peer join, not a code change.

### Corrections to the findings above

**Finding 4(a)'s proposed fix shape is unsound — do not re-attempt it.** "Adopt
the baseline from `pd->rank` at spawn instead of lazily" cannot work, because at
that point the value the delta will be measured against does not exist yet. The
CSE seed is only an *input* to `CCharacterInfo::Init`
(`character_info.cpp:154`), which calls `SetRank(trader->m_rank)` and then hands
the result to `InitSpecificCharacter` — and that fills an unset rank from the
profile's `RankDef` (`:65-72`). A fresh peer has `pd->rank == 0`, so the guard
`if (pd->rank != 0)` leaves `m_rank` at its constructed `NO_RANK`
(`xrServer_Objects_ALife_Monsters.cpp:171`), which is `-type_max(...)` — a large
NEGATIVE sentinel. Seeding `fwd_rank_base` from it makes the first delta tick
ship `live_rank - NO_RANK` to the peer as earned progress, on **every fresh-peer
join**. Reputation is identical (`NO_REPUTATION`).

That trades a rare ≤500 ms credit loss for a guaranteed large mis-credit, so
adoption stays lazy: the first tick that can read the live object is the first
place the baseline can be taken. 4(b) (the teardown flush) is independent and
was fixed. This was caught by review, after being implemented and reverted.

Two premises in finding 7 were stale, and following them would have shipped bugs:

- **`character_community()` returns `"monster"` for an avatar.** It keys on
  `IsStalker`, whose clsid list excludes `CLSID_XRR_PEER_AVATAR`
  (`clsid_game.h:26`). Classifying with it would have filed every peer kill as
  `killed_stalkers_n`. The wrapper uses `xrr_patch_meet.player_faction`, which
  `xrr_patch_meet.script` already documents as the one safe answer — promoted
  from `local` to module scope rather than restated a second time.
- **`increment_npc_statistic` already declines avatars** on that same
  `IsStalker` gate, so the npc-table over-credit the old comment described
  belongs to the retired `CProxyStalker` era. A guard for it would have been
  dead code. This also voids the same worry for `bind_monster`'s monster
  counter, which is gated identically.

The stale rule in `patch_motivator_death_dispatch`'s comment ("no listener on
this callback may count stats for an avatar killer") was rewritten — it now
records what actually holds: exactly one dispatch per avatar kill, so a listener
that credits the peer counts once.

### Verification status

Lua: `xrr_patch_common.script` and `xrr_patch_meet.script` both parse clean
(luajit `loadfile`). C++: **not compiled** — builds are user-triggered in this
repo. Nothing here has been exercised in-game; the kill-stat, progress-delta and
artifact changes all need a live host+peer run.

---

## Review of the validation round (2026-08-19, 13 findings)

The fix round above was itself reviewed (10 finder angles, xhigh). Verdicts:

### Fixed

| # | Finding | Resolution |
| - | - | - |
| 1 | **CRITICAL** — the eager baseline seed reads an unresolved CSE. `NO_RANK`/`NO_REPUTATION` are `-type_max(int)`, PeerDb entries start at `rank{0}/reputation{0}` (`xrr_net_handshake.cpp:519`), and the `!= 0` guards leave the sentinel in place — so every first join seeded `fwd_rep_base = -2147483647` and the next tick shipped a `+2147483647` delta (signed overflow once `cur >= 1`). | Reverted; adoption is lazy again. The reviewer also noted `CCharacterInfo::SetRank` does not write back to the SE, so the two sources can diverge even after resolution — recorded above. |
| 4 + 8 | `player_faction` strips `actor_` where vanilla does not, so host and peer could land in different `killed_stalkers_*` buckets — and the premise for using it was stale: `patch_character_community_avatar` (`:175`) already makes `character_community` avatar-aware, installed at `:953` before this patch at `:962`. | Wrapper calls `character_community(killer)`, exactly what vanilla calls. `xrr_patch_meet.script` reverted — no promotion, no second answer for an avatar's faction. |
| 5 | The credit block had no host gate, but `xrr_patch_common.apply()` is shared host+client (`xrr_callbacks.script:243`) and peers register dummies — a peer would hit `send_rpc_to` with no peers and log a drop per kill. | `XrrIsHost()` gate added. |
| 6 | `absorb` still lost the forwarded-but-unechoed window: the base advances at send time, `pd->rank` only at the peer's echo, so a peer that drops in between loses the credit. | `forward_progress_delta` now banks `dr`/`dp` into `pd->rank`/`pd->reputation` at send time. PeerDb holds host-side truth continuously; the echo writes the same total (or the peer's clamped version, which should win). |
| 7 | `ready_conns` returned a function-static reference and was public, with `send_rpc_all_except` holding it across the broadcast loop. | Moved to private, lifetime documented. |
| 9 | Tombstone comments (global CLAUDE.md). | Both removed — the C++ kill-credit comment and the `xrr_peer_db.cpp` one that existed only to explain a deleted comparator. |
| 10 | The load meter counted the post-filter live set while the sweep pays `net_Find` for every entry it then discards. | Meters `m_alive_npcs.size()`, read live at the gate. `m_npc_count` deleted (the stats line already used its own local). |
| 11 | `to_lower(xr_string(nickname))` built a temporary and copied it again inside. | `to_lower` takes `pcstr`; all six call sites simplify. |
| 12 | `flush_edges` indexed `buf[0]/buf[1]` on an invariant established 13 lines away. | `VERIFY(m_edge_buf.buf.size() >= 2)`. |
| 13 | `send_reliable` re-tested the precondition `send_reliable_pkt` already checks. | Removed. |

### Disputed

- **3 — "fix #1 newly breaks fire-then-swap".** Refuted as *newly*. On develop
  the weapon change was sent immediately inside `on_host_tick`, which runs
  earlier in `update()` than `flush_npc_shots` — so develop's order was already
  change-then-shots, which is what the fix restored. The PR introduced the
  inversion; the fix reverted it. The underlying observation stands as a
  **pre-existing limitation**: `m_pending_shots` is `host_id -> count` with no
  intra-tick ordering, so fire-then-swap within one tick is unrepresentable
  either way. A sequence number on the shell batch (or folding shots into
  `NPC_EDGE_BATCH`) is the only thing that removes the ambiguity — worth its own
  item, not a change to make blind.

### Accepted cost

- **2 — fix #7 makes stalker-kill credit conditional on the Lua patches
  surviving.** True, and it is the price of the trade doc-84 finding 7 asked
  for: one classifier (vanilla's, mod-overridable) instead of two. Unconditional
  C++ credit means restating the thresholds, which is the defect being removed.
  A mod that replaces the binder *after* `apply()` silently drops peer stalker
  credit, and the INSTALL FAILED log does not cover that. Flagged for a decision
  rather than fixed — reverting is a one-line change if the robustness matters
  more than the parity.

---

## Outcome + one bug this review did NOT catch (2026-08-19)

Both rounds landed as **cb65f8a37**, in-game verified host+peer: artifacts, kill
rep attribution matching the host's own-kill parity, monster abilities.

The same test session surfaced a defect neither review round found, in the
adjacent code: **mirrors of NPCs that come online beside a peer arrived
weaponless.** Worth recording here because two findings above circle it without
reaching it.

Two halves had to line up:

1. `xrr_broadcast_entity_online` (`sync/xrr_alife_send.cpp`) samples
   `inventory().ActiveItem()` during `net_Spawn`, before the engine has drawn
   anything — so `weap_sec` ships empty and the peer's spawn-time arm, gated on
   `!entry.weap_sec.empty()` (`mirror/xrr_mirror_spawn.cpp`), is skipped.
2. `extract_and_dispatch_global` treated a first-seen stalker as
   `is_new_entity` and adopted its drawn weapon into `last_weapon_section`
   *silently*, assuming (1) had already carried it — so no
   `ALIFE_NPC_WEAPON_CHANGE` ever fired.

The mirror therefore stayed empty-handed until the host NPC happened to switch
weapons. Fixed in **48faed043** by dropping the `is_new_entity` case: the
baseline already defaults empty, so the first extraction ships whatever the
stalker holds, and an NPC holding nothing extracts `""` and still sends nothing.

Why it evaded a 10-angle review of exactly this file: the bug is **pre-existing**
(the block is byte-identical on develop), and it never reproduces at JOIN —
there the host's NPCs are already online with weapons drawn, so the bulk carries
a real `weap_sec`. It only opens for NPCs onlining *fresh* beside a connected
peer. A diff-scoped review sees an unchanged block; a join-scoped test sees it
work. Evidence: Zaton Stancia, mercs 21319/21326 re-onlined with
`reconcile_set … slotted=0` and stayed unarmed until 21319 looted a
`wpn_protecta` off a corpse at 03:23:47 — a *change*, which finally fired the
edge.

Standing lesson for the next round: "unchanged on develop" ends a *regression*
question, not a *correctness* one.
