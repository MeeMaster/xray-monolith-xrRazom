# Host id reservations must survive the host's world reload

Status: §1, §2 and §6 implemented on `fix/lease-survives-host-reload`, not yet
tested in-game. Target: `develop` (cherry-pick to `develop-mt`).

## Problem

On a host level transition, a peer's id lease can silently shrink. The host
drops the ids from its lease record, and the host's own fresh mints take them.
Nobody tells the peer: it keeps the ids in its pool and draws from them. The
host and the peer then each own an entity at the same id.

What follows on the peer:

- **Identity-less mints.** The host names an id that is still undrawn in the
  peer's pool (`taken locally … IN LEASE POOL — minting identity-less`). The
  peer mints a fresh local id, so the host can no longer address that entity.
- **Squatter releases.** The host names an id the peer already drew. The peer
  releases its own entity at that id (`ItemSpawn(parent): … releasing the local
  squatter`). Mirror torches, squad beacons and PDAs disappear, and the
  released id is then adopted again straight away (`ADOPT-OVER-RELEASED`).
- **The mirror-torch crash.** A squatter mirror torch is put back into its
  NPC's torch slot while it is being destroyed, so the slot dangles
  (`CInventory::UpdateDropItem`). That is a separate defect with its own
  defence-in-depth fix (§6). This document is about why the collision happens
  at all.

### Evidence

