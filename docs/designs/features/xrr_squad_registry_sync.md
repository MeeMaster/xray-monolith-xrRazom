# Squad registry sync — all-squad PDA marks + fresh positions on peers

Status: design, not implemented.
Scope: replaces the faction-squad half of the PDA spot sync; role / sterrain / stash families untouched.

## 1. Problem

Peers see squad PDA marks only for squads whose commander is mirror-backed, i.e.
online inside some player's a-life bubble on the shared level: the sole peer-side
placement path is `render_spots()` (`xrr_pda_faction.cpp`), which computes a spot only
when `mirrors().client_id(anchor_srv)` resolves — a strict map hit with no fallback.
(Quest marks on squads are a different system — they anchor via the
`xrr_resolve_synced_target` chain with its shadow-spawn fallback, which is why a task
marker can track an off-bubble squad while its squad mark cannot.) The host, running vanilla
`sim_squad_scripted:show()`, sees every same-level squad — online or offline — because
vanilla anchors the spot to the commander's **se-object** and `CMapLocation` reads
`draw_level_position()` / `m_tGraphID` even for offline objects. The peer has no se-object
for host squads (client-side `sim_board`/`alife():create` are NOPed), so its map is
empty outside the bubbles, and nothing ever updates a spot's position except the
mirror pipeline.

Three compounding causes in the current code (`xrr_pda_faction.cpp`):

1. **Host-perspective sourcing (two paths, different gaps).** The join/transition bulk
   (`emit_faction_join_bulk`) iterates a-life squads directly — no PDA-tier check — so
   a PDA-3 peer does see neutral squads under a PDA-1 host. But it filters by the
   *host's* community (`factions_enemy_of(actor_comm, …)`): squads hostile to the host
   never reach a peer allied with them. And *mid-session* deltas ride the Lua map-spot
   seam, i.e. fire only when the host's own `show()` places a spot — which requires
   host PDA-2/3 and host-community match. Under a PDA-1 host, squads spawned or
   arriving on-level after the bulk don't sync until the next transition re-bulk; the
   squad set goes stale between transitions.
2. **Mirror-only anchoring.** `render_spots()` resolves the commander via
   `mirrors().client_id()` — a strict map hit, mirrors exist only for bubble-online NPCs.
   Same-level offline squads have no anchor and silently drop.
3. **No movement data.** The wire carries `{squad, commander, faction}` once; positions
   ride only the mirror AI broadcast. A squad that walks out of the bubble freezes,
   then vanishes.

Downstream symptom already patched once: quest markers pointing at squads needed the
shadow-spawn system plus a 50 m `TASK_UPDATE` drift re-broadcast (commit `97ec9b9`)
because the peer has no fresh position source for off-bubble squad targets.

## 2. Vanilla model (what we align with)

Per squad, vanilla needs exactly three things, all local:

- an **se-object** for the commander whose `m_tGraphID`/`o_Position` the offline sim
  keeps fresh — `CMapLocation` does the rest (position, level name, cross-level
  actuality) with zero extra code;
- a **visibility policy** evaluated on the viewing actor: same level, PDA-2 → same
  community, PDA-3 → relation ≠ enemy, monster squads never, suppressed while the
  commander carries a role marker (`show_disabled`);
- a spot add/remove/hint-change when the policy result changes.

The peer is missing only the first ingredient. The design supplies it and runs the
other two vanilla-style, locally, on each peer.

## 3. Design

### 3.1 Host: authoritative squad registry, scan-diff, broadcast

New `sync/xrr_squad_sync.{h,cpp}`. No Lua seam involvement — the host's own map spots
stop being the source of truth.

- Every `SQUAD_SCAN_INTERVAL_MS` (2000 ms — a-life movement granularity), iterate
  `ai().alife().objects()` for `CSE_ALifeOnlineOfflineGroup` with `npc_count() > 0`.
  Skip squads whose community is `monster`/`zombied` (vanilla never renders them
  outside the debug HUD; halves the set). Per squad, capture
  `{comm_srv, fac_id, gvid, pos}` where `pos`/`gvid` come from the **commander's**
  se-object (falls back to the squad se-object if the commander is transiently absent).
- Diff against the last-sent state, batch into at most one reliable
  `SQUAD_REGISTRY` message per scan:
  - `UPSERT` — new squad, or faction/commander changed.
  - `MOVE` — `gvid` changed or position drifted > 10 m.
  - `REMOVE` — squad gone from a-life (disband, wipe, warfare despawn).
