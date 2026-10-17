# Peer statics: the host decides which exist and at which ids

**Status:** implemented · 2026-10-17, verified in-game (GAMMA, host + 1 peer)

## Problem

The peer builds its own world from `all.spawn` and assumes its static objects end up with the
same object ids as the host's. Nothing enforces that. The comment at the `new_game()` hook claims
statics have a "lowest-free order both worlds share", but they share it only while both builds
make the same number of allocations.

An all.spawn build is not deterministic:

- `CSE_ALifeObject::spawn_supplies` rolls every `[spawn]` item with `randF(1.f) < p`
  (`alife_object.cpp:187`) at `p == 1.0`.
- `randF` can return exactly 1.0 (`xrCore/_random.h:50-52`), so a roll fails 1 time in 32768.
- The children it does create are minted in the same id sequence as the statics, so one skipped
  child shifts **every later object id down by one**.

A fresh GAMMA world holds 98 build-time children of statics, so a build makes on the order of 100
rolls: very roughly a 0.3 % chance of a skip. Two caveats on that number:
- the count includes traders' `device_pda`, which is not rolled (§4);
- `[spawn_loadout]` picks (`alife_object.cpp:73`) can also vary the child count.

So the true rate is unverified. Skips hit host new games and peer joins alike.

In the 2026-10-13 tester session (`xray_epilepsy_PEER_pes.log`), the peer swept 97 children on
its first join (line 7038), and 98 on two later joins against the same host save (lines 26731,
73522). That first session ran misaligned.

**Field case: tester save `save 1`.**
- The box `level_prefix_inventory_box` (id 9662, spawn_id 9604) got 18 of its 19 `[spawn]`
  children when the tester's new game was built.
- Every static from spawn_id 9605 (`exit_to_control_monolith_01`) onward sits one id lower than
  in a fresh world. That is 768+ objects, all of Escape included.
- Sidorovich (spawn_id 15669) is 15760 on the host and 15761 on the peer.
- On the host, 15761 is a `device_pda`, so the peer's talk request fails the host's
  `CEntityAlive` gate and gets `REFUSED`.
- A new game works because both fresh builds rolled clean.

No check catches this:
- `STATIC_LIVE_SET` is keyed on spawn_id, so host and peer agree on it.
- The spawn fingerprint covers only the file header.
- The `WORLD-BUILD DIVERGENT` alarm counts adopt fallbacks, and shifted statics never collide with
  an adopt.

Once a save carries a skip, **every** session on it is misaligned. Fixing `randF` stops new skips,
but it cannot heal saves that already carry one, and it does not cover a peer build that skips.
The decision has to come from the host.

## Design

This is the vanilla MP model, applied to the decisions only. In vanilla MP a client never decides
what exists: the server mints every id (`xrServer_process_spawn.cpp:88-117`) and sends its entity
list on connect (`xrServer::SendConnectionData`, `xrServer_CL_connect.cpp:75-83`).

A peer still needs a local alife, because single-player scripts query offline objects. It already
has every static's data in all.spawn, so the host sends only its **decisions**:
- which statics exist;
- which object id each one has.

The peer build then executes those decisions. Nothing in it is left to chance:
- **no spawn-graph rolls decide which statics exist** (§3);
- **no `[spawn]` children are created** (§4);
- **every static takes the host's id** (§3).

The change is C++ only. The Lua mentioned below shows up only as constraints the C++ has to
respect.

### 1. The id table replaces the live bitset

The host builds a dense `u16 table[max_spawn_id + 1]` from its live alife registry:

- `table[sid]` is the object id of the live static with `m_tSpawnID == sid`.
- `0xFFFF` means the host has no live object for that spawn point (it was released).
- Creatures are left at `0xFFFF` and never acted on (§3 tests the spawn object, not the entry).
  - The only spawn-registry creature is the actor, which is id 0 on both sides by construction.
  - The only group template, `flesh_group`, is a creature too.
- **One id per spawn_id.** Lua `alife():create(spawn_id)` (`alife_simulator_script.cpp:157`) can
  re-create a static under a runtime id while the original still lives. The builder keeps the
  lowest id and logs the rest. Nothing in our script layers calls it; GAMMA's mods are unchecked.

