# Wave 2 (Stages 3+4) — open questions & deferred decisions

> ## ✅ ALL DECIDED 2026-07-02 — protocol bump APPLIED (v30)
> Decisions: Q1 = netid in payload + host fan-out (implemented). Q2 = threshold
> 0.01 (implemented). Q3/Q4 = accepted as implemented. Q5 = fold in (1) trader
> stock + (2) map spots (implemented); (3) faction spots deferred. Q6 = ship
> separately after Wave 2 testing (NOT implemented).
> `XRR_PROTOCOL_VERSION` bumped 29 → 30 in `xrr_net_handshake.cpp`.
> Old builds are now cleanly rejected at HELLO.

Status legend: **BLOCKING** = implementation waiting on your answer.
**REVIEW** = implemented overnight on my own judgment; veto/adjust if wrong.

---

## Q1 [DECIDED: Option A + fan-out — IMPLEMENTED] 3.4 — DETECTOR_BEEP sender identity + fan-out (wire change)

**Context.** `sync/xrr_artifact_sync.cpp:314-365`. `xrr_on_detector_beep()` sends an
**empty payload**; `xrr_handle_detector_beep()` resolves the beep position from the
**first** online player-dummy in `player_dummy_client_ids()`. With 2+ peers the beep
plays at the wrong proxy. There is also no host fan-out: a peer's beep reaches only
the host — peers never hear each other's detectors. (Host→peers works, but every
peer resolves "first proxy", which on a peer is whichever mirror enumerates first.)

**Option A — sender netid in payload (recommended).**
Wire: `u64 sender_netid` (8 bytes, matches PLAYER_* family convention).
- Sender: `w.w_u64(mgr->get_my_snetid())` in `xrr_on_detector_beep`.
- Handler: resolve `player_dummy_client_id(sender_netid)` → that specific proxy's
  position (mirror registry path on peers; host_id path on host).
- Host fan-out: on host receive, after playing locally, re-broadcast the **same raw
  payload** unreliable to all except sender (`relay pattern`, netid already inside —
  no re-stamp needed).
- Trade-offs: +8 bytes/beep (rate-limited to 10 Hz — irrelevant); survives dispatch
  refactors; symmetric for all hops (host-originated and relayed payloads have
  identical shape). This is why PLAYER_DIED / PLAYER_EQUIPPED carry netid too.

