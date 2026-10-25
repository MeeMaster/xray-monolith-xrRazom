# Remote-authored predicates: retiring the mirror set

**Status: stages 1–3 implemented; the §7 fixes are open.** The status of record is the row in
`docs/README.md`.

On a peer, every creature the host sends is a mirror, and the peer creates almost no creatures of
its own. So "is this a mirror?" needs no list of mirrors. This proposal replaces the membership sets
in `MirrorRegistry` with:
- a **peer-world flag**;
- a **class rule**;
- a small **shadow set** for the one kind of creature record the peer creates itself;
- avatars on their own registry.

It also removes the corpse set and changes no wire format. Paths are relative to `src/xrGame/`
unless stated otherwise.

## 1. What the sets do today

`MirrorRegistry` keeps `m_client_ids` (the "mirror set") and `m_corpse_ids`. `xrr_is_mirror_npc(id)`
reads the first one. Together they do four jobs, none of which needs a list of every mirror:

| Job | How the set does it | Needs a list? |
|---|---|---|
| Tell a host creature from a peer-local one | membership | no: since the world connect-spawn, the peer creates almost no creatures (§2) |
| Keep mirrors gated through level teardown | the sets outlive the session until `on_level_objects_removed` (`xrRazom/net/xrr_net_level_change.cpp:446-448`) | no: that is a lifetime, a flag can hold it |
| Mark a host-driven death | `move_to_dead` moves the id to the corpse set before `Die()`, so `xrr_on_entity_die` sends no echo (`xrRazom/sync/xrr_alife_send.cpp:632-636`) | no: it is an event, a scoped guard can hold it |
| Mark avatars | `register_player_dummy` adds them on both machines (`xrRazom/net/xrr_net_manager.cpp:989-991`) | they already have their own registry |

The sets also cost every caller something:
- **The corpse exclusion makes callers OR the sets back together.** `ai/stalker/ai_stalker_fire.cpp:277`
  and `ai/monsters/basemonster/base_monster.cpp:478` test `npc || corpse`. `ai/stalker/ai_stalker.cpp:1372`
  adds `|| (peer && !g_Alive())`, because join-time dead rows go straight into the corpse set
  (`xrRazom/mirror/xrr_mirror_spawn.cpp:519-526`).
- **The avatar double ownership makes callers OR them too.** `Weapon.cpp:1878` tests `dummy || mirror`,
  and its first term is redundant. The same pattern is at `GameObject.cpp:1112` and `Explosive.cpp:783`.
- **The name is wrong.** On the host, `xrr_is_mirror_npc` is true only for avatars, which are neither
  mirrors nor NPCs.

## 2. What a peer holds

Since the world connect-spawn, a peer's `new_game` creates only its own actor
(`alife_surge_manager.cpp:72-75`). The world cut and the creation rows skip every creature root
(`filter_root`, `xrRazom/sync/xrr_world_rows.cpp:125`). Every creature-shaped thing on a peer is in
this table:

| Entity | Origin | Engine class | Server entity | Mirror? |
|---|---|---|---|---|
| Stalker, monster, psy-dog phantom | host online edge (rows or record) | `CCustomMonster` | creature | yes |
| Crow | host record | `CAI_Crow` (a `CEntity`) | `CSE_ALifeCreatureCrow` | yes |
| The peer's own actor | `new_game` | `CActor` | actor | no |
| Avatar | host record / avatar spawn | `CXrrPeerAvatar` : `CActor` | actor-class (`[xrr_avatar]:actor`; inferred) | no, its own registry |
| **Task shadow** | peer Lua, `xrr_create_direct` (`xrRazom/gamedata/scripts/xrr_net_client.script:432-466`) | **none**: pinned offline with `can_switch_online(false)` and `flCanSave = FALSE` (`xrRazom/net/xrr_net_script.cpp:808-815`) | the target's class: a creature, or an item, box or zone | **no** |
| **Psy-field phantom** | peer-local `level.spawn_item`: vanilla `phantom_manager` (psy antenna) and `xrr_patch_client.script:733` | `CPhantom` : `CEntity` | `CSE_ALifeCreaturePhantom` | **no** |
| Trader (Sidorovich class) | the world cut | `CAI_Trader` : `CEntityAlive` | `CSE_ALifeTrader`, **not** a creature | no |

How the peer-local creatures were ruled out:
- **Lua.** The a-life create gate (`alife_simulator_script.cpp:619-660`, `xrr_client_alife_create_blocked`)
  refuses every Lua create on a peer except actor-parented items. Its escapes are `xrr_create_direct`,
  used only by task shadows and level changers, and the workshop's scoped chain window, which creates
  items.
- **`level.spawn_item` / `level.spawn_phantom`** go through `CLevel::spawn_item`
  (`Level_network_spawn.cpp:228`) and are **not** gated. Across the vanilla scripts and the GAMMA
  mods, the only creature spawns through them are psy-field phantoms and the debug spawner
  (`ui_debug_main` / `ui_debug_launcher`).
- **C++.** `CPsyDog::spawn_phantom` runs from `Think()` (`ai/monsters/pseudodog/psy_dog.cpp:107-160`),
  which a mirror skips (`CustomMonster.cpp:367`). So psy-dog phantoms come only from the host.

Two consequences follow:
- **On a peer, a live `CCustomMonster` or `CAI_Crow` object is always a host mirror.** Task shadows
  never become objects, phantoms and traders are other classes, and actors are `CActor`.
- **At the server-entity level, a creature record is a host record unless it is:**
  - actor-class;
  - a `CSE_ALifeCreaturePhantom` (the host never mirrors that class, `xrr_creature_rides_rows`,
    `xrRazom/sync/xrr_online_bulk.cpp:161-163`);
  - a task shadow.

  Only the shadow needs a list.

