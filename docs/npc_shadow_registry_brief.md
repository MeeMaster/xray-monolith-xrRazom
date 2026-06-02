# Implementation Brief — Peer NPC Lifecycle Rework (Shadow Registry + sync-uid)

> Audience: a developer (or LLM) implementing this with no prior context.
> Status: design brief only — **do not implement until the team signs off stage by stage.**
> Author context: produced from a focused investigation (2026-06-02). See memory
> `investigation_npc_shadow_registry.md` for the raw findings this rests on.

---

## Task

Replace xrRazom's current peer NPC lifecycle — `ALIFE_ENTITY_ONLINE` / `ENTITY_RELEASED` /
`ALIFE_NPC_STATE_BULK`, broadcast to all peers and keyed on the host's **recyclable u16
server id** — with a **host-authoritative, per-peer "shadow registry"** keyed on a **stable,
never-recycled `sync-uid` (u32)**. Each peer holds one persistent record per host entity it
is aware of; the host streams **lifecycle deltas** (`REGISTER / ONLINE / OFFLINE / DIED /
RELEASE`) against that record. `OFFLINE` and `DIED` must **not** destroy the record or its id
mapping — only a true host-side `release()` does. The peer's own engine must be **structurally
forbidden** from bringing any non-mirror creature online.

**Why:** today a peer can wrongly drop or mis-spawn a mirror NPC because (1) the host's u16 id
recycles on `release()` while the peer still maps it, reconciled only by fragile 5-second TTL
guesses; (2) online/offline/death/release are conflated into spawn-or-destroy, so an NPC that
merely went offline (and should persist) can be torn down; (3) lifecycle is broadcast to every
peer (union bubble), so peers mirror NPCs nowhere near them. The result is the "random
missing/extra mirror NPC" instability. This rework removes all three root causes.

This is an **all-or-nothing** rework: a partial version still leaves the "wrong release"
window open. It is split into independently buildable/testable **stages A–E**, but all five
are in scope.

---

## Confirmed background (do not re-derive; cited for edit points)

