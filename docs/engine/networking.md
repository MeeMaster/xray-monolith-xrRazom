# Networking

Engine and xrRazom behaviour to know before you touch the network layer, in vanilla X-Ray (the
multithreaded `develop-mt` engine) and in xrRazom: which threads run the network callbacks, which pump
may dispatch a message when, how sends reach peers, how the world clock is kept in step across
machines, how often the host streams NPCs, and the wire and container traps. Each fact names the file
and function it describes, so you can re-check it against the tree. **Vanilla** marks engine behaviour,
including the upstream MT engine; **xrRazom** marks what this repo adds.

The message table, wire format and handshake rules are in CLAUDE.md → *Message protocol*;
[world_sync_overview.md](../guides/world_sync_overview.md) covers what a join sends.
[threads-timing.md](threads-timing.md) covers the frame, the threads and frame time underneath;
[alife-objects-ids.md](alife-objects-ids.md) covers the world and its entities, and
[lua-script-env.md](lua-script-env.md) the script layer. Where files live:
- `device.cpp`, `EngineThreading.cpp` and `xr_object_list.cpp` are in `src/xrEngine/`. Other bare
  engine files are in `src/xrGame/`.
- `core/`, `net/`, `sync/`, `mirror/`, `ai/` and `ui/` are under `src/xrGame/xrRazom/`.
- `xrRazom/gamedata/scripts/` is xrRazom's Lua.

## Contents