## 3. The model

### The peer-world flag

`xrr_peer_world()` is true from the moment a peer-session a-life is built or loaded (the build in
`new_game`, or the reload of the peer's own autosave on a cross-level transition) until
`XrrNetManager::on_level_objects_removed`. It is never true on the host or in solo play.

This is the lifetime the mirror set has today. It is not `xrr_is_peer_session()`, which goes false at
disconnect, before the level's objects are destroyed. A mirror un-gated in that window runs its AI with
nothing driving it, and crashes.

**Set** it in `xrr_on_alife_load` (`alife_update_manager.cpp:333-334`), gated on `xrr_is_peer_session()`.
That hook fires for both save loads and new games, before any host creature can arrive.

**Clear** it in `on_level_objects_removed`, called from `CLevel::remove_objects`
(`Level_network.cpp:116`). Every reload path removes objects before the next a-life load:
- `net_Stop` calls `remove_objects` (`Level_network.cpp:161`) before the next level starts;
- a same-level QuickLoad calls `remove_objects` and then `restart_simulator` (`GamePersistent.cpp:914-916`).

So the flag is never set and then cleared on the same boot.

### Predicates

| Predicate | Definition | Used where |
|---|---|---|
| `xrr_peer_world()` | the flag | inside a `CCustomMonster` / `CAI_Stalker` / `CBaseMonster` / `CAI_Crow` method: the class already says "host creature" |
| `xrr_is_npc_mirror(const CObject*)` | `xrr_peer_world() && (CCustomMonster \|\| CAI_Crow)` | generic code holding an object of unknown class |
| `xrr_is_host_creature_se(const CSE_Abstract*)` | `xrr_peer_world()` && creature abstract && not actor-class && not `CSE_ALifeCreaturePhantom` && not in the shadow set && not an avatar | id and server-entity questions: `host_owns`, the online block, claims, refresh, the offline handler |
| `xrr_is_player_dummy(id)` | `PlayerDummyRegistry`, unchanged | session-time avatar questions, both machines |
| avatar class | `CLS_ID` / `m_tClassID == CLSID_XRR_PEER_AVATAR` | the avatar term of the remote-authored forms |
| `xrr_is_remote_authored(…)` | npc mirror (object form, or the server-entity form when no object exists) `\|\|` avatar class | effects authored elsewhere: hits, throws, shots, condition, scripted health |

**Liveness** is read, not stored:
- **On an object:** `g_Alive() && !xrr_host_death_in_flight(ID())`. This is a member read plus one
  `u16` compare.
- **On a server entity with no object:** `CSE_ALifeCreatureAbstract::g_Alive()` (`fHealth > 0`). It is
  consistent there, because a dead row carries its health and an offline `NPC_DIED` writes
  `set_health(0)` (`xrRazom/net/xrr_rpc_alife.cpp:233-253`). An online creature's server-entity
  health can trail its object by an update, so a site that has an object reads the object.

"Live" forms: **PW-live** = `xrr_peer_world() && g_Alive() && !in_flight`. **RA-live** = live npc
mirror `||` avatar class, which is today's `xrr_is_mirror_npc` exactly.

**The avatar term needs no liveness.** A dead avatar stays in today's mirror set:
- no `move_to_dead` caller handles avatars;
- `PLAYER_DIED` only runs `apply_death` (`xrRazom/net/xrr_rpc_player_sync.cpp:387-410`);
- the avatar is removed only on disconnect (`xrr_proxy_release`, `xrRazom/net/xrr_net_manager.cpp:302`).

**The avatar term is the class, not `PlayerDummyRegistry`.** `end_session` clears the dummy
registry (`reset_owned_subsystems`, `xrRazom/net/xrr_net_manager.cpp:1564`), while the mirror set is
kept until `on_level_objects_removed` (`reset_session_flags`, `:1497-1498`). Avatar objects live through
that window, and on a host that ends the session and keeps playing they live until the next level
load. So today they stay gated only through the mirror set. `CLSID_XRR_PEER_AVATAR` has the object's
own lifetime, needs no `g_actor` (`xrr_is_remote_actor` misreads while it is unset), and costs one
compare. It also keeps an avatar gated in the window between `release_player_dummy` and its
`GE_DESTROY`, where today it has already left the set.

### The shadow set

A `u16` set of task-shadow ids:
- **Added to** at creation, before its `on_register` callbacks. Today `xrr_create_shadow_npc` calls
  `xrr_create_direct`, which registers the record and runs the `on_register` hooks, and only then
  `PinShadow`. In between, the shadow is an unmarked creature record that reads as host-owned. One
  `XrrAlife():CreateShadow` binding replaces the two calls. A creature cannot be created unregistered
  (`spawn_supplies` registers its inventory against it inside `spawn_item`), so the binding opens a
  scope around `spawn_item`. `xrr_on_alife_object_added`, which `register_object` calls after the
  registry add and before `on_register`, marks and pins the first record it sees in that scope: the
  shadow itself, registered before its supplies. A target can be any class (an item, a stash box, a
  zone), so the pins apply to every shadow; only a creature shadow matters to the host-creature rule.
  The scope is an RAII guard: left armed, it would take the next host creature for a shadow.
- **Removed from** when that id's server entity is released, from the a-life release hook
  (`alife_simulator_base.cpp`), so any release path covers it, Lua `release_shadow` included.
- **Cleared** with the flag.

Shadows carry the same pins as an adopted host row, so without the set they would read as host-owned,
and the peer's release of them would be refused (`host_owns`, `xrRazom/sync/xrr_entity_release.cpp:144-156`).

### The host-death guard

`xrr_host_death_in_flight(id)` is true while a host-driven `Die()` runs for that id. One file-static
`u16` (0xFFFF when idle) is set by an RAII scope around each host-driven synchronous `Die()`:

| Site | Path |
|---|---|
| `xrRazom/net/xrr_rpc_alife.cpp:225` | `NPC_DIED`, online `CEntityAlive` |
| `xrRazom/net/xrr_rpc_alife.cpp:231` | `NPC_DIED`, online crow |
| `xrRazom/mirror/xrr_mirror_spawn.cpp:822` | setup drain, crow corpse on join |
| `xrRazom/mirror/xrr_mirror_spawn.cpp:924` | setup drain, corpse on join |

- **Echo.** The peer branches of `xrr_on_entity_die` / `xrr_on_crow_die` send `PEER_NPC_KILLED` when
  the victim is a host creature and `!xrr_host_death_in_flight(id)`.
- **Why one id, not a bool.** A kill that a `Die()` triggers (a Lua `eDeath` callback calling
  `other:kill()`) goes through an async `GE_DIE` and lands outside the scope, where it is correctly a
  local kill.
- **Why "live" includes `!in_flight`.** Every live check reads "not live" through a host-driven
  `Die()`, as `is_mirror()` does today after `move_to_dead`. Without the term, `CAI_Stalker::Die`'s
  own code and the `InventoryOwner` callbacks fired from `SetSlotsUseful(false)` would see a live
  mirror until `CEntity::Die` sets health to -1 (`entity.cpp:78`).
- **`PEER_NPC_KILLED` stays.** A peer-side Lua `obj:kill()` (only scripted health writes are refused)
  and a crow shot on the peer (`CAI_Crow::Hit` is not relayed) are real local deaths. The host handler
  (`xrRazom/net/xrr_rpc_alife.cpp:303-334`) refuses an offline, dead or invulnerable victim, and
  otherwise kills it with the sender's avatar as killer.

### `MirrorRegistry` keeps state, not membership

`m_client_ids`, `m_corpse_ids` and `m_never_onlined` go. What stays is per-id state and the queues:
- the spawn, setup, weapon-change, slot-activation and grenade queues;
- the weapon binding, torch, script anim, goodwill and `m_last_flags`.

They are keyed by id and erased:
- at release (`teardown_registered`);
- at death (`on_mirror_died`, below);
- wholesale with the flag.

**`on_mirror_died(id)` replaces `move_to_dead(id)`.** It clears the torch light, the `m_weapons`
binding, the lean override, the script-anim record, the `m_last_*` caches and the monster-ability
state, and changes no membership. It runs exactly where `move_to_dead` runs today, so the cleanup
keeps its order:
- `NPC_DIED` before its `Die()` (`xrRazom/net/xrr_rpc_alife.cpp:189`);
- the two setup-drain sites;
- `refresh_from_rows` on a dead row (`xrr_mirror_spawn.cpp:708`);
- the crow's local death (`xrRazom/sync/xrr_alife_send.cpp:657`).

It is not moved into `xrr_on_entity_die`, which runs after `inherited::Die` and the Lua `eDeath`
callback (`entity_alive.cpp:339-348`).

`m_never_onlined` only feeds the `first` log line of `reonline_mirror` (`xrr_mirror_spawn.cpp:756`),
so it goes with the sets.

### Avatars

- `register_player_dummy` no longer calls `m_mirrors.add`.
- The avatar-only state in `MirrorRegistry` moves to the player module:
  - the detector and the use-animation prop become `CXrrPeerAvatar` members. They describe attachments
    on that one object, and `CGameObject` frees its attachments with itself, so nothing releases them;
  - `DeferredPlayerEquipped` moves to `PlayerDummyRegistry`, netid-keyed beside armor and community;
  - the bolt mint and the setup drain's avatar tail become `CXrrPeerAvatar` methods. The arm drain
    stays shared; `PendingSlotActivate::spawned` keeps meaning "mint attempted".
- Two avatar branches stay in `MirrorRegistry`:
  - the spawn drain's `planner_state == 254` branch. It is the shared id-claim path (`claim_host_id`,
    `create_mirror_cse`, the slot wait, newest-wins, the load-screen hold), not avatar state;
  - `teardown_registered`'s call to `release_player_dummy`. Its three callers (`ENTITY_RELEASED`, the
    claim's stale teardown, the rows' another-creature teardown) all hold an id that may be an avatar,
    and two of them are inside `MirrorRegistry`.