**Option B — dispatch-sender conn, no payload change.**
Handler uses the `HSteamNetConnection sender` dispatch argument → conn→netid → proxy.
- Trade-offs: zero wire change on peer→host leg, **but** host→peer and relayed legs
  have no meaningful conn→netid mapping on the receiving peer (the "sender" there is
  always the host's conn), so fan-out would still need a netid prepended on relay —
  now the two legs have different wire shapes. Asymmetric and error-prone; only
  attractive if we wanted to dodge the protocol bump, which Stage 4 already forces.

**Host fan-out: yes/no.** Recommend **yes** (peers hearing each other's detectors is
the point of the fix); it's 3 lines with Option A. If you consider peer-to-peer beeps
noise, Option A without the relay still fixes the 2-peer misattribution.

**Recommendation: Option A + fan-out.**
**Blocked work:** the beep edit itself + the protocol bump (last step of the wave).

---

## Q2 [DECIDED: Option A, 0.01 — IMPLEMENTED] 3.7c — HEALTH_THRESH = 1.0f makes the AI_HEALTH delta unreachable

**Context.** `player/xrr_player_sync.cpp:46` (`HEALTH_THRESH = 1.0f`), used at `:310`
(`fabsf(health - st.health) > HEALTH_THRESH`). Health is normalized 0..1, so the
delta can never exceed 1.0 → the AI_HEALTH bit is only ever set by the ~480 ms
heartbeat / baseline-invalid path.

**What the branch feeds** (checked): receivers of the player-state AI_HEALTH bit are
`player/xrr_peer_db.cpp:72` (host persists `pd->health` → save sidecar) and
`mirror/xrr_mirror_apply.cpp:114/173` (proxy mirror `NET.fHealth` — remote HP view of
the player, which B15's `GetfHealth` workaround reads). The death edge is separate
(reliable PLAYER_DIED), so nothing is *broken* outright — remote health view just
lags up to ~500 ms and only refreshes at 2 Hz.

**Option A — fix threshold to 0.01 (recommended).** Restores the intended
"push health promptly on real change" delta; cost is a few extra bytes on ticks where
health actually moved (combat only). Consistent with RADIATION_THRESH = 0.05 next to it.

**Option B — delete the branch + comment "health rides the heartbeat".** Honest about
current behavior, saves nothing measurable, and makes remote HP permanently 2 Hz —
fine today, but B15 (proxy health single-source-of-truth, Stage 9) will want the
prompt delta anyway.

**Recommendation: Option A (0.01).** One-line change, no wire impact (mask bit already
exists on both ends).
**Blocked work:** the one-liner.

---

## Q3 [ACCEPTED] 3.3 — s_destroyed_ids pruning: implemented as prune-on-id-recycle

**Context.** `sync/xrr_destroyable_sync.cpp` — `s_destroyed_ids` accumulated raw u16
ids for the whole level session and replayed them to every late joiner
(`JOIN_DESTROYED_OBJECTS`); released ids get re-minted, so a joiner could
force-destroy an innocent recycled object. The plan offered two fixes; both had
problems on inspection:

- **"Prune on CSE release" — REJECTED (would break the feature).** The entries that
  *need* replaying are exactly the ones whose CSE is released: a destroyed
  `CDestroyablePhysicsObject` / exploded explosive releases its CSE on the host, but
  the late joiner's own level still contains the intact object and must be told to
  destroy it. Pruning on release removes the entry at the moment it becomes useful.
  (Lamps/breakables keep their objects — their entries are never released and never
  at risk.)
- **"Restrict to level-static ids" — REJECTED (no reliable predicate).** Server ids
  are recycled from a free list at runtime; there is no clean "this id is
  all.spawn-static" test at destroy time.

**Implemented instead: prune when the id is demonstrably recycled.**
`xrr_destroyed_prune(id)` (new, `xrr_destroyable_sync.h/.cpp`) is called at the top of
`xrr_on_object_net_spawn` (`sync/xrr_alife_send.cpp` — existing bridge entry point, no
new engine edit): any net_Spawn on an id in the set means the engine re-minted it, so
the entry no longer describes the destroyed object. Cost of the miss: a late joiner
sees an intact prop the host destroyed *and* whose id happened to be recycled —
cosmetic, strictly better than destroying a wrong object. Set is per-level
(cleared in `reset_level_state` / end_session), so level-load static spawns run
against an empty set — no false pruning.

**Optional stronger variant (needs the wave's bump, NOT implemented):** carry the
destroyed object's section string per entry in `JOIN_DESTROYED_OBJECTS`; joiner
applies only if the resolved object's section matches. Keeps the replay even across
recycles. I judged it not worth the extra wire + code for a cosmetic gain, but the
bump is free this wave if you disagree.

**Action needed:** veto or accept. Accepting = nothing to do.

---

## Q4 [ACCEPTED] Stage 4 — no terminator chunks for the per-entry join bulks

**Context.** The instruction said "adopt the world_objects flush **+ terminator**
pattern". The terminator in `xrr_send_join_objects_auth` exists because its receiver
defers a one-pass **reconcile** until end-of-stream. I verified every receiver in
scope (`handle_join_task_bulk`, `handle_join_map_spots`→n/a, `handle_join_stash_spots`,
`handle_join_entities_bulk`, `handle_join_interactables`,
`handle_anomaly_zones_sync`, JOIN_ARTIFACT_PATHS, `handle_join_torrid_zones`,
`handle_join_info_portions`, `handle_join_actor_pstor`) — all apply entries
**independently per message** with no end-of-stream action. So each chunk is emitted
as a complete, self-contained message (`[count][entries…]`), which the existing
readers already handle; a `count==0` terminator would have **no consumer** and adds
one packet per bulk per joiner.

Exception where a terminator IS semantically required: **CONTAINER_CONTENTS** (4.1),
whose reconcile is destructive and needs the complete set — implemented as a
final-chunk **bit** (wire_kind `0x08`) rather than an empty terminator chunk, so the
empty-container case (`count==0`, final bit set) stays a single message and the corpse
money tail has an unambiguous home (final chunk only). Reassembly buffer:
`s_pending_contents` in `xrr_container_sync.cpp`, cleared via
`xrr_clear_synced_containers`.

**Action needed:** confirm the no-terminator reading of the instruction, or I add
`count==0` terminators to the join bulks for uniformity (readers tolerate them as
zero-iteration loops — pure cosmetics).

---

## Q5 [DECIDED: (1)+(2) — IMPLEMENTED; (3) deferred] Other unbounded senders in the same class, outside plan scope

Noticed during 4.x implementation; **not touched** (scope discipline), but this
wave's bump makes them cheap to fix *now* if you want them in:

1. **`TRADER_STOCK_RESP`** (`xrr_trade_sync.cpp`, `xrr_send_trader_stock`) — full
   trader inventory in one buffer; a big-trader stock (hundreds of items with
   upgrades) is the same CTD class as A6. Same fix shape as CONTAINER_CONTENTS
   (final-chunk bit + receiver accumulation) since `xrr_receive_trader_stock` also
   consumes a complete list.
2. **`JOIN_MAP_SPOTS`** (`XrrJoinSync::role_markers`) — role + sterrain spots, one
   buffer, `pstor_patch_u16` count. Receiver is per-entry → sender-side chunking
   only, trivial with the new `JoinBulkChunker`.
3. **`JOIN_FACTION_SPOTS`** (`XrrPdaSync::emit_faction_join_bulk`) — receiver calls
   `recv_join_faction_begin()` (a reset) **per message**, so chunking the sender
   requires moving the begin/reset to a first-chunk flag or separate message —
   small receiver change, still covered by the same bump.

**Recommendation:** fold in (1) and (2) this wave (1 is a real crash candidate; 2 is
free); defer (3) unless warfare sessions show fat faction bulks.
**Blocked work:** none of Stage 3/4 depends on this; purely additive.

---

## Q6 [IMPLEMENTED 2026-07-02, post-Wave-2-testing fixup round] Phase 4 — NET_Event::import crash instrumentation

> **Status update:** the Wave-2 test session reproduced this crash on peer
> disconnect (stack: `NET_Event::import` NET_Queue.h:55 ← `insert` ←
> `CLevel::ClientReceive`; log+dump in `logs/Remediation/Wave 2/`). Since Wave-2
> testing was complete (T1-T12 green), the guard shipped as the agreed
> "separately, after Wave 2 testing" change — same build round as the T13 beep
> diagnostics. Implemented exactly per the spec below (bool `import` + skip in
> `insert`, unknown-ID log + drop, M_EVENT_PACK inner-loop truncation guard),
> **plus one producer-side fix beyond spec** (flag for review):
> `xrServer_process_event_destroy.cpp` now flushes the M_EVENT_PACK and starts a
> new one when the next entry would overflow the 16 KB NET_Packet buffer — the
> destroy-cascade overflow (700-item-stash class) is the known producer of
> exactly this corruption, and the unchecked `w()` also smashes the heap, which
> a receive-side guard cannot undo. Byte-identical while the pack stays under
> the cap; receiver semantics unchanged (each M_EVENT_PACK is independent).

**Context.** Memory note *rejoin-clientreceive-packet-corruption*: pre-existing peer
CTD in the rejoin window, corrupt `NET_Packet` count in the local queue. Dumps in
`D:\Playground\prison\logs\Remediation\T8` are outside the mounted folder, so this
proposal is derived from code only (`src/xrCore/net_utils.h`, `NET_utils.cpp`,
`src/xrGame/NET_Queue.h`, `Level_network_messages.cpp:61` `CLevel::ClientReceive`,
`Level.cpp:712` `ProcessGameEvents`). Mount the logs folder when you're back if you
want the dump cross-checked against these bounds.

**Derived facts / legal bounds.**
- `NET_PacketSizeLimit = 16*1024`; `NET_Buffer.data` is a fixed 16 KB array;
  `B.count` is the logical byte count. For any legitimately received or locally
  well-formed packet, `B.count <= 16384` **always**.
- `r_elapsed() = B.count - r_pos` — **unsigned**, no underflow guard. `r()` and
  `r_advance()` only `VERIFY(r_pos <= B.count)` — compiled out in release.
- IDs that can legally reach `NET_Event::import` (from the `game_events->insert`
  call sites in `ClientReceive` + the M_EVENT_PACK inner loop): `M_SPAWN`, `M_EVENT`,
  `M_EVENT_PACK` inner events, `M_GAMEMESSAGE`, `M_STATISTIC_UPDATE`,
  `M_FILE_TRANSFER` (+`M_MOVE_PLAYERS` in the import switch, MP-era). Anything else
  falls into the `default: VERIFY(0)` — **silent in release**, leaving
  `type`/`destination` uninitialized.
- Header sizes at import (r_pos after the switch): `M_EVENT` = 10 bytes
  (u16 ID + u32 timestamp + u16 type + u16 destination); `M_SPAWN` = 0
  (`read_start()` rewinds); all others = 2 (ID only).
- **Failure mechanics:** a corrupt `B.count` (either > 16384, or smaller than the
  header so that `r_pos > B.count` after the header reads) makes
  `size = r_elapsed()` underflow to ~4 G → `data.resize(size)` throws / OOM-kills,
  or, for merely-oversized counts, `P.r(&data[0], size)` copies past the 16 KB
  `B.data` (OOB read) and later `implication()` does
  `CopyMemory(P.B.data, data.data(), data.size())` with `data.size() > 16384` —
  a clean 16 KB+ buffer overwrite inside `ProcessGameEventsData`. That matches a
  "corrupt count in the local queue" CTD signature.

**Proposed guard (in `NET_Event::import`, after the switch, before `r_elapsed`):**

```cpp
// xrRazom: corrupt-packet guard. For every well-formed packet B.count <= 16K
// by construction and r_pos (max header = 10 bytes, M_EVENT) <= B.count, so
// this branch is byte-identical never-taken in the non-corrupt case.
if (P.B.count > NET_PacketSizeLimit || P.r_pos > P.B.count)
{
    Msg("! [xrRazom] NET_Event::import DROP corrupt packet: ID=%u type=%u dest=%u B.count=%u r_pos=%u",
        ID, type, destination, P.B.count, P.r_pos);
    data.clear();
    return false;                     // see signature change below
}
```

- **Signature change:** `void import(P)` → `bool import(P)` (returns false on drop);
  `NET_Queue_Event::insert` becomes
  `NET_Event E; if (E.import(P)) queue.push_back(E);` — the corrupt event is
  **skipped**, never queued, so `ProcessGameEvents`/`implication` never see it.
  Both `import` callers live in `NET_Queue.h` itself (`insert`); grep found no others.
- **Drop semantics: skip the single event, do NOT clear the queue.** Reliable-order
  siblings are independently validated by the same guard; clearing the queue would
  turn one bad packet into a mass state-loss on the peer, which is strictly worse
  during the rejoin window.
- **Log line captures** ID, type, destination, `B.count`, `r_pos` — everything needed
  to identify the producing message class in the T8 dumps. (`type`/`destination` are
  only meaningful for `M_EVENT`; they print as garbage/0 for other IDs — acceptable,
  the line says which.)
- **Unknown-ID default case: yes, log it in release** (currently `VERIFY(0)` only):

```cpp
default:
    // xrRazom: release-visible trace for the VERIFY(0)-only path — an unknown
    // ID here means the local queue handed us a mis-framed packet.
    Msg("! [xrRazom] NET_Event::import UNKNOWN ID=%u B.count=%u", ID, P.B.count);
    VERIFY(0);
    break;
```
  (log only, then fall through to the same tail — the corrupt-guard above still
  bounds the copy; alternatively also `return false` — my preference, since
  dispatching an event with uninitialized `type/destination` is never right.)
- **Secondary site (optional, same argument): the `M_EVENT_PACK` inner loop**
  (`Level_network_messages.cpp:126-134`): `tmpP.B.count = P->r_u8()` then
  `P->r(&tmpP.B.data, tmpP.B.count)` with no check that the outer packet still has
  `tmpP.B.count` bytes — a truncated pack silently manufactures exactly the corrupt
  inner packet the guard above catches. Cheap belt-and-suspenders:
  `if (P->r_elapsed() < 1) break;` before the `r_u8`, and
  `if (tmpP.B.count > P->r_elapsed()) { Msg("! [xrRazom] M_EVENT_PACK truncated ..."); break; }`
  after it.

**Vanilla-behaviour argument:** every added branch is provably never-taken for
well-formed packets (bounds above); no state is mutated on the happy path; edits are
in one engine header + one engine cpp, both marked `// xrRazom`.

**Decision needed:** ship with Wave 2 or separately? (No wire impact — independent of
the protocol bump. My recommendation: separately, right after Wave 2 testing, so a
Wave-2 regression is never confounded with a new engine-queue guard.)

---

## Notes (no decision needed)

- **3.1** resolve-order flip: when the mirror map has an entry but the mapped local
  object is gone, `xrr_resolve_host_id` now returns null instead of falling back to
  identity — by design (the map entry proves the host id refers to the runtime
  object; identity would be a wrong-object hit). Matches `resolve_artifact_id`.
- New shared header `sync/xrr_join_chunk.h` (`JoinBulkChunker`) — used by
  `xrr_join_sync.cpp` (7 senders) + `xrr_pda_stash.cpp` (stash spots). Header-only;
  not added to the .vcxproj (headers don't need listing to build — say the word if
  you want it listed for IDE navigation).
- **Protocol bump checklist (LAST step, after Q1/Q2/Q5 decided):** single
  `XRR_PROTOCOL_VERSION` increment in `xrr_net_handshake.cpp`, covering: container
  final-chunk bit, chunked join bulks, DETECTOR_BEEP payload (Q1), and any Q5
  adoptees.