The table holds everything the bitset held (live means `!= 0xFFFF`). It replaces
`xrr_build_static_live_bitset` everywhere, so there is one source of truth instead of two. At
18,677 spawn points it is about 37 KB, well inside a GNS reliable message (cap 512 KB).

The host builds it from the registry *after* the gear-id serve and the lease mint in
`xrr_level_send_world_create` (`xrr_net_send_level.cpp:84-100`). Those mints have spawn_id −1, so
they never enter the table.

### 2. The peer waits for the table on the loading screen, before the server exists

The table travels at the **head of `WORLD_CREATE`**, the message that already carries everything
minted against the host's world. The ID lease follows it at the head, because the build needs both:
the table decides the statics, and the lease supplies every other id the build mints (§3 step 3). The host-side flow is unchanged everywhere, save-load DETACH
included.

**The constraint.** The peer's alife build runs inside `Server->Connect` (net_start2). No join-flow
handler can run before it, because the game's Lua VM is rebuilt inside that connect
(`alife_simulator.cpp:37`; `start_game_callback` runs Lua at `:75-78`). So today's boot hold sits
after the build, and so does every `WORLD_CREATE` the peer has not read yet:

- **On a save-load DETACH**, the host sends `WORLD_CREATE` only after its load.
- **On a join**, `WORLD_CREATE` races the boot. It follows `LOAD_LEVEL` in the same host call,
  but it is the bigger message. `LOAD_LEVEL` can arrive alone, start the game, and leave
  `WORLD_CREATE` unread until the hold. In the field-case join it was handled only after "New
  game is successfully created".

**The wait is a read-only step at the start of the boot.** A new loading event,
`CLevel::xrr_net_start_await_table`, is queued **before `net_start1`**:

- **The loading screen is already up.** `net_Start` calls `pApp->LoadBegin()`
  (`Level_start.cpp:37`) before it queues any step. While a step returns "not yet", the loading
  pump re-runs it and keeps drawing, as the existing hold does.
- **No server exists yet.** `net_start1` is what allocates it (`Level_start.cpp:171`).

The step:

1. **Runs only when this boot expects a bundle.** It proceeds at once unless
   `!is_host() && m_await_bundle`. That covers four cases: the host, solo, a peer-own level
   changer (no `LOAD_LEVEL`, no bundle), and a `WORLD_CREATE` already dispatched at menu time,
   which clears `m_await_bundle` (`xrr_rpc_join.cpp:538`).

   The test runs before anything touches the socket. On the host, a pull handles any incoming
   `HELLO` inline and calls Lua `OnPlayerConnected` (`xrr_net_handshake.cpp:~510`).
2. **Pulls the socket** with `pull_inbound_messages()`. On a peer this is pure C++ (GNS → inbound
   queue) and dispatches nothing:
   - a peer's host-side receive returns nothing (`xrr_link.cpp:337-342`);
   - the only peer message handled inline, `HELLO_MODS_DIFF`, needs no Lua.
3. **Scans the queue in arrival order, consuming nothing.** It walks `m_deferred` (older,
   budget-deferred) and then `m_queue`, skipping anything below the drop watermark.
   - **A `WORLD_CREATE`:** copy its head (the table and the lease) into the stashes and proceed. The message stays
     queued, and the hold dispatches it later in its normal order, so the world seed sent ahead
     of it still runs first.
   - **A `LOAD_LEVEL` before any `WORLD_CREATE`, or `has_deferred_load_level()`:** a newer world
     change supersedes this boot. Proceed without a table, which means a vanilla build. The
     deferred `LOAD_LEVEL` then tears the world down, as today. (A `WORLD_CREATE` behind a
     deferred `LOAD_LEVEL` is parked in `XrrWorldEntry::m_deferred_load_level`,
     `xrr_net_rpc.cpp:693-703`, where the scan cannot see it.)
   - **A `SESSION_RESET`:** abort, and leave the message queued for the menu's join-flow dispatch.
     `session_reset_pending()` is set only when the message is *dispatched*
     (`xrr_rpc_world.cpp:1022`), and this step dispatches nothing. This covers a DETACH peer with
     no PeerDb entry after the host's load, which gets `SESSION_RESET` instead of `WORLD_CREATE`
     (`xrr_net_level_change.cpp:761-771`).
