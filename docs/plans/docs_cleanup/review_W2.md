# Review: package W2 (phase 4)

Independent read of the W2 diff (`docs/guides/world_sync_creatures.md`, `docs/engine/actor-avatar-npc.md`,
`docs/designs/world/xrr_squad_rows.md`, `tools/xrr_test/tests/squad_rows.lua`, the seven code comments) against
the code. Paths are under `src/xrGame/` unless stated.

**Verdict:** the rewrite is accurate almost everywhere; two errors (one wrong user list, one wrong ordering
on the offline edge), the rest nits. All seven fixed code comments are correct. Every new anchor resolves.
No ledger decision or open item vanished without a plausible hand-off.

Counts: **error 2, loss 1, nit 10.**

## Findings

### 1. error, CONFIRMED: `resolve_obj` users list names physics, misses the grenade throw

Guide, MirrorRegistry, after the predicate table: "every handler that *drives* a mirror (state bulk, corpse
pose, weapon, monster ability, NPC hit, trade, physics) uses it".

Code: the `resolve_obj` callers are `mirror/xrr_mirror_apply.cpp:497` (state bulk), `mirror/xrr_mirror_weapon.cpp`
(2), `net/xrr_rpc_monster_ability.cpp` (9), `net/xrr_rpc_npc_hit.cpp:319` (the attacker), `sync/xrr_corpse_sync.cpp`
(`mirror_corpse_at`), `sync/xrr_trade_sync.cpp:124`, and `net/xrr_rpc_alife.cpp:292` (`GRENADE_THROW`, the
thrower). Physics does **not** use it: `sync/xrr_physics_sync.cpp:153` `resolve_object` is
`xrr_resolve_host_id`, a bare `net_Find`, and it drives objects (so it is not a "read-only resolver" either).

Fix: "(state bulk, corpse pose, weapon, monster ability, the attacker of a relayed NPC hit, trade, grenade
throw) uses it". If physics should be mentioned at all: "Physics sync resolves with a bare `net_Find`
(`xrr_resolve_host_id`): its targets are not only creatures."

### 2. error, CONFIRMED: a corpse's `ENTITY_OFFLINE` returns before the queued online is dropped

Guide, The edges, Offline row: "A queued online for the id is dropped (an avatar's is kept: the host keeps the
avatar entity). A corpse returns before the switch". And Before the online: "**Offline:** the same, but keeps an
avatar's entry."

Code, `xrr_offline_mirror` (`net/xrr_rpc_alife.cpp:64`): `xrr_release_bolts_of(id)` → **if
`xrr_host_creature_at(id) && !xrr_live_host_creature_at(id)` return** → `cancel_pending_arm`,
`drop_pending_setup`, `queued_spawn_released(host_id, false)` → `forget_attachments` → `switch_offline` →
`can_switch_online(false)`. So a held dead record returns before the queue drop and the setup drop, not only
before the switch: its queued online survives the offline (and it never goes offline here). Only its bolts are
released.

Fix (Offline row): "`ENTITY_OFFLINE` (`xrr_offline_mirror`, `net/xrr_rpc_alife.cpp`): the holder's bolts are
released; a held corpse stops there (a dead creature never offlines by distance, and forcing it lets
`redundant()` release a body the host keeps). Otherwise the pending setup and the queued online for the id are
dropped (an avatar's is kept: the host keeps the avatar entity), then the engine's own `switch_offline`. The
record and every id stay, pinned and frozen." Before the online: "**Offline:** the same, but keeps an avatar's
entry, and a held corpse's."

### 3. loss (minor), CONFIRMED: the host-actor id-0 defect is stated away

Guide, Records, not rows: "Its id on the wire is never 0, which is every receiver's own actor".

Code: `bulk_add_host_actor` (`player/xrr_peer_proxy.cpp:247-248`) sends `wire_id = minted ? minted : a->ID()`, so
a failed `host_actor_wire_id` mint sends 0; every peer's `claim_host_id(0)` is refused (`xrr_release_squatter` →
`xrr_is_own_actor_or_item`) and the host's avatar is dropped on that peer. closeout_W2 (e) row 2 logs it as a code
issue, but the guide states the opposite as fact and Known gaps does not carry it.

