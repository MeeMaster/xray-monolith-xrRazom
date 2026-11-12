# Psy phantoms per player

Status: proposed. Nothing is built.

Vanilla spawns a psy phantom when a monster that is fighting the actor comes within 30 m, and only if the
monster's section allows it or the actor stands in a psy-antenna field. The phantom flies at the actor
and psy-hits it on contact. In co-op each player should get their own phantoms: the peer sees the
phantoms aimed at itself, the host sees the ones aimed at the host, and the same vanilla rules decide
both.

Today the peer runs its own spawner, `xrr_peer_phantoms` in `xrr_patch_client.script`, because mirrors
skip `shedule_Update` and vanilla's trigger never fires there. That spawner drops two of vanilla's
conditions ([early_scripts_review.md](../../plans/early_scripts_review.md) row B7):

- **Fighting.** A flagged creature that is idle within 30 m spawns phantoms every 5 s.
- **Antenna.** An unflagged mutant inside the antenna field never spawns one. This is why a peer gets no
  phantoms in Yantar's or Radar's psy fields: the zombies and dogs there have `spawn_phantom` but not
  `can_spawn_phantom`.

It also spawns 15–30 m out along the actor's view cone. Vanilla spawns at the monster's own position.

The fix restores the two conditions in that spawner. Every input is already on the peer, so nothing is
sent and the host does nothing new.

## What vanilla checks

`phantom_manager.monster_on_update` (vanilla, a `local` function registered on `monster_on_update`) runs
every 5 s per monster (`st.__phantom_check`) and spawns when all of these hold:

| # | Condition | Input | Where a peer gets it |
|---|---|---|---|
| 1 | `spawn_phantom` set in the monster's section | `ini_sys` | static; both machines read the same configs (HELLO fingerprint) |
| 2 | `sr_psy_antenna.psy_antenna.global_state == 1`, **or** `can_spawn_phantom = true` in the section | antenna: the local actor's zone membership; flag: `ini_sys` | antenna: the peer's own scheme state; flag: static |
| 3 | `xr_combat_ignore.fighting_with_actor_npcs[npc:id()]` | the monster's enemy callback | not available: mirrors never enter vanilla's combat tables. Replaced by the mirror's current enemy, see below |
| 4 | the monster is within 30 m of `db.actor` | positions | the mirror's position |
| 5 | `dynamic_phantom_count(sec) <= 2` | `phantom_registry`, counted by the phantom binder | per machine: it counts local phantoms |

Then `spawn_dynamic_phantom(sec, npc:position())` calls `level.spawn_item`. The phantom
(`CPhantom`, `ai/phantom/phantom.cpp`) targets `Level().CurrentEntity()` in `net_Spawn` and
`SwitchToState_internal`, so it always flies at the local actor and psy-hits it there.

A psy field does not spawn phantoms by itself. `PsyAntenna:generate_phantoms` is commented out in
`sr_psy_antenna.script`, in base Anomaly and in GAMMA's Horror Overhaul copy. The field only sets
`global_state`, which unlocks condition 2 for every monster with a `spawn_phantom` section.

## Design

### A mirror monster already knows whether it fights this peer

The NPC stream carries each host monster's current enemy:

- **Host.** `extract_monster_state` (`ai/xrr_ai_broadcast.cpp`) writes `GetCurrentEnemy()`'s id into the
  monster's `AI_AIM_TARGET` field. The send loop replaces it with `XRR_AIM_TARGET_SELF` for the peer
  whose avatar it is. The bit is set in every monster entry, so a lost packet cannot leave it stale.
- **Peer.** `mirror/xrr_mirror_apply.cpp` stores it as `CBaseMonster::xrr_enemy_host_id`.
  `CBaseMonster::GetCurrentEnemy` (`base_monster_script.cpp`) resolves it on a mirror through
  `xrr_resolve_aim_target`, where `XRR_AIM_TARGET_SELF` is `Actor()`.

So on a peer, `mirror:get_enemy()` returns the peer's own actor exactly when the host monster's current
enemy is that peer's avatar. That is condition 3, with no message and no host code.

### The peer spawner, corrected

The time event stays where it is, with its 5 s throttle and its `level.iterate_nearest(db.actor:position(),
30, …)` pass. Per object it tests, in this order:

1. A live monster (`IsMonster`). Stalkers leave the test: no stalker section has `spawn_phantom`, and
   vanilla's trigger is `monster_on_update`.