Do the earlier `MirrorRegistry` audit first: `m_weapons` reduced to the pending wanted weapon, and
the avatar setup's `release_weapon` destroying the avatar's real weapon (`xrr_mirror_spawn.cpp:832-835`).
Both shrink what has to move.

### Lua: `IsMirror` and `IsMirrorOrCorpse` retire

Lua faces the same facts as C++:
- on a peer, every stalker and monster object is the host's;
- what a script really needs to know about an id is *ownership*, and `xrr_is_host_owned` already
  answers that.

So both bindings go (`xrRazom/net/xrr_net_script.cpp:761-765`, `:1292-1293`). `IsPlayerDummy` stays:
being an avatar is a separate fact. There are four in-tree callers, and no GAMMA mod outside xrRazom
calls `XrrMirrors()`:

| Site | Asks today | Replacement |
|---|---|---|
| `xrr_patch_client.script:48`: `xr_motivator` / `bind_monster` `net_spawn` clears the vertex bookmark | `IsMirrorOrCorpse(id)` | `XrrIsConnected()`. Every stalker or monster binder that spawns on a peer belongs to a host creature; shadows never spawn, and avatars bind through `bind_avatar` |
| `xrr_patch_client.script:725`: peer psy-phantoms near monsters | `IsMonster/IsStalker && alive && IsMirror` | drop the `IsMirror` test: the clsid tests already guarantee a mirror on a peer, and avatars have their own clsid |
| `xrr_net_client.script:315`: `OnPlaySound` anchors the sound to its object | `IsMirrorOrCorpse(np_id)`, so an owned object never raises a local AI-hearing event | anchor to `level.object_by_id(np_id)` unless it is `db.actor`. No AI runs on a peer to hear it (inferred). It is also only the fallback: the engine plays mirror sounds through their own `CSoundPlayer` (`xrRazom/net/xrr_rpc_world.cpp:417`) |
| `xrr_net_client.script:334`: `resolve_live_target` | `IsMirrorOrCorpse(host_id) && alife_object(host_id)`, ahead of a section-checked fallback for "peer ids still allocated independently" | `xrr_is_host_owned(host_id)`: the record at that id is the host's, which excludes shadows. The section-checked fallback stays for non-host-owned records |