Fix: "Its id on the wire is meant never to be 0 …" plus a Known gaps line: "**A failed host-actor mint** (the
host generator within `HOST_ID_RESERVE` of exhaustion) sends id 0; every peer refuses it and draws no host
avatar for that join."

### 4. nit, CONFIRMED: avatar registration is dropped inside `teardown_registered`

Guide, The edges, "The release is the invalidation edge": "`xrr_teardown_mirror` forgets … drops its queued online
…, drops an avatar's registration, then `MirrorRegistry::teardown_registered`: the pending setup, the per-id state,
and `xrr_release_entity`."

Code: `xrr_teardown_mirror` only logs for an avatar; `teardown_registered` (`mirror/xrr_mirror_registry.cpp:161`)
cancels a pending arm, then for an avatar calls `release_player_dummy` *instead of* `remove(id)`, then
`drop_pending_setup` and `xrr_release_entity`.

Fix: "… drops its queued online (…, avatars included), then `MirrorRegistry::teardown_registered`: an avatar's
registration (`release_player_dummy`) or the mirror's per-id state, the pending setup, and `xrr_release_entity`."

### 5. nit, CONFIRMED: which function resets a dropped member's `m_group_id`

Guide, Squads, Link, not register: "`xrr_peer_unlink_members` resets a dropped member's `m_group_id`."

Code (`alife_online_offline_group.cpp:186-223`): `xrr_peer_link_members` itself resets `m_group_id` of a member
it linked before and the new list drops; `xrr_peer_unlink_members` resets every linked member and clears the
list (called first in `refresh` and in `discard`).

Fix: "… and sets `m_group_id`, resetting it on a member the new list drops; `xrr_peer_unlink_members` resets
every linked member and empties the list."

### 6. nit, CONFIRMED: `se:kill()` is not in `alife_monster_abstract.cpp`

Guide, The engine facts squads rest on: "A member's `on_unregister` and `se:kill()` call
`groups().object(m_group_id).unregister_member(ID)` (`alife_monster_abstract.cpp`)".

Code: `on_unregister` is `alife_monster_abstract.cpp:51`; `kill` is `CSE_ALifeMonsterAbstract::kill`,
`xrServerEntities/xrServer_Objects_ALife_Monsters.cpp:1404`.

Fix: "(`alife_monster_abstract.cpp`, and `CSE_ALifeMonsterAbstract::kill` in
`xrServerEntities/xrServer_Objects_ALife_Monsters.cpp`)".

### 7. nit, CONFIRMED: `STATIC_RELEASED` for squads is not "only if an entry was sent"

Guide, Squads, Host: "`STATIC_RELEASED` is voiced for a released squad only if an entry was ever sent for it".

Code, `xrr_on_alife_entity_release` (`sync/xrr_alife_send.cpp`): voiced when `m_tSpawnID != -1 ||
xrr_is_static_world_seed_se(se) || offline_root || held_squad`, with `offline_root` excluding squads. A squad with
a spawn id (all.spawn) is voiced regardless.

Fix: "A released squad with no spawn id voices `STATIC_RELEASED` only if an entry was ever sent for it …".

### 8. nit, CONFIRMED: when a beacon is released for being off-level

Guide, SQUAD_REGISTRY, Peer, Anchor: "A beacon off this level is released unless it is warfare or
task-referenced."

Code, `update_beacon_position` (`sync/xrr_squad_sync.cpp:569`): released when the squad's new vertex is on a
different level from the beacon's current vertex (`level_id_of(se->m_tGraphID) != level_id_of(e.gvid)`), not
when it is off the viewer's level; `render` separately hides off-level marks.

Fix: "A beacon whose squad moves to another level is released, unless it is warfare or task-referenced (those
follow cross-level)."

### 9. nit, CONFIRMED: the helicopter marks only a mirror heli, and also calls `SetInitiator`

Engine doc, grenade latch: "`HelicopterWeapon.cpp` marks directly through `xrr_mark_remote_initiator`."

Code (`HelicopterWeapon.cpp:327-330`): `SetInitiator(this->ID())`, then `xrr_mark_remote_initiator()` only when
`xrr_is_mirror_heli(ID())`: a heli is no creature, so the predicate in `SetInitiator` never latches it.