- Join bulk: the same `UPSERT` records for the full set, chunked via `JoinBulkChunker`.
  Replaces `emit_faction_join_bulk` in the join sequence — no host-level filter, no
  host-relation filter.

No per-peer filtering and no event hooks: the scan diff is the single source of truth,
`send_rpc_all` fans out. A dead commander, a mid-session warfare spawn, a faction
flip — all surface as ordinary diffs within one scan period.

Volume: ~150–250 stalker squads. Join bulk ≈ 15 B × 250 ≈ 4 KB once. Steady state:
tens of squads move per scan → roughly 0.2–0.6 KB per 2 s. Noise next to the per-tick
AI bulk.

### 3.2 Wire

One new message + one repurposed join bulk; `XRR_PROTOCOL_VERSION` bump.

```
SQUAD_REGISTRY (reliable, host → all)          // new XrrMsgType, end of Map/PDA section
  u8  sub                                      // leading sub-action byte, per protocol convention
  sub=1 UPSERT: u16 count ×
        { u32 squad_srv, u32 comm_srv, u8 fac_id, u16 gvid, f32 x, f32 y, f32 z }
  sub=2 MOVE:   u16 count ×
        { u32 squad_srv, u16 gvid, f32 x, f32 y, f32 z }
  sub=3 REMOVE: u16 count × { u32 squad_srv }

JOIN_FACTION_SPOTS → repurposed: chunked stream of UPSERT records (same entry shape).
```

Retired: `MAP_SPOT_DELTA` actions `ACT_FACTION_ADD`/`ACT_FACTION_REMOVE` (codes left
reserved, handlers dropped), `faction_host_added/removed`, `faction_host_entity_died`,
`s_host_known`, the Lua-seam faction branch in `on_lua_spot_added/removed`.
Role/sterrain/stash actions keep their codes and paths.

The 4 symmetric changes apply as usual: enum entry, writer in
`xrr_net_manager_send.cpp` (or the new sync file), reader case in `xrr_net_rpc.cpp`,
no Lua handler needed.

### 3.3 Peer: registry + vanilla-parity render

Peer keeps `std::unordered_map<u32 squad_srv, SquadEntry>`:
`{fac_id, comm_srv, gvid, pos, spot_section, anchor_local_id, anchor_kind}`.

Render tick (existing 500 ms `faction_tick` slot), per registry entry — a direct
transliteration of vanilla `show()` with peer-local inputs:

1. **Level gate**: `level_of(gvid) == Level().name()` — off-level squads render nothing
   (vanilla parity; the registry still tracks them for Phase 2).
2. **Policy**: peer's own PDA tier (`actor_pda_tier`, existing), PDA-2 → same community,
   PDA-3 → not enemy (existing relation helpers), suppressed when the commander carries
   a role marker — checked against the role sync's srv-keyed tracking plus
   `any_role_marker_on(mirror_id)` when mirrored.
3. **Anchor resolution**, the vanilla online/offline analog:
   - commander mirror exists (`mirrors().client_id(comm_srv)`) → anchor to the mirror
     (live movement via the AI broadcast, exactly as today);
   - else → anchor to a **beacon** (3.4), whose se fields the registry keeps fresh.
4. Add/move/remove the spot when the computed `{spot_section, anchor}` differs from the
   tracked one. Hint = `CStringTable().translate(faction_name)` — matches vanilla
   `get_squad_props()` instead of today's raw faction cstr. Spots
   `SetSerializable(false)` — re-derived from the registry every session.

### 3.4 Beacons — the missing se-objects

For a squad that must render but has no mirror, the peer materializes one inert
offline se-object and lets **unmodified** `CMapLocation` machinery do everything else —
the same precedent as materialized stash boxes and task shadows, but with a shapeless,
classless-in-effect section:

- Section `xrr_squad_beacon`, `space_restrictor`-class (no visual, no AI, no physics),
  defined in `mod_system_xrr_proxy.ltx`. Spawned via `alife->spawn_item` offline,
  pinned `can_switch_online(false)`, `flCanSave = FALSE` (never enters a peer save),
  `flVisibleForMap` left TRUE.
- `MOVE` application = write `o_Position` / `m_tNodeID` / `m_tGraphID` on the se-object.
  `CalcPosition()` reads `draw_level_position()`, `CalcLevelName()` reads `m_tGraphID` —
  both come free.