**The mod contract changes.** The guides document both methods for third-party scripts. When this
lands:
- `docs/guides/lua_api.md:539-540`: remove the `IsMirror` and `IsMirrorOrCorpse` rows. Point at
  `XrrIsConnected()` for the "is this NPC the host's" question and at `IsPlayerDummy` for avatars.
- `docs/guides/modding_guide.md:172`, rule 3 becomes:

  > **Never run NPC logic on the host's creatures.** On a peer (`XrrIsConnected()` is true), every
  > stalker and monster is the host's, alive or dead: it runs no AI and takes no scheme, brain, timer
  > or loot logic from your mod. Run that logic on the host only. A player avatar is identified with
  > `XrrPlayers():IsPlayerDummy(obj:id())`.

No compatibility alias is kept: nothing outside the tree calls the methods, and an alias would
preserve a per-object question whose answer is constant on a peer.

### Cost

- `xrr_peer_world()` is a bool read, cheaper than today's hash probe.
- The object form adds one `smart_cast`, and only in generic code.
- The class-method sites, which are most of the hot ones (UpdateCL, shedule, animation), need no cast.
- The server-entity form does an a-life registry lookup plus the shadow-set probe. It runs only at
  the cold id sites: the offline handler, the spawn and online drains, release refusal and online
  blocks.

### The class rule is a contract

`(CCustomMonster || CAI_Crow)` and "creature record minus actor, `CSE_ALifeCreaturePhantom`,
shadows" must stay equal to what the host sends: `xrr_creature_rides_rows` plus the record kinds
(crows, psy-dog phantoms, avatars, the host actor).
- **The server-entity rule can be shared.** One classifier beside `xrr_creature_rides_rows`, called by
  the host's send filter and by `xrr_is_host_creature_se`.
- **The object rule cannot.** `(CCustomMonster || CAI_Crow)` is a separate statement about engine
  classes, and it carries a comment pointing at the classifier.

The failure mode is a **frozen local creature.** Something new on the peer spawning a creature of a
mirrored class, such as a mod calling `level.spawn_item` with a monster section, would be gated like a
mirror: no AI and no driver. Today the same creature would run peer-authored AI. A statue is the more
visible and safer failure.

## 4. Stages

Each stage is its own commit and its own in-game test.

1. **Avatars to their own registry, with no behaviour change.**
   - **1a.** `register_player_dummy` stops adding to the mirror set. The sites that reach avatars take
     `xrr_is_remote_authored` / RA-live, while the mirror set still exists; the avatar term is the
     class (§3).
   - **1b.** Move the avatar state to the player module.
2. **Flag, class rule and shadow set replace membership, with no behaviour change.**
   - Add `xrr_peer_world()` and the shadow set.
   - Switch every site to the form §5 lists, keeping today's live/corpse semantics through the live
     forms.
   - Remove `m_client_ids`, `m_corpse_ids` and `m_never_onlined`; add `on_mirror_died` and the
     host-death guard.

   One window changes: a mirror killed *locally* (Lua kill, crow) reads dead from its own
   `SetfHealth(-1)` instead of from the host's `NPC_DIED` a round trip later (§6).
3. **Widenings, one commit per site group.** The rows marked **Δ** in §5 drop the live form where
   today's corpse exclusion is wrong or pointless.
4. **Separate fixes** found by the audit (§7), each in its own commit.

## 5. Per-site verdicts

Verdicts:

| Code | Meaning |
|---|---|
| **PW** | `xrr_peer_world()`, in a creature-class method |
| **PW-live** | `xrr_peer_world() && g_Alive() && !in_flight` |
| **NM(o)** | `xrr_is_npc_mirror(obj)` |
| **HC(se)** | `xrr_is_host_creature_se(se)` |
| **RA** / **RA-live** | remote-authored, without and with liveness |
| **=** | the stage-2 result equals today |
| **Δ** | a stage-3 change; the note says what changes |

### 5.1 Creature methods (peer only, mirrors only)

