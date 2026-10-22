# Join & level-change pipeline vs the MT async loader

Date: 2026-07-05. Deep dive for doc 94 §A6. The MT branch made
`CALifeGraphRegistry::setup_current_level()` the **sole, bReady-latched,
async** level loader — this already produced one co-op regression (fake_start,
fixed in `51a1c6653`). This doc traces the full join / level-change / rejoin
flows against that loader as merged, and marks the remaining watch points.

## 1. The loader, as merged

```
CALifeUpdateManager::load(game_name)                    main, synchronous
 ├─ CALifeStorageManager::load(save)  OR  new_game()
 │    └─ ... → CALifeGraphRegistry::update(actor first registers)
 │         ├─ xrr_relocate_join_actor(actor)            ← seeds gvid/lvid/pos
 │         │                                              from pending join
 │         └─ setup_current_level()
 │              ├─ level_load.run([]{ Level().Load(levelid); })   WORKER
 │              └─ main continues: CALifeLevelRegistry build,
 │                 per-vertex object add, ai().load(name)  ← AI graph load on
 │                                                           main, CONCURRENT
 │                                                           with geometry load
 ├─ xrr_on_alife_load(...)   (PeerDb sidecar re-read)   main, concurrent w/ worker
 ├─ Level().OnAlifeSimulatorLoaded()
 └─ level_load.wait()                                   join point
```

Properties that matter:

- **bReady latch** (`IGame_Level.cpp:96` — `if (bReady) return TRUE`): any
  *second* `Level().Load()` silently no-ops. This is the fake_start class of
  bug. **Rule: all xrRazom level targeting must be decided BEFORE the first
  `setup_current_level()` reads the actor's graph vertex** — the seed pattern
  (`xrr_relocate_join_actor`, called from `CALifeGraphRegistry::update`) is
  the only sanctioned mechanism; never relocate-then-reload after the fact.
- The whole load sequence is one synchronous main-thread function;
  `level_load.wait()` is always reached (no UI/abort path can interleave), and
  PPL rethrows a worker exception at the wait — so an abort mid-load is a
  crash-on-load, not a dangling task. ✅ contained.
- Between `run` and `wait`, **main-side ALife init runs concurrent with
  geometry/shader/FS streaming on the worker** — including our
  `xrr_on_alife_load` (PeerDb `.xrr_peers` sidecar read → FS access
  concurrent with the loader's FS reads; upstream's LocatorAPI got MT
  adjustments for exactly this model). Constraint for future code: nothing in
  the alife-load window may touch `Level().Objects` / geometry / renderer —
  the level is not there yet.

## 2. Peer initial join — full trace (as merged, post-`51a1c6653`)

1. HELLO handshake (protocol + config fingerprint) → host accepts.
2. Host → `LOAD_LEVEL` (or SHOW_START → faction UI first): peer persists
   target in C++ (`set_pending_join` — survives the Lua VM restart of
   new_game), sets `host_directed_level_change`, `reset_level_state()`
   (mirror registry dropped; mirrors are `flCanSave=FALSE`, engine unload
   destroys their CObjects for free).
