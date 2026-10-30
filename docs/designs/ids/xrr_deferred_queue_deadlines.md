# Wall-clock deadlines that still drop wire state

Status: proposed.

A join stall frame on the peer can last 10–30 s ([frame time during a join](../engine/threads-timing.md#frame-time-during-a-join)),
so a wall-clock deadline of a few seconds on a queue of one-shot state can expire in a single step, and
the host sends that state once. The rule, and the queues already bounded by invalidation edges or frame
deadlines, are in [deferred and id-keyed queues](../engine/alife-objects-ids.md#deferred-and-id-keyed-queues).
These queues still use a short wall-clock deadline and drop their entry on expiry:

| Queue | Deadline | Lost on expiry | Proposed fix |
|---|---|---|---|
| `s_pending_materialize` (`xrr_queue_avatar_materialize`, `xrr_tick_possession`, `sync/xrr_possession.cpp`, host) | `MATERIALIZE_TIMEOUT_MS` 15 s | the peer avatar's real inventory for the session ("peer keeps a cosmetic avatar") | retry: the `PeerDb` source survives the expiry, so re-queue instead of giving up |
| `PendingPeerGrenade` phase 2 (`MirrorRegistry::drain_pending_grenades`, `mirror/xrr_mirror_spawn.cpp`; the host's pre-filled relay entry in `net/xrr_rpc_player_sync.cpp`) | 500 ms | the throw: the missile stays at its origin, damage stays host-side | raise to a few seconds or count frames; keep a bound, since an entry without one could fire `peer_activate_throw` at a re-minted id |
| `PendingRole` (`drain_pending`, `role_tick`, `sync/xrr_pda_role.cpp`) | `PENDING_ROLE_TTL_MS` 30 s | a PDA role icon; nothing re-sends it (`append_role_to_join_bulk` is join-only, `role_host_added` edge-only) | test resolution before the deadline in `drain_pending` (today an entry whose mirror resolved during a stall still drops); consider bounding it by the mirror's release edge instead |
| creation-row park (`xrr::creationrows::peer_tick`, `sync/xrr_creation_rows.cpp`) | `PARK_MS` 10 s | the created object(s) | to classify: whether a stall frame can cross `since_ms`, and whether anything re-sends |
| mirror claim retry (`keep_retrying` in `MirrorRegistry::drain_pending_mirror_spawns`, `mirror/xrr_mirror_spawn.cpp`) | `MIRROR_CLAIM_RETRY_MS` 5 s | the mirror | to classify, as above |
| squad-row park (`xrr::squadrows::peer_tick`, `sync/xrr_squad_rows.cpp`) | `PARK_ESCAPE_MS` 5 s | the squad row | to classify, as above |

Order: classify the three parks first (they are stamped inside the join window), then the
materialize retry, the grenade deadline and the role spot.