| Site | Gates | Verdict | Note |
|---|---|---|---|
| `ai/monsters/basemonster/base_monster.cpp:355` | skips grouping behaviour | PW = | inside `if (g_Alive())` |
| `base_monster.cpp:359` | mirror anim pair instead of `control().update_frame()` | **PW-live** = | the mirror branch has no alive check; a corpse would select and play animations over its ragdoll |
| `base_monster.cpp:370` | yaw from `NET_Last` | PW = | already `&& g_Alive()` |
| `base_monster.cpp:399` | shedule: auras and physics only | PW-live = | PW alone would also skip eyes, anti-aim and morale on corpses; harmless, not worth a stage |
| `base_monster.cpp:478` | `Hit` relays to the host | PW = | the `\|\| xrr_is_mirror_corpse` OR and its comment go |
| `ai/monsters/basemonster/base_monster_script.cpp:548` | `GetCurrentEnemy` returns the host enemy | PW-live = | `VERIFY(g_Alive())` is its contract |
| `ai/monsters/poltergeist/poltergeist.cpp:206` | applies host `m_pp_factor` | **PW-live** = | PW alone would keep a stale screen tint on a corpse |
| `poltergeist.cpp:509` | skips `ability()->update_schedule()` | PW **Δ** | today a corpse ticks `CPolterFlame`, including its RayPick test hits |
| `ai/monsters/pseudodog/psy_dog.cpp:217` | phantom `net_Spawn` fixes `m_parent_id` | PW = | phantoms spawn alive |
| `psy_dog.cpp:322` | phantom `Hit`: relay, forget, destroy | PW = | phantoms are destroyed, never dead |
| `ai/monsters/zombie/zombie.cpp:170` | no local fake death in `Hit` | PW = | `if (!g_Alive()) return` first |
| `zombie.cpp:224` | Lua `fake_death_fall_down` refused | PW **Δ** | today a Lua call on a corpse runs `ta_activate` |
| `ai/stalker/ai_stalker.cpp:1024, 1065, 1125, 1240` | object handler, rotation, `NET_Last` anim and physics, sight | PW = | each already inside or `&&` with `g_Alive()` |
| `ai_stalker.cpp:1140` | aim-target head tracking | PW = | nested in 1125; the test can be dropped |
| `ai_stalker.cpp:1372` | shedule skips Think/AI | PW = | the `\|\| (peer && !g_Alive())` term collapses; rewrite its comment |
| `ai/stalker/ai_stalker_fire.cpp:277` | `Hit` relays to the host | PW = | OR and comment go |
| `ai_stalker_fire.cpp:472, 500` | `OnItemTake` / `OnItemDrop`: plain `CInventoryOwner` path | PW **Δ** | a corpse skips `planner().add_item/remove_item`; harmless |
| `CustomMonster.cpp:367` | shedule returns before `inherited::shedule_Update` | **PW-live** = | pairs with `GameObject.cpp:1112`; PW alone would cut the monster corpse's binder tick |
| `CustomMonster.cpp:525, 548, 561, 566` | `NET` queue handling | PW = | only consumer is the alive-gated XFORM block |
| `CustomMonster.cpp:584` | `UpdatePositionAnimation` | PW = | `&& g_Alive()` |
| `CustomMonster_inline.h:114` | refuses local `set_invulnerable` | PW **Δ** | corpse schemes don't write it; negligible |
| `object_handler.cpp:174` | `weapon_bones` trusts the synced `strapped_mode` | PW **Δ** | today a corpse is forced unstrapped every frame even when the host keeps the weapon strapped |
| `stalker_animation_manager.cpp:148`, `stalker_animation_manager_impl.h:36, 44`, `stalker_animation_manager_update.cpp:244` | mirror animation inputs | PW = | behind `update_impl`'s alive gate |
| `ai/trader/ai_trader.cpp:251` | skips `UpdateInventoryOwner` for a mirror | **delete** = | **never true today:** a `CAI_Trader` is a `CSE_ALifeTrader`, not a creature, so it rides the cut and was never in the mirror set. The previous draft's "M" was wrong |

### 5.2 Shared entity code (mirrors and avatars, both machines)

| Site | Gates | Verdict | Note |
|---|---|---|---|
| `entity_alive.cpp:223` | skips condition decay, particles, wounds and the local `KillEntity` | RA-live = | a corpse keeps its blood and fire particles. The `KillEntity` branch cannot fire on a live mirror: the hit echo keeps health above zero until `NPC_DIED` (`xrRazom/net/xrr_rpc_npc_hit.cpp:352-355`), the bulk never streams a dead creature (`xrRazom/ai/xrr_ai_broadcast.cpp:927`), and scripted health writes are refused. A new health writer must keep that floor |
| `entity_alive.cpp:337` | `Die` skips `RELATION_REGISTRY KILL` | RA = | runs before `inherited::Die`; not live-gated |
| `GameObject.cpp:1112` | script binder `shedule_Update` | **RA-live** = | **load-bearing.** A peer corpse's binder runs `bind_monster`'s dead branch (`gamedata/scripts/bind_monster.script:58-81`), which installs the `use_object` loot callback that peer mutant looting depends on. Test the flag first, then cast, since this runs for every scheduled object. The redundant dummy term goes. `CPhantom` falls outside the class rule and keeps its binder, as today |
| `InventoryOwner.cpp:344, 517, 536, 551, 568` | suppress the Lua item take / drop / belt / ruck / slot callbacks | **RA-live** = | peer corpse looting fires `npc_on_item_drop/take` for `ui_inventory`, `xr_corpse_detection` and `release_item_manager`. 551 can fire inside `Die()`, which the guard covers |
| `InventoryOwner.cpp:389` | comment only | — | "corpse-channel clones" describes the old model; rewrite |
| `alife_trader_abstract.cpp:276` | keeps a `!can_save` child on a-life offline | HC(se) \|\| avatar class = | traders are not host creatures, as today |

### 5.3 Weapons and projectiles (mirrors and avatars, both machines)

These run on the host for avatars, so they take the dummy term. Without it, a host-side avatar would
throw and fire for real.

