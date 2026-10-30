# Ledger: docs/designs/world/xrr_dyn_anomaly_seed_migration.md

Package W1, group G2, target `docs/guides/world_sync_objects.md` "Classes with their own rules" →
Anomaly zones. Paths are relative to `src/xrGame/xrRazom/` unless stated otherwise; `CZ` =
`src/xrGame/CustomZone.cpp`, `ZSS` = `sync/xrr_zone_state_sync.cpp`.

## 1. Verdict

**Mixed.**
- **Stage 1 (§1–5, dyn anomalies as seed cargo): SUPERSEDED** by the cut. The seed is gone; zones ride
  rows like any parentless static, and `build_cut` keeps unsaved zones on purpose
  ([the cut](../../guides/world_sync_objects.md#what-goes-in)). The stage-1 machinery it deleted is
  confirmed absent: `collect_dyn_anomaly_ids`, `SpawnDynAnomaly`, `OnDynAnomaly` / `on_dyn_anomaly`,
  `host_dyn_update_wrapper`.
- **Stage 2 (§11–12, host-authoritative zone state, `ZONE_STATE`): FOLD → `world_sync_objects.md`.**
  Fully built and live; the guide has one clause for it. This is the largest missing mechanism in the
  G2 sources.
- The §12.11 "follow-up" `dyn_update_peer_aware`: **FOLD** (host-side, one paragraph).
- DAO-specific content already lives in `xrr_dao_coop_support.md` (package G); nothing of it here.

## 2. Facts to fold

**The model.** On a peer the host owns every zone's engine state (`CCustomZone::m_eZoneState`); the peer's
zones behave like vanilla MP client zones. Vanilla already has the wire: on a vanilla MP client
`OnServer()` is false, so `SwitchZoneState` generates no `GE_ZONE_STATE_CHANGE` and the client follows the
server's event stream. In Anomaly both machines run a local server, so xrRazom gates generation itself and
carries the stream as `ZONE_STATE`. **[missing]** (guide: "Live zone phases keep their join bulk
(`ZONE_STATE`)" only).

**Engine seams** (all behind `xrr_zone_state_is_remote()` = peer with an active session, `ZSS`):
- `CCustomZone::SwitchZoneState` (`CZ`): returns at once on a peer — the whole call, timer reset
  included (the comment: zeroing `m_iStateTime` would replay `UpdateBlowout`'s one-shot thresholds every
  `blowout_time`). **[missing]**; deviates from design §12.3 (only `OnServer()` gated, timer kept) —
  SD7.
- `CCustomZone::UpdateOnOffState` (`CZ`): returns on a peer (its `GoEnabledState`/`GoDisabledState`
  bypass `SwitchZoneState`, and its phase is this machine's `m_StartTime`). **[missing]**.
- `CCustomZone::net_Spawn` (`CZ`): `PlayIdleParticles` only if enabled or not remote — a zone that arrives
  disabled must not start idle particles that `Disable()` would never stop. **[missing]**; a fourth edit
  the design does not list.
- `CCustomZone::OnStateSwitch` (`CZ`): captures `old_state`, calls `xrr_on_zone_state_switch(this, old,
  new)` after the assignment. **[missing]**.
- `GoEnabledState`/`GoDisabledState` are not gated: `CZoneCampfire::turn_on_script`/`turn_off_script`
  call them, and on a peer that only runs as the host's INTERACT apply. **[missing]**, one line.

**Host send** (`xrr_on_zone_state_switch`, `ZSS`): only when `old != new`, on a host with active peers;
`ZONE_STATE` `u16 n=1, {u16 id, u8 state, u32 crc32(section)}`, sent `send_rpc_all` (**Ready** reach).
Every transition source lands here, after the event queue drains, so the send order is the applied order;
DAO's repeated same-state writes cost nothing. **[missing]**.

**Join bulk** (`XrrJoinSync::zone_states`, `sync/xrr_join_sync.cpp`): Phase B, a C++ walk of
`Level().Objects` for every `CCustomZone` (not only anomalies: a static a mod toggled arrives too), same
entry shape, chunked; log `[zonestate] join bulk: N zones (C chunks) -> peer`. Sent before
`torrid_zones`, because enabling a torrid zone restarts its animator. **[in-guide: Anomaly zones]**
partially ("keep their join bulk"); the walk scope and the torrid order **[missing]**.

**Peer apply** (`XrrZoneStateSync::handle`, `ZSS`): drops on a host (logged). Online zone with a matching
section crc → `apply_state`: a 1-byte `NET_Packet` into `zone->OnEvent(P, GE_ZONE_STATE_CHANGE)`, the
vanilla client door, so subclass `Enable`/`Disable` virtuals run (torrid animator). Not online, or crc
mismatch → `s_pending[id]`, last writer wins, no TTL. `XrrZoneStateSync::apply_pending` runs from the
peer branch of `xrr_on_object_net_spawn` (`sync/xrr_alife_send.cpp`): one shot, crc checked again.
Forgotten by `STATIC_RELEASED` (`xrr_handle_static_released`) and cleared by
`XrrNetManager::on_level_objects_removed` (`net/xrr_net_level_change.cpp`). Logs `[zonestate] queued
id=… (offline)`, `apply id=… (on spawn)`, `! … section crc mismatch`. **[missing]**.

**What still runs on the peer.** Its own state machine keeps ticking (timers, `feel_touch`), and
subclass side effects on the generation path (`CAmebaZone`, `CVisualZone`) still fire from its own
suppressed attempts, as on a vanilla client. Zone damage stays local: the peer's zone hits the peer's
actor through the vanilla path, and `xrr_relay_npc_hit_to_peer` (`net/xrr_rpc_npc_hit.cpp`) drops any hit
whose `who` is a `CCustomZone`, so the host's blowout on the avatar is never relayed. **[missing]**.

**Zones never switch offline** (`CSE_ALifeSpaceRestrictor::can_switch_offline` is false, so
`try_switch_online` onlines them with no distance test): every zone of the current level is online on both
machines for the whole level, which is why authority needs no handoff. **[missing]** (could go to
`engine/alife-objects-ids.md` instead, with a pointer).

**Zone layers** (`ANOMALY_ZONES_SYNC`, World reach, in `is_world_family`): only the anomaly-field binder
layers, `u16 count, {u16 id, u8 layer}`, from the Lua collector `xrr_collect_anomaly_zone_states`
(`xrr_patch_anomalies.script`) via `xrr_world_send_anomaly_zones_sync` (`net/xrr_rpc_world.cpp`). Sent
3 s after the host's `emission_end` / `psi_storm_end` (`on_emission_end_sync`, `actor_on_interaction`
"anomalies") and 2 s after the host's own `actor_on_first_update` (`on_arrival_sync`). Peer:
`OnAnomalyZoneLayer` → `try_zone_layer`, else a pending queue retried every 2 s, 120 s TTL. A joiner needs
no layer bulk: `anomaly_zone_binder:save` writes `cur_layer` into the binder's client data, which the cut
carries. **[in-guide: Anomaly zones]** for the timings (verified: 3 s, 2 s, World); the payload, the
emission names, the peer queue and the "joiner gets layers from the row" reason **[missing]**.
Artefact paths go separately 5 s after the emission end (`SendArtifactPathsSync`) — note only.

**Host dyn table update** (`dyn_update_peer_aware`, `xrr_patch_anomalies.script`): with peers, replaces
`bind_anomaly_field.dyn_anomalies_update`; vanilla's 15 m "don't switch a zone on top of the player"
window is measured from the nearest player including avatars
(`xrr_patch_common.nearest_player_dist_sqr`), not `db.actor`. A skipped zone waits for the next emission
on every machine. Logs `HOST dyn update: N zone(s) near a player / offline, left for the next emission`.
**[missing]**.

**Peer Lua lifecycle**: `xrr_patch_client.script` NOPs `bind_anomaly_field.load_state`,
`dyn_anomalies_refresh`, `_suffle`, `_update`, `_spawn` on the peer, so it never rolls its own table;
`ZONE_STATE` owns the engine state. **[missing]**, one line.

**Torrid / campfire stay on their own channels**: `JOIN_TORRID_ZONES` syncs animator time (a dimension
`EZoneState` lacks); the campfire's flame ramp / `m_turned_on` stays on INTERACT. **[missing]**, one line.

## 3. Decisions worth keeping

- **Replicate the whole engine state, not "is it enabled".** Enabled-ness is one value of `EZoneState`;
  carrying the full state makes blowouts coincide and covers map-placed zones a mod toggles. No dyn/static
  distinction anywhere.
- **No apply-verify loop.** With generation gated on the peer, nothing can emit a competing
  `GE_ZONE_STATE_CHANGE`, so the stage-1 race (2 of 69 zones overwritten at join) cannot happen. A
  verify/confirm loop was written and deliberately reverted — do not resurrect it.
- **No Lua in the apply path**: `enable_anomaly` / `is_enabled_anomaly` are one-line wrappers over public
  C++, so a Lua hop is a DLL→Lua→DLL round trip.
- **Fixed-size section crc32 as the fingerprint**, not a string: the delta rate makes a string wasteful.
- **No sub-state timer sync** (`m_iStateTime` stays local; parity is per transition, skew one RTT).
- **Vanilla `dyn_anomalies_update` runs on the host, so the host's phantom-enabled zone is the peer's
  phantom too** — parity means both machines agree, even when wrong. Only the safety distance is widened.
- **No peer-side `dyn_anomalies` table**: DAO's id classification falls back to its own
  `vanilla_anomaly_cache`, and a peer save is not a supported load.

## 4. Open items

| Item | Code confirms open? | In-game status | Home |
|---|---|---|---|
| §12.10 gate 9 / DAO flicker parity | — | unrun; tracked in `xrr_dao_coop_support.md` §8 gate 1 | stays with that doc (package G) |
| §12.11 host render leak: a disabled toxic anomaly keeps a visual on the host after enable→disable | host-side vanilla render path; not re-checked | observed once, cosmetic | guide known gap ("host-only cosmetic, pre-existing") |
| Solo gate 1 "by construction, not run" | gates return at `!is_host() && is_session_active()` | not run | ask user (SD8) |
| §5 open verifications (dead-statics replay, ghost sweep freeing a peer-saved zone) | moot: zones are rows; release is `STATIC_RELEASED` | — | drop |
| Zone-layer pending queue keys on id only (no section fingerprint) | yes: `ANOMALY_ZONES_SYNC` carries `{id, layer}`; `zl_pending` entries live 120 s | — | proposed code_issues row (CI-W1-1) |

## 5. Contradictions

- **SD7** Doc §12.3: `SwitchZoneState` keeps `if (OnServer())` with `&& !xrr_zone_state_is_remote()`, and
  "everything else in the function (timer reset) stays". Code: the whole function returns on a peer;
  the comment explains the phantom-replay reason. Settled by code.
- **SD8** Doc §12.11: solo gate 1 not run, "by construction". OPEN — ask the user whether a solo run
  through an anomaly cluster has been made since (`CustomZone.cpp` edits are on every zone's tick).
- **SD9** Doc §2 table / §12.7: `ANOMALY_ZONES_SYNC` is "zone layers only" and the join walk carries it
  (`XrrJoinSync::anomaly_zones`). Code: layers only, correct — but there is no join half: no
  `anomaly_zones` join function exists; a joiner gets layers from the row's client data. Settled by code.

## 6. In-game test status

- Stage 1: gates 1–4 pass on a vanilla pair, gate 5 (DAO zones ride the seed) passed on GAMMA — all on
  the retired seed; zones on rows have their own test record.
- Stage 2: gates 1–8 pass on one vanilla 2-machine run (solo by construction); GAMMA run 2026-08-10 clean
  (0 crc mismatches, the join bulk re-runs after `LOAD_LEVEL`). Gate 9 unrun.
- No `†` on the guide section unless the user says otherwise (SD8).

## 7. Drop list

§1 (resolved note gates, the corrected DAO bullet), §2–§3 stage-1 implementation steps, §4, §5 results
and engine facts (keep only those in §2/§3 above: `GE_*` events apply a frame later; the cycle is
interaction-driven so volume is bounded by occupied zones), §11 constraints list, §12.2 volume estimate,
§12.6 per-subclass table (fold only the two kept lines), §12.9 staging, §12.10 gates, run tallies.

## 8. Code findings

(a) Wrong code comments:
- `src/xrGame/CustomZone.cpp`, `CCustomZone::net_Spawn` above the `PlayIdleParticles` guard: was "the world
  seed carries the host's save-time client data". Proposed: "the world cut carries the host's save-time
  client data".
- `sync/xrr_alife_send.cpp`, `xrr_on_object_net_spawn`, above `XrrZoneStateSync::apply_pending`: was
  "Zone state can arrive before its object: the join bulk races the seed's world-create apply." Proposed:
  "Zone state can arrive before its object: a creation row or the peer's own switch-online may not have
  spawned it yet."

(b) Suspected defects:
- **CI-W1-1** (low confidence): `ANOMALY_ZONES_SYNC` has no section fingerprint and the peer's
  `zl_pending` entry lives 120 s keyed by id alone (`xrr_patch_anomalies.script` `on_anomaly_zone_layer`).
  An id released and recycled into another layered anomaly field within that window would take the old
  layer. Only layered field binders match (`try_zone_layer` needs `layers_count > 1`), so very unlikely.

## 9. Stale claims in other docs

- `docs/designs/world/xrr_dao_coop_support.md` (lines 6, 39, 514) and
  `docs/designs/world/xrr_living_fire_fixes.md` (line 386) cite this doc; package G / the Living Fire
  owner repoint to `world_sync_objects.md#classes-with-their-own-rules`.
- `docs/archive/xrr_dyn_anomaly_ownership.md` links it (archive; close-out decides).
