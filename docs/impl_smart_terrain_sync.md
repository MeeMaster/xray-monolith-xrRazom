# Smart-Terrain Sync — Deferred Design

**Status:** deferred. Current shipping behaviour is option A (PDA-marker-only,
relies on alife-id determinism). This document captures option C — full
smart-terrain mirror replication — for when warfare/territory-sensitive
features need it.

## Why this exists

Smart terrains are alife-server entities defined per level (way files +
`smart_terrain.script` configs). They own:

- **Owning faction** — drives warfare PDA circles (`pda_icons[fac]` =
  `circle_<fac>`), squad-spawn rules, and area-control mechanics.
- **Population caps and squad assignments** — host-side simulation logic in
  `sim_squad_warfare`, `sim_board:assign_squad_to_smart`, and the
  smart-terrain's own `update`.
- **Population state** — `population` field, `stayed_squads`,
  `last_respawn_update`, etc.
- **Capture timers / contest state** — when faction A is taking a terrain
  from faction B.

In coop today, peers see none of this state. They see only:

- Map-marker overlays (squads, role NPCs, smart-terrain circles via
  [xrr_pda_sync.script](../xrRazom/gamedata/scripts/xrr_pda_sync.script)).
- The peer's own static smart-terrain alife entries, loaded from the same
  level config the host uses — so static fields (level_vertex_id, position,
  name, level_id) match.
- **Nothing dynamic.** Owning faction, current population, and capture
  state on the peer reflect the peer's own simulation — which has no NPCs
  on the host's level — so they drift away from host immediately.

## What current shipping behaviour gets right

Today's `apply_sterrain_add` / `apply_sterrain_remove` use the host's server
id directly to call `level.map_add_object_spot` on the peer. This relies on:

1. **Static spawn determinism.** Smart terrains spawn at level-load time
   from the `way_*` files in the level's gamedata. They take alife slots
   before any dynamic entity. Host and peer load the same level files, so
   slot N on host should be slot N on peer.
2. **No actor offset for static objects.** Actor and player-dummy proxies
   are dynamic; they consume slots after the static spawn phase. So they
   don't shift smart-terrain ids.
3. **Same-level peer.** Cross-level smart-terrain spots aren't expected to
   render on the peer's PDA anyway (vanilla rules).

If any of these break (hot-loaded level patches, dynamic smart terrains,
mod alterations), the determinism assumption fails and we paint a circle
on the wrong entity. The `apply_sterrain_add` path already logs
`alife_object(srv_id):name()` so this is visible.

## What option C would add

A typed sync of smart-terrain dynamic state, mirroring the existing
`ALIFE_NPC_STATE_BULK` (0x1D) pattern.

### Data model

Per-tick or per-event for each owned/changing smart terrain on host's level:

| Field | Type | Notes |
| --- | --- | --- |
| `host_id` | u32 | smart-terrain server id |
| `owning_faction` | u8 | `fac_to_id` (existing 14-faction enum) |
| `is_combat_zone` | bool | from `smart.combat_zone` |
| `combat_attack_faction` | u8 | when contested |
| `combat_defense_faction` | u8 | when contested |
| `population` | u16 | npc count of squads currently inside |
| `last_capture_change_ms` | u32 | for contest UI |

### Wire

Two new typed messages:

- `JOIN_STERRAIN_BULK` (0x2E) — per-peer-join snapshot of all on-level
  smart terrains the host owns/contests.
- `STERRAIN_DELTA` (0x2F) — runtime delta when any of the above fields
  change. Field-mask payload, similar to `ALIFE_NPC_STATE_BULK`.

### Peer-side application

Replace the static `pda_icons[fac]` lookup driven by the peer's local
`smart.owning_faction` (which is wrong — peer's simulation hasn't run on
this level) with a "remote-owned" shadow table populated from
`STERRAIN_DELTA`. The peer's PDA renderer reads the shadow instead of the
local smart's owning_faction.

Same approach for combat-zone overlays.

### Host-side hook points

- `smart_terrain.smart_terrain:set_owning_faction(fac)` — emit DELTA when
  owner changes.
- `smart_terrain_warfare` capture/contest state machine — emit DELTA on
  attack/defense transitions.
- Population: piggyback on the existing squad-assign path (host already
  hooks `sim_board:assign_squad_to_smart`).

### Why this hasn't been built yet

- Cosmetic for current scope. Map circles + squad markers cover 90% of
  what a peer needs to see warfare progress.
- The dynamic model is more complex than the alife-NPC mirror because
  smart-terrain state is **simulation-driven**, not event-driven. Every
  squad spawn, every smart-terrain update tick can mutate it.
- Bandwidth: a level with ~30 smart terrains and per-tick deltas would
  rival the AI state-bulk channel. Worth a dedicated unreliable stream
  with a coalescing layer like AI delta-mask.
- Not on the critical path for the player-sync milestones we're chasing.

## When to revisit

- A coop game-mode feature explicitly tied to territory control is
  scoped (capture-the-base, faction-war progression visible on peer PDA).
- The alife-determinism assumption breaks in practice — observable as
  `apply_sterrain_add: srv=N spot=… name=mismatch` lines in peer logs.
- `smart_terrain_warfare` simulation code is hooked anyway for some
  other reason (host-only respawn deduplication, etc.) and adding the
  emit calls is incremental.

## Open questions

1. Does the peer's simulation_objects.ltx pull the same smart-terrain set
   as the host? If a level isn't in the peer's online list, its smart
   terrains may not be online on the peer side at all — even with the
   same level config. (Static *alife* slots may still match because alife
   loads everything regardless of online state, but `level.map_*_spot`
   needs the entity reachable on the local level.) This is the most
   likely first failure mode for option A in practice.
2. Should we sync smart_terrain population at all, or compute it on the
   peer from the per-NPC mirror count? Mirror-count is authoritative for
   what the peer sees and is already shipped — would avoid duplicating
   data.
3. Cross-level smart-terrain visibility: vanilla shows circles only on
   the actor's current level. If we don't sync cross-level state, peer
   sees nothing for terrains on levels it isn't on — same as vanilla. Good.

## Related

- Current shipping behaviour: [xrr_pda_sync.script](../xrRazom/gamedata/scripts/xrr_pda_sync.script)
  (`apply_sterrain_add` / `apply_sterrain_remove`).
- Alife-NPC mirror reference design: [src/xrGame/xrRazom/mirror/](../src/xrGame/xrRazom/mirror/)
  and `ALIFE_NPC_STATE_BULK` in [src/xrGame/xrRazom/net/xrr_net_rpc.h](../src/xrGame/xrRazom/net/xrr_net_rpc.h).
- STogether reference: [docs/stogether_sync_reference.md](stogether_sync_reference.md)
  notes that NPC AI is host-only on STogether and peers see only PDA
  markers — so STogether didn't sync smart-terrain state either. Option
  C would be a coop-mode innovation beyond the public reference.