| Site | Gates | Verdict | Note |
|---|---|---|---|
| `Bolt.cpp:34` | `CBolt::Throw` body | RA = | host avatar throw pose runs this state machine |
| `Missile.cpp:206` | `spawn_fake_missile` | RA **Δ** | today a mirror killed mid-windup can spawn a fake missile on the peer |
| `Missile.cpp:610` | `CMissile::Throw` launch + `xrr_send_grenade_throw` | RA **Δ** | today a corpse reaching `eThrow` launches a real local grenade (inferred reachability) |
| `ShootingObject.cpp:458` | `SendHitAllowed`: replay bullets deal no damage | RA **Δ** | the only damage gate for host-side avatar replay bullets; today a residual burst on a fresh corpse deals damage |
| `Explosive.cpp:419` | frag `SendHits = false` for a puppet initiator | RA **Δ** | `Initiator()` is an id read at detonation; resolve the object, else the server entity. Today a thrower killed during the fuse reads "not a mirror", so the peer copy deals frag damage. The server-entity fallback only helps a thrower that was never an object here: when the thrower's object is destroyed, `CExplosive::net_Relcase` resets the initiator to the grenade itself. See §7 |
| `Explosive.cpp:780` | no blast to players for a puppet initiator | RA **Δ** | same window; the dummy term at :783 is redundant (avatars are `CActor`) |
| `Weapon.cpp:1878` | no misfire roll for a replayed weapon | RA = | drop the redundant dummy-or-mirror |
| `WeaponRG6.cpp:71` | re-chambers the next fake rocket | RA = | load-bearing for host avatars |
| `WeaponMagazinedWGrenade.cpp:412` | skips `xrr_on_weapon_shot` | RA =, or delete | redundant: `xrr_on_weapon_shot` filters non-local actors, the peer and dummies itself (`:530-545`) |

### 5.4 xrRazom internals

| Site | Gates | Verdict | Note |
|---|---|---|---|
| `xrr_mirror_registry.cpp:135` | `resolve_obj`: a wire id reaches only a remote-authored object | RA on `net_Find` (NM(o) \|\| dummy) = | callers include ids that can be avatars: the NPC bulk (`xrr_mirror_apply.cpp:514`, `:652`, which carries the player-proxy bits), hit attackers (`xrr_rpc_npc_hit.cpp:319`), weapon changes, corpse and trade lookups. Shadows are never objects; phantoms and traders fail the class rule |
| `xrr_mirror_registry.cpp:183, 196` | `remove`, `teardown_registered` | — | erase per-id state; no membership left to drop |
| `xrr_mirror_registry.cpp:219-227` | `sample_stats` | — | count NM(o) while walking the level's objects, or drop the stat |
| `xrr_mirror_registry.cpp:232` | `move_to_dead` entry guard | — | becomes `on_mirror_died` |
| `xrr_mirror_registry.cpp:314` | `set_actor_goodwill` | HC(se) \|\| dummy = | cached per id until the object exists, as today |
| `xrr_mirror_registry.cpp:350` | `xrr_script_health_write_refused` | RA = | stops a scripted corpse revive |
| `xrr_mirror_registry.cpp:455` | `xrr_mirror_forget` (psy-dog phantom) | — | erase per-id state |
| `xrr_mirror_registry.cpp:555-557` | `xrr_peer_blocks_online` exemptions | HC(se) \|\| dummy = | the blocked rest is shadows (pinned anyway) and peer phantoms, as today |
| `xrRazom/mirror/xrr_mirror_spawn.cpp:182` | `note_script_anim` stores an add | PW-live on the object, else HC(se) = | let a clear (0xFF) through |
| `xrr_mirror_spawn.cpp:367, 394, 593` | `holds_entity`, claim teardown, record ownership | HC(se) = | `holds_entity` already says liveness is no part of it |
| `xrr_mirror_spawn.cpp:519-526` | `adopt_row`: dead row to the corpse set | — | no set to choose; the row's health says dead |
| `xrr_mirror_spawn.cpp:599` | dead record + alive rows = another creature | HC(se) && dead = | object first if online |
| `xrr_mirror_spawn.cpp:708` | `refresh_from_rows` dead → `move_to_dead` | — | becomes `on_mirror_died` |
| `xrr_mirror_spawn.cpp:756` | `first` log flag from `m_never_onlined` | — | drop the flag or the line |
| `xrr_mirror_spawn.cpp:784` | no setup push for a corpse | HC(se) && dead = | server entity only; consistent |
| `xrRazom/mirror/xrr_mirror_apply.cpp:652` | bulk accept (`is_mirror_or_corpse`) | RA: `resolve_obj`, else HC(se) for the offline position write = | the bulk carries avatars |
| `xrr_mirror_apply.cpp:697, 725` | health / torch refused on a corpse | object `g_Alive()` = | already object-based |
| `xrRazom/net/xrr_rpc_alife.cpp:40, 79, 181` | teardown log flag; offline of a non-mirror; `NPC_DIED` registered vs queued | HC(se) = | |
| `xrr_rpc_alife.cpp:69` | `ENTITY_OFFLINE` refused for a corpse | HC(se) && dead = | object first, server-entity fallback; see §6 for the local-kill window |
| `xrRazom/net/xrr_rpc_npc_hit.cpp:346, 408` | hit-echo apply; `xrr_on_mirror_hit` send | NM(o) = | both cast to `CCustomMonster` already |
| `xrRazom/net/xrr_rpc_world.cpp:417` | sound through the mirror's `CSoundPlayer` | NM(o) **Δ** | today a corpse falls back to positional Lua `OnPlaySound`; bone-attached is better |
| `xrRazom/net/xrr_net_level_change.cpp:446-448` | comment only | — | the flag now holds this lifetime; reword |
| `xrRazom/sync/xrr_alife_send.cpp:177, 202` | no rebroadcast of puppet script anims | — | **delete**: host-only, callers are `CAI_Stalker`-only, and the host has no npc mirrors |
| `xrr_alife_send.cpp:217` | no attach-state broadcast for puppets | — | **delete**: redundant with the `CAI_Stalker` cast at :222 |
| `xrr_alife_send.cpp:634, 654` | death echo | guard | §3 |
| `xrRazom/sync/xrr_grenade_send.cpp:46` | no relay of a puppet's NPC grenade | — | wrong shape: should be `!is_host() → return` (§7) |
| `xrRazom/sync/xrr_item_snapshot.cpp:43` | host attach state to npc-mirror items | PW-live on the parent object = | `mirror && !dummy` is exactly the npc term; plain NM(o) would let a corpse follow the host's attach state, plausibly fine |
| `xrRazom/sync/xrr_npc_info_sync.cpp:35` | `online_mirror` for `NPC_INFO` + companion roster | NM(o) for the apply **Δ**; PW-live for `companion_count` | NM(o) alone would list dead companions in the roster |
| `xrr_npc_info_sync.cpp:71, 132` | block peer-local `npcx_` writes; infos at `net_spawn` | HC(se) / NM(o) **Δ** | extends both to corpses; better |
| `xrRazom/sync/xrr_npc_lock.cpp:161, 173, 237` | `is_trader`, talk hint, log | NM(o) **Δ** | vanilla `is_trader` is not alive-gated; the talk path checks `g_Alive()` first |
| `xrRazom/sync/xrr_pda_role.cpp:47` | role spot anchors only on a mirror | HC(se) **Δ** | today a host removal for a just-killed NPC (:126) skips `RemoveMapLocation` and leaves a stale spot on the corpse |
| `xrRazom/sync/xrr_squad_sync.cpp:607` | squad mark on the commander mirror | PW-live on `net_Find` = | a dead commander would hold the mark until the host re-picks |
| `xrRazom/sync/xrr_possession.cpp:706` | spike move: nearest holder among the mirrors | walk the level's objects near the actor with RA-live = | it iterates `client_ids()`, which disappears. Today it also visits avatars on the peer; check whether that is wanted |
| `xrRazom/sync/xrr_tag_sync.cpp:279, 306` | entity tag on a host-addressable creature | NM(o) = | `g_Alive` already checked; keep `!xrr_is_player_dummy` for the host branch |
| `xrRazom/sync/xrr_telekinesis_sync.cpp:286`, `xrr_relation_sync.cpp:669`, `xrr_mutant_loot_sync.cpp:21, 32, 106, 140` | telekinesis grabber, community change, mutant loot | HC(se) \|\| dummy = | |
| `xrRazom/sync/xrr_corpse_sync.cpp:526` | peer corpse drag goes to the host | NM(o) && dead = | see §6 |
| `xrRazom/sync/xrr_entity_release.cpp:154, 261` | `host_owns`; squatter release refused | HC(se) \|\| dummy = | **the shadow set's reason to exist** |
| `xrRazom/net/xrr_net_script.cpp:762, 764` | Lua `IsMirror`, `IsMirrorOrCorpse` | — | **delete** both bindings (§3 Lua) |

