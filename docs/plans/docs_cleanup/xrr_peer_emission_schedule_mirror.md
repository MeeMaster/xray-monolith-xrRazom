# Ledger: docs/designs/world/xrr_peer_emission_schedule_mirror.md

Package W1, group G2, target `docs/guides/world_sync_overview.md` — a new "World-wide state" section
(none exists yet; the overview mentions emission only in the Phase B list). `PW` =
`xrRazom/gamedata/scripts/xrr_patch_weather.script`. C++ paths relative to `src/xrGame/xrRazom/`.

## 1. Verdict

**FOLD → `world_sync_overview.md`, new "World-wide state" section** (confirmed). Built as designed, with
the §10 schedule-received gate; nothing superseded. The writer should place the emission edge
(`EMISSION` start/end, `inited_time`) and the schedule mirror together there, and point at
`peer_world_actions.md` "The world clock" for `TIME_SYNC`. The doc's link to
`guides/item_sync.md#stash-reads-the-world-m_data-mirror` is already the new location — no repoint needed.

## 2. Facts to fold

**Wire** — `XrrEmissionWire` (`core/xrr_emission_wire.h`): `bool is_psy, bool active`, `inited_time`
anchor (Y/M/D/h/mi/s), `u32 delta` (game seconds), `last_*_time` anchor. The reader is tolerant: a short
message leaves the tail zero, read as "no phase / no schedule". Components, no clock arithmetic.
`EMISSION` (`xrr_world_send_emission_psy`, `net/xrr_rpc_world.cpp`) goes `send_rpc_all` (Ready reach);
`EMISSION_SYNC_WITH` is the per-joiner copy with a leading `u64 netid`, sent by
`XrrJoinSync::emission` (`sync/xrr_join_sync.cpp`) in Phase B **after `time_sync`** (its anchor is
measured against the host's clock). **[missing]** (overview lists "emission" in Phase B only).

**Host** (`apply_host`, `PW`):
- `start` / `end_surge` (surge) and `start` / `finish` (psi) send the edge (`send_emission_state`); `active`
  is `mgr.started and mgr.inited_time`, not the call site, because those functions self-skip on invalid
  levels.
- The schedule rides the same message. `update()` (vanilla `main_loop`, 1 Hz) is wrapped: after the
  original runs, `sched_host_push` compares `_delta` and the anchor with what was last sent and sends on
  change. That covers every writer: `new_surge_time` (from `end_surge`, `skip_surge`), the `time_forwarded`
  correction inside `update()`, and any mod poke. Logs `[Emission] schedule sent is_psy=… delta=…`.
- Join collector `xrr_collect_emission_state`: flat 28 numbers, surge `[1..14]` then psi `[15..28]`:
  active, inited Y..s, delta, anchor Y..s. The schedule half is unconditional (a joiner at rest needs it).
**[missing]**.

**Peer** (`apply_peer`, `PW`):
- On a peer `_delta` and `last_surge_time` / `last_psi_storm_time` are host-owned mirrors.
- `xrr_apply_emission`: an anchor with year > 0 sets `_delta` and the anchor and marks that manager
  seeded (log `schedule seeded is_psy=… delta=… pre-seed ticks skipped=N`); year 0 is the no-schedule
  sentinel. `active` starts the manager (`start(true, true)`) if not started and sets `inited_time`;
  `active=false` is not an end — the peer's own timer runs `finish`/`end_surge` so the afterglow plays.
- `update()` wrapper (`sched_peer_tick`): does nothing until the manager is seeded (counted), then
  snapshots `_delta` + anchor, runs the original, restores both. Every in-tick writer is covered in one
  place; the vanilla started/finished lifecycle still runs.
- `new_surge_time` / `new_psi_storm_time` are no-ops while connected (out-of-tick redraws).
- `start` runs only when forced (the host's `EMISSION`); the peer never starts an emission itself.
- `kill_objects_at_pos` is held on the peer (`hold_npc_sweep`): NPC deaths are the host's.
- `on_game_load` → `peer_init_emission_managers`: both singletons are created and initialized at world
  entry, surge first (psi `initialize()` reads `surge_manager.SurgeManager.ini`). The peer's m_data has no
  manager state, so without this both stay nil until the first `main_loop` tick, and
  `level_weathers.WeatherManager:change_period` indexes nil if the hour turns on the first actor update.
  Committed a616c65f8, test `tools/xrr_test/tests/peer_emission_managers.lua`.
**[missing]**.

**Readers this makes correct on a peer** (why it is a general gap, not a mod patch): Preblowout Murder's
crows (`surge_manager.script` override, `presurge_played` stages off `_delta` / `last_surge_time`),
`dynamic_news_manager:ReportNextEmission`, `psi_storm_manager:new_psi_storm_time`'s surge
deconfliction, `WeatherManager:change_period`'s `pre_blowout_period`. **[missing]**, one sentence; the
mod row stays in `gamma/SUPPORT_STATUS.md` (line ~126, Preblowout Murder).

## 3. Decisions worth keeping

- **Mirror vanilla's own fields, don't intercept the mod.** Every consumer — vanilla, modded, future —
  reads the host's numbers from `_delta` / `last_*_time`.
- **One dirty check per tick, not a list of send hooks**: enumerating schedule writers means the next mod
  that pokes `_delta` reopens the gap. Same rule on the peer: one snapshot/restore around `update()`
  instead of patching each writer.
- **Rejected: `WORLD_MDATA`** — the managers write `m_data.SurgeManager` / `PsiStormManager` only in
  `save_state`, and `load_state` nils the key, so the mirror would carry nothing or stale numbers.
- **Rejected: `TIME_SYNC`** — C++-authored from engine hooks with no Lua; the schedule is Lua state, and
  `EMISSION` is already Lua-authored and sequenced right after `time_sync`. Two senders writing different
  payloads for one message type is the worse variant. Would flip only if the schedule had to reach a peer
  with the VM down.
- **Rejected: a new `EMISSION_SCHEDULE` slot** (same domain, cadence and recipients) and **a peer-computed
  schedule** (the next emission is a random draw the host already made).
- **Gate the peer's tick on a received schedule**: a phantom save-loaded schedule inside the crow window
  would latch the mod's stages before the real one arrives; clearing the mod's upvalue is not ours to do.

## 4. Open items

| Item | Code confirms open? | In-game status | Home |
|---|---|---|---|
| Out-of-tick `end_surge` / psi `finish` on the peer (e.g. `stop_surge` on a level change) writes the anchor directly | yes: only `update()` and `new_*_time` are wrapped | — | guide known gap (accepted: the next join bulk re-seeds) |
| G3 — peer PDA/radio forecast matches the host | — | unrun | ask user (SD15) |
| G5 — join during an emission resumes at the host's phase | — | unrun | ask user (SD15); same question as the memory note's "a join during a live emission" |
| G6 — stale peer rejected by the protocol bump | handshake fingerprint / proto covers it | unrun | drop (generic handshake behaviour) |
| `freq` / `emission_state` per-install options still gate whether a peer runs the emission at all | yes (`start` honours the peer's own option: "start() self-skipped (invalid level / option off)") | — | guide known gap, one line |

## 5. Contradictions

- **SD15** Doc header: G1, G2, G4 pass (GAMMA, 2026-08-26); G3, G5, G6 unrun. OPEN — ask the user whether
  G3 (forecast) or G5 (join mid-emission) has been seen since. If not, the guide gets a `†` note on those
  two readers.
- **SD16** Doc §7 says the comments at `xrr_join_sync.cpp` and in `handle_time_sync` call `TIME_SYNC`
  "the periodic post-sleep TIME_SYNC". Code: no such wording remains (grep for "periodic" + TIME_SYNC
  finds nothing). Settled by code — already fixed.

## 6. In-game test status

Verified in-game 2026-08-26 (GAMMA host + peer): G1 (schedules match at rest and after a host
`end_surge`), G2 (crow stages on both machines), G4 (joiner at rest seeded in Phase B). The managers-at-entry
fix (a616c65f8) is scripted-test verified (FATAL without, 5/5 PASS with) — see the memory ledger.

## 7. Drop list

§1 mod walkthrough (keep one line in §2), §2 root-cause table with line refs, §3, §5.1 byte counts and
proto number, §6 staging, §9 gate list, §10 send-cadence note.

## 8. Code findings

(a) Wrong code comments: none found in `PW` or `core/xrr_emission_wire.h`.

(b) Suspected defects: none.

## 9. Stale claims in other docs

- `docs/gamma/SUPPORT_STATUS.md` (Preblowout Murder row) may link this doc; package G repoints it to
  `world_sync_overview.md#world-wide-state` once the section exists.