3. `try_start_game` → engine boot → `CALifeUpdateManager::load` → §1 flow;
   `xrr_relocate_join_actor` consumes the pending join, seeds the actor, and
   clears `host_directed_level_change` (the flag would otherwise stick —
   see the comment block in `xrr_net_level_change.cpp` — and break the
   peer's first real level-changer forward).
4. Level online → actor `net_Spawn` → `on_local_actor_net_spawned` →
   **CLIENT_READY** (re-sent per level).
5. Host Phase A: `sync_join_all` bulk snapshots → **JOIN_PRE_COMPLETE**
   (peer's first-update gate opens; main-thread RPC, no MT interaction).
6. Host Phase B stream + `xrr_proxy_emit_join_sync_to` mirror-spawn snapshot →
   **JOIN_BULK_COMPLETE**; peer's `world_sync_ready()` = bulk received AND
   mirror-spawn queue drained.
7. `xrr_should_hold_load()` (GamePersistent.cpp:505) keeps the load screen /
   "press any key" held until (6) — FrameMove ticks behind it so the bulk
   applies invisibly.

MT touch points in this flow, audited:

- **Steps 5–7 all run on main** (RPC dispatch is main-only, doc 95 §2). The
  GameThread worker is already live during the held load screen — mirror
  NPCs spawned by the Phase B queue get their first `shedule_Update` on the
  worker while the bulk is still applying on main in FrameMove. Same temporal
  separation as steady state; no new window. ✅
- **`scheduler_flush` spans the entire join.** Upstream's
  `aaaa_script_fixes_mp.script` (deployed to both installs) sets
  `level.scheduler_flush(true)` at `actor_on_first_update` and clears it at
  `on_loading_screen_dismissed`. Our load-screen hold (step 7) **extends that
  window across all of Phase A/B** — the scheduler runs with a 65536 batch
  cap while mirror spawns and bulk application are in flight. Intended effect
  is fast catch-up; watch for join-time frame spikes and confirm the flag
  actually clears on peers (if a peer path dismisses the load screen without
  firing `on_loading_screen_dismissed`, the scheduler stays in flush mode for
  the whole session — verify once in the next join test, `SchedulerLog 1`
  shows the batch size).

## 3. In-game level change

1. Level-changer contact → `CALifeUpdateManager::change_level` →
   `xrr_intercept_level_change` (runs on **main** — change_level comes from the
   server-event path, not the scheduled ALife tick; verified for doc 95).
2. Peer: forwards `PEER_LEVEL_REQUEST` to host, aborts local transition
   (unless `host_directed_level_change` — i.e. it's executing the host's
   order).
3. Host: `on_host_level_change` broadcasts LOAD_LEVEL (with per-peer
   inventory bundle + spawn fan), then proceeds with the vanilla transition —
   autosave → net_Stop → reload through the §1 loader.
4. Peer `OnLoadLevel`: same-level reload → console `disconnect` + fresh
   rejoin (full §2 flow); different level → `SetGameLoaded(false)` +
   ChangeLevel → transition through the §1 loader with the pending-join seed.
5. Fresh CLIENT_READY per peer on the new level → host respawns proxies →
   Phase A/B repeat.

Watch points:

- The host's autosave inside `change_level` and the peer's transition run
  concurrently in wall time; peers that arrive early hold at the load screen
  (step 7 of §2) until the host's new level answers CLIENT_READY. Unchanged
  by MT except that both sides' loads are now async internally. ✅
- `reset_level_state()` on LOAD_LEVEL happens on main in RPC dispatch; the
  worker may still be running mirror `shedule_Update`s **that same frame**
  only if LOAD_LEVEL arrived mid-FrameMove — it can't (dispatch runs before
  workers fork). The registry-clear-vs-worker-tick pairing is safe under the
  doc 95 §0 invariant. ⚠ same fragility class as everything else — covered
  by the doc 95 §6 assertions.

## 4. Rejoin / reconnect

Pre-game LOAD_LEVEL (peer at main menu) → identical to §2 from step 2 on.
Same-level reload mid-game → `disconnect` + §2. Both funnel through the
single loader; both re-seed via the pending join. The removed
`reinitialize_level` overloads (`51a1c6653`) must **stay** removed — any
future "just reload the level" convenience API would reintroduce the
double-load no-op class.

## 5. Rules distilled (for future xrRazom work)

1. **Seed, never re-target.** Level destination changes go through
   `set_pending_join` + `xrr_relocate_join_actor` before the first
   `setup_current_level()`. A second `Level().Load()` is always a silent
   no-op.
2. **Nothing in the alife-load window touches the level.** Code between
   `new_game()`/storage-load and `level_load.wait()` (PeerDb, registries,
   callbacks) must not assume geometry, `Level().Objects`, or the renderer
   exist.
3. **CLIENT_READY is the only "level is up" signal** the host may trust —
   `bReady` on the peer says geometry loaded, not world-synced.
4. **Keep the load-screen hold and the flush window paired.** If
   `xrr_should_hold_load` gains new release conditions, re-check that
   `on_loading_screen_dismissed` (→ `scheduler_flush(false)`) still fires
   after them.
5. Join smoke test checklist for this branch (feeds 94 next-actions #2):
   fresh join, same-level rejoin, cross-level change (both directions),
   host-save-load mid-session (`auth_replace` path), each with
   `SchedulerLog 1` once to confirm flush windows open/close.