- [Network threads](#network-threads) — the link's poll thread and the transport pump, and what they
  may touch.
- [The inbound queue and the dispatch pumps](#the-inbound-queue-and-the-dispatch-pumps) — who pulls the
  wire at the menu, in game and on the load screen; join-flow messages; the budget; the `LOAD_LEVEL`
  drop; ending a session.
- [Gates around a transition](#gates-around-a-transition) — the deferred `CLIENT_READY`, `PEER_LIVE`,
  the host's level change, the peer's same-level rejoin, `Level().Send` inline.
- [Sending](#sending) — failed sends, reach, the shared recipient buffer, solo as host, throws.
- [The world clock](#the-world-clock) — reading it mid-frame, sub-minute corrections, `TIME_SYNC`,
  the world-create seed, the ChangeLevel drift.
- [The host's NPC stream rates](#the-hosts-npc-stream-rates) — crows and the scope wedge's three copies.
- [Containers, packets and init traps](#containers-packets-and-init-traps) — `xr_vector{N}`, empty
  readers, null `shared_str`, static containers, global threads, corrupt event packets.

## Network threads

The frame and its worker threads are in [threads-timing.md](threads-timing.md#threads-and-what-runs-where).

**xrRazom: two background threads run the network callbacks; neither touches game or Lua state.**
1. The link's poll thread, `XrrLink::poll_loop` (`net/xrr_link.cpp`), every 50 ms: calls
   `SteamNetworkingSockets()->RunCallbacks()`, and sends the peer's `HELLO` once a connection comes up.
2. The transport pump, `pump_loop` (`net/xrr_transport.cpp`), every 100 ms: `SteamAPI_RunCallbacks()` in
   Steam mode, the standalone GNS (GameNetworkingSockets) `RunCallbacks()` otherwise.

The connection callback, `XrrLink::on_connection_changed`, therefore runs off the main thread, and it
touches only `XrrLink` members. Every reaction goes to the main thread in two steps:
1. The callback posts it to the handoff queues (under `m_handoff_mutex`) or to atomics
   (`m_pending_session_lost`, `m_pending_hello_conn`, …).
2. The main thread consumes those in `XrrNetManager::service_session_lifecycle` (`drain_accepts`,
   `take_session_lost`, `take_steam_join`).

Rules that follow:
- An inbound connection is accepted on the main thread, not in the callback, because the main
  thread's `end_session` may destroy the poll group while the callback runs.
- The `HELLO` nickname crosses as a fixed `char` buffer copied under the mutex
  (`set_hello_nickname`), never as an `xr_string`.
- `stop_pump` joins the pump before `SteamAPI_Shutdown` / `GameNetworkingSockets_Kill`: Steamworks
  forbids any Steam call racing the shutdown.
- Nothing on these threads reads the inbound queue or calls Lua. The inbound queue's mutex
  (`XrrRpcDispatcher::m_mutex`) exists for a producer on the poll thread, but today both ends of the
  queue run on the main thread.

## The inbound queue and the dispatch pumps

**xrRazom: only the main thread reads the sockets.** `XrrNetManager::pull_inbound_messages`
(`net/xrr_net_manager.cpp`) receives from GNS and calls `XrrRpcDispatcher::enqueue`. On the way in:
- A `HELLO` on the host is handled inline, at the pull, by `xrr_on_hello_received`, which calls into Lua.
- A `HELLO_MODS_DIFF` on the peer is handled inline (`xrr_peer_msg_handled_inline`). It arrives just
  before the host closes the connection to reject the peer. Queued, it would be dropped unlogged by
  `end_session`'s flush.
- Every queued message carries `recv_ms`, the transport's own arrival stamp (`m_usecTimeReceived`,
  converted by `transport_recv_ms`), and `seq`, its 1-based arrival order.
- On the peer the pull loops until the socket is empty, so join messages never wait behind a backlog.

**xrRazom: who pulls depends on where the peer is.** There is one pump per situation:
1. **Main menu:** `CMainMenu::OnFrame` (`MainMenu.cpp`) calls `xrr_menu_tick` while the menu is active
   and no level is ready. That reaches `XrrNetManager::update` through `tick()`.
2. **In game:** every `CActor::UpdateCL` (the local actor's and each avatar's, on host and peer alike) calls `xrr_tick`
   (`Actor.cpp`). `update` runs only for the first call of a frame (`m_last_update_frame`).
3. **Loading screen:** nothing above runs. While a loading event is pending, `on_idle` runs it, draws the
   load screen and returns before `FrameMove` (`device.cpp`). The peer's boot steps pull the wire
   themselves:
   - `xrr_await_world_cut` (`net/xrr_net_level_change.cpp`, the loading event
     `CLevel::xrr_net_start_await_cut` before `net_start1`) takes only the queued `WORLD_ROWS` cut (the
     host's snapshot of the world, see
     [world_sync_objects.md](../guides/world_sync_objects.md#the-cut)) and peeks for `WORLD_CREATE`.
     It is pure C++: the game VM does not exist yet.
   - `xrr_boot_hold` (the loading event `CLevel::xrr_net_start_hold`, after the connect) runs
     `pump_join_flow`, the join-flow drain below.

   Each returns `XRR_BOOT_WAIT` to run again next frame with the load screen up
   (`Level_start.cpp`). Messages that neither step takes sit in the socket for the whole load.

**xrRazom: before the world is live, only join-flow messages dispatch.** `update` drains the queue in
two calls, which are not equivalent:
- `dispatch_pending_join` runs on every tick, the menu's included, and in the boot hold. It dispatches
  only the rows marked `jf=1` in `net/xrr_msg_table.h` (`SHOW_START`, `LOAD_LEVEL`, `WORLD_CREATE`,
  `SESSION_RESET`, `MCM_AUTHORITY`, the actor-state rows, `WORLD_ROWS`, …). Everything else goes back
  into the queue **in front of** whatever arrived meanwhile, since it preceded those later arrivals on
  the wire.
- `dispatch_pending` dispatches the rest, and only while `game_live = m_game_loaded && g_pGameLevel`
  holds. `m_game_loaded` alone is not enough: a same-level reload's late first update can raise it
  after `LOAD_LEVEL` tore the level down.

So a message without `jf=1` waits, silently, until the world is built. Nothing logs the delay, so it
reads as "the feature did not work". A message that must apply before the world, such as
`MCM_AUTHORITY` (the host's MCM overlay, read by mods at module load), needs two things:
1. `jf=1` on its row. Its order against `SHOW_START` and `LOAD_LEVEL` then follows from the FIFO
   drain, since they are join-flow too.
2. A handler that tolerates no world: it buffers or stashes, and gates any Lua call on
   `XrrNetManager::is_game_loaded()`, not on `g_pGameLevel` (see
   [lua-script-env.md](lua-script-env.md#engine-lifecycle-points-seen-from-lua) for why
   `level.present()` lies during a boot).

**Vanilla: `Actor()` crashes with no level.** The chain:
1. `Actor()` (`Actor_Network.cpp`) asserts `GameID() == eGameIDSingle`.
2. `GameID()` reads `Game()` through `Level()`, which dereferences `g_pGameLevel`.
3. `g_pGameLevel` is null at the main menu, where join-flow handlers run.

The same handler often also serves the in-game cross-level case, where `Actor()` is fine, so the menu
path is easy to forget. In a join-flow handler write `g_pGameLevel ? Actor() : nullptr`
(`handle_load_level`, `net/xrr_rpc_join.cpp`) or read `g_actor`. Inside `update`'s `game_live` block
`Actor()` is safe.

**xrRazom: the peer holds the actor's state until its first update.** `dispatch_typed`
(`net/xrr_net_rpc.cpp`) holds back `is_actor_state_msg` types (info portions, `JOIN_ACTOR_PSTOR`,
`PEER_PSTOR`, `JOIN_TASK_BULK`, `JOIN_PRE_COMPLETE`), in arrival order, while the peer's world is not
live. `XrrNetManager::set_game_loaded(true)` replays them. The actor binder's first update reaches that
call before any `actor_on_first_update` reader runs.

A boot in flight also holds a newer `LOAD_LEVEL`, and what follows it, until the world is ready.
`replay_deferred_load_level` then runs that `LOAD_LEVEL`.

**xrRazom: the in-game drain is budgeted, with three exceptions.** `dispatch_pending` handles this
frame's arrivals plus last frame's leftovers (`m_deferred`):
1. `PLAYER_STATE` is coalesced to the newest per sender and never deferred.
2. `JOIN_PRE_COMPLETE` is exempt from the budget, so a `PLAYER_STATE` stream cannot starve it.
3. `ALIFE_NPC_STATE_BULK` is thinned to the last 4 per sender (`XRR_AI_BULK_KEEP`), not to 1: the host's
   16 ms tick beats against a 16.7 ms frame, so two real samples often share a frame.

Everything else runs, backlog first, until `DISPATCH_BUDGET_MS` (4 ms of `GetTickCount()`) is spent; the
remainder waits for the next frame. The budget is checked between messages, so one slow handler still
takes as long as it takes. The join-flow drain and the actor-state replay have no budget at all.

**xrRazom: handlers run one at a time, on the main thread, and never nest.** `dispatch_one` runs each
message to completion before the next. A single global flag that means "a handler is servicing X right
now" is therefore safe for any number of peers. Example: `xrr_set_peer_dialog_active` makes the host
actor's `IsTalking()` answer true while the host services a peer's dialog. Work a handler defers with
`CreateTimeEvent` runs on a later frame, after the handler has returned, so such a flag no longer covers it.

**xrRazom: the queue has no level generation; `LOAD_LEVEL` drops what preceded it.** A queued message
carries no stamp of the world it was sent for, so messages queued for the old world would otherwise
apply to the next one. `handle_load_level` (`net/xrr_rpc_join.cpp`) calls
`xrr_msg_queue_drop_preceding`, which moves a watermark to the dispatching message's `seq`:
- `keep_world = false`: everything up to it drops at its next drain.
- `keep_world = true` (a ChangeLevel reload keeps its world): only non-world messages drop; the World
  families (`is_world_family`) survive, because they describe the persisted world.

Both drains log `inbound queue: dropped N messages that preceded LOAD_LEVEL on the wire`.

The watermark catches only messages that preceded `LOAD_LEVEL` on the wire. A late arrival, one the
host sends after its `LOAD_LEVEL`, is the other half of the same problem, and the watermark cannot
catch it. So a duplicate host avatar on the peer means a message left the host after its
`LOAD_LEVEL`. Look at the host's deferred `CLIENT_READY` replay (`replay_deferred_client_ready`), not
at the peer's queue.

**xrRazom: never end the session from inside a handler.** `end_session` tears down state the rest of
the batch still reads. A handler calls `request_session_reset()` instead (the `SESSION_RESET` handler
in `net/xrr_rpc_world.cpp`, the boot aborts in `net/xrr_net_level_change.cpp`).
`service_session_lifecycle` runs `end_session` at the top of the next `update`, before anything is
pulled. A lost connection reaches the same place through `take_session_lost`.

**xrRazom: the menu learns about the connection by polling.** C++ calls no Lua at menu time for the
connect UI. Instead, `xrr_menu.script`'s `Update` polls the edge-triggered getters
`ConsumeShowConnecting` and `PendingError`. `m_pending_error` is the only channel to a peer still at the menu.

## Gates around a transition

How the level loads underneath is in [threads-timing.md](threads-timing.md#the-level-loader).

**xrRazom: the host defers `CLIENT_READY` until its own level has settled.** `dispatch_typed`
(`net/xrr_net_rpc.cpp`) stores a `CLIENT_READY` in `XrrHostTransition` in two cases: within
`XRR_TRANSITION_SETTLE_MS` (750 ms, `net/xrr_host_transition.h`) of the host's level going live, or
while the item m_data prime is pending. `replay_deferred_client_ready` replays it from `update` under
`game_live`. `handle_client_ready` (`net/xrr_rpc_join.cpp`) drops a duplicate. A `CLIENT_READY` from
another level than the host's gets a `LOAD_LEVEL` redirect, at most three per peer, and only for a
peer that has a character. The peer meanwhile waits behind its load-screen hold.

**xrRazom: `PEER_LIVE`, not `CLIENT_READY`, lets the host make a transition.** `CLIENT_READY` only
marks a peer ready for the join bulk. The peer sends `PEER_LIVE` (`send_peer_live_if_settled`,
`net/xrr_net_manager.cpp`) once it is past the load screen and its gear restore has settled. While a
peer is still in flight (`xrr_level_any_peer_in_flight`), two gates refuse, both in
`net/xrr_net_level_change.cpp`, and both queue a "waiting" notice:
- `xrr_level_change_refused` refuses a host `change_level`. It also retracts a transition notice
  already sent and aborts the host transition. The refusal is not queued, so a refused scripted
  `change_level_now` is lost.
- `xrr_block_host_save_load` refuses a host save load; its caller then skips the load.

**xrRazom: a host level change sends `LOAD_LEVEL` before the host's own save and reload.**
`on_host_level_change` (`net/xrr_net_level_change.cpp`) runs inside `CALifeUpdateManager::change_level`,
before `Level().ClientSave`. In order:
1. It places the peers past the level changer, teleporting cars first.
2. It sends `LOAD_LEVEL` to each peer that has a character.
3. It runs `reset_level_state`, `clear_ready` for every peer, and `tr.begin()`.

The world cut and the gear bundle ride `LOAD_LEVEL` only for a same-level change. A cross-level peer
reloads its own autosave instead.

**xrRazom: a same-level reload on the peer disconnects and rejoins; it never uses `ChangeLevel`.**
The trigger is a same-level `LOAD_LEVEL` or a host save load (`XRR_LOAD_SAVE_LOAD_DETACH`, even across
levels). `handle_load_level` (`net/xrr_rpc_join.cpp`) then runs the console `disconnect`, and the peer
rejoins from the menu boot. A `ChangeLevel` autosave would capture stale xrRazom state that crashes on
reload. `reset_level_state` only begins the mirror teardown. The mirror registry and the peer-world
flag are cleared once `CLevel::remove_objects` reaches `on_level_objects_removed`, so live objects stay
gated until they are actually gone. That path also covers `Game:QuickLoad`.

**Vanilla: `Level().Send` runs the server handler on the sender's thread; only the reload is
deferred.** In a `/single` game, `CLevel::Send` (`Level_network.cpp`) calls `Server->OnMessage`
directly, with no lock ([threads-timing.md](threads-timing.md#threads-and-what-runs-where)). So
`M_CHANGE_LEVEL` runs `CALifeUpdateManager::change_level`, and `xrr_intercept_level_change` with it,
inside the caller. The reload comes later: the broadcast reaches `CLevel::OnMessage`, whose
`MakeReconnect` hands `KERNEL:disconnect` and `KERNEL:start` to the event pump. Both in-tree callers
are main-thread: a level changer's `feel_touch_new` (inside `UpdateCL`) and `jump_to_level`. A caller on
a worker would run the host's transition bookkeeping there, racing the registries. Nothing asserts
against it.

## Sending

**xrRazom: a failed reliable send is a drop, not a retry.** `XrrRpcDispatcher::send_reliable`
(`net/xrr_net_rpc.h`) returns false and the message is gone. An edge-triggered sender (one that sends
only when its state changes) must re-arm on false instead of trusting its own bookkeeping.

**xrRazom: pick the recipients by reach.** The senders in `net/xrr_net_manager.h`:
- `send_rpc_all` skips peers that are not ready yet;
- `send_rpc_world` also reaches world-subscribed peers;
- `send_rpc_all_incl_joining` reaches every connection.

The reach table is in
[world_sync_overview.md](../guides/world_sync_overview.md#rules-every-path-follows). A send that must
reach a peer mid-rejoin loops over the connections itself. `send_entity_offline`
(`sync/xrr_alife_send.cpp`) does: the peer may already hold the creature from the join bulk, which is
not gated on readiness either.

**xrRazom: `ready_conns` returns a shared scratch buffer.** `XrrNetManager::ready_conns` fills one
function-static vector and returns a reference to it. The next call overwrites it, so never hold the
result across a nested send. It is also unsynchronised. The a-life worker's offline sends and the main
thread's sends share it safely only through the frame's
[temporal separation](threads-timing.md#threads-and-what-runs-where).

**xrRazom: with no session, `XrrIsHost()` is true.** Solo play behaves as the host, so a host branch
in a patch is also the solo branch. The one exception is a peer whose host dropped while the peer's
world is still loaded (`XrrPeerWorldOrphaned` and `level.present()`, `xrr_core.script`). That world
keeps the peer-side guards until it unloads.

**Vanilla MP: a throw carries no launch parameters.** On `GE_OWNERSHIP_REJECT`, `CMissile::OnH_B_Independent`
(`Missile.cpp`) calls `Throw()` on every machine whose copy is in the throw state. Each machine
therefore computes its own arc. xrRazom sends the origin and velocity instead (`PLAYER_GRENADE_THROW`,
`GRENADE_THROW`; `sync/xrr_grenade_send.cpp`).

## The world clock

Why `dwTimeGlobal` is frozen during a load and stale inside a long frame, and what a message's queue
age (`xrr_msg_queue_wait_ms()`) measures, is in [threads-timing.md](threads-timing.md#frame-time-during-a-join).

**Vanilla: the a-life clock is read from the frame's start.** `CALifeTimeManager::game_time()`
(`alife_time_manager_inline.h`) is `m_game_time + time_factor × (dwTimeGlobal − m_start_time)`. Inside
a long frame it is stale by `time_factor ×` the frame's age.

**xrRazom: stamp and compare with `xrr_game_time_now_ms()`.** It adds
`time_factor × (TimerAsync() − dwTimeGlobal)` to `game_time()` (`net/xrr_time_authority.cpp`). The host
stamps every clock it sends with it (`TIME_SYNC`, the join's time sync in `sync/xrr_join_sync.cpp`,
`WORLD_CREATE` in `net/xrr_net_send_level.cpp`), and the peer's `handle_time_sync` reads its own clock
with it. Without it, comparing a frame-start clock against a real-time transit estimate puts the peer
ahead by `time_factor ×` the frame's age on every sync.

**Vanilla: `level.change_game_time` cannot move the clock by less than a minute.** Its binding,
`change_game_time(days, hours, mins)` (`level_script.cpp`), has no seconds parameter. A sub-minute
correction floors to `(0, 0, 0)` and does nothing. xrRazom applies clock deltas in C++ with
`xrr_apply_clock_delta_ms` (`net/xrr_time_authority.cpp`). It performs the same pair of calls as the
vanilla function, `Environment().ChangeGameTime` and `time_manager().change_game_time`, without the
floor.

**xrRazom: `TIME_SYNC` moves the peer's clock forward only.** `handle_time_sync`
(`net/xrr_rpc_world.cpp`):
1. takes the host's stamp and time factor;
2. credits the host for the message's queue wait: `host_now = host_time + tf × xrr_msg_queue_wait_ms()`;
3. compares with `xrr_game_time_now_ms()` and applies the delta only when it is positive;
4. logs `[xrRazom][time] TIME_SYNC %+.3f game-sec (queue wait N ms, tf, join)` on every sync, applied
   or not. Read that line before blaming a replicated time anchor.

Transit time is not measured, so the peer lands slightly behind. Behind is the side a forward-only
apply can correct. `handle_time_sync` then calls Lua's `OnTimeChanged`
(`xrr_patch_weather.script`), which handles only the sleep latch and `set_time_factor`. On the join's
sync (`is_join`), `handle_time_sync` also resets the actor's condition time baseline, so the clock jump
does not land as one large starvation step.

**xrRazom: the world-create clock is seeded before the peer's world runs.** The `WORLD_CREATE` handler
(`net/xrr_rpc_join.cpp`) stores the host's stamp and time factor with the arrival time
`TimerAsync() − xrr_msg_queue_wait_ms()`. `xrr_inject_peer_gear` (`net/xrr_net_level_change.cpp`), in
the world step:
1. applies the host's time factor with `xrr_apply_time_factor`; otherwise the world runs at
   `alife.ltx`'s factor until the join's own sync;
2. advances the clock by `host_ms + tf × (dwTimeGlobal − arrival) − game_time()`, if positive.

The load's own length is not credited in that formula. It does not need to be: the frozen
`dwTimeGlobal` catches up in one step after the load, and that step advances the clock by the load's
length anyway. A fresh join's estimate can land well behind; the join's `TIME_SYNC` corrects it seconds
later.

**Known defect: a peer can end up ahead after a ChangeLevel.** Each machine's clock stops for its own
ChangeLevel teardown (the save, then the boot frame). The two stops differ in length, and on GAMMA the
host loses more, so the peer comes back ahead by tens of game-seconds per transition. A forward-only
apply never corrects that. The fix needs a backward-capable absolute set at Phase B (a
`CALifeTimeManager` setter for `m_game_time`), which does not exist. Never assume host and peer clocks
agree to the second.

**Vanilla: `CTime:set` takes signed fields and passes them to unsigned ones.** `xrTime::set(int y, …)`
(`xr_time.cpp`) calls `generate_time(u32 years, …)` (`date_time.h`), so a negative field wraps. Never
ship an elapsed time and subtract it from the receiver's fields. Ship the absolute components of the
anchor and `set()` them verbatim, as the emission anchor does in
`xrRazom/gamedata/scripts/xrr_patch_weather.script`.

## The host's NPC stream rates

The host sends creature state to peers in `ALIFE_NPC_STATE_BULK`, encoded per tick by
`ai/xrr_ai_broadcast.*`. How often an NPC is sent depends on its distance band and on whether it lies in
a peer's view cone.

**xrRazom: a faster send rate alone does not smooth a far NPC; the host must also update it every
frame.** Far from the host actor, an NPC's locomotion is integrated at schedule rate, a few times a
second. Extra sends of it carry nothing new. A "crow" is an object the engine updates every frame
(`CObject::AlwaysTheCrow`, `xr_object.cpp`) instead of at its scheduled, distance-scaled rate. So the
host force-crows NPCs near or in front of each peer (`crow_classify`,
`mirror/xrr_mirror_registry.cpp`). The force-crow set is rebuilt and read on the main thread; the
peer views it is built from are also read on workers (see
[threads-timing.md](threads-timing.md#xrrazom-code-on-worker-threads)).

**xrRazom: the scope wedge exists in three copies that must agree.** While a peer looks through a
scope or binoculars (the `FLAG_AIM` bit already on the wire, `ai/xrr_ai_flags.h`), a thin wedge of
about 30° and 600 m in front of its body gets:
- a faster send rate: `XRR_SCOPE_TX_RADIUS_SQ` / `XRR_SCOPE_TX_COS2` (`ai/xrr_ai_broadcast.h`);
- force-crowing: `XRR_PEER_SCOPE_CROW_RADIUS_SQ` / `XRR_PEER_SCOPE_CROW_COS2`
  (`mirror/xrr_mirror_registry.cpp`);
- per-frame bones in `CalculateBonesThread`'s peer bubble: `XRR_PEER_SCOPE_BONES_*`
  (`EngineThreading.cpp`).

Change one, change all three. The bones copy also caps its reach at the weather's `fog_distance`, as
the host camera's own bones pass does; the send and crow copies do not. Outside this scope tier, a
peer's ordinary crow wedge stays bounded at 100 m, so long range never crows in every direction.

**xrRazom: the per-tick send cap has no near-first priority, on purpose.** Near-first would mean
serving the NPCs nearest a peer before the rest. A strict near-first order
would starve far mirrors. A capped near share would need a design, and none is chosen. The cap's
analysis is item 9 of [83_complexity_audit.md](../perf/83_complexity_audit.md).

## Containers, packets and init traps

**Vanilla: `xr_vector<T>{N}` is a size, not an element.** `xr_vector` (`src/xrCore/_stl_extensions.h`)
derives from `std::vector` but declares its own constructors and no `initializer_list` one. So
brace-init picks `explicit xr_vector(size_t count)`:
- `xr_vector<u8>{ 0 }` is an **empty** vector, not one byte of 0;
- `xr_vector<u8>{ 3 }` is three zero bytes.

As an RPC payload, `{ 0 }` ships an empty body. Build payloads with `XrrWriter` and send `w.buf`
(`end_session`'s `SESSION_RESET`, `net/xrr_net_manager.cpp`); keep `xr_vector<u8>{}` for a genuinely
empty payload.

**xrRazom: `XrrReader::good()` is true on an empty buffer.** It is `ok && p <= end`
(`core/xrr_buf.h`), so `rd.good() ? rd.r_u8() : 0` still reads. The read overruns, clears `ok` and
returns 0. The field silently reads as 0, and `dispatch_one` logs
`Malformed message type=0x%02X (truncated payload)`. That log line is the tell for a short payload.

**Vanilla: an unset `shared_str` has a null `c_str()`.** `shared_str::c_str()` (`src/xrCore/xrstring.h`)
returns 0 when no string is held. Assigning that to a `std::string` or `xr_string` is undefined
behaviour. Fill wire strings through `xrr_wire_str(pcstr)` (`core/xrr_buf.h`), which maps null to empty.

**xrRazom: a table read off the main thread is built at compile time.** `enqueue` may in principle be
called from another thread, so the join-flow lookup it uses is a `constexpr` table generated from
`xrr_msg_table.h` (`k_join_flow`, `net/xrr_net_rpc.cpp`). A function-local static would add a
thread-safe-init guard to that path.

**xrRazom: function-static scratch containers are main-thread only.** `dispatch_pending` keeps its
coalescing maps as function statics, cleared each use, so they keep their capacity; `ready_conns`
does the same with its vector (see [Sending](#sending)). Each such container is correct only while
one thread uses it at a time.

**xrRazom: a global `std::thread` must be heap-held.** A joinable `std::thread` with static storage
calls `std::terminate` in its destructor on any exit that skips the shutdown path. The transport pump is
therefore a `std::thread*` that `stop_pump` joins and deletes (`net/xrr_transport.cpp`).

**xrRazom: a corrupt engine event packet is dropped, not copied.** `NET_Event::import`
(`NET_Queue.h`) returns false and logs
`NET_Event::import DROP corrupt packet: ID=… type=… dest=… B.count=… r_pos=…` when
`B.count > NET_PacketSizeLimit` or `r_pos > B.count`. The guard is needed because every `NET_Packet`
read and write bound is a `VERIFY`, which release builds strip. Without the guard, a stomped `B.count`
would copy past the 16 KB buffer. Known defect: the writer that stomps a queued packet's `B.count` has
not been identified. That log line is the hook if it recurs.

**Vanilla: never drop every game event during a peer's teardown.** The level unload depends on the
queued `GE_DESTROY` events. So a blanket skip in `NET_Queue_Event::insert` turns a soft crash into a
hard use-after-free. Guard narrowly, one corrupt packet at a time, as the import guard does.
