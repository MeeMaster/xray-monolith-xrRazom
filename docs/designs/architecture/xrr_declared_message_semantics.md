# Declared message semantics

**Status: proposed, nothing built.** This doc comes from reading every guide's Known gaps section
and auditing six concerns in the tree: refusals, id lifetime, join vs live, deferral and peer gates,
delivery, and authority and routing. Most of the gaps fall into a few recurring shapes, and those
shapes come from three design flaws. This doc designs the fix for the first flaw.

**[xrr_network_architecture.md](xrr_network_architecture.md) is the target model.** This doc is
now its source for the diagnosis (§1–§2), the Stage 0 fixes (§3) and the envelope rules E1–E6
(§4). Where the two differ, the architecture doc wins:
- **§4.1, reliability:** three sends read `rel` from the row. Reliability is no longer chosen by
  the routing primitive the call site names. Reach stays a send argument, not a column.
- **§4.5, epoch:** the epoch is a `u16` frame field on every message, kept per peer, with a
  `WORLD` / `LEVEL` / `NONE` row column. It is not an echo in two messages.
- **§5, stages:** replaced by the architecture doc's migration.
- **§6, F2 and F3:** replaced by its §3–§4.

## 1. The three flaws

**F1. A message's network semantics live in its handler, not in the protocol.**
- A row in `net/xrr_msg_table.h` records one property, `jf`.
- Every other property is decided inside the handler: delivery class, direction, relay and reach,
  who the sender is, which lifetime of a recycled id is meant, which world it belongs to, and whether
  a reply comes back.
- So each of those exists in several spellings:

| Concern | Spellings |
|---|---|
| Refusal formats | 6 (`NPC_LOCK_RESULT`, `PLAYER_NAME_CHANGE` REJECT, `MUTANT_LOOT` verdict, `VEHICLE_SEAT` `~0`, `MONEY_TRANSFER` REFUND, `RESCUE_RESULT`) |
| Stale-packet checks | 6, of which only `xrr_kin_push` is shared |
| Echo-guard idioms | 3 (bool scopes, depth counts, a Lua global read from C++) |
| Sources of the sender's identity | 2: the connection, or a netid the payload claims (`sent_by` checks 4 handlers) |
| Relay code | hand-written in each handler |

This is CLAUDE.md's "two sources of truth for one engine concept" applied to the envelope.

**F2. The peer runs a full simulation that a denylist mutes.**
- In Lua, about 120 rows in `xrr_patch_client.script` plus about 100 patch files each mute one known
  path.
- The engine refuses only entity create and release (`xrr_client_alife_create_blocked`,
  `xrr_peer_release_blocked_se`) and a few field writes.
- An unknown mod's goodwill, info-portion, pstor, se_object, `kill_entity` and `set_switch_*` writes
  land on the peer and diverge silently.
- On the host the reverse holds: no acting-player context exists, so the host's own actor stands in
  for whoever acted.

**F3. Convergence relies on events, with no reconciliation against the peer's state.**
- The join snapshot and the live stream are partly written by different code.
- Some snapshot receivers only add.
- Every keepalive diffs against the host's own last-sent cache, so drift on the peer is never seen.
- About 25 deferral queues in 4 idioms decide one by one what waits and what drops.

## 2. Shapes produced by F1, with the gaps each explains