2. Condition 1: the section's `spawn_phantom`. The per-id cache keeps this string, no longer gated on
   `can_spawn_phantom`.
3. Condition 2: `sr_psy_antenna.psy_antenna and sr_psy_antenna.psy_antenna.global_state == 1`, or the
   section's `can_spawn_phantom`.
4. Condition 3: `obj:get_enemy()` is the local actor (same id as `db.actor`).
5. Condition 5: `phantom_manager.dynamic_phantom_count(sec) <= 2`.
6. `phantom_manager.spawn_dynamic_phantom(sec, obj:position())`: vanilla's own call at the monster's
   position. The view-cone offset goes.

The pass still stops at its first spawn, because the phantom count only updates once the new phantom's
binder is constructed (open question 3).

**Condition 3 is stricter than vanilla's.** `fighting_with_actor_npcs` is filled from `enemy_callback`,
an acceptance filter that runs for every enemy candidate the monster weighs. A monster that has accepted
the actor but is attacking something else spawns phantoms in solo. With the current-enemy test it does
not on a peer. The stricter test is the only one that is defined for several players: each player gets
phantoms from the monsters attacking that player, and no monster is counted twice.

**Why condition 2 is the peer's own state.** `global_state` is written by
`action_psy_antenna:zone_enter` / `zone_leave`, from `db.actor_inside_zones`, which `bind_restrictor`'s
`on_enter` / `on_exit` fill for `AC_ID` only. A peer still runs the active `sr_psy_antenna` scheme's
`update` for its own actor
([world_sync_objects.md](../../guides/world_sync_objects.md#restrictors-and-doors), "Peer: never
evaluates a replicated restrictor"). So the peer's `global_state` is vanilla's answer for the peer,
quirks included. A phantom is a hallucination that only its target sees and nothing shared depends on,
so this gives up no authority.

### The host

Nothing changes. Vanilla's `monster_on_update` callback keeps serving the host's actor, and the host
sends nothing about phantoms. Solo runs vanilla's path with no added code.

### Ids: each phantom draws one leased id

`level.spawn_item` sends a spawn with `ID = 0xffff`. On a peer `PerformIDgen(0xffff)` first calls
`xrr_lease_draw` (`core/xrr_id_space.cpp`), so each phantom takes an id from the peer's lease
([alife-objects-ids.md](../../engine/alife-objects-ids.md#ids)). The host reserved that id for this peer,
so no host object can collide with it. The phantom is local:

- Its CSE is `CSE_ALifeCreaturePhantom`. `xrr_is_host_creature_se` and the online bulk
  (`sync/xrr_online_bulk.cpp`) exclude that type, so it never gets a row or a mirror.
- The peer sends nothing about it. `xrr_on_object_net_spawn` on a peer runs only the mirror and zone
  appliers, which find nothing at that id. `CPhantom` is a `CEntity`, not a `CEntityAlive`, so its
  self-hit death never reaches `xrr_on_entity_die` (`entity_alive.cpp`). The hit relays are in
  `CBaseMonster` and `CAI_Stalker` only. Its `GE_CHANGE_VISUAL` goes to the peer's own server.

**The cost.** The id goes back to the peer's local generator when the phantom dies. It does not go back
into the lease pool, which has no return path; only `peer_clear_lease_pool` frees undrawn ids. Fresh
mints draw from the pool first, so each phantom permanently uses one leased id, and the host keeps it
reserved until the peer disconnects. Bound: one spawn per 5 s pass, at most 3 live per section. A
sustained antenna fight therefore draws at most one id per 5 s: a refill (`REFILL_AT` = 256) about every
20 minutes of continuous phantom combat, and under 1 k host ids per hour of it, against roughly 60 k
free. **This is not new.** The current loop draws the same way, and more often, because it over-spawns.
This design states the cost and does not solve it (open question 2).

### Docs in the same commit

- [world_sync_creatures.md](../../guides/world_sync_creatures.md): the "peer's psy phantoms are local and
  unverified" known-gap bullet becomes the mechanism above.
- [mirror-npcs.md](../../engine/mirror-npcs.md): one line at `GetCurrentEnemy` saying the peer's phantom
  spawner reads it.
- [early_scripts_review.md](../../plans/early_scripts_review.md): row B7 closed.

## Third-party phantom mods

- **Demonized More Dangerous Phantoms** wraps `phantom_manager.Phantom.net_destroy` and
  `DynamicPhantom.net_destroy` to psy-hit `db.actor` by distance. The phantom dies on its target's
  machine, so the wrap applies unchanged.
- **Phantoms at low psy health** (`xcv_phantoms`, tuned by "Maybelline's Restore XCV phantoms") is not a
  phantom mod in this sense. It spawns a real a-life squad with `alife_create`, aims it at the actor and
  releases it on contact or on any hit. On a peer the gated create returns nil and the mod exits, so a
  peer gets no hallucinations. **Standing decision: left as is.** The entity needs the host's brain, and
  every step of the mod is keyed on `db.actor`; a per-player version does not translate to co-op.
- **REDone Monster AI** (psysucker, karlik) and **Arrival Anomalies** (`zone_mine_ghost`) call
  `phantom_manager.spawn_phantom` around `db.actor`. Both are disabled in the GAMMA profile and neither
  was triaged here.

## Test plan

Host + 1 peer. Scripted where possible
(`test.ps1` + [tools/xrr_test](../../../tools/xrr_test/README.md): spawn on the host, judge from both logs), by hand for
what needs line of sight. Log line to add on the peer:
`[xrRazom][phantom] npc=<id> sec=<s> antenna=<0|1> count=<n> -> spawn`.

1. **Flag, no antenna.** A `can_spawn_phantom = true` section (`m_controller_psy`, or `psysucker_normal`
   in `m_bloodsucker.ltx`) attacks only the peer, outside any antenna zone. Expect
   phantoms on the peer, none on the host. Swap the target: the inverse.
2. **The B7 over-spawn.** The same flagged creature idle (not fighting) within 30 m of the peer. Expect
   no phantom. Today's loop spawns here.
3. **Antenna active, peer inside.** A Yantar `yantar_psi_radiotion_*` field or Radar's `rad_psy_zone_*`,
   while the field's scheme is still `sr_psy_antenna`. An unflagged mutant (zombie, dog, flesh) fights
   the peer inside the field. Expect phantoms on the peer. Today's loop spawns none here.
4. **Antenna split.** The host inside the field, the peer outside, each fought by an unflagged mutant.
   Expect phantoms on the host only. Then the reverse.
5. **Enemy is someone else.** A flagged creature within 30 m of the peer attacks the host. Expect
   phantoms on the host only.
6. **Cap.** A long fight in the field: never more than 3 live phantoms per section on either machine.
7. **Target and hit.** A peer phantom flies at the peer and psy-hits the peer's actor on contact. The
   host sees nothing of it.
8. **Ids.** Before and after a five-minute fight in the field, compare the peer's `lease pool` refill
   lines with a baseline fight outside the field. Expect `lease pool DRY` never.
9. **Solo.** Test 3 without a session: phantoms exactly as in vanilla, and no `[xrRazom][phantom]` lines.

## Open questions

1. **`AC_ID` on a peer.** Condition 2 relies on the peer's own actor being `AC_ID` (0) in its world, so
   `bind_restrictor.on_enter` fills `db.actor_inside_zones` for it. This was read, not run †. Tests 3
   and 4 settle it, and the Yantar fix depends on it.
2. **Lease ids burned by peer-local transients.** Phantoms are the clearest case of a short-lived local
   entity that uses up a leased id. Returning a freed id to the pool is unsafe in general: an item's id
   can change owner through possession (`host_lease_consume`). It may be safe for classes the host never
   adopts, such as `CSE_ALifeCreaturePhantom`. That is a general lease question, not a phantom one.
3. **One spawn per pass.** Vanilla throttles per monster, so several monsters can each spawn in the same
   5 s. The peer pass spawns once and stops, because `phantom_registry` is only incremented when the new
   phantom's binder is constructed. A pack fight gives a peer fewer phantoms than solo. Lifting it needs
   a per-pass count per section; not planned unless the difference shows in play.
4. **Helmet variant in a field.** The fields choose `@no_helmet` / `@bad_helmet` / `@good_helmet` with
   `{=actor_has_item(...)}`, which a peer never evaluates: it takes the host's section. If so, a peer's
   psy damage in a field follows the host's helmet †. This does not affect phantoms, which read only
   `global_state`. Outside this design.
5. **Stale enemy at range.** The stream sends a distant monster less often. Within the 30 m this
   spawner looks at, entries are frequent, so a stale enemy should cost at most one 5 s pass. Not
   measured †.