Session of 2026-09-26, `D:\Playground\xrr-logs\xray_player_09-26-26_18-47-42\`
(host `xray_arc.log`, peer `xray_sweet.log` = nick QuaQ = netid
144653557605529, GAMMA, one or two peers connected at a time). The host's
re-take line is the discriminator, and it fired on 9 of the session's 12
transitions, losing 30 to 199 ids each. The second `l09_deadcity` transition:

```
[xrRazom][idspace] lease: minted inline 512 ids [27648..29688] (blocks >= 75) to peer 144653557605529 (outstanding 512)
* Game player - autosave is successfully loaded from file '...\player - autosave.scop' (3.571s)
[xrRazom][idspace] lease: re-reserved 825 leased id(s) after alife load (199 lost to the loaded world)
[xrRazom][idspace] lease: peer 144653557605529 already holds its LOAD_LEVEL lease — CLIENT_READY grant skipped
```

The peer (netid 144653557605529) then collides inside that very range:

```
![xrRazom][idspace] host_id=29295 taken locally (bolt) — reserved, NO entity (IN LEASE POOL) — minting identity-less
![xrRazom] ItemSpawn(parent): id=29327 wire=bolt vs local xrr_squad_beacon — id collision, releasing the local squatter
![xrRazom] ItemSpawn(parent): id=29395 wire=bolt vs local device_pda — id collision, releasing the local squatter
```

Every other host log at hand (four tester hosts, two local GAMMA hosts, ten
transitions) re-takes with `0 lost`, so the loss depends on the save: the lease
above was minted at the host's fresh-mint frontier, which is why fresh mints
reached it at once.

The same session's `gear id … already taken AT ALIFE LOAD` lines name the same
occupant at every load (`31336 … occupant jar parent=16563`), so those are
stale gear records sitting on saved entities, not window theft. The window fix
below still covers gear; the stale records are a separate cleanup.

The peer log's crash stack is unsymbolised; the `CInventory::UpdateDropItem`
attribution comes from the dump beside it.

## Mechanism (from the code)

1. **The lease is minted in the world being left.**
   `CALifeUpdateManager::change_level` calls
   `XrrNetManager::on_host_level_change` (`xrr_net_level_change.cpp:382`)
   before it saves (`alife_update_manager.cpp:245`). The transition's
   `WORLD_CREATE` writer, sent right behind `LOAD_LEVEL`, mints each peer's
   lease inline from that world's id generator
   (`xrr_level_send_world_create`, `xrr_net_send_level.cpp:96` →
   `host_mint_lease_inline`).
2. **The reservation lives only in that generator.** The save is written while
   the leased ids are reserved, but it records only real entities. The load
   builds a fresh generator, and in it the leased ids are free again.
3. **The re-reservation runs too late.** `CALifeStorageManager::load`
   (`alife_storage_manager.cpp:147-167`) runs in this order:
   - it restores every saved entity's id (loop at `:154-160`);
   - it loads the registries;
   - it runs every object's `on_register()` (vanilla and mod Lua `se_*`
     callbacks);
   - then `autosave_manager().on_game_loaded()`, and the outer
     `load(LPCSTR)` runs `groups().on_after_game_load()`.

   Only after all of that does `CALifeUpdateManager::load` call
   `xrr_on_alife_load` (`alife_update_manager.cpp:318`). That hook re-takes
   the lease (`xrr_mirror_registry.cpp:451` →
   `host_reserve_lease_records_after_load`). Any fresh mint in between takes
   the lowest free id from the generator, and the lease was itself minted from
   the lowest free block above the peer's frontier, so on a dense generator the
   two regions coincide (they did in the evidence above). The re-take then
   finds them occupied, drops them from the lease record ("lost to the loaded
   world"), and says nothing to the peer.
4. **The peer is never corrected.** When the peer's `CLIENT_READY` arrives,
   the host logs `already holds its LOAD_LEVEL lease — CLIENT_READY grant
   skipped` (`xrr_rpc_join.cpp:1020`).

**Gear reservations have the same flaw.** `xrr_forget_gear_reservations` /
`xrr_reserve_gear_ids_after_load` (`xrr_mirror_registry.cpp:433,445`) re-take
at the same late point, and a lost gear id re-keys an item.

**This design doesn't depend on which script mints in that window.** Whether it
is a mod's `on_register`, a restock, or something else, the fix is the same.

## Design

### 1. Re-reserve at the generator-rebuild seam (the fix)

- Add one bridge entry point, `xrr_on_alife_ids_restored`. Call it from
  `CALifeStorageManager::load(void*, …)` right after the id-restore loop
  (after `:160`), before `registry().load` and the `on_register()` pass.
- At that instant the generator holds exactly the saved entities. No fresh
  mint has run yet.
- **Same generator.** The loop reserves into the alife's `server()`, which is
  the `xrServer` the simulator was built with (`game_sv_single.cpp:362`,
  `&server()`). That is the same object as `xrr_server()` (`Level().Server`).
  The implementation asserts once that the two pointers match.
- **The seam takes the save name and the load kind**, the same pair
  `xrr_on_alife_load` takes: `xrr_on_alife_ids_restored(pcstr save_name, bool
  loaded_from_save)`. `XrrPeerDb::load` wants the bare save name: not the
  path, and not `m_save_name`, which already carries `SAVE_EXTENSION`. The
  load passes `g_last_saved_game`, which `load(LPCSTR)` sets to exactly that
  name before `load(void*)` runs; `new_game` passes its spawn name and `false`.
- **What moves to the seam, in this order** (each keeps the gate it has today
  in `xrr_on_alife_load`, `xrr_mirror_registry.cpp:425-457`):
  1. The PeerDb refresh, `xrr_level_on_alife_load`. It already re-runs
     idempotently (`xrr_net_level_change.cpp:647`): a transition keeps the live
     entries through `consume_peerdb_keep_live`, a save-load re-reads the
     sidecar. With it at the seam, PeerDb is current there on every load, so no
     transition predicate is needed.
  2. Gear: `xrr_forget_gear_reservations`, then
     `xrr_reserve_gear_ids_after_load` under its existing gate
     (`!xrr_is_peer_session() && peer_db().has_any_character()`). That gate is
     wider than `hosting` on purpose: the load that starts a hosting session
     runs before the session does.
  3. Under `hosting` (`mgr->is_host() && mgr->is_session_active()`):
     `host_reserve_wire_sentinels`, then `host_reserve_lease_records_after_load`.
     Gear first, because a lost lease id is cheap and a lost gear id re-keys an
     item.
- **What stays in `xrr_on_alife_load`:** `xrr_proxy_drop_host_actor_wire_id`,
  `peer_on_world_created`, `host_reset_static_watermark`,
  `xrr_level_flush_save_load_notify`. The moved calls are deleted there, not
  guarded.
- **`new_game` calls the seam too**, after `spawn_new_objects()` and before
  its `on_register()` loop (`alife_update_manager.cpp:281-287`). Not right
  after `PerformIDgen(0x0000)`: `spawn_new_objects` mints every all.spawn
  static lowest-free, and the peer-static alignment
  (`host_static_frontier_block`) relies on both worlds allocating those in
  the same order, so nothing may be reserved ahead of them. A hosted new game
  rebuilds the generator, and the "session start" sentinel reservation
  (`xrr_net_manager.cpp:1259`) lives in the old one; without this call,
  deleting the late sentinel call would drop them. Two engine call sites, one
  bridge function, no need to prove that a hosted `new_game` always follows a
  session end.
- **Why this is correct by construction for transitions.**
  - The transition save is written while the lease ids are reserved, so no
    saved entity can sit on one.
  - At the seam only saved entities hold ids.
  - After the seam, fresh mints cannot take a reserved id.
  - So a loss on a transition load is impossible, not merely unlikely.
- **Save-load path** (the host loads a save mid-session). The old lease
  records are freed and re-minted from the new generator right after the load
  anyway (`xrr_level_flush_save_load_notify` → `WORLD_CREATE` →
  `host_mint_lease_inline`). Losses there are harmless: the peer's old pool
  dies with its own world unload.
- **Vanilla behaviour.** In solo the seam does exactly what `xrr_on_alife_load`
  does there today (the PeerDb refresh) and never touches the generator, so
  single-player loads are unchanged.

### 2. Make any remaining loss loud

In `host_reserve_lease_records_after_load`, log each lost id: the lease owner's
netid, plus the occupant's section, parent and `spawn_id`, in the same shape as
the gear path's `already taken AT ALIFE LOAD` line. After §1 this line should
never print on a transition. If it does, the construction argument has a hole.

Also, temporarily, a check at the old hook position
(`xrr_mirror_registry.cpp:451`) that walks every lease record and confirms
each id is still reserved (`!xrr_id_is_free(id)`). It is silent when
everything holds and logs each id that doesn't. That is direct evidence that
nothing between the seam and the late hook took a leased id. It comes out once
the GAMMA transition chain in the test plan verifies clean.

### 3. Revoke — deferred, not built now

After §1 a transition can't lose leased ids, and on the save-load path a loss
doesn't matter, so a revoke message would have no path that uses it. If §2
ever fires in a normal session, this is the shape to build:

- **Wire.** `ID_LEASE_GRANT` gains a leading sub-action byte:
  `0` = grant/refill, `1` = revoke. The payload stays `u16 count` + `count ×
  u16 id`. This changes an existing message's payload, so it bumps
  `XRR_PROTOCOL_VERSION` (currently 109). No new message slot.
- **Host.** Queue lost ids per peer at the seam. Send the revoke from the
  `CLIENT_READY` handler, in place of "grant skipped", ahead of the join
  drain, so it lands before any mirror spawns.
- **Peer.**
  - An id still in the pool: remove it, and `FreeID` it only if the pool
    belongs to the current world generation (`s_pool_world_gen ==
    s_world_gen`).
  - An id still in the stash: remove it.
  - An id already drawn: leave it. The existing collision path handles it
    when the host names that id; that is only safe once §6 is in.

### 4. Out of scope

- Peer-side pre-grant mints (already counted by the mint census).
- Stale gear records sitting on saved entities (the `already taken AT ALIFE
  LOAD` lines with a constant occupant): a cleanup of its own.

## Open items

- **A. Gear re-take on save-loads** — resolved into §1: the PeerDb refresh
  moves to the seam, so gear is re-taken there on every load.
- **B. Does anything mint between `objects().load` and the id-restore loop?**
  In the same fresh generator such a mint would hit a saved id and trip the
  loop's `R_ASSERT`, which crashes single-player as well, so no working mod can
  do it. Nothing to do.

## Test plan

The tester session above is the field reproduction. For a local one, with the
host and peer installs:

1. **Reproduce first.** A fixed mint count proves nothing: a fresh mint takes
   the lowest block that still has a free id, and whether ~300 mints reach the
   lease blocks depends on the gaps in that save (the arc save had none).
   - The scratch script (never committed or deployed with the build) runs in
     `on_register` during the host's load.
   - It keeps calling `alife_create` until a minted id falls inside a peer's
     lease range, which it reads from the host's
     `lease: minted inline … [lo..hi]` line (or a debug accessor), then stops.
   - Before the fix, the run must show `re-reserved … (N lost)` with N > 0. If
     it doesn't, the test isn't exercising the window.
   - The peer should then show `IN LEASE POOL` / `releasing the local squatter`
     once the host's minted entities are named.
2. **After §1**, the same run should show:
   - `re-reserved 512 … (0 lost)` for every peer on every transition;
   - no §2 lines;
   - no `IN LEASE POOL` / `releasing the local squatter` on the peer.
3. **Regression checks.**
   - Host mid-session save-load: the peer rejoins cleanly, and
     `gear ids re-taken after load` prints for every peer in the sidecar.
   - Host starts a new game while hosting: both `wire sentinel id … reserved`
     lines print from the seam.
   - Host loads a save from the main menu, then hosts: the gear re-take still
     runs (its gate is wider than `hosting`).
   - Single-player load: no xrRazom lines, same behaviour as before.
   - GAMMA transition chain (5+ levels) in a normal session.

## 6. Related fix: mirror-torch re-seat (defence in depth)

The crash itself: `xrr_apply_mirror_torch` (`xrr_mirror_torch.cpp:41-51`)
resolves the torch through the cached id `m_torches[M].item_id` via
`net_Find`. It then force-places the result into the torch slot
(`strict_placement`), even when that object is dying and no longer in the
NPC's inventory.

The fix is to align with the weapon path (`find_desired_item`,
`xrr_mirror_weapon.cpp:83`) and resolve the torch through the NPC's own
`m_all`, so a dropped or dying torch can't be found. Also clear the
`m_torches` record whenever its item is released. Ship it in a separate commit.