| Shape | Mechanism in the tree | Gaps it explains |
|---|---|---|
| No request/result contract | Most refusals are a host log line. Peers wait forever (MAP_MARK, TIME_ADVANCE, ALIFE_TELEPORT, LEVEL_REQUEST, GIVE) or have already applied the change and are never told (MINE_PLANT, QUEST_ACCEPT, STASH_DEPLOY). Timeouts are 5 s, 12 s, 300 s, or none. | Silent save, load and use refusals; companion take; gifts; mines and stashes |
| No lifetime tag, no world epoch | `ITEM_MOVE/REMOVE/STATE`, `NPC_DIED`, `ENTITY_RELEASED/OFFLINE` and `CORPSE_DRAG` carry a bare id. `s_world_gen` (`core/xrr_id_space.cpp`) never goes on the wire. `CLIENT_READY` compares level names. | `DROP` re-creating an item; `ITEM_MOVE` on a recycled id; a stale `PEER_LIVE` re-marking a peer live; a same-level save load passing `CLIENT_READY` |
| Delivery class undeclared | Transitions ride unreliable delta bits that are marked sent on send and left out of the heartbeat (NPC weapon state, invulnerability, aim). Reliable BEGIN edges are found only when the NPC is extracted (at most `XRR_EXTRACT_CEIL` per tick, latest first). One fact can travel two paths with no ordering between them (heli dead bit vs `HELI_LIFECYCLE`). Pollers move their baseline whatever the send's result. | NPC reload missed; short monster actions losing BEGIN; heli explode vs death; last report window lost on a drop |
| Routing undeclared | Each handler writes its own `if (is_host()) relay_*(sender, raw)`, choosing primitive, reach and reliability. | `PLAYER_DIED` relayed unreliably (§3); `PLAYER_CHAT` sent at two reaches; relayed state under-reporting its lag |
| Sender identity unvalidated | GIVE, MONEY_TRANSFER, PEER_ACTOR_HIT and PEER_NPC_KILLED act on a netid from the payload. `handle_peer_give_item` never sees the connection. | A wrong-attribution class one bug away from use |

## 3. Stage 0: defects to fix before any design

These are local fixes with no protocol change. Each was checked against the code.

- **`handle_player_died` (`net/xrr_rpc_player_sync.cpp`) relays through
  `relay_player_state_to_all_except`.** That function sends with `reliable = false`. With three or
  more players, one lost packet leaves a dead player standing on the other peers. The fix is
  `relay_raw_reliable_except`.
- **`PEER_NPC_KILLED` (`net/xrr_rpc_alife.cpp`) falls back to `Level().CurrentControlEntity()` when
  the avatar is missing.** That credits the host's actor with the goodwill cascade.
  `xrr_destroyable_sync.cpp` refuses the same fallback and drops the hit instead. Dropping a kill
  would leave the NPC alive on the host. So the fix is to delete the fallback line: the existing
  `Die(killer_obj ? killer_obj : victim)` then credits nobody.
- **Two doc corrections:**
  - `code_architecture.md` says `xrr_player_sync_send_full` bypasses the RPC stats. It now uses
    `send_rpc_to` / `send_to_host_reliable`.
  - `item_sync.md` / `world_sync_objects.md` say "a pickup's `ITEM_MOVE` does not wait for a pending
    creation row". On the peer it does: `apply_item_move` returns `InFlight` on
    `creationrows::peer_parked`.

## 4. The design for F1: declare it in the table, enforce it in the dispatcher

**The rule.** Every property that can be decided once per message type is a column in
`xrr_msg_table.h`. Expansion sites generate it into constexpr lookup arrays, as the join-flow table
already is. `dispatch_one` / `dispatch_typed` and the routing primitives enforce it, so handlers stop
re-deciding it.

