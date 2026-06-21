# NPC lifecycle — how it works (as-built)

> **This is the reference for the *current* peer NPC lifecycle** (host ↔ peer mirror
> creatures: stalkers, monsters, crows). It describes the flow as it actually works
> after Stages A / E / D.1, layered on the vanilla a-life mechanics it rides on.
>
> For the *history* (the staged rework, designs that were built then reverted, probe
> data) see `npc_shadow_registry_progress.md` (staging log) and
> `npc_shadow_registry_brief.md` (original design). For the not-yet-built offline
> role-marker work see `npc_offline_layer_d2_brief.md`. This doc supersedes those for
> "how does it work now". Last updated 2026-06-03.

---

## 0. One-paragraph summary

The host is authoritative. For every creature the host brings **online**, the peer
spawns a **separate mirror entity** keyed by a never-recycled **sync-uid**. The peer's
mirror has no brain (AI suppressed); its position and state are streamed from the host.
The peer's **own a-life** decides when each mirror is locally online or offline **by
distance** (mirrors are unpinned), exactly like a vanilla offline NPC — but the host is
the only thing that **creates** (ALIFE_ENTITY_ONLINE) or **destroys** (ENTITY_RELEASED,
on a *true* release only) a mirror. Death is a corpse, not a release. The peer never
applies AI/anim/jump/ability data to an *offline* mirror — only position.

---

## 1. The substrate: vanilla a-life lifecycle (one engine)

Every alife object (`CSE_ALifeDynamicObject`) is either **offline** (a server entity
only — a record in the global alife graph) or **online** (also has a live client
`CObject`). The switch is distance-driven by the scheduler:

- **`try_switch_online` / `try_switch_offline`** ([alife_dynamic_object.cpp](../src/xrGame/alife_dynamic_object.cpp)):
  run per scheduled object; compare the object's position to the actor's online/offline
  radius (with hysteresis: `online_distance < offline_distance`). `can_switch_online()` /
  `can_switch_offline()` are per-object pins that veto the autonomous switch.