### 5.5 Lua call sites

The four callers take the replacements in §3 Lua: `xrr_patch_client.script:48, 725` and
`xrr_net_client.script:315, 334`. They change in stage 2, together with the binding removal. The 28
`IsPlayerDummy` sites are avatar-only already.

## 6. Risks

- **The class rule must track what the host sends** (§3). Keep it and `xrr_creature_rides_rows` in
  one place.
- **Peer-local creatures of a mirrored class freeze.** No vanilla script or GAMMA mod spawns one, but
  `level.spawn_item` is ungated and the debug spawner can. Spawning on the peer is already discouraged
  (`feedback-no-debug-spawn-on-peers`).
- **A new a-life boot path must pass `xrr_on_alife_load`,** or the flag stays clear and mirrors run
  un-gated. Every path today does (§3).
- **The destroy window after a release.** An object waiting for its `GE_DESTROY` after
  `teardown_registered` is un-gated today, because it has left the set. Under the class rule it stays
  gated until destroyed. This is a difference inside a stage labelled "no behaviour change", almost
  certainly benign: gated is the safer state for an object nothing drives.
- **Local-kill window (stage 2).** A mirror killed by a peer-side Lua `kill()` or a peer-shot crow reads
  dead from its own `SetfHealth(-1)`, about a round trip before the host's `NPC_DIED`. Corpse drag
  (`xrr_corpse_sync.cpp:526`) would send `CORPSE_DRAG` for an NPC still alive on the host, and
  `ENTITY_OFFLINE` is refused for it. If the host refuses the kill (invulnerable, or offline on the
  host), the peer keeps a corpse of a live NPC, as it does today.
- **The above-zero health floor is load-bearing** for `entity_alive.cpp:223` (§5.2).
- **`GameObject.cpp:1112` and `CustomMonster.cpp:367` move together.** Changing one without the other
  cuts the binder tick on monster corpses and breaks peer mutant looting.
- **The host-death guard must wrap every host-driven `Die()`.** A missed site echoes
  `PEER_NPC_KILLED`. The host drops it (`!victim->g_Alive()`), but the live checks inside that
  `Die()` read alive.
- **Shadow release must reach the set.** Hooking the a-life release rather than `release_shadow`
  covers every path. A leaked id would make a later host creature at that id read as a shadow.
  Clearing the set with the flag bounds the leak to one level.

## 7. Separate fixes found by the audit

None of these is part of the change. Each is its own commit.

- **Grenade provenance: fixed.** The `Explosive.cpp` frag and player-blast gates read the initiator at
  detonation, and `CExplosive::net_Relcase` resets it to the explosive when the initiator's object is
  destroyed (offline or released). `CExplosive::SetInitiator` now decides provenance while the
  initiator still resolves and keeps the mark. That covers the grenade replay drain and every launcher
  round (RG6, RPG-7, underbarrel, SSRS). A thrower's own relayed throw names the local actor and is
  never marked. One host-side consequence: a peer that disconnects during its grenade's fuse leaves the
  host's copy inert, where it used to deal the frags.