**Engine id lifecycle (single engine — verified in source):**
- `online ↔ offline` **preserves** an alife object's id. `CALifeSwitchManager::remove_online`
  ([alife_switch_manager.cpp:99-103](../src/xrGame/alife_switch_manager.cpp#L99)) calls
  `Perform_destroy` (frees the id) then `object->ID = server().PerformIDgen(object_id)`, and
  `PerformIDgen(id)` with a concrete id **re-reserves the same value** (only `0xffff` mints a
  fresh one — [id_generator.h `tfGetID`](../src/xrGame/id_generator.h#L95)).
- An id is freed for reuse **only** on true `release()` → `xrServer::entity_Destroy` →
  `vfFreeID` ([xrServer.cpp:872-873](../src/xrGame/xrServer.cpp#L872)). **Death = corpse** that
  stays registered with its id until corpse cleanup `release()`s it. **Level change = offline**,
  keeps id (the alife graph is global).
- The recyclable-id hazard the current code fights with 5 s-TTL `pending_dead` /
  `pending_released` notes ([xrr_mirror_spawn.cpp:47-128](../src/xrGame/xrRazom/mirror/xrr_mirror_spawn.cpp#L47))
  is exactly host-side `release()` recycling a u16 the peer still maps. A never-recycled
  sync-uid eliminates this whole class and lets that machinery be **deleted**.

**Host and peer are independent engines with independent id spaces.** The peer runs a real new
game (full `all.spawn` graph) and only blocks *new* alife population — it still loads every
native NPC. The host's id `N` has no relation to the peer's id `N`. This is why a translation
map (`xrr_mirror_map`, `MirrorRegistry`) exists today and why the sync-uid is needed.

**Probe findings (k00_marsh, via `xrRazom/gamedata/scripts/xrr_probe_npcs.script`,
`run_string xrr_probe()`):**
- The peer brings up **zero** of its own native NPCs *alive* (peer `mirror=14` == host
  `alive=14`; peer native `alive=0`; the only peer "native" entries are dead mirror corpses
  that `move_to_dead` hides from `HostId`). The suppression today is **fragile Lua**
  ([xrr_patch_client.script:208-229](../xrRazom/gamedata/scripts/xrr_patch_client.script#L208)).
  **Stage E replaces it with a hard engine invariant.**
- Offline NPCs are **packed inside squad group objects** (`CSE_ALifeOnlineOfflineGroup` /
  `sim_squad`), not individual offline CSEs. Marsh = **38 squads / 98 members (14 online, 84
  offline)**. So "send all offline" = replicate the **squad layer** (tens of records/level),
  not per-NPC. Enumerate via `sim_board.get_sim_board().squads` + `squad:npc_count()` /
  `squad:squad_members()`.

---

## The new model

### Lifecycle states (per `<peer, entity>`, tracked on the host)

```
ABSENT       → not tracked for this peer.
REGISTERED   → peer knows the entity exists (shadow record + uid↔local-id mapping + an
               OFFLINE local CSE). No live CObject. (Used for offline NPCs / squad members.)
ONLINE       → peer has a live mirror CObject, driven by ALIFE_NPC_STATE_BULK (as today).
DEAD         → corpse. CObject may be up (ragdoll) or pending; record + mapping PERSIST.
RELEASED     → record + mapping dropped, CSE/CObject torn down. ONLY on true host release().
```

Transitions are **host-authoritative and per-peer**. `OFFLINE` tears down the peer's mirror
**CObject** (engine `switch_offline`) but keeps the offline CSE + record. `DIED` ragdolls but
never releases. The host emits `RELEASE` only when its own entity is genuinely `release()`d.

### sync-uid

- The host owns a `XrrSyncUid` allocator: a monotonic `u32` counter, **never reused within a
  session**, starting at 1 (0 = "none"). New file `src/xrGame/xrRazom/sync/xrr_sync_uid.h/.cpp`.
- Host keeps two maps: `host_server_id (u16) → sync_uid (u32)` and `sync_uid → host_server_id`.
  A uid is minted the first time the host tracks an entity. When the host's a-life `release()`s
  an entity (id now free to recycle), the host **first** emits `RELEASE(uid)` to every peer that
  had it, **then** drops the uid↔id pair. A later entity that reuses the freed host id gets a
  **new** uid → no collision.
- **All NPC wire messages carry `sync_uid`, never the raw host server id.** The peer keeps the
  translation `sync_uid → peer_local_id` (the re-keyed mirror map).

### Per-peer routing

The host already tracks every peer's proxy position (`PeerView` cache,
[xrr_net_manager.cpp:465](../src/xrGame/xrRazom/net/xrr_net_manager.cpp#L465); the AI bulk
already does per-peer relevance in [xrr_ai_broadcast.cpp `on_host_tick`](../src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp#L854)).
Lifecycle deltas move from `send_rpc_all` to `send_rpc_to(peer_netid, …)`, decided by whether
the entity is within **that peer's** bubble. Reuse the existing distance/relevance helpers.

---

## ⚠ Critical: the force-online + double-pin block must change (user-flagged)

[xrr_mirror_spawn.cpp:205-210](../src/xrGame/xrRazom/mirror/xrr_mirror_spawn.cpp#L205):

```cpp
if (auto* dyn = smart_cast<CSE_ALifeDynamicObject*>(se))
{
    a->switch_online(dyn);
    dyn->can_switch_offline(false);
    dyn->can_switch_online(false);
}
```

This encodes the **old binary**: a mirror exists ⇔ it is online and pinned, so it can only be
*online* or *destroyed*. In the new model that is wrong and **harmful**:
- `a->switch_online(dyn)` force-onlines on spawn even when the entity should be `REGISTERED`
  (offline) for this peer.
- `can_switch_offline(false)` keeps it online forever, so the new `OFFLINE` state (tear down the
  CObject, keep the record) **can never be realized** — the registry would lie.

**Required change (Stage C):** the spawn/drain path becomes:
1. `REGISTER` → `a->spawn_item(...)` registers the CSE **offline** (do **not** call
   `switch_online`); record the `sync_uid → cid` mapping; set `flCanSave=FALSE` (keep).
2. Keep the autonomy pins `can_switch_online(false)` / `can_switch_offline(false)` so the peer's
   **own** a-life never drives transitions — but drive transitions **manually**:
   - `ONLINE` delta → `a->switch_online(dyn)` (manual call bypasses the `can_*` gates, which are
     only consulted by the *autonomous* `try_switch_*` paths — verify against
     [alife_switch_manager.cpp `switch_online`/`switch_offline`](../src/xrGame/alife_switch_manager.cpp#L114)).
   - `OFFLINE` delta → `a->switch_offline(dyn)` (tears down the CObject, keeps the offline CSE).
   - `RELEASE` delta → `xrr_release_entity(cid)` + drop mapping/record.
3. The peer-local id is **stable across its own online/offline** (same `PerformIDgen` preserve
   behavior as the host), so `sync_uid → peer_local_id` stays valid across `OFFLINE`/`ONLINE`.

Net: the block is **not deleted** but **split** — registration (offline) vs. host-driven
online/offline. The autonomy pins stay (they protect the invariant); the unconditional
`switch_online` on spawn goes away.

---

## Stages

### Stage A — sync-uid (behavior-preserving) + full channel migration (F)

Introduce the uid and re-key everything on it, with **no behavioral change** (still
broadcast, still spawn-on-online). This isolates the riskiest mechanical change.

**Add:** `src/xrGame/xrRazom/sync/xrr_sync_uid.{h,cpp}` — the allocator + host maps + helpers
`xrr_uid_for_host_id(u16) -> u32 (mint if absent)`, `xrr_host_id_for_uid(u32) -> u16`,
`xrr_release_uid(u32)`. Host-only state; reset on session end / level change (see "uid
lifetime" below).

**Re-key the peer translation:** `MirrorRegistry`
([xrr_mirror_registry.h:248-252](../src/xrGame/xrRazom/mirror/xrr_mirror_registry.h#L248))
`m_host_to_client` / `m_client_to_host` and `m_dead_host_to_client` become `uid → client_id` /
`client_id → uid`. Update every method (`add`, `client_id`, `host_id`, `move_to_dead`,
`client_id_including_dead`, …) and the Lua bindings (`XrrMirrors():HostId/ClientId` in
[xrr_net_script.cpp:548-552](../src/xrGame/xrRazom/net/xrr_net_script.cpp#L548)).
`xrr_mirror_map.{h,cpp}` (items/objects) **stays host-id-keyed** unless it shares the NPC path
— audit, but the NPC mirror map is `MirrorRegistry`, separate from the item map.

**Channel migration inventory (F).** Every message that today carries a host NPC server id
must carry the uid instead. Writer site → reader site. Confirm each against the dispatch in
[xrr_net_rpc.cpp](../src/xrGame/xrRazom/net/xrr_net_rpc.cpp) and
[xrr_rpc_alife.cpp](../src/xrGame/xrRazom/net/xrr_rpc_alife.cpp):

| Message | Writer | Reader | Notes |
|---|---|---|---|
| `ALIFE_ENTITY_ONLINE` / `ALIFE_ONLINE_BULK` | `rpc_alife_entity_online` / `OnlineBulkAccumulator::add_entity` ([xrr_alife_send.cpp:40](../src/xrGame/xrRazom/sync/xrr_alife_send.cpp#L40), [xrr_online_bulk.cpp:16](../src/xrGame/xrRazom/sync/xrr_online_bulk.cpp#L16)); join walk [xrr_peer_proxy.cpp `emit_join_sync_to`](../src/xrGame/xrRazom/player/xrr_peer_proxy.cpp#L205) | `read_mirror_spawn_entry` ([xrr_rpc_alife.cpp:27](../src/xrGame/xrRazom/net/xrr_rpc_alife.cpp#L27)) | add a `u32 sync_uid` field; `host_id` may stay during A as transitional debug, removed by C |
| `ENTITY_RELEASED` | `rpc_entity_released` ([xrr_alife_send.cpp:71](../src/xrGame/xrRazom/sync/xrr_alife_send.cpp#L71)) | case `ENTITY_RELEASED` ([xrr_rpc_alife.cpp:106](../src/xrGame/xrRazom/net/xrr_rpc_alife.cpp#L106)) | key on uid |
| `NPC_DIED` | `rpc_npc_died` | case `NPC_DIED` ([:130](../src/xrGame/xrRazom/net/xrr_rpc_alife.cpp#L130)) | key on uid; **drop `note_pending_dead`/`mark_pending_setup_dead` in C** |
| `PEER_NPC_KILLED` | `rpc_peer_npc_killed` | case `PEER_NPC_KILLED` ([:263](../src/xrGame/xrRazom/net/xrr_rpc_alife.cpp#L263)) | peer→host: send uid; host resolves `xrr_host_id_for_uid` |
| `ALIFE_NPC_STATE_BULK` | `XrrAiBroadcast::on_host_tick` `write_state_wire` ([xrr_ai_broadcast.cpp:616](../src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp#L616)) | `xrr_apply_npc_state_bulk` ([xrr_mirror_apply.cpp:733](../src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp#L733)) | replace `w_u32(host_id)` / `r_u32 host_id` + `mirrors().client_id(host_id)` with uid |
| `NPC_SHOTS` | `flush_npc_shots` ([xrr_ai_broadcast.cpp:485](../src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp#L485)) | `xrr_apply_npc_shots` ([xrr_mirror_apply.cpp:840](../src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp#L840)) | keys: `m_pending_shots` host_id → uid |
| `ALIFE_NPC_WEAPON_CHANGE` | `send_npc_weapon_change` | case ([:182](../src/xrGame/xrRazom/net/xrr_rpc_alife.cpp#L182)) → `apply_weapon_change` | uid |
| `STALKER_PLANNER_EDGE` | `extract_and_dispatch_global` ([xrr_ai_broadcast.cpp:818](../src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp#L818)) | apply handler | uid |
| `ALIFE_NPC_SCRIPT_ANIM` (+ prop sentinels 0xFE/0xFD) | `send_npc_script_anim*` / `send_npc_prop_attach` ([xrr_alife_send.cpp:105-143](../src/xrGame/xrRazom/sync/xrr_alife_send.cpp#L105)) | `xrr_apply_npc_script_anim` ([xrr_mirror_apply.cpp:871](../src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp#L871)) | uid |
| `MONSTER_CONTROL_EDGE` | `xrr_send_monster_control_edge` (bridge) | monster-ability/control apply | uid |
| `MONSTER_ABILITY_EFFECT` | `xrr_rpc_monster_ability.cpp` | same | uid |
| `ALIFE_NPC_INVENTORY` | `queue_npc_inventory` send side | case ([:197](../src/xrGame/xrRazom/net/xrr_rpc_alife.cpp#L197)) | uid; keep deferred-by-uid queue |
| `GRENADE_THROW` | grenade send | case ([:218](../src/xrGame/xrRazom/net/xrr_rpc_alife.cpp#L218)) | uid for the *thrower* id |
| `TELE_GRAB` / `TELE_RELEASE` | `xrr_telekinesis_sync.cpp` | same | uid for the *monster* id (grabbed object id is an item — uses item map, leave) |
| `PEER_NPC_HIT` / `PEER_ACTOR_HIT` | `xrr_rpc_npc_hit.cpp` | `xrr_handle_peer_npc_hit` | uid for NPC target |
| container/corpse sync | [xrr_container_sync.cpp](../src/xrGame/xrRazom/sync/xrr_container_sync.cpp) | same | corpse container is keyed by the dead NPC's id → uid; box containers are items (item map) |

> Rule of thumb: **creature (stalker/monster/crow) ids → sync-uid. Item / physics-object /
> world-object ids keep the existing `xrr_mirror_map` host-id translation.** Telekinesis and
> grenades carry *both* (monster=uid, grabbed/thrown object=item map).

**Bump the protocol:** any HELLO wire change isn't needed, but bump `XRR_PROTOCOL_VERSION`
([xrr_net_handshake.cpp](../src/xrGame/xrRazom/net/xrr_net_handshake.cpp)) once the wire shape
changes, so a stale peer rejects cleanly.

**uid lifetime / teardown:** clear the host uid maps in `clear_level_sync_state` /
`reset_level_state` ([xrr_net_level_change.cpp:26-60](../src/xrGame/xrRazom/net/xrr_net_level_change.cpp#L26))
and on session end. Across a level transition the peer re-spawns mirrors fresh (it already
does), so uids are **per-level**; the monotonic counter may simply keep climbing within a
session (u32 won't exhaust). On reconnect / `SESSION_RESET`, reset to 1.

**Stage A acceptance:** no behavioral change; `xrr_probe` shows the same mirror counts; kill an
NPC, let the host recycle its id by spawning many entities, confirm the peer never mis-handles
the recycled id (the bug that motivated this). The TTL machinery is still present but should now
be dead weight (verify it never fires).

### Stage E — peer-side hard invariant guard (small, do early)

Make "only host-driven mirror creatures may be online on the peer" a structural rule, not an
emergent Lua side-effect.

**Inject** in the peer's alife switch path. The autonomous online decision runs through
`CALifeSwitchManager::try_switch_online` → `CSE_ALifeDynamicObject::try_switch_online`
([alife_dynamic_object.cpp:149](../src/xrGame/alife_dynamic_object.cpp#L149), gated by
`can_switch_online()`) and the group path
([alife_online_offline_group.cpp:188](../src/xrGame/alife_online_offline_group.cpp#L188)).
Add a guarded bridge predicate `bool xrr_peer_blocks_online(u16 id)` (declared in
[xrr_engine_bridge.h](../src/xrGame/xrRazom/core/xrr_engine_bridge.h)) that returns true when:
session active **and not host** **and** the entity is a creature/group **and** it is **not** a
known mirror (`!MirrorRegistry::is_mirror`) and not a player dummy. Call it at the top of the
peer's switch-online decision (and the group's `update`/online loop) to refuse the transition —
mirroring how the host uses `xrr_nearest_actor_distance` at the same sites. Returns false (no
effect) on host / solo, so the vanilla path is byte-for-byte unchanged.

> Because mirrors are created by xrRazom (registered in `MirrorRegistry`) and driven online
> manually (Stage C), and everything else is blocked here, the peer can never autonomously
> online a native creature — even if a future engine/mod path tries.

**Stage E acceptance:** `run_string xrr_probe()` on the peer in a dense level shows native
`alive=0` **with the Lua NOPs in [xrr_patch_client.script:208-229] temporarily removed** (prove
the engine guard alone holds). Then restore the Lua NOPs as defense-in-depth (or delete them —
team call).

### Stage B — per-peer lifecycle routing

Move `ALIFE_ENTITY_ONLINE` / `ENTITY_RELEASED` (and the new `OFFLINE`) from `send_rpc_all`
([xrr_net_manager_send.cpp:53](../src/xrGame/xrRazom/net/xrr_net_manager_send.cpp#L53)) to
`send_rpc_to(peer_netid, …)`. The host computes, per peer per entity, whether the entity is in
that peer's bubble (reuse the relevance logic from `xrr_ai_broadcast`). The host needs a
per-peer "is this entity currently REGISTERED/ONLINE for peer P" table — add it to the new
shadow-registry host state (Stage C introduces the table; B can start with a simpler per-peer
"online set" and C generalizes it).

**Stage B acceptance:** a peer standing alone in an empty area mirrors **only** NPCs near
itself; `xrr_probe` `mirror=` count tracks the peer's local crowd, not the host's.

### Stage C — persistent record + OFFLINE state + delete the TTL machinery

The core. Introduce the host-side per-`<peer,entity>` state machine and the new `OFFLINE`
delta; make `DIED` and `OFFLINE` non-destructive.

**New message:** `ALIFE_ENTITY_OFFLINE = 0x80` (next-free slot — verify in
[xrr_net_rpc.h:366](../src/xrGame/xrRazom/net/xrr_net_rpc.h#L366), last is `PULSE_ANOMALY =
0x7F`; bump the "next free" comment to 0x81). Payload: `u32 sync_uid`. Peer handler:
`switch_offline` the mirror CObject, keep the CSE + record. Put it in the same section as
`ENTITY_RELEASED` and add the reader case in [xrr_rpc_alife.cpp](../src/xrGame/xrRazom/net/xrr_rpc_alife.cpp).

**Host emit logic:** when the host's entity leaves peer P's bubble → `ALIFE_ENTITY_OFFLINE(uid)`
to P (not RELEASE). When it dies → `NPC_DIED(uid)` (record stays DEAD). When the host genuinely
`release()`s it (corpse cleanup / despawn) → `ENTITY_RELEASED(uid)` to every peer that had it,
then `xrr_release_uid`. Hook the host `release()` seam: `xrr_on_alife_npc_offline`
([xrr_alife_send.cpp:338](../src/xrGame/xrRazom/sync/xrr_alife_send.cpp#L338)) currently fires
`ENTITY_RELEASED` on **offline** — change it to fire `OFFLINE`, and add a **new** hook on true
`release()` (the engine seam is `CALifeSimulatorBase::release`
[alife_simulator_base.cpp:270](../src/xrGame/alife_simulator_base.cpp#L270), or the existing
`xrr_on_alife_actor_item_release` pattern at :287) to fire `RELEASE`.

**Replace the spawn pin block** as described in the "Critical" section above
([xrr_mirror_spawn.cpp:205-210](../src/xrGame/xrRazom/mirror/xrr_mirror_spawn.cpp#L205)).

**Delete** (now unreachable):
- `m_pending_dead` / `m_pending_released` + `note_pending_dead` / `note_pending_released` /
  the TTL expiry loop ([xrr_mirror_spawn.cpp:47-128](../src/xrGame/xrRazom/mirror/xrr_mirror_spawn.cpp#L47)).
- `mark_pending_setup_dead` / the `NPC_DIED`-beat-spawn corpse-flip path
  ([xrr_rpc_alife.cpp:137-180](../src/xrGame/xrRazom/net/xrr_rpc_alife.cpp#L137)) — with a
  persistent record, death simply sets the record DEAD; spawn reads the record's state.
- `move_to_dead` / `m_dead_host_to_client` ([xrr_mirror_registry.h:252](../src/xrGame/xrRazom/mirror/xrr_mirror_registry.h#L252))
  — the record persists through death, so a separate dead table is unnecessary. (Audit corpse
  container sync, which used the dead table to translate ids — it now uses the live uid map.)
- The corpse-finalize 1.5 s deadline fallback / `mark_pending_death_drop` machinery
  ([xrr_alife_send.cpp:400-483](../src/xrGame/xrRazom/sync/xrr_alife_send.cpp#L400)) **only if**
  the persistent-record model makes it redundant — verify; the active-weapon-drop timing fix it
  encodes may still be needed for loot snapshot ordering. Treat as "review, likely keep the
  drop-timing, delete the TTL."

**Stage C acceptance:** an NPC that walks out of a peer's bubble and back in is **never**
released — it goes `ONLINE→OFFLINE→ONLINE` with the same uid and no missing/extra. Corpses
persist exactly as long as the host's do. No `pending_*` / `move_to_dead` code remains.

### Stage D — offline-squad streaming (so OFFLINE ≠ "unknown")

Replicate the host's squad layer so the peer's shadow registry knows about offline NPCs and
never treats "I don't have this NPC online" as "release it."

**New messages** (next-free after C): `JOIN_SQUADS` (bulk at join, host→peer) and
`SQUAD_DELTA` (runtime add/remove/move). Payload per squad: `sync_uid` (mint a uid for the
group too), squad section, game-vertex/level, member roster (sections + per-member uid +
alive/health), online-flag. Host enumerates with `sim_board.get_sim_board().squads` +
`squad:npc_count()` / `squad:squad_members()` (Lua side; or the C++ `CSE_ALifeOnlineOfflineGroup`
registry). When a squad onlines on the host (members spawn), the existing per-entity `ONLINE`
path takes over for each member by uid.

> Scope is small (≈ tens of squads/level). This is the stage that makes the registry
> *complete*: the peer holds a record for every host NPC, online or offline, so an `OFFLINE`
> delta is unambiguous and a missing online mirror is never mistaken for a release.

**Stage D acceptance:** offline squads show on the peer's PDA map consistently with the host;
an offline squad that onlines near the peer appears with correct composition/faction and the
same uids; no duplicate/native spawns (Stage E guard holds).

---

## Template to follow (copy these patterns)

- **Adding a `XrrMsgType` + writer + reader (4-point symmetry):** copy the shape of
  `ENTITY_RELEASED` — enum entry in [xrr_net_rpc.h](../src/xrGame/xrRazom/net/xrr_net_rpc.h),
  writer `rpc_entity_released` ([xrr_alife_send.cpp:71](../src/xrGame/xrRazom/sync/xrr_alife_send.cpp#L71)),
  reader case ([xrr_rpc_alife.cpp:106](../src/xrGame/xrRazom/net/xrr_rpc_alife.cpp#L106)). It's
  the minimal id-only message — `ALIFE_ENTITY_OFFLINE` is structurally identical.
- **Per-peer send:** copy `send_rpc_to` usage (declared
  [xrr_net_manager.h:469](../src/xrGame/xrRazom/net/xrr_net_manager.h#L469)); the per-peer
  iteration pattern is in `XrrAiBroadcast::on_host_tick`
  ([xrr_ai_broadcast.cpp:901-924](../src/xrGame/xrRazom/ai/xrr_ai_broadcast.cpp#L901)).
- **Engine-bridge predicate (guarded, no-op when inactive):** copy `xrr_nearest_actor_distance`
  ([xrr_mirror_registry.cpp:372](../src/xrGame/xrRazom/mirror/xrr_mirror_registry.cpp#L372)) and
  its declaration/comment style in [xrr_engine_bridge.h:112](../src/xrGame/xrRazom/core/xrr_engine_bridge.h#L112)
  for the new `xrr_peer_blocks_online`.
- **Manual switch_online/offline:** the engine calls are `a->switch_online(dyn)` /
  `a->switch_offline(dyn)` (`CALifeSwitchManager`, [alife_switch_manager.cpp:114-134](../src/xrGame/alife_switch_manager.cpp#L114)).
- **Squad enumeration (Lua, for D):** `sim_board.get_sim_board().squads` + `squad:npc_count()` /
  `squad:squad_members()` — pattern visible in the temp probe
  ([xrr_probe_npcs.script](../xrRazom/gamedata/scripts/xrr_probe_npcs.script) `scan_squads`).

---

## Constraints (must not violate)

- **Engine edits stay guarded** by `xrr_engine_bridge.h` predicates so the vanilla/solo path is
  byte-for-byte identical when no session is active (`xrr_is_host()`, session-active checks,
  `xrr_peer_blocks_online` returning false off-session).
- **Never use `Local()` / `Remote()`** to detect mirrors — use `xrr_is_mirror_npc(id)` /
  `MirrorRegistry::is_mirror`.
- **`XrrMsgType` symmetry across 4 locations:** enum entry (correct section + bump next-free
  comment), writer, reader/dispatch case, Lua handler if any. **Writer field order == reader
  field order**, exactly.
- **`u64` over luabind only via the decimal-string helpers** in `core/xrr_lua_call.h` — never
  `lua_pushnumber((lua_Number)netid)` or a `double netid` param. (sync-uid is u32, so it's safe
  to pass as a Lua number — but netids in any new Lua surface still follow this rule.)
- **No DLL→Lua→DLL round-trips.** Squad enumeration in D may start in Lua, but if it becomes a
  per-frame cost, promote to C++ (`CSE_ALifeOnlineOfflineGroup` registry) — don't have a C++
  caller invoke a Lua function whose only job is to call back into C++.
- **Heavy logic in C++**, Lua only for essentials.
- **Script edits go in the repo** at `xrRazom/gamedata/scripts/` — never edit
  `D:/Games/.../gamedata`. The user runs `build.ps1` (`-SkipBuild` for script-only). **Do not
  run the build yourself. Do not commit before in-game test.**
- **Bump `XRR_PROTOCOL_VERSION`** on any HELLO/wire-shape change so stale installs reject.

---

## Acceptance criteria (whole rework)

- A peer never receives `RELEASE` for an NPC that is merely offline or dead on the host; the
  peer's record persists until the host truly `release()`s the entity.
- A host id recycled after `release()` can never be confused with a live mapping (sync-uid is
  never reused; the peer keys on uid).
- A peer mirrors only the NPCs relevant to **its own** position (no union-bubble extras).
- The peer's engine cannot bring any non-mirror creature online (Stage E guard holds even with
  the Lua NOPs removed).
- Offline NPCs are represented on the peer (squad layer) so OFFLINE is unambiguous.
- No `move_to_dead` / `pending_dead` / `pending_released` / per-spawn `switch_online` pin
  remains; corpses and offline transitions work without them.
- Vanilla/solo behavior is byte-for-byte unchanged (all new paths gated off-session).
- `run_string xrr_probe()` regression check at each stage (counts as expected; native alive=0
  on peer).

---

## Out of scope

- Letting the peer run its **own** a-life simulation/decisions (the model stays
  host-authoritative; the peer is a renderer of host-owned state — brain suppression unchanged).
- Forcing `peer_local_id == host_id` (the equal-id approach was rejected; uid translation stays).
- Item / physics-object / world-object id translation (`xrr_mirror_map`) — those keep host-id
  keying; only **creature/squad** ids move to sync-uid.
- Player proxies / dummies lifecycle (owned by proxy spawn/teardown; not NPC mirrors).
- The temporary probe ships during development only: **delete
  `xrRazom/gamedata/scripts/xrr_probe_npcs.script` and the `xrr_probe_npcs.activate()` call in
  `xrr_callbacks.script` before final.**
```