4. **Otherwise waits** (`Sleep(10)`, return false). It aborts on the same set as `xrr_boot_hold`
   (`xrr_net_level_change.cpp:293-306`): connection loss, `session_reset_pending()` (a reset
   already dispatched at menu time), and `await_bundle_expired`.
   - An abort clears both await flags, as the hold does, and sets
     `net_start_result_total = FALSE`.
   - `net_start1` gains an early return on a false result, so no server is allocated and nothing
     needs freeing. Vanilla never sets the flag false before `net_start1`, so the guard is a no-op
     there.
   - With the default `m_connect_server_err`, net_start6 then takes its plain `main_menu on`
     branch.

How long the wait lasts:

| Boot | Wait on the loading screen |
|---|---|
| Initial join, transition rebuild | Until the `WORLD_CREATE` already in flight behind `LOAD_LEVEL` arrives (`xrr_net_send_level.cpp:49`, `:57`); no wait if it was dispatched at menu time |
| Save-load DETACH | The host's load, ending when `xrr_level_flush_save_load_notify` sends `WORLD_CREATE`. It is the same loading screen as today but a longer wait. Today the peer builds its world *while* the host loads; now it builds after, so the GAMMA build time is added. |
| Cross-level ChangeLevel | Same as a join. Its load is a save reload, not a build, so the table is used only to release and verify (§5) |

**Stash lifetime.** The stash is cleared in exactly three places:
- `handle_load_level`, because every boot that expects a bundle starts there;
- the world-create step (§5), which consumes it;
- session end, alongside today's bitset drop (`xrr_net_manager.cpp:1494`). The bridge's
  consumed-id state is cleared there too.

The build (§3) **reads the stash without consuming it.** If it consumed the stash, every boot whose
`WORLD_CREATE` was dispatched before the boot would reach the world step with an empty stash.
Nothing would refill it, so the world-create step would silently skip its work. Those boots
include a same-level rejoin and any join where `LOAD_LEVEL` and `WORLD_CREATE` land in one pull
(`dispatch_pending_join` dispatches the whole batch, `xrr_net_rpc.cpp:881-905`). A stash left
behind by a boot that failed before its world step is cleared by the next `LOAD_LEVEL`.

Queue support:
- `m_queue` changes from `std::queue` to `std::deque`, together with the local `std::queue`s
  that swap with it (`xrr_net_rpc.cpp:282, 296, 865, 878, 934`). `std::queue` cannot be iterated,
  and its default container is already a deque. `m_deferred` is already an `xr_vector`.
- `XrrRpcDispatcher` gets one read-only scan, taken under `m_mutex`.
- The head reader (`xrr_read_world_create_head`: the table, then the lease, right after the type
  byte) is a single function, called by both the step and `handle_world_create`.

Once the boot reaches `xrr_boot_hold`, the hold behaves as today. It dispatches `WORLD_CREATE`,
whose table read overwrites the stash with the same bytes, then waits for the actor-state group.

**No double stash of the lease.** When the step took the lease out of the queue, the build has
already applied it. So `handle_world_create` must not stash it again: a second apply would push the
same ids into the pool twice. The probe drops them as taken, but the pool bookkeeping is wrong
and every id logs a warning. A per-boot flag records that the step took the lease, and
`peer_stash_lease` refuses while it is set. The flag is reset with the id-space latch: at
`handle_load_level`, at the world step (by which point the hold has dispatched `WORLD_CREATE`), and
at session end. When `WORLD_CREATE` was dispatched before the boot, the step is skipped and the flag
stays clear, so the dispatch stashes the lease and the build applies it, as before.

