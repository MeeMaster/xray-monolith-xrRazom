# Squads as host rows

Status: built (scope A), untested in-game. Scope A: the peer holds a squad whenever it holds at least
one of its members. Scope B, every squad in the cut, is an extension of this design (see
[Scope B](#scope-b-every-squad)). Paths are relative to `src/xrGame/` unless stated otherwise.

Builds on the mirror-set split
([xrr_remote_authored_predicates.md](../architecture/xrr_remote_authored_predicates.md)). There is no
list of mirrors: on a peer, a creature's class says it is the host's. Squads follow the same rule.

## Why

The peer holds every host creature it has seen online as a real a-life record, built from the host's
rows ([world_sync_creatures.md](../../guides/world_sync_creatures.md)). Squads are the exception: the
peer holds none, so `get_object_squad(mirror)` is nil and `se.group_id` is 65535 on every mirror. In
place of the squad, xrRazom grew its own model of one: the `SQUAD_REGISTRY` member index,
`XrrAlife():SquadOfMember` / `IsTrackedSquad`, and per-mod patches for code that indexes the nil squad
(`tasks_guide`, the D-rows of the 2026-10-24 census). Each new mod that reads squad data is another
patch. Skills Expansion's `utjan_skills.get_real_community` is one: it runs on trade start on the peer and
indexes `get_object_squad(trader)` unguarded.

The engine already has the object these mods ask for. A squad is a host-owned a-life record like any
creature, so it rides rows like one: created from the host's row at the host's id, pinned, refreshed in
place, deleted only by a host release. The member list is already in the squad's own STATE
(`xrServerEntities/xrServer_Objects_ALife_Monsters.cpp:2264-2292`).

Earlier verdicts against real squads (`docs/audits/peer_squad_identity_analysis_2026-10-12.md`, the
connect-spawn plan's "Stage 6, checked against the code") listed the Lua branches that turn live once a
squad exists. Those are the same kind of gate creature records already carry (`host_owns`, release
refusal, gated brain update), not a reason to model squads ourselves. Their engine findings are folded
in below.

## The engine facts this rests on

- **`register_member` switches.** An offline member of an online squad is onlined directly; an online
  member of an offline squad onlines the whole squad (`alife_online_offline_group.cpp:116`, `:130`). The
  peer must never call it. Membership on the peer is set by a peer-only link instead.
- **`STATE_Read` inserts every member with a null pointer** (`Monsters.cpp:2283-2290`). The destructor
  and `unregister_member` dereference each entry without a null check (`:2246-2250`,
  `alife_online_offline_group.cpp:151-169`). A squad CSE must never be destroyed or unregistered while
  a null entry remains.
- **`m_group_id` is never serialized** (`Monsters.cpp:1220`, ctor only). A member row arrives squadless;
  only the link sets it. `group_id` is exposed to Lua read-only (`..._script4.cpp:94`).
- **A member's own unregister unbinds it** (`alife_monster_abstract.cpp:44-51`): `groups().object(gid)`
  must still hold the squad, or it dereferences `end()`. So no member may keep a `m_group_id` that names
  a squad already gone from `groups()`.
- **A registered squad stays out of the graph and level registries.** `on_before_register` sets
  `m_tGraphID = -1` and clears `flUsedAI_Locations` (`alife_online_offline_group.cpp:344-348`), so
  `graph().update` adds nothing; only `register_member` puts it in. Out of the level registry, the switch
  pass (`alife_switch_manager.cpp:234-252`) never reaches it, so `redundant()` never releases it.
- **`register_object` schedules it** (`alife_simulator_base2.cpp:35`). Its `update()` copies the
  commander's position while `m_bOnline`, then runs `brain().update()` only while offline
  (`alife_online_offline_group.cpp:56-95`). For `sim_squad_scripted` that body runs only when the Lua
  `update` calls the base: `update` is a luabind virtual.
- **A host death does not reach the peer's squad.** `NPC_DIED` calls `Die()` directly
  (`xrRazom/net/xrr_rpc_alife.cpp:229`, inside an `XrrHostDeathScope`); only a `GE_DIE` reaches `on_death` → `notify_on_member_death`
  (`alife_simulator_base2.cpp:90-105`). The host's membership change is what the peer follows.
- **A squad never goes through `add_online`.** `switch_online` onlines each member
  (`alife_online_offline_group.cpp:285-300`), and the creature hook fires per member.

## Host

### The squad entry

A new kind on the existing online messages, applied at dispatch like a creature entry:

```
u8 kind = XRR_ONLINE_SQUAD (2)
RowEntry                      — the squad: u16 id, u16 len + Spawn_Write(TRUE), u16 len + UPDATE_Write, empty se blob
u8 online                     — the host squad's m_bOnline
```

Written with `write_row_entry` (`xrRazom/sync/xrr_world_rows.cpp:285`, file-local today, so it is
exported). A squad has no children and no
client data. `ALIFE_ENTITY_ONLINE` carries one entry; `ALIFE_ONLINE_BULK` carries them after the
creatures. **Protocol 143** (a new kind is a payload change). No new message slot.

### When it is sent

- **One seam, five calls in four functions:** `xrr_on_alife_squad_changed(u16 squad_id)` in
  `xrr_engine_bridge.h`, called at the end of `CSE_ALifeOnlineOfflineGroup::switch_online`,
  `switch_offline`, both exits of
  `register_member` (the `if (!empty) return` and the end), and the end of `unregister_member`. That
  covers onlines, offlines, recruits, companion joins, deaths (`on_death` → `notify_on_member_death`) and
  releases (`on_unregister` → `unregister_member`).
- **The seam only marks the squad dirty.** It runs on the a-life thread (switching) and the main thread
  (Lua `register_member` / `remove_npc`), so one small lock covers it and the sent-online set (which
  the release hook reads on the a-life thread). Sending from it would flood: a
  host same-level load deletes the a-life while peers are live, and its unregister pass would send every
  squad once per member.
- **The flush** is a free function of the squad module, called from the host's main-thread net tick.
  It skips while there is no a-life. For each dirty id still in `groups()`:
  - online, or online when last sent → send the entry to every ready peer, and record the online flag,
    whether or not a peer is ready (a superset is harmless);
  - offline and never sent online → nothing (scope A: the peer holds none of its members).
- **Bookkeeping.** A release erases the id from both sets, so a recycled id inherits nothing. Both sets
  are cleared where the creation-row queue is cleared on a host a-life load, and that must happen
  before the first post-load flush: the load's `groups().on_after_game_load()`
  (`alife_storage_manager.cpp:238`) re-fires the seam for every member.
- **Ready gap.** Entries go to ready peers only, so a change between a peer's join bulk and its ready
  mark waits for the squad's next edge. Creatures have the same gap.
- **Stream order** puts members first: a member's creature entry goes out inside `add_online`, the
  squad entry on a later tick.
- **The join bulk** (`xrr_proxy_emit_join_sync_to`, `xrRazom/player/xrr_peer_proxy.cpp`) gets a second
  pass after `bulk_add_creature_rows`: every squad with `m_bOnline`, each recorded as sent online.
  Otherwise a squad a peer received only through the bulk would never get its offline entry or its
  release.

### Release

`xrr_on_alife_entity_release` (`xrRazom/sync/xrr_alife_send.cpp:570-578`) voices a non-creature
release through `STATIC_RELEASED` only for spawn-graph objects, seed fixtures and offline roots, and
excludes squads from the last. Story squads already pass (they have a spawn id); sim squads do not. Add
`CSE_ALifeOnlineOfflineGroup` to the voiced condition, only for a squad an entry was ever sent for (a
held set, separate from the flush's sent-online filter, which an offline entry clears): the host
releases many sim squads no peer ever held. No wire change: `STATIC_RELEASED` already means "a host
non-creature released, by id and section". It is already sent from the a-life thread on a redundant
release, so voicing squads adds no new threading case.

## Peer

**Ownership is a class rule.** In a peer world every `CSE_ALifeOnlineOfflineGroup` is the host's,
for the same reason every `CCustomMonster` is. The peer creates no squad of its own:
- its build drops squads (`xrr_peer_build_begin`, `xrRazom/sync/xrr_alife_send.cpp`);
- `_G.alife_create` refuses a parentless spawn (`xrRazom/gamedata/scripts/xrr_patch_client.script:143-159`);
- `sim_board` `create_squad` and `utils_obj.create_squad` are stubs.

The one squad the peer does create is a task shadow: `task_shadow_of` sends a squad's own section when
its commander cannot be resolved (`xrRazom/sync/xrr_join_sync.cpp:414-448`).

A new bridge predicate, `xrr_is_host_squad_se(se)`, is `xrr_peer_world()` plus the class, minus task
shadows, exactly as `xrr_is_host_creature_se` excludes them (`xrRazom/mirror/xrr_mirror_registry.cpp:369-372`).
One window is left open: between the session's end and the removal of the level's objects, the peer's
create gate is open while the peer world still stands, so a squad a script created then would count as
the host's. Nothing creates one there today. `host_owns`
(`xrRazom/sync/xrr_entity_release.cpp:144-156`) adds it beside `xrr_is_host_creature_se`, so
`xrr_is_host_owned` refuses the peer's own Lua release of a squad, and the Lua gates below read the same
predicate.

A new module `xrRazom/sync/xrr_squad_rows.{h,cpp}` holds the one piece of per-squad state the peer
needs: `squad id → wanted member ids`, the row's full STATE list, for late members.

**The invariant everything below keeps:** a peer squad never holds a null member entry outside the
create and refresh steps, and a member's `m_group_id` names exactly the squad whose `m_members` holds
it.

### Link and unlink (E1)

`CSE_ALifeOnlineOfflineGroup::xrr_peer_link_members()` / `xrr_peer_unlink_members()`, new, under
`XRGAME_EXPORTS` (`m_members` is private):
- **Link:** for each listed id, `smart_cast<CSE_ALifeMonsterAbstract*>` the record and keep it only if
  the cast succeeds and the record is the host's creature here (`xrr_is_host_creature_se`: alive or
  dead, never a task shadow). A kept member
  whose `m_group_id` names another squad is first erased from that squad (the host moved it; Useful
  Idiots' split does this). Then set its pointer and `m_group_id`. Erase every other id. No switching,
  no registry calls.
- **Unlink:** reset a member's `m_group_id` only when it equals this squad's id, then clear
  `m_members`.

### Create (no record at the id)

1. `xrr_host_row_create` (`xrRazom/sync/xrr_host_row.cpp:59`). This runs the Lua constructor and Lua
   `STATE_Read`; members are in `m_members` with null pointers. Remember the full list as `wanted`.
2. Claim the id (`xrr_host_row_claim_id`):
   - refused → clear `m_members`, discard;
   - wait (the id is still being freed) → clear `m_members`, discard, and park the raw row bytes,
     newest per id wins. Each tick re-runs from step 1, with the same 5 s escape as the online drain's
     destroy window. A parked CSE would carry null members into its destructor, so none is kept.
     `peer_forget` drops a parked row.

   The claim runs before the link: it can release a squatter, which runs Lua while members name an
   unregistered squad.
3. Link. **No member linked:** scope A holds no such squad; clear, discard, done.
4. Pin: `flCanSave = FALSE`; `can_switch_online(false)`; `can_switch_offline(false)`;
   `m_story_id = INVALID_STORY_ID`.
5. `xrr_host_row_register`. Nothing runs between the link and `groups().add` inside `register_object`.
   `on_before_register` resets the vertex; afterwards copy `o_Position`, `m_tNodeID` and `m_tGraphID`
   from the first linked member, as `register_member` does for its first member
   (`alife_online_offline_group.cpp:140-149`), without `graph().update`.
6. `m_bOnline = online`. A field write, never `switch_online`.

`graph().update` adds nothing at step 5 only while the level registry exists; with `m_level` null the
squad would go to `m_temp` and from there into the level registry (`alife_graph_registry.cpp:101-107`,
`:191-195`). Rows apply after the peer's actor is registered, so `m_level` is always set. The code
asserts it.

### Refresh (a record held)

Same section → unlink, `xrr_host_row_read_in_place`, link, re-pin, copy the position, set `m_bOnline`.
Unlinking first matters: `STATE_Read` re-inserts every listed id with a null pointer, and
`associative_vector::insert` overwrites (`associative_vector_inline.h:231-244`), so reading onto a
linked squad would null live pointers. If the link finds no member left, the record stays, empty,
until the host releases it. A different section → release, create.

`STATE_Read` → `init_squad_on_load` → `set_squad_sympathy` runs on every create and refresh. It reads
only `k.id` and writes the same sympathy the host has: harmless.

### Late and leaving members

- **Late:** a member whose creature record registers after its squad's entry is linked from both
  creature paths, `apply_creature_rows` after `register_row` and `register_mirror` (the hand-built
  record, `xrRazom/mirror/xrr_mirror_spawn.cpp:480`) once `create_mirror_cse` has registered it. Both call
  `xrr::squadrows::peer_member_registered(id)`: if a held squad lists the id in `wanted`, it links.
  In scope A the only late case is the hand-built fallback, which no test session has hit yet: the join
  bulk sends creatures first, and an edge entry goes out inside `add_online`. It is built now because
  scope B needs exactly this, and because retiring `SquadOfMember` depends on every member linking.
- **Leaving:** a member's release (`ENTITY_RELEASED`, `teardown_registered`) drops it from its squad
  through `on_unregister` → `unregister_member`, with E2. It is also dropped from `wanted`, so a
  re-minted id never links an unrelated creature into the old squad.

### Release

`xrr_release_entity` (`xrRazom/sync/xrr_entity_release.cpp:200`) releases a
`CSE_ALifeOnlineOfflineGroup` synchronously, whatever its `m_bOnline`. Its online branch sends
`GE_DESTROY`, which a squad cannot answer: it never had a client object, so the record and its id would
stay. The destructor then unlinks every member (`Monsters.cpp:2246-2250`, with E2). That covers every
caller: `STATIC_RELEASED`, a squatter eviction in `xrr_claim_host_id`, and a refresh to another
section. `xrr_handle_static_released` only adds `xrr::squadrows::peer_forget(id)` beside its other
forgets, which drops the squad's `wanted` and any parked row.

## Engine edits

The peer-side edits sit inside a squad-class method, so they gate on `xrr_peer_world()`, as creature
methods do. The host-side seam (E7) returns inside the bridge unless this is a host in a session.

**Teardown runs vanilla.** `xrr_peer_world()` ends in `remove_objects` (`Level_network.cpp:116` →
`xrr_peer_world_end`), before the server deletes the a-life and its registry unregisters every object.
So at teardown E2 and the Lua gates are off and vanilla's paths run: `unregister_member` re-adds members
already in the registries, which `CSafeMapIterator::add` drops in Release (a `THROW2` in Debug,
`safe_map_iterator_inline.h:38-46`), and `sim_squad_scripted:on_unregister` runs as it does on the host.

| # | Where | Change |
|---|---|---|
| E1 | `xrServer_Objects_ALife_Monsters.h:576` area (under `XRGAME_EXPORTS`), `alife_online_offline_group.cpp` | `xrr_peer_link_members()` and `xrr_peer_unlink_members()` ([link and unlink](#link-and-unlink-e1)) |
| E2 | `alife_online_offline_group.cpp:151-169` `unregister_member` | On a peer, skip `graph.update(member)` and `scheduled().add(member)`. The link never took the member out of either. For an offline member the re-adds are duplicates; the real harm is `scheduled().add` of an online mirror, which is never scheduled. Sitting inside `unregister_member`, it covers every reach path: a member's own `on_unregister` (the common one), the destructor, `notify_on_member_death` after a local `GE_DIE`, Lua `se:kill()` (`Monsters.cpp:1400-1405`) and Lua `remove_npc` |
| E3 | `alife_online_offline_group.cpp:103` `register_member` | Return on a peer. The peer has no squads of its own, and a mod's `squad:register_member` (Useful Idiots' split, `smr_pop`) must not switch host creatures |
| E4 | `alife_online_offline_group.cpp:414` `force_change_position` | Return on a peer. It is how Lua `set_squad_position` would put a squad into the level registry, where `redundant()` releases it, and where the switch manager would run `on_failed_switch_online` or `switch_offline` over the mirrors (`:202-283`). L2's `set_squad_position` entry only keeps the peer from drifting from the host |
| E5 | `xrRazom/sync/xrr_alife_teleport.cpp:114` `xrr_alife_teleport_routed` | On a peer, after the world-fixture branch (fixtures and cars are host-owned too and must still forward), refuse an id `xrr_is_host_owned_entity` names. Vanilla `teleport_object` on an online-flagged squad runs `switch_offline` over the member mirrors and `graph().change` → `level().add`. Reachable now: `TeleportSquad` (`_g.script:522-533`) from Tasks QoL `tasks_agent_rescue` |
| E6 | `alife_online_offline_group.cpp:285` `switch_online`, `:302` `switch_offline` | Return on a peer. Both are Lua-callable virtuals: on a host squad they hit `R_ASSERT` on the field-written `m_bOnline`, or `add_online` / `remove_online` the member mirrors past the drain. No enabled GAMMA mod calls them on a squad today |
| E7 | the five seam calls | `xrr_on_alife_squad_changed(ID)`; returns at once unless host in a session |

`try_switch_online` keeps its existing gate (`xrr_peer_blocks_online`, `:211`). A peer squad never
reaches it anyway: E4 and E5 keep it out of the level registry.

## Lua gates (peer only, `xrr_patch_client.script` unless named)

| # | Path | Today | With squads | Gate |
|---|---|---|---|---|
| L1 | `_G.alife_release` (`xrRazom/gamedata/scripts/xrr_core.script:163-172`) | The squad branch is dead (no squad) | `remove_npc(id, true)` → local unregister, `death_condlist` on the last member, `release(self)`; the group branch reaches `remove_squad` | Hoist the `XrrIsConnected() and xrr_is_host_owned(id)` test above both branches. A host-owned squad is refused, never forwarded: the host's despawn handler refuses only creatures and avatars, then runs `remove_squad` (`xrr_net_server.script:157-164`) |
| L2 | `sim_squad_scripted:remove_npc`, `on_npc_death`, `set_squad_position`, `set_squad_relation`, `assign_smart` | Unreached | Reached by surge kill sweeps (`surge_manager` 1387/1411, GAMMA Preblowout), story effects, a local `GE_DIE` | No-op when `xrr_is_host_owned(self.id)`. Membership changes only on the host's row, with no `death_condlist` here; the host's runs and its effects replicate |
| L3 | `sim_squad_scripted:on_register` / `on_unregister` (`sim_squad_scripted.script:1006-1032`) | Unreached | `SIMBOARD.squads[id] = true` fills mod loops (GAMMA `squads_filler` dereferences an unheld commander and a missing smart); `server_entity_on_register` → `axr_main` → `story_objects.check_spawn_ini_for_story_id` registers the squad's story id, and `get_story_squad` / `squad_exist` turn true, waking story effects (`kill_squad`, `teleport_squad*`, `heal_squad`, `set_squads_enemies`) | For a host-owned squad: only `cse_alife_online_offline_group.on_register` / `on_unregister`. The peer runs no simulation, so `SIMBOARD.squads` stays empty as today, and squad story ids stay unregistered. Scope B revisits both. `on_unregister` repeats the choice `on_register` made (the squad object's `xrr_host_owned` field), because a task shadow is forgotten before `on_unregister` runs |
| L4 | `utils_obj.execute_script_on_squad` (`utils_obj.script:426-440`) | A nil squad calls the forwarder once | It calls the forwarder per member, and the host re-expands each forward to the squad (`xrr_patch_companions.script:252-260`): N×N, toggles flip | In `xrr_patch_companions`, tag the setter forwarders `install_peer_orders` creates and the `__companion_remove` forwarder; the wrap of `execute_script_on_squad`, installed in `install_peer_orders`, calls a tagged forwarder once with the original `obj`. The host op is unchanged. Do not move the expansion to the host per NPC: the peer's loop skips members without `db.storage` |
| L5 | Dialog actions that returned early on a nil squad | `set_esc_2_12_stalker_fanat_as_companion` (`dialogs_escape.script:36-48`), `rescue_hostage` (`dialogs.script:617-632`), `txr_paid_companions` take/register; G_FLAT Individually Recruitable Companions `become_actor_companion_individually` / `become_paid_actor_companion_individually_and_register` (`stalker_cloning_utility.clone_stalker` reads the squad section, then the peer's nil `alife_create` errors mid-dialog) | They run locally: companion logic on mirrors, local money taken, a script error | Fanat and `rescue_hostage` are `SPECIAL_DIALOGS` rows in `xrr_patch_companions`, so they run on the host. `txr_paid_companions` keeps `take_guard_money_*` local (the peer pays) and forwards the contract registration as `__paid_companion:<days>`; the host's handler runs vanilla `register_paid_companion` and sets the period. The vanilla recruit dialog becomes visible (`is_non_story` / `is_actor_friend` pass) and `become_actor_companion` already forwards. The host does not re-check the squad cap: story recruit dialogs omit it, and the peer's precondition counts the host's offline companions too (`CompanionKnownCount`). G_FLAT Individually Recruitable Companions forwards its recruit (`xrr_patch_individually_recruitable_companions.script`): the host clones, releases and recruits the clone with the peer as leader, and skips the mod's dialog reopen, which would open on the host's screen |
| L6 | `sim_squad_scripted:update` stub (`xrr_patch_client.script:496`) | Empty: `update` is a luabind virtual (`xrServer_script_macroses.h:327-333`), so the stub replaces the C++ body too | Without a change the squad's position never moves | `if self.online then cse_alife_online_offline_group.update(self) end`, as vanilla's own `update` calls the base first (`sim_squad_scripted.script:146`). Online, the C++ body copies the commander's position and never reaches the brain (`bfActive`, `alife_online_offline_group.cpp:41-44`). No ownership test: the stub exists only on a peer, where every squad but a task shadow is the host's, and a shadow is never online |

`squad_on_update`, `squad_on_first_update` and `squad_on_npc_death` stay silent: the first two fire only
from vanilla's Lua `update()`, which L6 does not run, the last only from `on_npc_death` (L2).
`STATE_Read` → `init_squad_on_load` → `assign_squad_to_smart` is already stubbed (`:449`).

## What it fixes and what it retires

**Fixed natively, no patch:**
- Skills Expansion trade start (`get_real_community` gets the trader's squad);
- census rows D4 hostage-giver key, D5 `rescue_hostage` (with L5), D6 trader faction, D7 jup_b6, D10, D11
  `is_squad_commander`, D12 squad count;
- U1 PDA companions tab leader icon;
- U2 Catspaw dot marks (`group_id`, `commander_id`).

**Retired in scope A:**
- `XrrAlife():SquadOfMember` and the registry's member index: both callers (the sim task hand-in in
  `xrr_patch_quests.script`, `drx_sl_dont_has_npc_task` in `xrr_patch_quest_drx.script`) read the
  member's own `group_id`. Done: every squad create and refresh in the test runs linked all its listed
  members. The drx patch itself stays (it reads `task_info` live). The upsert still carries the member
  list on the wire; scope B drops it with the rest of the registry.

**Stays in scope A:**
- `IsTrackedSquad` in `task_giver_alive` (`xrr_patch_quests.script:1232-1237`): a giver squad whose
  members the peer never held has no record;
- the `SQUAD_REGISTRY` member index, map spots and beacons;
- `peer_roster` and the roster patches: `companion_squads` is filled by host-only recruit and load code
  and by `squad_on_first_update`, which never fires on the peer;
- the `tasks_guide` stubs: they still guard squadless mirrors;
- story-squad conditions (L1–L4 of the census) stay false, as today.

**Known differences from the host, scope A:**
- A squad's `npc_count()` / `commander_id()` count only linked members. While the squad is online every
  member is held, so they match; offline, or with a dropped member row, the commander can differ. The
  `SQUAD_REGISTRY` spot anchors on the host's commander (`xrRazom/sync/xrr_squad_sync.cpp:241`), so map
  spots are unaffected.
- Offline membership changes reach the peer at the squad's next online. A member released offline drops
  out by itself (its `ENTITY_RELEASED`).
- An offline peer squad keeps the position it had when it went offline. An online one follows its
  commander (L6).

**Open after scope A** (known, not fixed; no in-game report so far):
- The peer's companion cap (`CompanionKnownCount`) counts task companions (escort, hostage, guide):
  `add_special_task_npc_to_actor_squad` flags them `npcx_is_companion` without entering the host's
  `non_task_companions`. During such a task a recruit dialog can be hidden on the peer while the host
  would accept. A fix needs a host-side signal that tells task companions apart.
- The host does not re-check the cap, so two peers recruiting at the same moment can exceed it.
- Vanilla never removes a companion released without a dismiss or a squad death from
  `non_task_companions`; a long save can carry phantom companions against the cap, on the host as in
  solo.
- G_FLAT's recruit-one closes the peer's dialog with the released original; the mod's reopen on the
  clone is skipped.
- Releasing an offline peer squad hits a Debug-only `THROW2` in `CSafeMapIterator::remove` (level
  registry); Release builds are silent.
- Not run in-game: the paid escort contract, the fanat and `rescue_hostage` delegates, one host order
  per companion click (the L4 forwarder tag), the command menu appearing after a peer recruit, a Useful
  Idiots squad split, a Tasks QoL squad teleport refused on the peer.

## Scope B: every squad

B changes inputs, not mechanism:
- **The cut carries squads.** Drop squads from the cut's root filter (`xrRazom/sync/xrr_world_rows.cpp`,
  `filter_root`); the peer build registers them through the same create path. With no member held, the
  record is kept anyway (step 3 above becomes "keep").
- **Members link as they arrive,** through `peer_member_registered` (already built in A).
- **The host sends offline changes too:** the flush drops the "online or sent online" filter.
- **The squad record replaces the beacon.** A `SQUAD_REGISTRY` MOVE writes the squad record's position;
  offline members follow it through a peer branch in `update` that copies the squad's position onto its
  members and returns before the brain.
  Beacons and `IsTrackedSquad` retire; the registry shrinks to a position feed.
- **Story ids and `SIMBOARD.squads`** (L3) are revisited: with every squad real, `squad_exist` /
  `get_story_squad` can answer, and the story-effect gates of the census become necessary.

B's open cost is the empty or partial squad: `commander_id()` reports the lowest linked id, which can
differ from the host's commander whenever that commander is not held.

## Decisions

All three are confirmed as recommended.

1. **`m_bOnline` mirrors the host's flag** (recommended). Lua reads `squad.online` (vanilla
   `has_items_to_sell`, companion checks), and the C++ `update` copies the commander's position only
   while it is set (L6). Its costs are the synchronous release, E5 and E6. Alternative:
   always false on the peer; `squad.online` then lies for online squads, and the position never moves.
2. **Squad story ids stay unregistered in scope A** (recommended). Registering them wakes story effects
   on the peer, which needs the census's story-effect gates. B decides it.
3. **`SIMBOARD.squads` stays empty on the peer** (recommended). The peer runs no simulation; mod loops
   over it are simulation code.

## Verify before coding

- A local lethal hit or a script `npc:kill()` on a mirror: does it reach `GE_DIE` on the peer? With E2 and
  L2 it is harmless either way; this confirms whether L2's `on_npc_death` stub is exercised.
- `relationship_condlist` in `init_squad` runs `pick_section_from_condlist(db.actor, self)` at
  construction. Confirm `db.actor` exists when the join bulk is dispatched.
- No peer path calls `squad:update()` besides the scheduled registry (a mirror's binder tick is cut at
  `GameObject.cpp:1112` by `xrr_is_remote_authored`; `sim_squad_scripted:update` is stubbed).
- A mod spot anchored on a squad id (Milspec, warfare `show()`): with a real record at a frozen offline
  position, check whether a stale spot appears.

## Tests

Online and offline edges are hard to see in-game: use the logs and `xrr_goto`.

| Run | Expect |
|---|---|
| Join near a stalker squad | Peer: one `squad created … N linked` per online squad; each member's `group_id` equals the host's |
| Trade on the peer with a trader of community `trader` (Skills Expansion loaded) | No crash; the barter bonus matches the host's |
| Hand in a sim task to a squad member on the peer | Completes, as on the host |
| A squad member dies on the host | Peer: `squad refreshed … linked N-1`; no `death_condlist` effect on the peer |
| A squad goes offline, then online (`xrr_goto` away and back on both machines) | Offline entry, then a refresh with every member re-linked |
| The host releases a sim squad (wipe it out) | Peer: `STATIC_RELEASED` releases it; no assert, no member left with its `group_id` |
| A companion recruited on the peer, then ordered (toggle distance) | One host order per click; the toggle flips once |
| A mod release sweep on the peer over squad members (B4 class) | Refused, as today; no local `remove_npc` |
| Useful Idiots splits a squad on the host | Peer: the moved member links into its new squad and leaves the old one; releasing it later leaves neither squad holding it |
| A Tasks QoL agent rescue teleports a squad (peer) | Refused on the peer; the host's teleport arrives as positions |
| A host squad keeps the id of a squatter on the peer (missed release) | The claim evicts it; no `GE_DESTROY` for a squad |
| A peer joins next to an online squad; the squad then goes offline, and later the host wipes it out | Peer: the join bulk creates it, the offline entry arrives, then `STATIC_RELEASED` releases it |
| A task targets a squad whose commander is unresolved (a squad-section task shadow) | The shadow is not counted as the host's: the peer's own release of it still works |
| The peer quits to the menu with squads held | No crash or assert in teardown |
| Emission on the peer with squads held | No local member removal; squads unchanged until the host's rows |
| A host same-level quickload with a peer connected | No squad flood in the RPC stats; squads re-sent once by the join bulk |
| Solo, and a host with no peers | Unchanged: every seam returns at once |
