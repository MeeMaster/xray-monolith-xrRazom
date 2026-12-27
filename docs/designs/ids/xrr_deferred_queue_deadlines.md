# Deadlines that still drop wire state

Status: built except the peer-in-flight barrier. Run in-game: the role spot under slow frames and its
remove-cancel (`tools/xrr_test/tests/deferred_deadlines.lua`), the materialize, grenades by hand, and
the normal paths of the rest; their waiting states were not forced †.

The host sends most state once, so a queued entry dropped at its deadline is lost for the session. The
rule, and the queues already bounded by invalidation edges or frame deadlines, are in
[deferred and id-keyed queues](../../engine/alife-objects-ids.md#deferred-and-id-keyed-queues).

## What a deadline is exposed to

Load length and frame rate vary widely across machines and mod sets, and each clock fails differently:

- **`Device.dwTimeGlobal` is the frame's start.** An entry stamped in frame N is first tested in frame
  N+1 with an age equal to frame N's whole length. A peer's join frames last 10–30 s
  ([frame time during a join](../../engine/threads-timing.md#frame-time-during-a-join)), and a host's
  frame that replays a deferred `CLIENT_READY` has been logged at 13.3 s. An entry stamped at a
  frame's start by work done late in that frame is already old when it is created.
- **`Device.dwTimeGlobal` is frozen during a load.** An entry stamped on it before or during a load
  is charged the whole load on the first live frame. None of the queues in the first table can be
  stamped there: their messages are not join-flow, so they dispatch only once the game is live.
- **A frame count scales with frame rate.** 120 frames is about 6 s at 20 fps and 0.4 s at 300 fps.
  A client object is created only after the spawn prefetch thread has loaded its model
  (`CLevel::ProcessPrefetchEvents`, `Level.cpp`, on by default through `spawn_antifreeze`), which takes
  wall-clock time. A frame count therefore fits a wait on per-frame work and is the wrong unit for a
  wait on a client object.
- **`Device.TimerAsync()` is real time** and runs through a load.

The bound to use follows from what the entry waits for:

| The entry waits for | Bound |
|---|---|
| a remote event, or an object that may never come | its invalidation edges (release, teardown, level change), with a section fingerprint against id reuse |
| a client object, behind the prefetch thread | keep waiting while its spawn is still queued; if a cap is wanted, expire only when a frame count **and** a wall-clock time have both passed |
| per-frame work on this machine | a frame count |

In every drain, test resolution before the deadline. An entry whose condition cleared during a stall
then lands instead of dropping.

## The queues with a short wall-clock deadline

| Queue | What it waits for | Finding | Seen in logs | Fix |
|---|---|---|---|---|
| `PendingRole` (`drain_pending`, `role_tick`, `sync/xrr_pda_role.cpp`), `PENDING_ROLE_TTL_MS` 30 s | the mirror's creature row and client object; for an NPC offline on the host, the host bringing it online | the deadline is tested before resolution, so a resolved entry still drops; a role remove does not cancel a pending entry; no dedupe. The join bulk re-sends on every `CLIENT_READY`, so the icon returns at the next level | 506 `gave up on role` in 25 peer logs. Most are NPCs never mirrored on that level; two match the order bug | test resolution first; cancel the pending entry in `apply_remove_local`; dedupe by id and spot; then bound by the creature row's release instead of the TTL |
| `PendingPeerGrenade` phase 2 (`MirrorRegistry::drain_pending_grenades`, `mirror/xrr_mirror_spawn.cpp`; the host's pre-filled entry in `net/xrr_rpc_player_sync.cpp`), 500 ms | the missile's client object | stamped at the frame's start, so an entry spawned in a frame of 500 ms or more is born expired. On the host an expiry leaves the thrower's real grenade never activated. The spawned server entity is not released. The 500 ms is today's only guard against an id re-mint on a peer | 3 `PeerGrenade timeout`, one with no stall (frames of 41–51 ms on GAMMA) | wait while the server entity exists with the entry's section, and drop when it is gone or differs; cap on frames and ms together; release the server entity on expiry |
| `s_pending_materialize` (`xrr_queue_avatar_materialize`, `xrr_tick_possession`, `sync/xrr_possession.cpp`, host), `MATERIALIZE_TIMEOUT_MS` 15 s | the avatar's client object on the host. A peer's load cannot cross it; a host frame can | resolution is tested first. The `PeerDb` source survives an expiry, and the next `CLIENT_READY` re-queues. Only session end clears the queue: an avatar release or a level teardown leaves the entry to expire | 0 expiries in 227 joins; longest wait 8.5 s | drop the deadline; erase the entry on avatar release and on level teardown, and require the avatar id to still be that player's at the drain; keep `s_gear_inflight` armed while the entry waits |
| squad-row park (`xrr::squadrows::peer_tick`, `sync/xrr_squad_rows.cpp`), `PARK_ESCAPE_MS` 5 s | the id claim (`xrr_claim_host_id`, no client-slot test) | the deadline is tested before the retry. The claim wait here is an id reserved with no entity and no lease, which nothing on a peer frees, so the entries it drops mostly could not have landed | none; squad rows are newer than every archived peer log | retry first, then expire |
| creation-row park (`xrr::creationrows::peer_tick`, `sync/xrr_creation_rows.cpp`), `PARK_MS` 10 s | a parked parent, or an old client object leaving the id's slot | resolution is tested first. Exposed only when the wait is still pending at the first check after a frame over 10 s | none | expire only when the ms and a frame count have both passed |
| mirror claim retry (`keep_retrying` in `MirrorRegistry::drain_pending_mirror_spawns`, `mirror/xrr_mirror_spawn.cpp`), `MIRROR_CLAIM_RETRY_MS` 5 s | the id claim; the same constant also bounds the client-slot wait before a mirror goes online | resolution is tested first. The queue feeds `MirrorRegistry::has_pending_spawns()`, the join load hold, which has no timeout: this deadline is the load screen's only escape from a claim that cannot succeed. The slot half onlines anyway on expiry | none | keep the claim deadline; expire the slot wait only when the ms and a frame count have both passed |

[xrr_network_architecture.md](../architecture/xrr_network_architecture.md) (C3, track D step 2) took
the creation-row and squad-row parks further than the fixes above: their deadlines are gone, because the
claim now refuses the id that nothing frees, so a claim's wait is an occupant on its way out (an old
client object that never leaves its slot is the one unbounded case, under Open). The mirror claim keeps its
deadline as the load hold's escape (Built, below).

## Other deadlines at risk

**Slow load.**

| Site | Finding | Fix |
|---|---|---|
| `XRR_AWAIT_BUNDLE_MS` 120 s (`XrrWorldEntry::await_bundle_expired`, `net/xrr_rpc_join.cpp`; acted on in `boot_abort_reason`, `net/xrr_net_level_change.cpp`), real-time clock | armed at `LOAD_LEVEL`. On a host save load the host sends `WORLD_CREATE` only once its own world is loaded (`xrr_level_flush_save_load_notify`), so a host load over 120 s resets the session for every peer. No log hit | raise the ceiling far past any load, or drop it: connection loss and `SESSION_RESET` already release the peer |
| peer-in-flight barrier (`xrr_level_any_peer_in_flight`), no deadline | while one player loads, a level change and a host save load are refused, and a scripted `change_level_now` refused there is lost. Logged twice in one host log | queue the scripted change and replay it when the last peer is live |
| a join while the host is on a load screen | the host accepts connections only on its main thread and sets no connect timeout (`net/xrr_net_sockets.cpp`); the transport's default was not checked | unverified |

**Frame counts that wait on a client object.**

| Constant | Seconds at 20 / 300 fps | Lost on expiry | Seen in logs |
|---|---|---|---|
| `XRR_CREATION_PARENT_WAIT_FRAMES` 120 (`sync/xrr_item_facts_host.cpp`, host) | 6 / 0.4 | the creation fact never reaches peers | 2757 `parent never came online`; not separated from parents that were offline |
| `MOVE_WAIT_FRAMES` 120 (`sync/xrr_item_facts_peer.cpp`) | 6 / 0.4 | the item stays at its old parent on that peer | none |
| `WINDOW_CREATE_WAIT_FRAMES` 120 (`sync/xrr_container_intent.cpp`) | 6 / 0.4 | an item the host never learns of | the drop logs nothing |
| `XRR_SEED_RETRY_FRAMES` 3000 (`sync/xrr_world_seed.cpp`) | 150 / 10 | a fixture's stored state; it can sit behind the 10 s creation-row park | 72 `mutation gave up` |
| `FIXUP_WAIT_FRAMES` 60 (`sync/xrr_item_facts_peer.cpp`; a literal 60 in `sync/xrr_world_objects.cpp`) | 3 / 0.2 | the host's pose | 11 |
| deferred equip, 120 frames (`XrrPendingRestore::try_deferred_equip`) | 6 / 0.4 | join gear in the wrong drawn or hidden state | 3 |
| `EXPLOSION_WAIT_FRAMES` 600, `CLIENT_FLAGS_WAIT_FRAMES` 600 | 30 / 2 | a blast replay; an item's pin or torch attach | none |

One fix covers them: keep waiting while the object's spawn is still queued.

**Smaller.**

- `VERB_MOVED_OWN_TTL_MS` 2 s (`sync/xrr_possession.cpp`): a frame of 2 s or more makes the peer send
  a spurious item drop for an item the host just moved. The wait is one frame step, so a frame bound
  fits.
- Vehicle `PENDING_MS` 10 s (`sync/xrr_vehicle_sync.cpp`): the join pose and damage of a car that
  spawns later are dropped with no log.
- `pending item props EXPIRED` (`xrr_tick_pending_item_props`): 1957 lines, the most common drop in
  the logs. Whether anything beyond a client-side re-apply is lost was not checked.
- Lua: the use-intent waits (12 s and 10 s, `xrr_use_intent.script`) and the Mags Redux carried-mag
  window (10 s) can expire in one long frame. The transition fade's 15 s timeout
  (`xrr_patch_common.script`) and the anomaly pending entries (120 s, `xrr_patch_anomalies.script`)
  depend on whether they are stamped before the load's clock jump, which was not traced.

## Built

The tables above describe the code before these changes.

| Deadline | Now |
|---|---|
| `PendingRole` | resolution is tested first; `apply_remove_local` cancels a pending entry; one entry per id and spot. The TTL stays, and expires only after 30 s **and** 600 frames: the wire names no section and the creature row's release does not reach this file |
| grenade phase 2 | waits while the server entity keeps the entry's section and while `xrr_client_spawn_queued` holds; otherwise expires after 2 s **and** 60 frames (unmeasured) and releases the entity. An entity gone or re-minted to another section drops the entry |
| `s_pending_materialize` | no deadline. The drain drops an entry whose avatar is no longer that player's (`dummies().avatar_id`); `xrr_possession_drop_level_pending` clears it at world teardown; `xrr_avatar_gear_pending` reads the queue. An avatar that stays registered and never spawns waits with no log |
| the id claim (`xrr_claim_host_id`, `sync/xrr_mirror_map.cpp`) | an id taken with no server entity and no lease is refused at once, logged: the engine frees an id only with its entity (`xrServer::entity_Destroy`), so nothing in flight would free it. A Wait is now an occupant whose release is in flight, a client slot not yet clear, or no server |
| squad-row park | no deadline †. It ends when the row lands or is refused, a newer row for the id arrives, the host releases the id (`squadrows::peer_forget`), or the peer world begins or the session ends; a local release of the occupant keeps it (`peer_forget_links`) |
| creation-row park | no deadline †. It ends when the entry lands, its root is refused, the host releases its root (`creationrows::peer_forget`), or `worldseed::peer_drop_pending` runs. A child's wait holds the whole entry; a child released or refused is skipped; an `ITEM_STATE` for an id in the entry is held, baked into the entity before a spawn into an online parent, replayed when the entry lands and discarded when it ends without landing |
| mirror claim retry | unchanged, 5 s: it is the escape of the join load hold (`MirrorRegistry::has_pending_spawns`). A stuck id no longer reaches it: the claim refuses it, and the entry drops at once |
| mirror slot wait | expires after 5 s **and** 30 frames |
| a creature's child row whose claim waits | was dropped; now parked as a creation-row entry with the rows under it (`MirrorRegistry::register_child_rows`), so it takes that park's bounds, held states and release handling †; it does not hold the load screen (`has_pending_spawns`) |
| `WORLD_OBJECT_SPAWN` whose claim waits | was refused; now parks in `parked_spawns` (level lifetime, `sync/xrr_world_objects.cpp`) with no deadline †, retried each tick (`retry_parked_spawns`), ended by success, a refusal, `WORLD_OBJECT_REMOVE`, `STATIC_RELEASED` or a newer spawn for the id |
| grenade phase 1 | a waiting claim is retried until 2 s **and** 60 frames have passed (`GRENADE_WAIT_MS`, `GRENADE_WAIT_FRAMES`) or the section's `destroy_time` has passed in real time, whichever is first (`MirrorRegistry::drain_grenades`), then the visual is dropped (`not claimed here in time`) †. The fuse bounds it because the host sends nothing when a detonated missile is released (`is_thrown_grenade_detonating`). Another object taking the id during the wait drops the entry; an `ITEM_REMOVE` for the host's id ends it (`drop_waiting_grenade`) |
| the four parks with no deadline | each traces a long wait (`XrrParkWaitLog::due`, `sync/xrr_entity_release.cpp`): one line once its oldest entry has waited 10 s, then once a minute, naming what it waits on (`xrr_claim_wait_cause`); nothing is dropped for it † |
| ground `ITEM_SPAWN` whose claim waits | was refused; now parks in `pending_ground` (level lifetime) with no deadline †, retried each tick, ended or retargeted by a later fact for the id |
| `XRR_AWAIT_BUNDLE_MS` | 180 s |
| `CLIENT_FLAGS_WAIT_FRAMES` | past its 600 online frames the entry keeps waiting only while `xrr_client_spawn_queued` holds, then drops |
| `MOVE_WAIT_FRAMES`, `WINDOW_CREATE_WAIT_FRAMES`, `XRR_CREATION_PARENT_WAIT_FRAMES` | extended by a full window while `xrr_client_spawn_queued` holds (`CLevel::SpawnQueued`, which also sees the prefetch thread's batch). The move and window-create entries carry a section fingerprint; the window-create drop logs; the creation drop names its reason (`parent online, but no live client object` or `parent never came online`) |
| `XRR_SEED_RETRY_FRAMES` | the count restarts while the fixture's creation row is parked, so the mutation waits as long as the row does |
| `VERB_MOVED_OWN_TTL_MS` | replaced by `VERB_MOVED_OWN_FRAMES` 3 |

## Open

- **The peer-in-flight barrier.** Queueing a refused change needs the target at the refusal:
  `xrr_level_change_refused()` takes no arguments and runs before the packet is parsed, so the bridge
  and `alife_update_manager.cpp` change. The barrier also clears when the loading peer disconnects, so
  a replay hooked on `PEER_LIVE` alone strands the change. A scripted change, a level changer, the
  travel dialog and `jump_to_level` all arrive as the same `M_CHANGE_LEVEL`. Proposed: queue every
  refused host change, newest wins, replay by re-sending `M_CHANGE_LEVEL` at `PEER_LIVE` and after a
  peer is removed; clear on session end, a host save load and a host level change.
- No section fingerprint catches an id re-minted with the same section.
- The grenade copy on a peer: while it is offline nothing is queued, so 2 s and 60 frames alone cover
  the a-life switch; one logged timeout had no stall and is not explained. Expiry now releases the
  entity, on the host the thrower's real missile. Whether the peer can then hand out the host's id was
  not traced.
- An avatar that stays registered and never gets a client object keeps its materialize entry with no
  log. With no gear made, `xrr_avatar_gear_pending` now turns false at once, not after up to 18 s.
- `CLevel::SpawnQueued` does not see an `M_SPAWN` still in `game_events`, for about a frame.
- `xrr_client_spawn_queued` is defined in `sync/xrr_item_facts_peer.cpp` and called on the host too.
- `FIXUP_WAIT_FRAMES`: its queue has no section fingerprint, so it does not take the spawn-queued hold.
- `xrr_client_slots_clear` uses `CLevel::SpawnQueued`, which sees the prefetch thread's batch; `CLevel::PostponedSpawn`
  missed it and decoded every waiting packet per call.
- The parks with no deadline have no bound where their ending edge never comes: a creation entry whose
  root gets no release message from the host (an online parentless non-item with no spawn id may be one,
  not traced), and the online client-slot wait of a creation row, a ground spawn or a world object.
  A creature's parked child row does not fingerprint its parent, so a creature id re-minted before
  the next retry can take it. A squad squatter whose
  release never completes is released again every few frames. Such a wait is no longer silent: its park
  logs `still waiting after N s on <cause>` once a minute, but nothing ends it.
- None of the parks above has been forced by hand in-game †. The console hooks for forcing them
  (`xrr_test_claim_hold`, `xrr_test_reserve_id`, `xrr_test_free_id`) exist under the test switches.
- The 2757 `parent never came online` lines come from older builds and cannot be split into real and
  expected; about half are `bolt` and `device_pda` created into offline NPCs.