Alternatives considered. **A peer must never wait for the host at the main menu.** It looks broken,
and a slow host loading a GAMMA save can keep the peer there for a long time. That rules out the
first and last options below, even though both would avoid the queue scan.
- **Table on `LOAD_LEVEL`, with DETACH reworked into a post-load `LOAD_LEVEL` + `WORLD_CREATE`
  pair** while the peer waits at the main menu. No wait step would be needed, but the save load
  would show the main menu, and the host's save-load flow would change.
- **No early DETACH message at all.** The peer stays in its old world under a `TRANSITION_PENDING`
  fade. But the host has no inbound cut across a save load (`m_rpc.flush()` runs only at session
  end, `xrr_net_manager.cpp:1532`), so pstor and m_data deltas from the old timeline would land
  in the freshly loaded world.
- **Hold the boot start until `WORLD_CREATE` is dispatched at menu time.** A DETACH peer would sit
  at the main menu for the whole host load.

Wire changes. Both are payload changes, so **`XRR_PROTOCOL_VERSION` goes from 129 to 130**
(`xrr_net_handshake.cpp:17`). The HELLO table fingerprint hashes only row order, so without the
bump a stale install would misread these payloads silently.

- **`WORLD_CREATE`:** the bitset block (`u32 bit_count + bytes`) is removed. The payload now
  opens with the table (`u32 entry_count + u16[entry_count]`) and then the lease
  (`u16 count + u16[count]`), which moves up from behind the clock. The rest is unchanged: faction,
  health, clock, the m_data block, gear. The lease is still minted before the table is built.
- **`STATIC_LIVE_SET`** (the Phase-B catch-up, `xrr_alife_send.cpp:457-470`, `:573-585`): the
  bitset becomes the table.

### 3. The peer build executes the host's static set

All of this happens in `CALifeSurgeManager::spawn_new_objects()` (`alife_surge_manager.cpp:67-73`).
Its only caller is `new_game()` (`alife_update_manager.cpp:292`), and the engine has no surge-time
respawn. So the spawn graph's choices and bookkeeping (`fill_new_spawns`,
`object_existance_limit`, `spawned_item`) matter only inside this one build, and nothing consults
them afterwards.

**One bridge call between `fill_new_spawns` and `spawn_new_spawns`** does three things on a peer
build that has a table. On solo, on the host, and on a tableless build it does nothing.

1. **Rewrite the spawn list.** `fill_new_spawns` leaves `m_temp_spawns` sorted and unique
   (`process_spawns`, `alife_spawn_registry_inline.h:38-48`). The new list is:
   - every **creature** spawn_id from that list, unchanged (the actor);
   - plus every `sid` with `table[sid] != 0xFFFF` whose spawn vertex exists, has no edges (only
     leaves are ever created; `alife_spawn_registry_spawn.cpp:122-128`) and is not a creature;
   - sorted and deduplicated, as vanilla leaves it.

   Non-creature statics the host does not have are dropped. Statics the host has but the peer's
   own rolls did not pick are added. A table entry that fails validation is logged loudly and
   skipped: the host has an object the peer cannot build, which means the two installs' all.spawn
   files differ.
2. **Reserve every table id** that step 1 kept. Each one is probed with `xrr_id_is_free` and then
   reserved; a taken id is logged and skipped, never asserted. Nothing has minted yet at this
   point, apart from the actor's id 0 (`alife_update_manager.cpp:287`).
3. **Prepare the peer's id space for this world**, in this order:
   1. capture the virgin frontier, while the generator holds only the bootstrap reservations;
   2. bump the world generation (`peer_note_world_built`);
   3. apply the stashed lease (`peer_apply_stashed_lease`).

   From then on, every fresh mint in the build draws a host-reserved lease id
   (`PerformIDgen(0xffff)` tries the pool first, `xrServer.h:183-195`). That includes the actor's
   PDA (§4) and any Lua `on_spawn` / `on_before_register` mint.
4. **Arm the build flag** that §4 reads. A second bridge call after `spawn_new_spawns` clears it.

