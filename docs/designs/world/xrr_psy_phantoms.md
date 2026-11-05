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
- **Antenna.** An unflagged mutant inside the antenna field never spawns one.

It also spawns 15–30 m out along the actor's view cone. Vanilla spawns at the monster's own position.

The fix is not a one-line port of the missing conditions. On a peer, mirrors never enter vanilla's
combat tables ([npc_mirror_sync.md](../../guides/npc_mirror_sync.md)), so the peer cannot tell which
monster is fighting it. The host knows that.

## What vanilla checks

`phantom_manager.monster_on_update` (vanilla, a `local` function registered on `monster_on_update`) runs
every 5 s per monster (`st.__phantom_check`) and spawns when all of these hold:

| # | Condition | Input | Whose fact |
|---|---|---|---|
| 1 | `spawn_phantom` set in the monster's section | `ini_sys` | static; both machines read the same configs (HELLO fingerprint) |
| 2 | `sr_psy_antenna.psy_antenna.global_state == 1`, **or** `can_spawn_phantom = true` in the section | antenna: the local actor's zone membership; flag: `ini_sys` | antenna: **per player**; flag: static |
| 3 | `xr_combat_ignore.fighting_with_actor_npcs[npc:id()]` | the monster's enemy callback | the **host's** AI |
| 4 | the monster is within 30 m of `db.actor` | positions | the host has both |
| 5 | `dynamic_phantom_count(sec) <= 2` | `phantom_registry`, counted by the phantom binder | **per machine**: it counts local phantoms |

Then `spawn_dynamic_phantom(sec, npc:position())` calls `level.spawn_item`. The phantom
(`CPhantom`, `ai/phantom/phantom.cpp`) targets `Level().CurrentEntity()` in `SwitchToState_internal`, so it
always flies at the local actor and psy-hits it there.

Conditions 2 and 5 are the actor's own state, and only the machine that owns that actor has it. Condition
3 exists only on the host. So the decision is split by who holds each fact. It is not all on the host.

## Design

### Host: one more `monster_on_update` callback, for avatars

`xrr_patch_common.script` registers a second `monster_on_update` callback, inside the
`if process and process.enemy_callback then` block that owns `fighting_players`, so the table needs no
export. The vanilla callback is `local` and cannot be wrapped; it keeps running unchanged for the host's
actor. The new callback:

1. Returns at once when `XrrPeerCount == 0` or the monster is dead. It only reads; it allocates nothing
   on the hot path.
2. Throttles per monster on its own key (`st.__xrr_phantom_check`, 5 s), never vanilla's
   `__phantom_check`, so vanilla's cadence for the host actor does not change.
3. Checks conditions 1, 3 and 4 for the avatar the monster fights:
   - **1.** The section has `spawn_phantom`.
   - **3.** `fighting_players[npc:id()]` is an avatar id that passes `XrrPlayers():IsPlayerDummy`, the
     same test `is_enemy_fighting_actor` makes. That table is the avatar analogue of
     `fighting_with_actor_npcs`: it is filled from the same `enemy_callback`, and cleared on a false
     result, at death and at unregister.
   - **4.** The avatar is alive and within 30 m (`distance_to_sqr <= 900`) of the monster.