Fix: "`HelicopterWeapon.cpp` sets its own id and marks the rocket through `xrr_mark_remote_initiator` when the
heli is a mirror (`xrr_is_mirror_heli`), which the creature predicates do not cover."

### 10. nit, CONFIRMED: `PEER_NPC_KILLED`'s killer fallback

Guide, MirrorRegistry, PEER_NPC_KILLED bullet: "otherwise it kills the creature with the sender's avatar as the
killer."

Code (`net/xrr_rpc_alife.cpp:333-344`): the sender's avatar, else `Level().CurrentControlEntity()` (the host's
actor) when the avatar is not registered or not found. Optional: "… the sender's avatar as the killer (the
host's actor when the avatar does not resolve)."

### 11. nit, CONFIRMED: the teardown re-add is Release-silent only

Guide, Squads, At the end of the peer's world: "`unregister_member`'s re-adds of members already registered are
dropped by `CSSafeMapIterator::add`".

Code: `CALifeScheduleRegistry::add` (`alife_schedule_registry.cpp:25`) calls `inherited::add(id, schedulable)` with
the default `no_assert = false` (`safe_map_iterator.h:43`); `CSSafeMapIterator::add` (`safe_map_iterator_inline.h:38`)
returns on a duplicate, but under `#ifdef DEBUG` first `THROW2(no_assert, …)` — the same shape as the `remove`
fact the guide flags as Debug-only. Fix: "… are dropped by `CSSafeMapIterator::add` in Release (a Debug build
throws there, as for the offline release below)."

### 12. nit, CONFIRMED: the scope-B doc lists a decision as an open defect

`xrr_squad_rows.md`, Open after scope A: "The host does not re-check the cap, so two peers recruiting at the same
moment can exceed it."

