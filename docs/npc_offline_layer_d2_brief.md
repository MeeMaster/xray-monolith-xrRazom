# Stage D.2 — current-level offline dynamic layer (investigation + plan)

> Companion to `npc_shadow_registry_progress.md`. Goal: the peer sees PDA **role markers**
> (dynamic medic/technician/trader stalkers) and **faction warfare spots** for NPCs that are
> **offline and far** on the current level (Marsh/Zaton scale), and those NPCs **online correctly**
> when the peer approaches. Scope: **current level, dynamic creatures**. Designed to be *extensible*
> to whole-world / warfare later, but that is explicitly **not** a constraint we build around now
> (user 2026-06-02). Read after D.1 (peer-autonomous mirrors).

---

## Investigation findings (verified in source 2026-06-02)

1. **Online bulk is online-only.** `XrrNetManager::emit_join_sync_to`
   ([xrr_peer_proxy.cpp:205](../src/xrGame/xrRazom/player/xrr_peer_proxy.cpp#L205)) iterates
   `Level().Objects` (live CObjects) and `ALIFE_ONLINE_BULK` / `ALIFE_ENTITY_ONLINE` only ever carry
   **online** entities. The host's **offline CSE layer is never streamed** → the peer has no record
   of offline-on-host NPCs.

2. **Each host-online NPC gets a SEPARATE peer mirror** (fresh peer id), keyed by `sync-uid`
   (`xrr_uid_for_host_id(host_id)`), NOT the peer's native copy. Markers translate host-srv-id →
   mirror-client-id via `MirrorRegistry::client_id`. `add(uid, host_id, client)` populates BOTH the
   uid map and the legacy host-id map, so `client_id(host_srv)` resolves for any mirrored entity.

3. **Role markers** ([xrr_pda_role.cpp](../src/xrGame/xrRazom/sync/xrr_pda_role.cpp)):
   - Host tracks markers only for **online** stalkers — `host_discovery_sweep` does
     `if (!se->m_bOnline) continue;`, and the Lua-seam `role_host_added` fires when vanilla
     `reset_show_spot` places the spot (online logic). The spot string lives on the alife slot.
   - Peer `apply_add_local` resolves `client_id(srv_id)` AND requires `Level().Objects.net_Find(loc_id)`
     (a live CObject) or it defers with a 30 s TTL then gives up.
   - **Two blockers for offline-far role NPCs:** (a) the peer has no mirror to translate to, and
     (b) even with one, `apply_add_local` insists on an online CObject.

4. **Faction warfare spots** ([xrr_pda_faction.cpp](../src/xrGame/xrRazom/sync/xrr_pda_faction.cpp)):
   - Host `emit_faction_join_bulk` **already enumerates ALL squads incl. offline** —
     `ai().alife().objects().objects()` → `smart_cast<CSE_ALifeOnlineOfflineGroup*>` (no `m_bOnline`
     filter), sending `squad_srv + commander_srv + faction_id` for every squad on the host's level.
   - But peer `render_spots` only draws if `client_id(anchor_srv) != -1` (commander **mirrored**).
     Offline-far commander → tracked but never rendered. Same "needs the anchor resolvable" blocker.

5. **ID reality** (user-confirmed): **static** all.spawn entities share ids host↔peer (Sidorovich,
   heli); **dynamic** (runtime warfare / smart-terrain) do not. The peer's own dynamic simulation is
   **disabled** (`xrr_patch_client`: stop_respawns, smart terrains off, sim_board NOP), so the peer
   has only **static** squads natively — dynamic squads exist **only on the host**. ⇒ no native-vs-mirror
   duplicate for dynamics; we must stream them.

6. **Offline squad data on the host:** `CSE_ALifeOnlineOfflineGroup` exposes `squad_members()`
   (individual member CSEs — each a real `CSE_ALifeCreatureAbstract`), `npc_count()`,
   `commander_id()`, and `m_tGraphID` / `o_Position` (squad position, graph-vertex granularity; offline
   members share it). This is the per-creature data D.2 streams.

**Core gap:** the peer has no representation of offline-on-host dynamic NPCs, so it can't anchor their
markers and can't online them on approach.

---

## Design — offline pre-population via the SAME mirror, shared sync-uid

The clean shape (matches the user's "peer's engine has both populated; position/state come from host"):
**pre-spawn the mirror as an OFFLINE CSE before the host onlines it**, keyed by the same `sync-uid`.
Then everything else (D.1 online-on-approach, marker translation) falls out for free.

### A. Stream the offline layer (host → peer)
- **Host enumeration:** scan `ai().alife().objects().objects()` for **offline creatures on the current
  level** — via squads (`CSE_ALifeOnlineOfflineGroup` → `squad_members()`), so we get role/faction
  context and match the faction-bulk pattern. For each offline member: `host_id`, `sync-uid`
  (`xrr_uid_for_host_id`), `section`, squad graph-vertex + `o_Position`, `alive`, `visual`,
  `character_name`. (Reuses the `OnlineBulkAccumulator` field shape; `planner_state = PLANNER_NPC`.)
- **New messages** (next free slot `0x80`): `JOIN_OFFLINE_NPCS` (bulk at join, chunked like
  `ALIFE_ONLINE_BULK`) + `OFFLINE_NPC_DELTA` (runtime spawn / position-move / release as squads
  change). Logically the offline twin of `ALIFE_ENTITY_ONLINE` / `ENTITY_RELEASED`.
- **Peer apply:** `spawn_item` an **OFFLINE** CSE (do NOT online; leave UNPINNED so D.1's engine
  onlines it on approach), `flCanSave=FALSE`, set visual/char_name, `add(sync_uid, host_id, client)`.
  This is the existing drain path minus the force-online + setup.

### B. Keep offline positions fresh
- `OFFLINE_NPC_DELTA` (or a low-rate batched position message) updates each offline mirror CSE's
  `o_Position` / graph vertex as the host's offline sim moves squads. Squad-level, low frequency
  (graph-vertex changes are seconds-scale). This is the offline counterpart to D.1's
  "state-bulk position → offline CSE" (which covers *online-on-host* NPCs).

### C. Markers resolve for free (+ two small relaxations)
- With the offline mirror in the map, `client_id(host_srv)` now resolves for both families.
- **Role:** relax `apply_add_local` so an offline mirror (CSE exists, `net_Find` null) still attaches
  the map location — map spots work on the alife slot, not just a live CObject. Confirm the host's
  role spot **persists in `s_host_known` across the NPC's offline** (it should — the spot string stays
  on the slot; only `reset_show_spot`'s removal clears it). If the host drops it on offline, also teach
  `host_discovery_sweep` / tracking to keep offline role NPCs (OPEN — see below).
- **Faction:** `render_spots` already does the right thing once `client_id(commander_srv)` resolves;
  verify it doesn't implicitly need an online CObject (it reads the CSE via `objects().object`, which
  works offline — looks fine).

### D. Dedup with the online path — automatic via shared sync-uid
When the host onlines a pre-populated NPC, `ALIFE_ENTITY_ONLINE` carries the **same** sync-uid →
the peer's drain `client_id_by_uid(uid)` hits the existing offline mirror → "already mirrored" no-op
(no duplicate). The peer's own engine then onlines that mirror by distance (D.1). The offline→online
handoff is the same id, so no second entity is ever created.

---

## Staged implementation (each independently testable)

- **D.2a — pre-populate + online handoff:** stream `JOIN_OFFLINE_NPCS` + spawn offline mirror CSEs;
  verify (a) no duplicates when they online (uid dedup), (b) approaching one onlines it correctly,
  (c) the offline-death corpse from D.1 now resolves too. No markers yet.
- **D.2b — offline position stream:** `OFFLINE_NPC_DELTA` position updates; verify offline mirrors
  track host squad movement (check on the map once markers land).
- **D.2c — role + faction markers offline:** relax `apply_add_local` net_Find; verify medic/tech/trader
  + warfare spots show for offline-far dynamic NPCs and clear/move correctly.

---

## Open questions to resolve before / during build

1. **Host offline-role knowledge:** does the host keep the role map-spot (and `s_host_known` entry)
   when the role NPC offlines? If yes, role sync already covers it once the peer can resolve the
   mirror. If no, D.2c must derive the role for offline NPCs (from profile/community/smart-terrain
   job) — bigger. *Verify by checking whether the HOST itself shows the marker for an offline-far
   role NPC.*
2. **Stream cost / cadence:** ~tens of squads × members per level (Marsh ≈ 84 offline). Bulk at join is
   cheap; position-delta cadence needs tuning (graph-vertex granularity, only on change).
3. **Static offline role NPCs (rare):** a static role NPC that's offline-far has a peer-native copy
   (Stage-E-blocked) AND would get a streamed offline mirror → a second dormant CSE. Harmless (only
   the mirror onlines; native stays blocked), but if we want to avoid it, skip streaming offline
   creatures whose id resolves to a live native CSE on the peer — defer unless it bites.
4. **Release/transition:** offline mirrors are `flCanSave=FALSE` (never serialized) and cleared on
   level transition like online mirrors; a host squad that despawns sends `OFFLINE_NPC_DELTA` release
   (or rides `ENTITY_RELEASED`).

## Extensibility note (do NOT cornerstone)
The wire (`JOIN_OFFLINE_NPCS` + `OFFLINE_NPC_DELTA`, sync-uid keyed, squad-enumerated) is shaped so a
future whole-world / warfare offline replication can reuse it by widening the host enumeration beyond
the current level. Keep the enumeration filter (current-level) and the cadence in one place so that
widening is a localized change — but build/tune only for the current-level case now.