- **online → offline** = `CALifeSwitchManager::remove_online` ([alife_switch_manager.cpp:78](../src/xrGame/alife_switch_manager.cpp#L78)):
  destroys the `CObject`, then **re-reserves the SAME id** (`object->ID = PerformIDgen(object_id)`).
  **The id is preserved across an offline↔online cycle.**
- **id is freed for reuse ONLY on a true `release()`** → `xrServer::entity_Destroy` → `vfFreeID`
  ([xrServer.cpp:872](../src/xrGame/xrServer.cpp#L872)). Corpse cleanup, scripted despawn,
  squad-member removal, GE_DESTROY all funnel through `CALifeSimulatorBase::release`
  ([alife_simulator_base.cpp:270](../src/xrGame/alife_simulator_base.cpp#L270)).
- **Death** = a corpse; the dead creature CSE keeps its id until corpse cleanup `release()`s it.
- **Level change** = offline (keeps id; the alife graph is global).
- Offline creatures are usually packed into **squad groups** (`CSE_ALifeOnlineOfflineGroup`),
  not individual CSEs; squads move on the graph via the offline sim.

---

## 2. Two engines, two id spaces

Host and peer are **independent engines** running **independent new games** off the
**same all.spawn graph**. Consequences:

- **Static all.spawn objects share ids** host↔peer (Sidorovich, the helicopter) — loaded
  deterministically, same slot, same id.
- **Dynamic (runtime-spawned) creatures do NOT** — each engine mints its own. The peer's
  own dynamic simulation is **disabled** (`xrr_patch_client`: stop_respawns, smart-terrains
  off, sim_board NOP), so dynamic squads exist only on the host.
- Because dynamic ids diverge, a host id is meaningless in the peer's id space → we need a
  stable cross-machine identity (§3) and a translation map (§4).

---

## 3. Identity: sync-uid

The recyclable host server id can't be the wire key (the host may free + reuse it under a
peer that still maps it → "random missing/extra NPC"). So the host mints a **monotonic,
never-recycled `u32` sync-uid** per tracked creature (`xrr_sync_uid.h`, impl in
`xrr_mirror_registry.cpp`):

- `xrr_uid_for_host_id(host_id)` — mint/return the stable uid.
- `xrr_host_id_for_uid(uid)` — host-side reverse.
- Released on true teardown only (`xrr_release_uid_for_host_id`); reset on level/session.

**Wire rule:** **creature** ids (stalker/monster/crow) → **sync-uid**. **Item / physics /
world-object** ids keep the host-id `xrr_mirror_map` translation (unchanged). Telekinesis
and grenades carry both (monster/thrower = uid; grabbed/thrown object = item-map).

---

## 4. The mirror model (peer side)

For each host-online creature the peer spawns a **separate local mirror entity**
(`CAI_Stalker` / `CBaseMonster` / `CAI_Crow`), tracked in `MirrorRegistry`:

- **Primary key:** `sync-uid ↔ peer-local client_id` (`m_uid_to_client` / `m_client_to_uid`),
  persists through death. A legacy `host_id ↔ client_id` map is kept for the un-migrated
  surface (corpse/trade/PDA — the deferred "grind").
- **AI is suppressed**: `xrr_is_mirror_npc(id)` cuts `UpdateCL` / `shedule_Update`, so the
  mirror runs no brain. Its movement/animation come from the wire.
- **Player-dummy proxies** (the remote players' avatars) are also mirrors but are a special
  case: they stay **pinned online** (lifecycle = proxy teardown, never distance) and are
  invulnerable. Everything below about "unpinned, distance-managed" is **NPC mirrors only**.
- Mirrors spawn `flCanSave=FALSE` (never serialized → autosave/reload resurrects none).

---

## 5. Stage E — peer engine guard (the hard invariant)

On a peer, the engine itself refuses to bring the peer's **own native** creatures/squads
online. `bool xrr_peer_blocks_online(id)` ([xrr_mirror_registry.cpp](../src/xrGame/xrRazom/mirror/xrr_mirror_registry.cpp))
returns true when `session active && !host && !is_mirror(id) && !is_player_dummy(id)`, and
is injected before `switch_online` in both `CSE_ALifeDynamicObject::try_switch_online`
([alife_dynamic_object.cpp](../src/xrGame/alife_dynamic_object.cpp), gated by
`cast_creature_abstract()` + excluding the local actor) and
`CSE_ALifeOnlineOfflineGroup::try_switch_online` ([alife_online_offline_group.cpp](../src/xrGame/alife_online_offline_group.cpp)).
→ Only host-driven mirrors (which it clears) and the peer's own items/physics objects come
online on the peer; native creatures stay offline. No-op on host / solo (vanilla unchanged).

---

## 6. The peer-autonomous lifecycle (D.1) — the core flow

NPC mirrors are **unpinned**: the peer's own a-life manages each mirror's local online/offline
by distance, on top of the §1 substrate. The host only bounds **existence**.

```
HOST event                         WIRE                       PEER reaction
─────────────────────────────────  ─────────────────────────  ───────────────────────────────────
NPC comes online (near any player) ALIFE_ENTITY_ONLINE         spawn mirror UNPINNED; force-online
  (net_Spawn → xrr_on_object_       (host_id + sync-uid +       once (immediate visibility + setup);
   net_spawn)                        section/pos/state)          then the peer's engine owns it.
                                                                If uid already mapped → no-op.

per tick, per-peer view LOD        ALIFE_NPC_STATE_BULK        ONLINE mirror  → apply full state
  (xrr_ai_broadcast on_host_tick)   (sync-uid + pos + AI)       OFFLINE mirror → write POSITION only
                                                                to the CSE (§7). net_Find is the tag.

NPC goes offline (left EVERY        (nothing — prune_entity     peer's own engine has already
  player's bubble)                   stops the stream)           offlined the mirror by distance;
  (remove_online →                                               the CSE is KEPT, repositioned by the
   xrr_on_alife_npc_offline)                                     trickle of LOD position above.

NPC dies                           NPC_DIED                     ONLINE  → Die() → ragdoll corpse
  (Die → xrr_on_entity_die)         (host_id + sync-uid)         OFFLINE → set_health(0) on the CSE
                                                                 (so it onlines DEAD, never resurrects)

NPC truly released                 ENTITY_RELEASED             remove_by_uid + GE_DESTROY the mirror,
  (corpse cleanup / scripted        (host_id + sync-uid)         drop the record. The ONLY teardown.
   despawn → CALifeSimulatorBase
   ::release → xrr_on_alife_
   entity_release, creatures only)
```

Key points:

- **The peer keeps the mirror CSE across its own local, distance-driven offline** (a far
  mirror's `CObject` is destroyed, the CSE stays). It is fully torn down by `ENTITY_RELEASED`
  (true release) or `ENTITY_OFFLINE` (the host's a-life offlined it).
- **Offline is host-authoritative (proto 17+).** When the host's a-life offlines an NPC it
  sends `ENTITY_OFFLINE` (ungated, so it reaches a peer mid-rejoin) and every peer drops the
  mirror. The original model sent *nothing*, assuming the host offlines only once *every*
  player's proxy is far — so each peer's own engine had already offlined its mirror. That
  assumption breaks on save-load / level-transition: the a-life reconciliation offlines
  entities *inside* the shared bubble (host + peer standing on them), stranding a frozen,
  unkillable orphan; the explicit message fixes it. The host keeps the uid, so a re-online
  re-mirrors. (Multi-peer caveat: an NPC online via peer B but far from peer A → see §10.)
- **`ENTITY_RELEASED` means a genuine release** (corpse cleanup, scripted despawn, proxy
  teardown, psy-dog phantom self-destruct) — **never** death (that's `NPC_DIED`, keeps the
  corpse). Distinct from `ENTITY_OFFLINE`: release frees the uid, offline keeps it.
- **Re-online re-mirrors from the host**: when a player nears the offline NPC again, the host's
  per-player bubble onlines it and sends `ALIFE_ENTITY_ONLINE`, spawning a fresh mirror (the
  prior one was torn down by `ENTITY_OFFLINE`). The full state stream resumes once `net_Find`
  resolves.

---

## 7. The online/offline data-separation invariant

**`net_Find(client_id)` is the universal online/offline tag.** Every peer apply path checks
it and applies *only* what is valid for that tier:

| What the host sends | OFFLINE mirror (`net_Find` null) | ONLINE mirror |
|---|---|---|
| `ALIFE_NPC_STATE_BULK` | **position only** → CSE `o_Position` | full pos + yaw + health + flags + weapon state |
| `NPC_SHOTS`, `STALKER_PLANNER_EDGE`, `ALIFE_NPC_SCRIPT_ANIM` | skip | apply |
| `MONSTER_CONTROL_EDGE` (jump / rot-jump / psy / threaten) | skip | replay on the mirror's vanilla CControl* |
| `MONSTER_ABILITY_EFFECT` | applies to the **actor**; monster used only for null-guarded cosmetics | same |
| `ALIFE_NPC_WEAPON_CHANGE`, `ALIFE_NPC_INVENTORY` | **deferred**, replayed on online | apply |
| `GRENADE_THROW`, `TELE_GRAB` | skip | apply |
| `NPC_DIED` | mark CSE health 0 (no Die-anim) | `Die()` |

So an offline mirror **never** receives AI / animation / jump / ability data — only its
position is kept fresh so the peer's engine onlines it at the right place. Writing position
to the offline CSE is what closes the "NPC walked toward me while its mirror was offline →
invisible" gap.

---

## 8. Host-driven mutant control coms (and the crash class they cause)

Mutant jumps and special attacks are driven on the mirror by **`MONSTER_CONTROL_EDGE`**:
the host detects the edge (BEGIN from the per-tick broadcast; GROUND/END from the vanilla
control chokepoints) and the peer replays it by driving the mirror's own `CControlJump` /
`CControlRotationJump` / `CControllerPsyHit` / `CControlThreaten`, so the engine's
`eventAnimationEnd` plumbing runs the animation.

**Hazard:** the engine's control coms assume *they* own the animation capture for their
whole lifecycle. On a mirror the lifecycle is **wire-driven**, so a host **END → `stop()` /
`deactivate()` releases the capture**, and a queued engine `eventAnimationEnd` can then
re-enter an anim-write on a com that no longer owns the channel → `m_man->data(this,
eControlAnimation)` returns **null**, the release build strips the `VERIFY`, and the next
write faults (`0xC0000005` near-null). Guarded with `if (!ctrl_data) return;` at every
event-reachable anim-write site in the externally-terminated family:

- `CControlJump::select_next_anim_state` ([control_jump.cpp:273](../src/xrGame/ai/Monsters/control_jump.cpp#L273))
- `CControlRotationJump::on_event` ([control_rotation_jump.cpp:137](../src/xrGame/ai/Monsters/control_rotation_jump.cpp#L137))
- `CControllerPsyHit::play_anim` ([controller_psy_hit.cpp:243](../src/xrGame/ai/monsters/controller/controller_psy_hit.cpp#L243))

(`CControlThreaten` is safe — its anim writes are activate-time post-capture; its `on_event`
only calls `notify_end()`.) Guards are no-ops on the host (capture always held).

---

## 9. Concrete end-to-end trace (single-peer)

1. A bandit squad onlines near the host. Host `net_Spawn` → `ALIFE_ENTITY_ONLINE(uid=42)` to
   the peer. Peer spawns mirror #42 unpinned, force-onlines it, applies the setup snapshot.
2. Peer is far → its engine `try_switch_offline`s mirror #42 (CObject gone, CSE kept). The
   host's LOD still trickles position → peer writes it to the offline CSE (§7).
3. The bandit walks toward the peer. The trickle keeps the CSE position current; when it
   enters the peer's online radius, the engine onlines mirror #42 at the right spot. Full
   state resumes. The bandit is visible, correctly placed.
4. The host kills it. `NPC_DIED(uid=42)`. Mirror #42 is online (peer near) → `Die()` → a
   lootable ragdoll corpse. (If the peer had been far, the CSE health is zeroed so it onlines
   as a corpse — except the *ragdoll* only forms from a live `Die()`; see §10.)
5. Minutes later the host's corpse cleanup `release()`s it → `ENTITY_RELEASED(uid=42)` →
   peer GE_DESTROYs mirror #42, drops the record, frees the uid.

---

## 10. Known gaps / deferred (current)

- **Offline-death corpse not visible:** if the host kills an NPC while the peer's mirror is
  *offline*, only the CSE health is flagged; the engine builds the ragdoll from the `Die()`
  *event*, so no visible corpse appears on later approach. Deferred to the offline-map work
  (`npc_offline_layer_d2_brief.md`); not band-aided.
- **Re-online stale state:** a mirror that engine-offlines then re-onlines gets no fresh full
  snapshot (the host's per-peer baseline is unchanged across the peer's *local* offline), so
  weapon-slot / stance / invuln re-sync only on the next host change or the ~2 s heartbeat →
  brief wrong stance on re-approach. Proper fix = host-side per-peer online tracking (the
  residual "Stage B").
- **Multi-peer stale position:** `xrr_nearest_actor_distance` on a peer is its *own* actor
  only, so an NPC online via peer B but far from peer A can drift while A's mirror is offline.
  Also Stage B territory.
- **Offline-far role/faction markers** (medic/trader/warfare): not shown for offline NPCs.
  The host only shows them after first online anyway; the minimal fix is to relax the peer's
  `apply_add_local` `net_Find` gate so the marker anchors to the kept offline mirror CSE —
  see `npc_offline_layer_d2_brief.md`.
- **The "grind":** corpse/container, trade, PDA role/faction, world-item, and the Lua
  `XrrMirrors():ClientId(host_id)` bindings still key on host-id; the legacy dual-map +
  dead-table stay until that surface migrates to sync-uid.

---

## 11. Message reference (lifecycle channels)

| Msg | Dir | Meaning |
|---|---|---|
| `ALIFE_ONLINE_BULK` | host→joining peer | join snapshot of all online creatures (uid-keyed) |
| `ALIFE_ENTITY_ONLINE` | host→peers | a creature is online on the host → mirror exists |
| `ENTITY_RELEASED` | host→peers | a creature was **truly released** → tear down the mirror (only teardown) |
| `NPC_DIED` | host→peers | death → corpse (Die / health-0); not a release |
| `ALIFE_NPC_STATE_BULK` | host→peer (per-peer LOD) | per-tick pos + AI delta (offline → pos only) |
| `NPC_SHOTS` / `STALKER_PLANNER_EDGE` / `ALIFE_NPC_SCRIPT_ANIM` | host→peers | fire / torso-anim / script-anim+props |
| `MONSTER_CONTROL_EDGE` / `MONSTER_ABILITY_EFFECT` | host→peer(s) | mutant jump/control edges / ability effects |
| `ALIFE_NPC_WEAPON_CHANGE` / `ALIFE_NPC_INVENTORY` | host→peers | weapon swap / inventory snapshot (deferred if offline) |
| `PEER_NPC_KILLED` / `PEER_NPC_HIT` / `NPC_HIT_PEER` | peer↔host | peer-side damage attribution |

Enum + next-free slot are canonical in [xrr_net_rpc.h](../src/xrGame/xrRazom/net/xrr_net_rpc.h).

---

## 12. Pointers

- History / staging: `npc_shadow_registry_progress.md`, `npc_shadow_registry_brief.md`
- Offline role markers (next): `npc_offline_layer_d2_brief.md`
- Crash family (null ctrl_data): memory `investigation_peer_crashes_0530.md`
- Engine rules: memory `engine_online_release_ge_destroy.md`, `engine_async_destroy_reselection.md`,
  `mirror_ai_suppression.md`, `feedback_alife_objects_const.md`