Ledger `xrr_squad_rows.md` §3 decision 9 records it as deliberate (story recruit dialogs omit the cap; the peer's
`CompanionKnownCount` already counts the host's offline companions), routed to package N. The race itself is
real, so the bullet can stay; add the why so nobody "fixes" the deliberate part: "The host does not re-check the
cap (deliberate: story recruit dialogs omit it), so two peers …".

### 13. nit (hand-off check), CONFIRMED: inbound links to the deleted sources are still live in the tree

`docs/README.md` (lines ≈30, 36, 50, 74, 80, 84, 121), `docs/gamma/SUPPORT_STATUS.md:104`,
`docs/designs/architecture/xrr_gns_lane_separation.md:13`, `docs/designs/ids/xrr_mirror_spawn_cse_blob.md:4`,
`docs/designs/architecture/xrr_world_connect_spawn_plan.md:4047`. All are proposed in closeout_W2 (b)/(c) for the
governing session; listed here so the commit does not land with them dangling.

## Checked and correct (no finding)

- **Before the online / `NPC_DIED`** (`net/xrr_rpc_alife.cpp:177-267`): no host creature record →
  `queued_spawn_died`; else `on_mirror_died` first; an object offlined this frame is treated as absent (`m_bOnline`
  check); with no object: `mark_pending_setup_dead`, teleport only when the record is offline and the vertex is on
  this level, then `queued_spawn_moved`, then `set_health(0)`; `reonline_mirror` pushes no setup for a dead record.
  Killer id 0 refused. All as written.
- **`claim_host_id`** (`mirror/xrr_mirror_spawn.cpp:390`): `holds_entity` (section, plus owner netid for an avatar
  with `owner_netid != 0`), stale teardown with `mirror stale teardown`, `xrr_claim_host_id` Wait → Retry, Refused →
  `mirror claim refused`; refusals in `xrr_release_squatter` are own actor/item, host creature, avatar. Retry 5 s
  (`MIRROR_CLAIM_RETRY_MS`), stamped past the precache gate, `mirror claim gave up … entry dropped`.
- **`register_mirror`** order (claim → `create_mirror_cse` → script anim → `can_switch_online(false)` →
  `peer_member_registered`); avatars in the drain; avatars skip the budget; `enqueue_spawn` erases same-id entries.
- **`apply_creature_rows` / `refresh_from_rows` / `adopt_row`**: same-creature test, pins before
  `xrr_host_row_register`, child reconcile, dead row → `on_mirror_died`, fallback to the create path.
- **Drain**: precache gate, 4-per-tick budget, already-online re-online costs nothing, slots wait 5 s then onlines,
  `reonline_mirror` order (level check, `teleport_object`, yaw, `switch_online`, `can_switch_offline(false)`, no
  corpse setup).
- **Predicate table**: every definition matches `mirror/xrr_mirror_registry.cpp:352-415`; the avatar CSE is
  `CSE_ALifeCreatureActor` (`object_factory_register.cpp:260`).
- **Shadow set**: `xrr_create_task_shadow` RAII arm, `xrr_task_shadow_on_added` from `register_object` right after
  `objects().add`, forget from `xrr_on_alife_entity_release`, cleared by `xrr_peer_world_end`; `host_owns` and
  `xrr_is_host_squad_se` both exclude shadows.
- **`PEER_NPC_KILLED`** senders (`xrr_on_entity_die`, `xrr_on_crow_die` with its own `on_mirror_died`), host
  refusals (id 0, no object, not alive-class, dead, invulnerable); `xrr_handle_peer_npc_hit` refuses target 0.
- **Host-actor stand-in**: minted from `host_mint_possession_id`, cached, dropped (never freed) at alife load and
  session end, log lines (prefixed `[xrRazom][idspace][w5]`).
- **Squads**: seam's five calls and its mutex/peer gate; flush rules (sent-online set, superset); join bulk
  online-only; peer `apply` level check; create order pin → claim → link → register → follow → `m_bOnline`; park
  newest-per-id, 5 s; refresh order; section-change release; `follow_commander` without `graph().update`; engine
  gates; Lua `update`/no-op list/`on_register`/`on_unregister` field; `_G.alife_release` refusal; `squadrows::clear`
  call sites (peer world begin, `xrr_world_seed_clear`).
- **Squad engine facts**: `register_member`, `STATE_Read` null insert, destructor, `on_before_register`, `update()`
  / `bfActive`, `switch_online` via `add_online`, `CSSafeMapIterator::remove` Debug `THROW2`.
- **SQUAD_REGISTRY**: 2 s pass, chunk `n/64+1` ≥ 256, `classify_squad` rules, UPSERT/MOVE/REMOVE wire, 10 m MOVE,
  re-check before REMOVE, catch-up vs `JOIN_SQUAD_REGISTRY`, `apply_*`, `commander_mirror_here`, beacon pins,
  12 s task grace, `anchor_for_host_id`, `invalidate_local_anchors` from `net/xrr_rpc_join.cpp`, `clear()`,
  `HostIdIsSquad` / `IsTrackedSquad` Lua users, PDA-3 `factions_enemy_of(my_comm, fac)`.
- **Engine-doc site table**: every listed site uses the stated predicate (grepped all engine calls of
  `xrr_peer_world`, `xrr_peer_world_live`, the remote-authored family and `xrr_is_npc_mirror`); grenade latch
  (`Explosive.cpp:414, 770, 871-882`, `net_Relcase`), callers of `SetInitiator`, `xrr_send_grenade_throw` host-only;
  `CAI_Stalker::Die` returns after `SetSlotsUseful(false)` (`ai_stalker.cpp:636`); binder/`CCustomMonster`
  gates both live-only.
- **Code comments**: all seven read correctly against the code they sit on (`CEntityAlive::Die`'s `_or_corpse` is
  needed because liveness reads dead inside `XrrHostDeathScope`; `queued_spawn_released` is the only one taking
  avatars; `adopt_row`, `refresh_from_rows` and `register_mirror` all clear `can_switch_online`).
- **Anchors**: `#which-predicate-a-site-asks`, `#mirror-npcs`, `#before-the-online`, `#decisions-that-stand`,
  `#mirrorregistry`, `#at-dispatch-in-stream-order`, `#squads`, `coop_ui.md#squad-and-stash-marks`,
  `world_sync_objects.md#the-claim`, and every inbound `world_sync_creatures.md#…` link from other docs resolve.
- **Ledger coverage**: every "Decisions worth keeping" and open item of the seven ledgers is in the guide, the
  engine doc, the scope-B doc, or routed in closeout_W2 (d)/(e)/(f) (item_sync bake rule, coop_ui render policy,
  companions to N, `alife-objects-ids` lease mints to E, world_sync_objects silent evictions to W1).