**One owner for the id-space preparation.** Today the world step does the three calls in step 3
(`xrr_net_level_change.cpp:344-358`), and it still has to for a cross-level ChangeLevel, which
reloads a save and builds nothing. Both sites therefore call a single id-space function with a
per-world latch, and the first caller wins:
- a build does the work in `xrr_peer_build_begin`, and the world step finds it done;
- a ChangeLevel does it at the world step, as today.

Calling it twice would break two things:
- `peer_note_world_built` bumps the generation on every call (`xrr_id_space.cpp:657-660`). A
  second bump would make the just-applied pool look like a previous world's: its undrawn ids would
  be forgotten instead of freed (`:641-650`).
- `peer_on_world_created(false)` re-arms the frontier capture from `xrr_on_alife_load`, which runs
  *after* `new_game()` returns (`:691-696`). It must not re-arm a capture the build already took;
  a recapture would count the lease ids and push the frontier up.

The latch is reset at `handle_load_level`.

**Ids are handed out by `spawn_new_spawns`, not inside `create()`.** `create(i, j, sid)` gains a
trailing `u16 xrr_requested_id = 0xffff`, the same convention `spawn_item` already uses
(`alife_simulator_base.cpp:103-113`):
- The loop in `spawn_new_spawns` (`alife_surge_manager.cpp:43`) passes
  `xrr_static_build_id(sid)`.
- A requested id is already reserved, so it is used directly, with no second `PerformIDgen`.
  `0xffff` keeps line 221's vanilla mint.
- Lua `alife():create(spawn_id)` (`alife_simulator_script.cpp:157-168`) calls `create` with the
  default, so a mod creating statics during the build can never take a reserved id.
- The bridge hands each id out once.
- A table id is not a fresh mint, so `xrr_note_fresh_id_mint` is skipped for it.

**Why reserve everything first instead of claiming each id at create.** Claiming at create would be
safe only if nothing else minted during the build, and things do: Lua callbacks from mods, the
actor's PDA, group members (`:175`). Any of them can take the id the host gave a later static, and
claiming a taken id is an `R_ASSERT` CTD (`id_generator.h:84`). With every host id reserved up
front, and every later fresh mint drawing from the lease pool, the build never mints a host id.

New `xrr_engine_bridge.h` entry points (signatures only):

```cpp
// spawn_new_objects(), before spawn_new_spawns(): rewrite the spawn list to the host's static set,
// reserve its ids, prepare the id space (frontier, generation, lease), arm the build flag.
// No-op unless a peer build holds a table.
void xrr_peer_build_begin(xr_vector<ALife::_SPAWN_ID>& spawns);
// spawn_new_objects(), after spawn_new_spawns(): clear the build flag.
void xrr_peer_build_end();
// spawn_new_spawns() only: sid's reserved id, handed out once; 0xffff otherwise (always solo/host).
u16 xrr_static_build_id(ALife::_SPAWN_ID sid);
// The [spawn] and trader supply guards (§4): true between begin and end.
bool xrr_peer_world_build_active();
```

The wrong comment at `new_game()`'s `xrr_on_alife_ids_restored` call is rewritten in the same
change.

### 4. The peer build creates no `[spawn]` children

`CSE_ALifeObject::spawn_supplies` is deliberately left unguarded on the peer today. Its comment
(`alife_object.cpp:14-19`) gives a single reason: skipping children would shift static ids. Static
ids no longer depend on allocation order, so that reason is gone.

**Change.** While `xrr_peer_world_build_active()` is true, two supply paths create nothing:
- **`CSE_ALifeObject::spawn_supplies(LPCSTR)`** (`alife_object.cpp:25`, the overload that rolls).
  Every static's `[spawn]` section goes through it.
- **`CSE_ALifeTrader::spawn_supplies`** (`alife_trader.cpp:15-19`). Traders also get a
  `device_pda` from `CSE_ALifeTraderAbstract::spawn_supplies`, which calls `spawn_item` directly
  (`alife_trader_abstract.cpp:24-33`) and never reaches the first guard. The tester log shows one:
  `swept child: id=2424 device_pda parent=2423`, on every join.