- Materialized **lazily** (only when a spot actually needs one — same-level,
  policy-passing, un-mirrored: typically 10–40 objects), released when the squad is
  REMOVEd or its spot has been hidden for a grace period. When a mirror appears the
  spot re-anchors to it and the beacon is parked (kept, position still updated — it
  will be needed again the moment the squad leaves the bubble; churn avoided).
- Level transition resets the peer's a-life, so beacons die with it; the standard join
  re-bulk replaces the registry wholesale (`clear` + UPSERTs) and beacons re-materialize
  lazily. A stale-anchor sweep mirrors `invalidate_stale_stash_anchors`.

Why not the alternatives:

- *Engine "ownerless" spots* (external-position mode on `CMapLocation`) avoid the
  objects but need edits in a hot UI class plus a synthetic-id scheme that must never
  collide with real peer ids — more invasive and a new engine concept, vs. reusing the
  one vanilla already renders from.
- *Task shadow-NPCs* are real stalker sections — heavyweight, interactable, and their
  repositioning story is exactly the clunk this design removes.

### 3.5 What this deletes

The host-perspective pipeline in `xrr_pda_faction.cpp`: seam capture, `s_host_known`,
`s_comm_to_squad`, `faction_host_entity_died`, `faction_peer_entity_died`,
`emit_faction_join_bulk`'s level/relation filters, the FACTION half of
`handle_map_spot_delta`. Net effect is less special-casing, not more: one scan-diff on
the host, one vanilla-shaped render loop on the peer.

## 4. Phase 2 — quest markers on squads

`resolve_task_marker_anchor` (host) already maps squad → commander. Peer-side, insert
one step into the `xrr_resolve_synced_target` chain, before the shadow-spawn fallback:

> if the target host-id is a registry squad (or the commander of one), anchor the task
> spot to that squad's current anchor — mirror or beacon.

Because `MOVE` keeps beacons fresh at scan granularity, the 50 m `TASK_UPDATE` drift
re-broadcast becomes unnecessary for squad targets (it stays for non-squad targets, or
can be retired for them separately later). Cross-level squad targets also resolve —
`CMapLocation` handles other-level task spots natively once the beacon's `m_tGraphID`
is right; the registry deliberately tracks **all** squads, not just same-level ones,
for exactly this.

Phase 2 is implemented and tested after Phase 1 lands.

## 5. Edge cases

- **Peer PDA tier changes** (equip/unequip PDA) — pure render-tick input, next tick
  re-evaluates. Same for community change via disguise.
- **Commander death / replacement** — host diff emits UPSERT with the new `comm_srv`;
  peer re-anchors on the next render tick.
- **Squad spawned and wiped within one scan** — never sent; correct.
- **Transient `npc_count()==0`** during staged spawns — skipped until a commander exists.
- **Registry apply vs. join gate** — registry data is peer-local state only; applying
  it before first-update is safe, rendering starts with the render tick.
- **Host save/load mid-session** — join re-bulk path already re-runs; wholesale replace.
- **Warfare** — larger squad counts and frequent faction flips are just bigger diffs;
  the 2 s scan bounds the cost. Measure before optimizing further.
- **Debug HUD parity** (`DEV_DEBUG + dbg_map_hud` shows mutant squads / squad props) —
  not supported on peers; monster squads aren't synced. Accepted loss.
- **PDA-2 "same community" check** — vanilla compares `player_id` to the actor
  community; the current goodwill-threshold approximation (`factions_friend_of`) is
  kept for PDA-3 but PDA-2 should use exact community equality to match vanilla.

## 6. Testing checklist

- Host PDA-1, peer PDA-3: a squad spawned mid-session appears on the peer within one
  scan period (previously: not until the next transition re-bulk).
- Host at war with faction X, peer neutral/allied to X: peer sees X squads
  (previously filtered out host-side by `factions_enemy_of`).
- Peer sees an offline squad outside every bubble; its mark steps every ~2 s as the
  squad travels; mark disappears when the squad is wiped by off-screen a-life combat.
- Squad walks into the bubble: spot hands off beacon → mirror with no flicker/dup;
  walks out: mirror → beacon at the frozen-then-updated position.
- Role-marked commander (mechanic/trader) suppresses the squad spot on the peer.
- Level transition + rejoin: no stale spots, no beacon leaks (check peer a-life object
  count), no beacons in any save.
- Phase 2: task pointing at an off-bubble squad shows a moving marker with no
  `TASK_UPDATE` drift traffic in the RPC stats.