It stays within [code_architecture.md](../../guides/code_architecture.md#decisions-that-stand):
- no registration map;
- no interface;
- the dispatch switches stay;
- a lookup array indexed by the type byte is what `jf` already is.

### 4.1 Columns

`XRR_MSG(name, jf, dir, relay, rel, s)`. The macro stays fixed-arity, so all ~173 rows change in one
mechanical commit.

| Column | Values | Enforced by |
|---|---|---|
| `dir` | `UP` (peer → host), `DOWN` (host → peer), `ANY` | `dispatch_typed` pre-gate: an `UP` on a peer or a `DOWN` on the host is dropped with one budgeted log line per type |
| `relay` | `NONE`; `RAW_<reach>` (the host forwards the bytes unchanged to every other peer at that reach, after the handler returns); `HANDLER` (the handler rewrites and relays: grenade id patch, vehicle stamp rebase) | the dispatcher, for `RAW_*`. The per-handler relay calls for those rows are deleted |
| `rel` | `REL`, `UNREL`, `BOTH` (PLAYER_STATE, VEHICLE_STATE, ARTIFACT_REVEAL) | the three sends that read it from the row (amended, [architecture §2](xrr_network_architecture.md#2-the-envelope-f1)). A `RAW_*` relay of a `BOTH` row keeps the class the message arrived with, so `XrrRawMessage` gains the receive-side reliable flag from `m_nFlags` |

A `RAW_*` relay is unconditional. A row whose relay depends on the handler's validation is
`HANDLER`: for example, the vehicle driver-seat check. Today `PLAYER_DIED` relays only when the host
resolved the avatar; under `RAW_Connected` it relays regardless, which is the intended change.

The table fingerprint (`xrr_msg_table_fingerprint`) hashes the new columns and `jf`. A `jf` that
isn't hashed is an existing known gap, and a column two installs disagree on is exactly the skew
HELLO exists to reject.

### 4.2 Sender identity

On the host, `dispatch_typed` resolves `netid_by_conn(sender)` once and passes it down.

For the rows whose payload begins with a claimed sender netid (an inventory is part of this stage),
the dispatcher runs `XrrPlayerManager::sent_by` before the handler and drops a mismatch. The four
hand-written `sent_by` calls are then deleted.

There is no wire change. Removing the claimed netid from payloads is a later protocol bump and is
not needed for correctness.

### 4.3 Request/result contract (protocol bump)

**The `RESULT` slot.** One new slot, `RESULT`, host → requester. Its payload:
- `u8 request_type` (the `XrrMsgType` it answers);
- `u16 token`;
- `u8 verdict` (granted, refused, busy, gone);
- `u8 reason`, a per-type code that Lua turns into a string id.

A request row opts in with a `u16 token` appended to its payload. The token is a per-sender counter
from one send helper.

**On the peer**, one pending-request table holds the requests:
- it is keyed by `(request_type, token)`;
- it has one default timeout and a per-type override;
- it invalidates every entry at `LOAD_LEVEL` and session end.

A refusal and a timeout reach the same per-type callback, and the request's owner decides what the
player sees.

Each **optimistic** request (applied before it is sent) must name its rollback in the same commit
that opts it in: QUEST_ACCEPT, MINE_PLANT, STASH_DEPLOY, PUT, SELL, DROP.

**What this replaces:**
- the per-type refusal formats, once each type migrates;
- the in-flight TTL `XRR_INTENT_INFLIGHT_TTL_MS` (`sync/xrr_possession.cpp`), which becomes the
  table's timeout for item intents;
- the `xrr:save_refused` script event.

**What stays:** answers that carry state of their own (`NPC_LOCK_RESULT` with the pstor snapshot,
`CONTAINER_READY`, `MUTANT_LOOT` STATE). These keep their shape and add a token only if they need the
timeout. `xrr_restate_item_to_sender` stays as well: it corrects divergence and is not a refusal.

**Migration order** follows what the player sees:
1. save/load;
2. use-intent (the `xrr_use_intent.request` poll gives way to the result);
3. map mark;
4. take and give;
5. companion take;
6. sleep;
7. time advance;
8. the teleports.

### 4.4 Delivery classes (protocol bump where a field moves)

| Class | Rule |
|---|---|
| `REL` edge | Produced by an engine hook at the moment it happens, never by sampling a state stream |
| `UNREL` state | Each field is either sent in every packet or in a periodic full keyframe. The packet carries a stamp, and the receiver drops stale packets with one shared helper, the generalisation of `xrr_kin_push` |
| Poll | `send_to_host_reliable`, `send_rpc_all` and the other routing primitives return `bool`. A poller moves its baseline only on success, as `xrr_world_mdata_tick` already does |

The concrete moves:
- **NPC weapon state and invulnerability** leave the bulk delta and become reliable edges in
  `NPC_EDGE_BATCH`, as `NPC_SHOTS` already is.
- **Monster control BEGIN edges** come from the hooks that already raise the END edges.
- **`ARTIFACT_POS`, `MOUNTED_GUN_STATE` and the two disguise streams** get the shared stale check.
- **Heli death** rides `HELI_LIFECYCLE` only, and the dead bit stops being authoritative.

### 4.5 Entity lifetime and world epoch (protocol bump)

**Section crc on bare-id facts.** Every fact that names an entity by bare id gains the section crc:
`ITEM_MOVE/REMOVE/STATE`, `NPC_DIED`, `ENTITY_RELEASED`, `ENTITY_OFFLINE`, `CORPSE_DRAG`.
- This is the existing convention, already used by `ZONE_STATE`, `STATIC_RELEASED`,
  `DESPAWN_REQUEST` and `WORLD_OBJECT_REMOVE`. A mismatch is a dropped fact plus a budgeted log line.
- **Limit:** a crc catches a recycled id of another section, not a successor of the same section.

**Rejected for now: a per-id generation counter.** The host would keep a `u16` per id (128 KB),
bumped at release and carried by every spawn path, rows included. It closes the same-section case,
but it changes the CSE row format, and no known gap needs it. Reconsider if a same-section recycle
is ever seen.

**Epoch echo, peer → host only.** Amended: replaced by the per-peer frame epoch in
[architecture §2](xrr_network_architecture.md#2-the-envelope-f1). Kept here as the alternative it
replaced. The host stamps a `u16` world epoch into `LOAD_LEVEL` /
`WORLD_CREATE`, bumped at each level change and save load. The peer echoes it in `CLIENT_READY` and
`PEER_LIVE`, and the host drops a mismatch.

Host → peer already has the arrival watermark (`xrr_msg_queue_drop_preceding`). Peer → host is where
a stale message is acted on today. This closes the stale-`PEER_LIVE` gap and the same-level
save-load pass through `CLIENT_READY`.

### 4.6 Relay frame (protocol bump, last)

**The frame.** `RAW_*` relays prepend a host-written frame: origin netid plus `u16` age, where age
is the hop's queue time plus the measured owner → host lag.

**What it fixes:**
- The receiver gets the true origin without trusting the payload.
- The avatar's lag stops undercounting with three or more players.
- The vehicle stamp rebase and the grenade id patch become uses of the frame instead of hand
  edits.

## 5. Stages

Superseded by the migration in [xrr_network_architecture.md](xrr_network_architecture.md). Kept for
the gates each stage names. One stage per commit, each a hard cut-over that deletes what it replaces
([decisions that stand](../../guides/code_architecture.md#decisions-that-stand)).

| Stage | Content | Wire | Gate (host + 1 peer, plus a 3-player run where stated) |
|---|---|---|---|
| 0 | §3 fixes | none | peer death seen by a second peer (3 players); peer kill with no avatar |
| 1 | §4.1 columns + direction gate + `RAW_*` relays in the dispatcher; §4.2 sender check | none (fingerprint changes) | a full session with the `dir` drop line never firing; the RPC-out stats per type unchanged from a baseline run |
| 2 | §4.4, one stream per commit | bump per stream | the gap each stream closes, reproduced before and after |
| 3 | §4.3 `RESULT` + table, then requests in migration order | bump | each migrated request refused on purpose |
| 4 | §4.5 | bump | a recycled-id drop; save load on the same level during a peer's `PEER_LIVE` |
| 5 | §4.6 | bump | 3-player lag readout |

Stage 1 is also the message-type classification that
[xrr_gns_lane_separation.md](xrr_gns_lane_separation.md) §4 names as that design's real cost. A
`lane` column can be added there if that design's trigger ever fires.

### 5.1 Keeping compression possible

[xrr_packed_reliable.md](xrr_packed_reliable.md) is held until a GAMMA join is measured. It wraps
large reliable payloads at send and unwraps them in `XrrRpcDispatcher::enqueue`. These stages must
keep it buildable:

- **`enqueue` stays the first reader of the type byte.** Stage 1's receive-side reliable flag is
  stored in `XrrRawMessage` there, beside where the unwrap would go. No later stage may read
  `data[0]` before `enqueue` except `HELLO` and `HELLO_MODS_DIFF`, which are already exempt.
- **Every `RAW_*` relay is one dispatcher path** (stage 1). That path is where a relayed packet
  would be re-wrapped, so no relay may go back to a per-handler `send_raw`.
- **The relay frame (§4.6) sits after the type byte**, inside what the wrap compresses.
- **The `PACKED` row** would be `dir=ANY, relay=NONE, rel=REL`. The direction gate only ever sees
  the inner type.

## 6. F2 and F3: direction only

Replaced by [xrr_network_architecture.md](xrr_network_architecture.md) §3–§4. The per-id park below
is now that doc's row-owned park (C3).

**F2: gate world mutation on the peer by kind, not by script.**
- **Engine refusals.** Add them for the mutation kinds that have none:
  - goodwill writes not targeting the local actor;
  - `CInfoPortionRegistry` writes for host-owned ids;
  - `kill_entity`;
  - `set_switch_online` / `set_switch_offline`.
- **Arming the create gate.** It moves from Lua (`SetClientCreateGate`) into session start.
- **Acting player.** Give C++ a scoped acting-player context, the counterpart of Lua's
  `call_with_player_identity`, so host-side credit, fees and witness checks ask "who acted" instead
  of `Actor()`.
- **Related:** [xrr_npc_player_parity.md](../world/xrr_npc_player_parity.md), which applies the
  identity swap to NPC perception.

**F3: one writer per row, replace-not-merge, digests for drift.**
- **Row flags.** The row-flags tail (`XRR_ROW_FIXED`, `XRR_ROW_ATTACHED`) is written only by
  `xrr_write_creation_rows`. The cut's `write_subtree` and `xrr_write_creature_rows` should share
  it. That one change closes the joiner's torch gap and the `fix()` pin gap.
- **Snapshot receivers replace.** Stash spots and the task bulk should replace, as npcx `kClearAll`
  and the map-mark `apply_snapshot` already do.
- **Drift detection.** A per-domain digest the host sends periodically would let a peer ask for a
  resync on mismatch. Nothing today compares against the peer's own state.
- **Dependency parks.** The spawn-seam idiom (desired-state maps replayed in
  `on_mirror_net_spawn`) should become one per-id park, invalidated on release, covering the
  messages addressed to an avatar that is not there yet (`WPN_STATE_EDGE`, `ACTOR_SHOTS`,
  `PEER_ANIM`, mirror edges).
- **Related:**
  - [xrr_deferred_queue_deadlines.md](../ids/xrr_deferred_queue_deadlines.md), the deadline rule
    for those queues;
  - [xrr_mirror_spawn_cse_blob.md](../ids/xrr_mirror_spawn_cse_blob.md), one creature spawn
    serializer.

## 7. Open questions

1. **Where the `dir` gate logs.** Should a drop be an error log line in release builds, or only under
   `DEBUG`? The `ANY` rows also need checking: a row the table comment calls "any↔any" may in fact be
   handled only on one side. Stage 1's baseline run shows which rows actually arrive where.
2. **Opting in to `RESULT`.** Should the token ride every request row by stage 3's end, or only
   the ones that opt in? Opt-in keeps payload churn small. Every row keeps one rule.
3. **Unreported audit findings.** These were reported by the audits and not checked here; check
   them before stage 1:
   - `ARTIFACT_POS` is not chunked (up to 255 × 16 B per packet);
   - a possible host-side loss: `xrr_on_container_item_arrived` skips the move while the row is
     pending, then `skip_reason` drops a row whose root is an avatar;
   - the dispatcher's `PLAYER_STATE` join seed runs ahead of earlier reliable messages
     (`dispatch_pending`). If one of those spawns the avatar, the seed is dropped in
     `resolve_dummy_object`.