The guard goes on `CSE_ALifeTrader`, not on the abstract. The actor reaches the same abstract
(`xrServer_Objects_ALife_Monsters.cpp:1610-1613`) and needs its PDA. **The actor's PDA is the one
child a peer build still creates**, and it draws a host-reserved lease id (§3 step 3). Today it is
neither swept (it has a creature parent, `xrr_alife_send.cpp:547`) nor released. Without the lease,
it would pop the lowest free hole in the host's static range, which the host recycles first after
a save load, so it would likely squat a live host id.

The `alife_object.cpp:14-19` comment is rewritten with the new reason.
`CSE_ALifeHumanAbstract::spawn_supplies` is already peer-guarded, which is the precedent.

Boxes and traders stay empty until `CONTAINER_OPEN` / the trade sync fills them from the host. That
is exactly what a peer sees today after the sweep.

**Precondition, checked.** Nothing on the peer may read a static's children between the build and
world-create.
- The base `on_register` bodies of non-creature statics (`se_item`, `se_zones`, `se_car`,
  `se_heli`, `se_level_changer`, `se_smart_cover`, `smart_terrain`) only chain to the engine and
  fire `server_entity_on_register`.
- In GAMMA, the only live subscriber to that callback is Alife Plus
  (`ap_core_cache.script:268-271`), and it acts on squads only (`:209-214`). Every other hit is
  commented out or sits in an `old_shit/` folder.

### 5. World-create and catch-up: release, sweep, verify

`xrr_apply_static_live_set` keeps its three steps and gains a verify:

1. Release statics whose `table[sid] == 0xFFFF`.
2. Sweep `[spawn]` children of live statics.
3. **Verify** `o->ID == table[o->m_tSpawnID]` for every remaining non-creature static whose
   spawn_id is inside the table. It reuses the creature skip at `xrr_alife_send.cpp:491`; the
   actor has a spawn_id but is id 0 by construction. Log the mismatch count plus the first N, as
   the sweep already does (`:513`, `:558`). A misaligned reload would otherwise print thousands of
   lines.

**After a fresh peer build, steps 1 and 2 find nothing.** The build created only the host's
statics (§3), and no children apart from the actor's PDA, which step 2 skips (§4). A non-zero
count after a fresh build is logged as an anomaly. Step 2 still catches an item a Lua `on_spawn`
parented to a static.

The steps still do real work for worlds the build did not just create:
- a peer's reloaded autosave after a cross-level transition;
- the Phase-B catch-up, which covers statics the host released between `WORLD_CREATE` and
  `CLIENT_READY`.

**Renumbering after the build is rejected.** The registry is keyed by id, and the id is also held
by parent links, the story and smart-terrain registries, and the spawn registry's object index.
(Only `spawn_item` objects and group members also embed it in `name_replace`; all.spawn statics
keep their all.spawn names.) The id has to be right at mint time.

### 6. Transitions, leases, frontier

- **Cross-level transition.** This is a vanilla save + reload of the peer's own world.
  - Ids persist, so the alignment made at the join build carries through.
  - The table on that transition's `WORLD_CREATE` is used only to release and verify; no build
    consumes it.
  - The host's ids persist through its own change-level save and reload, so a table built from
    its pre-transition world is valid.
- **Lease.** On a build it is applied inside `xrr_peer_build_begin`, right after the table
  reservations (§3 step 3), so every fresh mint in the build draws host-reserved ids. On a
  ChangeLevel (no build) it is applied at the world step, as today. One latched function owns this
  in both places. For the build to have it, the lease travels at the head of `WORLD_CREATE` with
  the table, and the await step stashes both (§2).
- **Virgin frontier.** It is captured in `xrr_peer_build_begin`, before the lease is applied, while
  the generator holds only the host's live statics and the actor. So it reports the same block as
  today or a lower one. A lower frontier is safe, because the host mints leases above it from its
  own generator. The host's static frontier carries one block of margin (`top/bs + 2`,
  `xrr_id_space.cpp:447-449`).

## The two cases

**Case 1: the host's save carries the skip** (the field case). The table maps spawn_id 9605 → 9681
… 15669 → 15760. The peer builds exactly the host's statics at those ids, with no children. Every
static matches the host. Sidorovich is 15760 on both sides, and the lock is granted. The box shows
the host's 18 items when it is opened.