- **`xrr_grenade_send.cpp`: fixed**, returns unless on the host.
- **`CAI_Stalker::Die`'s ammo `GE_DESTROY`: fixed.** It went straight to the local server, past every
  Lua release guard, and followed the mirror's own active slot. In a peer world the pass is skipped;
  the host's destroys reach peers as `ITEM_REMOVE` (`state_held_item_removal`). Until it arrives the
  peer corpse still shows that ammo; a take in that window is the host's to refuse.
- **A peer stalker corpse replays its live logic chain: fixed.**
  - **Setup.** A mirror that onlines alive sets up its `[logic]` at `net_spawn`. With
    `m_smart_terrain_id` at 0xffff, `setup_gulag_and_logic_on_spawn` falls through to
    `xr_logic.initialize_obj`, which reads the section's `custom_data` or the row's `m_ini_string`.
  - **Frozen.** Its binder never ticks while it is alive (`GameObject.cpp:1112`), and no stalker
    section is replicated, so its `active_section` stays at the spawn pick.
  - **Replay.** Once it dies online, `xr_motivator`'s dead branch calls
    `try_switch_to_another_section` every update, against the peer's actor. That walks the switches
    the host took while the NPC lived, `%effects%` included, and re-activates schemes on a corpse.
    Vanilla never does this: the host's corpse already sits in its last section.
  - **Exposed.** The 369 creature sections with their own `custom_data` (Bar arena, Warlab,
    Monolith control, Yantar tunnel, labs), 41 of them with effects in the spawn section. Sim
    stalkers get `default_custom_data.ltx` (`active = nil`), which is what `corpse_gates.lua`
    logged. A mirror that onlines dead never reaches `initialize_obj`.
  - **Other callers in the class.**
    - A monster has no per-tick switch: `bind_monster`'s dead branch returns at
      `gamedata/scripts/bind_monster.script:84`. It switches once at death, in `mob_death`'s
      `death_callback`.
    - A dialog's `dialogs.update_npc_dialog` action switches a live mirror (one Zaton dialog).
  - **Effects in vanilla content.** `=make_enemy` between AI-less mirrors (`bar_arena_stalker_4_1`
    on its first dead tick in a fight), a 0.001 `=hit_npc_from_actor` that the corpse hit relay
    forwards, and a `=destroy_object` that the release guard refuses. Actor info grants are
    idempotent (`inventory_owner_info.cpp:47-56`, `:126`). No vanilla `[death]` or `mob_death`
    section has a condition, so the death grants repeat the host's.
  - **Risk.** Mod logic that does real work, judged against the peer's actor.
  - **Fix.** A general gap: the gated live tick and the ungated dead tick disagree.
    `xrr_patch_client.script` wraps `try_switch_to_another_section` to return false while
    `XrrIsConnected()` when `db.storage[id].stype` is stalker or mobile. `CAI_Trader` binds as
    `stype_trader` (`bind_trader`) and keeps its logic. It costs one compare per call, and a
    corpse's section stays frozen, which nothing reads afterwards.
- **`CAI_Trader::Think` / `ProcessScripts`: no defect.** `Think()` is empty, and the trader is no
  creature: it rides the world cut and is the peer's own. `ProcessScripts` runs only actions the peer's
  own scripts queued for it.
- **Stale comments: fixed** in `alife_dynamic_object.cpp`, `xrRazom/net/xrr_rpc_alife.cpp` and
  `xrRazom/mirror/xrr_mirror_apply.cpp`. The others were rewritten or deleted with their sites.

## 8. Docs to update when it lands

- `docs/guides/world_sync_creatures.md` §MirrorRegistry. Its five reasons why membership cannot be
  derived are answered here: avatars are their own registry, task shadows are the shadow set, the
  corpse edge is the guard, teardown is the flag's lifetime, and the cost is lower.
- `docs/guides/lua_api.md:539-540` and `docs/guides/modding_guide.md:172`: the rewrite in §3 Lua.
- `CLAUDE.md` §Engine injection pattern: the predicate list, and the rule "never `Local()`/`Remote()`"
  now reads "`xrr_peer_world()` / `xrr_is_npc_mirror`".

## 9. In-game checks

| Stage | Scenario | Pass |
|---|---|---|
| 1, 2 | Host kills an NPC next to the peer | the peer ragdolls it, no `PEER_NPC_KILLED` in the peer log, the peer can loot it |
| 1, 2 | Peer kills an NPC | the host's `NPC_DIED` comes back; one death on both |
| 2 | A Lua `kill()` on the peer; a crow shot by the peer | one `PEER_NPC_KILLED`, the host kills it |
| 1, 2 | Peer loots a mutant corpse | the loot UI opens (binder `use_object` installed) |
| 1, 2 | Join next to existing corpses | the corpses are lootable, with no setup applied to them |
| 1 | The host avatar throws a grenade and a bolt, and fires at an NPC | no real projectile or damage authored on the host by the replay |
| 2 | A task with a shadow target; complete it | the shadow is created, then released (no "release blocked on peer" for its id) |
| 2 | Psy antenna / `xrr_peer_phantoms` phantoms near the peer | they spawn, attack and vanish as today |
| 2 | Disconnect the peer mid-fight; cross-level transition; same-level reload | no AI on mirrors during teardown, no crash, and mirrors gated again on the next level |
| 2 | Force a corpse's offline/online edge (`xrr_goto` both players away and back) | the corpse stays, `ENTITY_OFFLINE` refused |
| 3 | A thrower killed during its grenade fuse | the peer copy deals no damage |
| 3 | A companion dies | the companion roster drops it |