4. Sends one cue to that avatar's peer: `xrr_script_event.send("xrr:phantom_cue",
   XrrPlayers():PlayerDummyPeerNetid(avatar_id), tostring(npc:id()))`.

The host does not test condition 2 or 5. The cue means "this monster is fighting you within 30 m and has
a phantom section". It does not mean "spawn now".

`enemy_callback` is an acceptance filter: it runs for every enemy candidate the monster weighs, not only
the one it attacks. So a `fighting_players` entry is the last avatar accepted, not necessarily the current
target. Vanilla's `fighting_with_actor_npcs` is just as loose for the actor, so this is vanilla's meaning
(open question 4 covers two peers). The host actor stays in vanilla's own table, so a monster that fights
the host and is cued for a peer is handled on both machines independently, as vanilla would per player.

### Peer: the rest of vanilla's test, then vanilla's spawn

The handler (`xrr_script_event.register("xrr:phantom_cue", …)` in `xrr_patch_client.script`, where the
old loop was) does what vanilla's callback does after condition 4:

1. Accepts only `sender == "host"`.
2. Resolves the monster: `level.object_by_id(id)`. Ids are the host's on both machines. A missing or dead
   mirror means skip.
3. Condition 2: `sr_psy_antenna.psy_antenna and sr_psy_antenna.psy_antenna.global_state == 1`, or the
   section's `can_spawn_phantom`.
4. Condition 5: `phantom_manager.dynamic_phantom_count(sec) <= 2`.
5. `phantom_manager.spawn_dynamic_phantom(sec, mirror:position())`, which is vanilla's own call at the
   monster's position. The view-cone offset goes.

The phantom targets the peer's own actor through `Level().CurrentEntity()`. Nothing else is needed for
"aimed at itself".

**Why condition 2 runs on the peer.** `global_state` is written by `action_psy_antenna:zone_enter` /
`zone_leave`, from `db.actor_inside_zones`, which `bind_restrictor`'s `on_enter` / `on_exit` fill for
`AC_ID` only. A peer still runs the active `sr_psy_antenna` scheme's `update` for its own actor
([world_sync_objects.md](../../guides/world_sync_objects.md#restrictors-and-doors), "Peer: never
evaluates a replicated restrictor"). So the peer's `global_state` is vanilla's answer for the peer,
quirks included. A phantom is a hallucination that only its target sees and nothing shared depends on,
so leaving this test on the peer gives up no authority. The host has no per-avatar antenna state. Building one means a second tracker that
tests every antenna zone against every avatar: a parallel copy of a vanilla mechanism the peer already
runs. See open question 1.

### Wire: `SCRIPT_EVENT`, not `MONSTER_ABILITY_EFFECT`

| | `MONSTER_ABILITY_EFFECT` + `ME_PHANTOM_CUE` (0x13) | `SCRIPT_EVENT` `"xrr:phantom_cue"` |
|---|---|---|
| Shape fit | source id + effect byte; `param1` / `dir` unused | name + a decimal id string |
| Host side | the decision is Lua; it needs a new Lua binding for `xrr_send_monster_ability_effect` | `xrr_script_event.send`, already bound |
| Peer side | the C++ reader would have to call back into Lua for conditions 2 and 5 (`sr_psy_antenna`, `phantom_registry`): a DLL→Lua round-trip | Lua end to end |
| New slot / C++ | a new effect code plus a binding | none |
| Intended use | a special attack's effect on the peer's actor, applied in C++ | "make machine Y run something local" (modding guide §7); already used by `xrr:warfare_capture_tip`, `xrr:save_refused` |

Choose `SCRIPT_EVENT`. Every input on both ends is Lua (`fighting_players`, `psy_antenna`,
`phantom_registry`, `spawn_dynamic_phantom`), and the event is exactly a local effect on one receiver.
Nothing in C++ changes, and the message table and the protocol version are untouched.

Rate: at most one cue per fighting monster per 5 s, to that monster's target only. Outside the antenna,
most mutant sections have `spawn_phantom` but not `can_spawn_phantom`, so the peer discards most cues. A
pack of six dogs on a peer is about 1.2 events/s of a few dozen bytes on the reliable lane, well inside
the guide's "don't spam it". The events are fire-and-forget. One lost to a join or a level change only
skips a phantom roll, as a missed 5 s tick would.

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
reserved until the peer disconnects. Bound: at most 3 live per section, each living a few seconds. A
sustained antenna fight therefore draws roughly one id per 2–5 s. That is a refill (`REFILL_AT` = 256)
every 10–20 minutes of continuous phantom combat, and about 1–2 k host ids per hour of it, against
roughly 60 k free. **This is not new.** The current loop draws the same way, and more often, because it
over-spawns. This design states the cost and does not solve it (open question 2).

On the host nothing changes: vanilla's phantoms come from the host's own generator, as in solo.

### Removal of the peer loop

`xrr_patch_client.script`, the block under `-- Psy phantoms:`:

- `_phantom_sec_cache`, its `xrr_register_cleanup`, and `_phantom_section`;
- `_phantom_next` and the `CreateTimeEvent("xrr", "xrr_peer_phantoms", …)` time event.

The `xrr:phantom_cue` handler replaces them. Docs in the same commit:

- [world_sync_creatures.md](../../guides/world_sync_creatures.md): the "peer's psy phantoms are local and
  unverified" known-gap bullet becomes the mechanism above.
- [npc_mirror_sync.md](../../guides/npc_mirror_sync.md): one line next to `fighting_players` saying it
  also drives phantom cues.
- [early_scripts_review.md](../../plans/early_scripts_review.md): row B7 closed.

### Solo and host-without-peers behaviour

- Vanilla's `monster_on_update` callback and its state are untouched and still serve the host actor.
- The new host callback is registered always and returns on its first line without peers. That is the
  pattern the `enemy_callback` wrap already uses. `fighting_players` only fills with peers.
- The peer handler is registered on every machine, but only a host-sent event reaches it, and only in a
  session.

Solo behaviour is vanilla's: the same phantoms at the same moments. The code path is not identical. Solo
pays one extra Lua call per monster update, which returns at once. A host with peers keeps vanilla's
phantoms for its own actor exactly.

## Test plan

Host + 1 peer. Scripted where possible
(`test.ps1` + [tools/xrr_test](../../../tools/xrr_test/README.md): spawn on the host, judge from both logs), by hand for
what needs line of sight. Log lines to add: host `[xrRazom][phantom] cue npc=<id> -> <netid>`; peer
`[xrRazom][phantom] cue npc=<id> sec=<s> antenna=<0|1> count=<n> -> spawn|skip`.

1. **Flag, no antenna.** A `can_spawn_phantom = true` section (`m_controller_psy`, or `psysucker_normal`
   in `m_bloodsucker.ltx`) attacks only the peer, outside any antenna zone. Expect
   phantoms on the peer, none on the host. Swap the target: the inverse.
2. **The B7 over-spawn.** The same flagged creature idle (not fighting) within 30 m of the peer. Expect
   no cue and no phantom. Today's loop spawns here.
3. **Antenna active, peer inside.** Radar's `rad_psy_zone_*` (`sr_psy_antenna@no_helmet`, active until
   `bar_deactivate_radar_done`). An unflagged mutant (dog, flesh) fights the peer inside the field.
   Expect phantoms on the peer. Today's loop spawns none here.
4. **Antenna split.** The host inside the field, the peer outside, each fought by an unflagged mutant.
   Expect phantoms on the host only; the peer's log shows `antenna=0 -> skip`. Then the reverse.
5. **Cap.** A long fight in the field: never more than 3 live phantoms per section on either machine.
6. **Target and hit.** A peer phantom flies at the peer and psy-hits the peer's actor on contact. The
   host sees nothing of it.
7. **Ids.** Before and after a five-minute fight in the field, compare the peer's `lease pool` refill
   lines with a baseline fight outside the field. Expect `lease pool DRY` never.
8. **Solo.** Test 3 without a session: phantoms exactly as in vanilla, and no `[xrRazom][phantom]` lines.

## Open questions

1. **Host-decided antenna.** The brief asked the host to decide. This design leaves the antenna test on
   the peer, because only the peer has the state. The host-side alternative wraps
   `action_psy_antenna:switch_state` to also test `self.object:inside(avatar:position())` for every
   avatar, and keeps a per-avatar `global_state`. That is a parallel antenna tracker, and it would differ
   from vanilla's quirk that leaving one of two overlapping zones resets the state. Its only gain is
   cutting the cues the peer discards outside the field. Keep the antenna test on the peer unless that
   traffic is measured to matter.
2. **Lease ids burned by peer-local transients.** Phantoms are the clearest case of a short-lived local
   entity that uses up a leased id. Returning a freed id to the pool is unsafe in general: an item's id
   can change owner through possession (`host_lease_consume`). It may be safe for classes the host never
   adopts, such as `CSE_ALifeCreaturePhantom`. That is a general lease question, not a phantom one.
3. **`AC_ID` on a peer.** Condition 2 relies on the peer's own actor being `AC_ID` (0) in its world, so
   `bind_restrictor.on_enter` fills `db.actor_inside_zones` for it. This was read, not run †. Tests 3
   and 4 settle it.
4. **Two or more peers in one fight.** `fighting_players` keeps one avatar per monster, the last one
   accepted. With two peers in range, the cue may go to the peer the monster is not attacking. Vanilla
   has only one actor, so it has no rule here. Options: cue every avatar the monster accepts (a set per
   monster), or only the monster's current enemy (`npc:get_enemy()`). Outside the host + 1 peer test
   scale.
5. **`monster_on_update` far from the host.** The host's callback runs only when the monster's binder
   updates. A monster fighting a peer far from the host is scheduled less often, so its 5 s cue may
   arrive late. Phantoms would be rarer, not wrong. Not measured.
6. **GAMMA.** "Demonized More Dangerous Phantoms" patches `phantom_manager.*.net_destroy`, and
   "Phantoms at low psy health" (`xcv_phantoms`) has its own `monster_on_update` spawner
   ([INVESTIGATION_RESULTS.md](../../gamma/INVESTIGATION_RESULTS.md)). The cue path calls vanilla's
   `spawn_dynamic_phantom`, so the first applies unchanged. The second is outside this design.