**Case 2: the peer's build skips.** This can no longer happen: a peer build rolls no `[spawn]`
children, and its spawn-graph choices are replaced by the host's set. Today this case silently
misaligns a session from the peer side, as in the 2026-10-13 tester session.

**Both clean:** statics get the ids the build would have minted anyway. The ~1150 statics the host
released are never built, and boxes fill on open, as today.

## Related changes (separate commits)

- **`randF` guard** (`p >= 1.f || randF(1.f) < p`) at `alife_object.cpp:187`, plus the same guard
  at `alife_spawn_registry_spawn.cpp:94-98` and `:142`.
  - It prevents new skips in host worlds, and it changes solo behaviour in the 1/32768 case.
  - It was declined on 2026-07-27; this field hit is new evidence.
  - Peer builds no longer roll, so the table does not need it for correctness.
- **Host talk gate** (`xrr_rpc_npc_trade.cpp:354`).
  - An identity miss (the target is not a `CEntityAlive`) currently fires the Lua callback
    `xrr_on_peer_npc_talk_refused`, which then errors on `npc:alive()` for the PDA. The C++
    should fire it only on a usability or hostility verdict.
  - The refusal should carry a distinct reason byte, so the peer can say *why*. The tester could
    not describe this failure because it was silent.
- **`STATIC_RELEASED` join replay.** It becomes redundant after a fresh build: the table is taken
  from the live registry at the same moment. It is harmless and can be retired separately.

## Test matrix

| Run | Expect |
|---|---|
| Host loads the tester's `save 1`, peer joins | Sidorovich lock `granted=yes`; 0 verify mismatches; peer `esc_m_trader` = 15760 |
| Fresh host new game, peer joins | Statics as today; 0 mismatches |
| Any peer build | World-create releases 0 statics and sweeps 0 children; box and trader contents arrive from the host |
| Any peer build | The actor's PDA id is a leased id; the frontier log line precedes the lease apply; the world generation bumps once per build |
| Any peer build | The bootstrap mint census shows 0 PRE-GRANT; the actor's PDA has a leased id; the `lease grant` line appears inside the build, after `bootstrap frontier captured at peer build`, and the dispatched `WORLD_CREATE` logs its lease as not re-stashed |
| Peer cross-level ChangeLevel (no build) | Id-space preparation runs at the world step, as today, exactly once |
| Mod calls `alife():create(sid)` during the build | Default requested id → vanilla mint; no reserved id taken |
| Second peer joins mid-session | Table built live at its character select (`xrr_rpc_join.cpp:822`); 0 mismatches |
| Mid-session host loads `save 1` (DETACH) | Peer waits on the loading screen in the await step, then builds aligned; 0 mismatches |
| Join where `WORLD_CREATE` arrives after `LOAD_LEVEL` started the boot | Await step picks the table out of the queue; build aligned |
| Join where `LOAD_LEVEL` and `WORLD_CREATE` land in one pull | Await step skipped (bundle already dispatched); the build reads the stash; world-create verify still runs |
| DETACH peer with no PeerDb entry after the host's load | Await step sees the queued `SESSION_RESET` and aborts at once (not after 120 s); the menu dispatches the reset with its real reason |
| Host tries a second save load while the peer sits in the await step | `xrr_block_host_save_load` refuses it while a peer is in flight (`xrr_net_level_change.cpp:533-547`); the step's `LOAD_LEVEL` branch stays a defensive path |
| Connection lost during the await step | Abort before `net_start1`; no server allocated; back to the menu |
| Host cross-level transition, peer already on the destination level | Fresh-rejoin rebuild from the pre-transition table; 0 mismatches |
| Peer cross-level transition after an aligned join | Verify on the reloaded autosave: 0 mismatches |
| Peer-own level changer (no host LOAD_LEVEL) | Await step skipped (no bundle expected); no build; unchanged |
| Host with no peers, solo | Byte-identical path (every bridge call is a no-op) |
