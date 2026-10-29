# Player sync: how another player's body is fed

This guide describes how each player's body reaches the other machines and is kept current:
- the messages that carry a player's movement, gear, weapon use, gestures and death;
- how a join seeds them, and how the receiving body applies them;
- the main hazard of the design: the body is a `CActor`, but it is not the player;
- how the host keeps a player's progress, faction and disguise;
- the wounded-and-rescue feature.

What the other players see on their HUD and map is in [coop_ui.md](coop_ui.md).

Engine facts about the body itself are in [actor-avatar-npc.md](../engine/actor-avatar-npc.md): what
`CXrrPeerAvatar` overrides, the real inventory it holds on the host, local-view landmines in `CActor`
code, weapon replay, torso animation, class tests and the identity swap. This guide links there
instead of repeating them. How the host's world reaches a peer is in
[world_sync_overview.md](world_sync_overview.md); players are not rows there.

Where files live:
- `core/`, `net/`, `sync/`, `mirror/`, `player/` and `ui/` are under `src/xrGame/xrRazom/`.
- A bare engine file (`Weapon.cpp`, `Missile.cpp`, `Actor_Network.cpp`) is in `src/xrGame/`.
- A `*.script` is in `xrRazom/gamedata/scripts/` unless it is named as vanilla.

## Contents

- [The model](#the-model)
- [The registry](#the-registry)
- [The channels](#the-channels)
- [Join seeding](#join-seeding)
- [How the avatar applies state](#how-the-avatar-applies-state) — movement and interpolation, flags,
  equipment, weapons and throws, gestures
- [A CActor is not the player](#a-cactor-is-not-the-player) — the guard idioms, a GAMMA triage rule
- [The player's record](#the-players-record) — PeerDb, rank and reputation, statistics
- [Faction, goodwill and disguise](#faction-goodwill-and-disguise)
- [Wounded and rescue](#wounded-and-rescue)
- [Decisions that stand](#decisions-that-stand)
- [Known gaps](#known-gaps)
- [Where the code lives](#where-the-code-lives)
- [Log lines](#log-lines)

## The model

**Each player is one `CXrrPeerAvatar` on every other machine.** The host spawns an avatar for each
peer. A peer holds an avatar for the host's actor and one for every other peer, never one for itself.
The avatar is a `CActorMP` → `CActor`, so the engine's own remote-actor path animates it
(`shedule_Update`'s non-control branch, `make_Interpolation`, `g_SetAnimation`). xrRazom feeds that
path; it does not copy it.

**The owner is the authority for its own player.** Each machine sends the state of its own actor.
The host relays a peer's state to the other peers. Health, death, wounded state, rank, reputation and
statistics are decided by the machine whose player it is. The host decides what its world decides:
NPC hostility, disguise exposure, faction relations, and the missiles a player throws.

**The host keeps every peer's record.** PeerDb (`player/xrr_peer_db.*`) holds what a peer must get
back after a rejoin or a level change: gear, inventory, rank, reputation, money, statistics, condition,
faction, disguise. It is saved beside the host's save (`<save>.xrr_peers`). A peer has no save of its
own, so this record is the only memory of its player.

## The registry

**`XrrPlayerDummyRegistry` maps each player's netid to its avatar's ids.**
`XrrNetManager::register_player_dummy(peer_netid, host_id, client_id)` fills it; code reads it through
`mgr->dummies()`.
- On the host, the avatar is spawned at `CLIENT_READY` (Lua `OnClientReady` in `xrr_net_server.script`
  → `player/xrr_peer_proxy.cpp`) and registered with `host_id == client_id`.
- On a peer, the host's and the other peers' avatars arrive in the online bulk, and the drain
  registers them.
- The host's own actor is id 0, and id 0 reads as each receiver's own actor. So its avatar goes out
  under a minted wire id (`host_actor_wire_id`, `player/xrr_peer_proxy.cpp`).
- `dummies().host_id(netid)` returns 0 for "no avatar".

From Lua, `XrrPlayers():IsPlayerDummy(id)` takes the local object id: pass `obj:id()`.

## The channels

All rows are in the "Player sync" section of `net/xrr_msg_table.h`. Most receivers are in
`net/xrr_rpc_player_sync.cpp`, which hands each message to `player/xrr_peer_avatar.cpp`. The senders
are spread out: `player/xrr_player_sync.cpp` (state, equipment, death, push),
`net/xrr_rpc_player_sync.cpp` (weapon edges, gestures), `XrrNetManager::flush_actor_shots` (shots),
`sync/xrr_grenade_send.cpp` (throws), `net/xrr_rpc_npc_hit.cpp` (avatar hits, both ways) and
`net/xrr_item_intent_send.cpp` (item intents).

| Message | Lane | Route | Carries |
|---|---|---|---|
| `PLAYER_STATE` | unreliable | owner → host → others | Pose, health, flags, movement word, lean, radiation, physics slice |
| `PLAYER_EQUIPPED` | reliable | owner → host → others | Visual, armor, weapon, slot, addons, hand device, fire mode, launcher mode, lights, helmet, item ids |
| `WPN_STATE_EDGE` | reliable | owner → host → others | One state edge of the held item |
| `ACTOR_SHOTS` | reliable | owner → host → others | Exact shell count this tick, plus the fire ray |
| `PLAYER_GRENADE_THROW` | reliable | thrower → host → all | Launch origin and velocity; the host mints the missile |
| `PLAYER_DIED` | reliable | owner → host → others | The only death of an avatar |
| `PEER_ACTOR_HIT` | reliable | hitter → host → victim | A hit on an avatar, applied by its owner |
| `PEER_ANIM` | reliable | owner → host → others | Item use, instruments, gestures, cancel |
| `PEER_PUSH` | reliable | pusher → host → target | A push on an idle avatar |
| `PLAYER_INVENTORY`, `REQUEST_INVENTORY`, `PLAYER_QUICKSLOTS` | reliable | peer ↔ host | Full inventory snapshot (recovery, on demand), quickslot assignments |
| `ITEM_INTENT` | reliable | mostly peer → host | Per-item reports and verbs, including drop (`XRR_INTENT_DROP`) and ground pickup (`XRR_INTENT_TAKE_GROUND`) |

**`PLAYER_STATE` is a delta stream with a heartbeat.** The period is the cvar `xrr_player_sync_ms`
(default 60 ms). Every 8th tick is a heartbeat that carries the full mask
(`compute_player_delta_mask`). Between heartbeats:
- `AI_POS`, `AI_YAW`, `AI_AIM` and `PLAYER_PHYS` go every tick. The receiver arms its interpolation off
  `PLAYER_PHYS`, and that slice is coherent only beside `AI_POS`. A seated player sends no
  `PLAYER_PHYS`.
- `AI_FLAGS` also goes every tick (7 bytes), so a lost movement edge heals on the next packet. It holds
  the flag byte, slot, visual tier, and a `u32` movement word whose high bits carry
  `XRR_MSTATE_WOUNDED` and `XRR_MSTATE_SEATED`.
- `AI_HEALTH`, `PLAYER_RADIATION` and `PLAYER_LEAN` (torso roll) go when they pass a threshold.
- `PLAYER_VEL` goes while the actor moves and on the stop sample. It is `NET_SavedAccel`, an
  acceleration, not a speed ([local-view landmines](../engine/actor-avatar-npc.md#local-view-landmines-in-cactor-code)).
- `AI_WEAPON_STATE` is sent only by `send_full` ([join seeding](#join-seeding)).

**`PLAYER_EQUIPPED` is polled.** The sender compares its gear every 250 ms and sends on change; a join
sends it from `send_full`. The detector field holds whatever device is in the hand: detector,
binoculars or PDA. `XRR_WPN_MODE_UNSTATED` means "no fire mode". Item ids of `0xFFFF` mean an empty
slot. A packet shorter than expected is dropped whole, so it never reads as "naked". The host also
files each one into PeerDb (`capture_player_equipped`).

**`WPN_STATE_EDGE` carries what a sampled stream would miss.** Three engine sites send it, each for
the local actor's own held item:
1. `CWeapon::SwitchState` (`Weapon.cpp`, gated on `ParentIsLocalActor()` and the active item):
   `eReload`, `eBore`, `eIdle` when it leaves a reload, and knife `eFire` / `eFire2` (a knife never
   reaches `OnShot`);
2. `CMissile` (`Missile.cpp`): missile edges, with sub-state `XRR_WSE_SUB_MISSILE`;
3. the grenade-launcher flip in `CWeaponMagazinedWGrenade`: `eSwitch`, carrying the mode after the
   flip.

Gun fire never rides it (that is `ACTOR_SHOTS`), and nor does aiming (that is `FLAG_AIM`). The receiver
is `apply_weapon_edge`.

**`ACTOR_SHOTS` replays real shots.** The avatar stores the sender's ray (`set_shot_ray`), then
`fire_mirror_shells` refills the weapon and fires it through the real `kWPN_FIRE` path. The bullets do
no damage on the observer: `CShootingObject::SendHitAllowed` returns false for a remote-authored
shooter (`xrr_is_remote_authored_or_corpse`), because the damage is dealt where the shot was fired.

**Health is the owner's.** `CXrrPeerAvatar::Hit` never applies damage. It relays the hit to the owner
(`xrr_relay_npc_hit_to_peer` on the host, `xrr_send_peer_actor_hit` on a peer), and the owner's health
returns in `PLAYER_STATE`. `apply_player_state` keeps streamed health above zero, so only
`PLAYER_DIED` kills an avatar (`apply_death`). The host zeroes the peer's PeerDb health on that edge,
because the sampled stream stops before the killing blow arrives.

**`PEER_PUSH` moves an idle player.**
1. **Pusher:** after 150 ms of contact with an avatar, it sends `PEER_PUSH` to that avatar's owner.
2. **Target:** it acts only if its own player has given no movement input for 30 s
   (`xrr_player_sync_is_afk`). It then applies the push as a walking force, so ordinary collision
   stops it at a wall.
3. **Everyone:** the target's own `PLAYER_STATE` carries the move.

## Join seeding

1. **Host:** right after spawning the joiner's avatar, it calls `xrr_player_sync_send_full(peer)`.
   This sends the host's own `PLAYER_STATE` and `PLAYER_EQUIPPED` to the joiner.
2. **Peer:** it answers with its own `send_full`, once, on the first `PLAYER_STATE` that arrives with
   no restore pending (`pending_restore().has_pending()`). While a restore is pending its equipment
   is still empty, and empty equipment would wipe its PeerDb gear on the host.
3. **`send_full`** is reliable. It adds `AI_WEAPON_STATE`, so a joiner sees a player who is mid-reload.
   It leaves out `PLAYER_PHYS`, so the receiver hard-places the body instead of interpolating from
   nowhere.
4. **A `PLAYER_EQUIPPED` that arrives before its avatar exists** is parked by netid
   (`dummies().defer_player_equipped`). `CXrrPeerAvatar::on_mirror_setup` applies it in the setup drain.
   A live `PLAYER_EQUIPPED` clears the parked one, so the drain never replays an older snapshot over
   a newer one.

## How the avatar applies state

### Movement and interpolation

`apply_player_state` builds a vanilla net-update snapshot and hands it to `CActorMP::process_packet`
and `postprocess_packet`, which xrRazom made protected for this. It then does the three things
vanilla's `M_CL_UPDATE` handler did, because the RPC path bypasses that handler:
1. **`Level().UpdateDeltaUpd`.** It is the only writer of `lvInterpSteps`. Without it the interpolation
   window is zero, and every correction is a near-snap (stutter and teleports at 100 ms ping).
2. **A pinned window.** Adaptive interpolation (`net_cl_interpolation 0`) measures one process-wide
   update spacing, and several interleaved avatar streams halve it. So when adaptive mode is on, the
   avatar pins the default fixed window (`Level().SetInterpolationSteps`). Vanilla declared
   `SetInterpolationSteps` but never defined it; xrRazom gave it a body. Do not remove the pin.
3. **`Level().SetNumCrSteps`.** It is the only setter of `m_bNeed_CrPr`. Without it client-side
   prediction never runs and the body freezes. The step count comes from the measured lag, at least 1.

It also refreshes `NET_Last` on every packet (the join seed ships no physics slice) and normalizes
the wire torso yaw (the sender's camera yaw is unbounded). The movement word is applied as sent.
A seated avatar is never placed, because the car holds its body.

**The sender's body yaw is `-r_model_yaw`.** `derive_body_yaw` reads `CActor::xrr_model_yaw()`. It must
not read `Direction()`: that carries `g_Orientate`'s strafe lean, which the receiver's own
`g_Orientate` adds again, so a strafing player would turn twice as far.

**Testing under bad networks:** `xrr_net_sim <lag_ms> [loss_pct] [reorder_pct] [reorder_ms]`, or
`xrr_net_sim off` (`net/xrr_transport.cpp`). Run it on one machine only, because the effects stack.
Lag is per direction. Reorder is what causes jitter; constant lag alone does not reproduce stutter.
It is guaranteed on the standalone GNS transport; whether the Steam transport honours it is not
verified.

### Flags

The avatar reads three bits of the `AI_FLAGS` byte; the others have no reader on it.
- **`FLAG_STRAPPED`:** a timed holster or draw gesture, then `strapped_mode` with the weapon drawn on
  the strap bones (`g_WeaponBones` override).
- **`FLAG_SAFE`:** writes `m_bSafemode` directly. `set_safemode` would reach `g_player_hud` and Lua
  callbacks, which are the observer's own.
- **`FLAG_AIM`:** `CWeapon::xrr_set_zoom_state`. `OnZoomIn` would touch screen DOF, night vision and
  HUD globals. `FLAG_AIM` reuses the bit the NPC stream calls `FLAG_RUN`. It drives both the rifle
  aim pose and the detector's `aim_0`.

### Equipment

`apply_equipped`:
1. `ChangeVisual` to the wire visual. `CCustomOutfit::ApplySkinModel` skips avatars, so the wire is the
   only source of the body model.
2. `reconcile_worn_gear` slots outfit, helmet and torch by id
   ([what the avatar carries](../engine/actor-avatar-npc.md#what-the-avatar-carries)).
3. `MirrorRegistry::ensure_weapon` puts the weapon in the hand by id; `ensure_detector` the device.
4. The fire mode, and a silent `SetGrenadeLauncherMode`. That serves both as the join seed and as a
   backstop for a lost or refused `eSwitch` edge.

**The sender reports the weapon the avatar should show, not the raw active item.** An actor holsters
to fists, so `resolve_avatar_weapon` reports the last in-hand slot as slung, shows the incoming weapon
during a switch, and never treats a PDA or an animation item as held (`avatar_can_hold`). Every
channel that ships the weapon goes through `xrr_resolve_avatar_weapon_view`. `ActiveItem()` alone
diverges from what the avatar can show.

### Weapons and throws

Rocket attach, knife swings, the shared missile and weapon state enum, and launcher-mode edges are in
[replaying weapons on the avatar](../engine/actor-avatar-npc.md#replaying-weapons-on-the-avatar).

**A thrown grenade is minted once, on the host.** `PLAYER_GRENADE_THROW` carries the launch origin and
velocity. The host spawns the missile and relays the throw to every peer, the thrower included. Each
machine re-launches it with `CMissile::peer_activate_throw` (`Missile.cpp`, from
`drain_pending_grenades`). The host's copy is authoritative; its flight reaches the others through the
physics stream.

**The re-launch exempts the thrower from contact.** The throw starts at head height, inside the
thrower's own capsule. `peer_activate_throw` takes the `initiator_id`, resolves it to a
`CPhysicsShellHolder` and passes it to `set_CallbackData`, as vanilla `activate_physic_shell` does.
Without the exemption the grenade is pushed out of the thrower's body at spawn, and every throw lands
slightly off.

**A thrown bolt flies like a grenade; the bolt in the hand is local.** `CBolt::Throw` on an avatar
plays the pose only (`Bolt.cpp`); the flying bolt comes from `PLAYER_GRENADE_THROW`. The bolt held
for the gesture is never replicated: each machine mints its own (`mint_local_bolt`).
`drive_throw_pose` is only a fallback swing for a throw that came with no edge.

### Gestures

**`PEER_ANIM` plays item use and instruments.** The owner sends it; the host fans the raw packet out to
everyone except the sender. Flags (`player/xrr_peer_avatar.h`): bit 0 hand usage, bit 1 full body,
bit 2 loop, `0x08` cancel, `0x10` a full-body clip played as a torso overlay, `0x40` an edge of a phased
set (`XrrPhasedGesture`). The avatar plays it with `play_use_anim` and attaches a hand prop with
`ensure_prop`. Consumable use starts in C++ (`xrr_on_actor_item_use`, from `CInventory::Eat`).

**The use clip's torso latch is released at its deadline, unconditionally.** `m_bAnimTorsoPlayed` is
also released on cancel and when a full-body clip supersedes it (`play_use_anim`). Any override that
presets the torso motion (the wounded crawl, a ladder climb, a mounted gun) would otherwise strand the
latch and pin the torso for good.

**The avatar's motions come from one OMF.** `xrr_proxy_player.omf`, in
`xrRazom/gamedata/meshes/actors/modded_stalker_animations/`, loads after every other bank, so its clips
shadow theirs. The hand-device torso machine is in
[animation](../engine/actor-avatar-npc.md#animation).

**xrMPE's aim clips are fidgets under vanilla names.** xrMPE's `stalker_animation_new.omf` files a
401-frame idle fidget as `*_aim_0` / `aim_1`. Vanilla `STorsoWpn` plays `aim_1`–`aim_3` as the plain
unzoomed hold (`ActorAnimation.cpp`), so a held item would fidget. Our OMF overrides the bolt slot's
`norm_torso_6_aim_0`–`3` with GAMMA's calm hold. The same fidget also sits under the knife, artefact,
crouched-rifle and crouched-unarmed names, and the PDA's `norm_torso_pda_aim_0/1`. None of these is
visibly affected; the PDA pose comes from the device machine.

## A CActor is not the player

Every `CActor` method, and every global the local player's actor touches, also runs for each avatar.
Vanilla and modded-exes code written for one `CActor` writes player-wide state without asking whose
actor it is. How the avatar meets the class objections (not the player, no binder, its own clsid,
third-person render, its own death) is in [the peer avatar](../engine/actor-avatar-npc.md#the-peer-avatar)
and the [avatar pivot design](../designs/avatar/xrr_actor_avatar_pivot.md). What stays open is every
site that tests "is a `CActor`" and means "is the player".

**The guard idioms in the tree:**

| Idiom | Use it where | Examples |
|---|---|---|
| `CHudItem::ParentIsLocalActor()` | An item's owner must be the local player | About 50 sites: HUD attach, safe mode, sprint, second viewport, no-ammo callbacks, devices, PDA; the `WPN_STATE_EDGE` sender |
| `xrr_is_remote_actor(a)` (`a != g_actor`) | A `CActor` method's tail writes player globals | `CActor::UpdateCL` (Discord, the shader's `actor_data`, the HUD zone readout); `ActorCameras.cpp`'s function-static HUD sway |
| `xrr_is_player_dummy(ID())` | A Lua functor is raised from a movement path that also runs for avatars | `g_cl_ValidateMState`'s `_G.CActor_on_land` (`Actor_Movement.cpp`). `CActor_on_jump` is safe only because it sits in the control-only `g_cl_CheckControls` |
| Identity, `== Actor()` | The choice is "the local player or someone else" | Monster abilities (controller, burer, bloodsucker, gigant, psy-dog) choose the local effect or `xrr_send_monster_ability_effect`; `xrr_on_weapon_shot` (`ai/xrr_ai_broadcast.cpp`). Never `smart_cast<CActor*>`: a class test once echoed replayed shots back as the observer's own |
| An avatar override | The base method keeps player-wide state | `UpdateArtefactsOnBeltAndOutfit` is empty; `TransferInfo` / `HasInfo` forward to the local actor; `g_fireParams` uses the sender's ray |
| Owner check on the item | An inventory bridge fires for avatars too | `CActor::OnItemTake` / `OnItemDrop` call `xrr_on_actor_item_take` / `_drop` for avatars; the bridge checks `H_Parent()`, or `xrr_actor_owned_item` for the mutation bridges (`net/xrr_item_intent_send.cpp`) |
| The Lua swaps | Lua tests the player by class or by `db.actor` | `XrrAvatarAwareCall`, `XrrPlayerIdentityCall`, the `character_community` fix, the `death_manager.decide_items_to_keep` guard (`xrr_patch_common.script`; see [class tests](../engine/actor-avatar-npc.md#class-tests) and [the identity swap](../engine/actor-avatar-npc.md#the-identity-swap)) |

Vanilla's own correct guards are `IsFocused()` (`CurrentEntity() == this`) and `CurrentViewEntity()`.
The unguarded sites are mostly modded-exes additions. `Actor()`, the HUD, the cameras and the
inventory UI are singletons of the local player.

**Read an avatar's state through its client object, never its CSE.** The avatar's server entity is a
`CSE_ALifeCreatureActor`, but its Lua binding exposes no trader or creature methods: `se:alive()`,
`se:rank()` and `se:character_name()` are nil and crash. One factory row registers both the client
class `CXrrPeerAvatar` and the server class `CSE_ALifeCreatureActor` under one clsid
(`ADD(CXrrPeerAvatar, CSE_ALifeCreatureActor, …, "xrr_avatar")`), so `se_obj:clsid()` is also
`clsid.xrr_avatar`. The avatar has no Lua binder, so no binder puts it in `db.storage` or
`db.OnlineStalkers`. Its CSE is still in the a-life registry on both machines. On the host only,
`heli_sync_proxy_targets` (`xrr_callbacks.script`) puts each live avatar in `db.storage[id].object`
every 1.5 s, for heli targeting. The full site audit is
[xrr_isstalker_avatar_sweep.md](../audits/xrr_isstalker_avatar_sweep.md).

**An avatar's community is `actor_<faction>`.** It follows a disguise, so an armour-less peer reads
`actor_stalker`. A mod that keys a table by plain faction names drops avatars even after an
`IsStalker` fix.

**GAMMA triage rule.** When a mod reacts to another player's action as if it were your own (a screen
shake when a peer lands, a sound on a peer's jump), suspect a global Lua functor or a global write
reachable from an avatar before suspecting a sync relay. The effect relays are whitelisted and
host-gated; the avatar's `CActor`-ness is the open door. `actor_on_land` reached five GAMMA mods at
once this way. The fix is an owner guard at the engine site, not a patch per mod.

**Before routing an avatar through a vanilla method,** check that the method's side effects depend
only on synced state. A method that reads local bookkeeping the avatar does not mirror (ammo,
magazine and inventory counts, the local HUD), or writes a player global, misbehaves on it. Tri-state
shotgun reloads stay on a raw-state puppet for this reason.

## The player's record

**PeerDb is keyed by nickname and saved in the sidecar.** Each peer's row is a `PeerPlayerData`
(`player/xrr_peer_data.h`), saved by `player/xrr_peer_db.cpp`. New fields are appended last, so an
older sidecar reads as a strict prefix. A change to an existing field's shape needs a version bump
(`XRR_PEERS_VERSION`).

**The peer reports; the host persists and restores.** `sync/xrr_peer_report.cpp` holds all of these:

| Message | Owner | What it carries | Restore |
|---|---|---|---|
| `PEER_PROGRESS` | peer, polled about every 0.5 s | Rank, reputation, money | Sent at the avatar spawn |
| `PEER_PROGRESS_DELTA` | host, every 500 ms | Rank and reputation the engine granted the peer's avatar | — |
| `PEER_STATS` | peer, ~1 s and on level change | `game_statistics` counts and visited levels, as an opaque Lua blob | Sent at the avatar spawn, always, even empty |
| `PEER_CONDITION` | peer | Hunger, thirst, sleep | Sent at the avatar spawn |
| `PEER_VAR` | peer | A key → value store; an empty value deletes | Echoed back at the respawn |

**A reporter stays disarmed until its restore lands.** A reload or rejoin recreates the peer's actor
at default values (rank 15, empty statistics) before the host's restore arrives. A report sent then
would ship those defaults over PeerDb. So each reporter disarms when it sees a new `CActor`, and the
restore's seed re-arms it. The actor pointer is not enough on its own, because the allocator can reuse
the old address; the session reset disarms too (`xrr_peer_report_session_reset`). That is why the
restore is sent even when empty: it is what arms a first-time joiner.

**Rank and reputation the engine grants the avatar are forwarded as drift.** On the host, the engine's
own cascades credit the avatar, not the peer: attack reputation per hit, kill rank and reputation,
fight-help reputation. The **drift** is the avatar's current rank and reputation minus a per-peer
baseline.
1. **Host:** every 500 ms, `forward_progress_delta` computes the drift, banks it into PeerDb at once,
   moves the baseline, and sends the drift as `PEER_PROGRESS_DELTA`.
2. **Peer:** applies it through `game_statistics.increment_rank` / `increment_reputation`.
3. **Peer:** its next `PEER_PROGRESS` reports the new totals. The host forwards any drift not yet sent,
   then writes the totals as the new baseline.
4. **On a disconnect,** `xrr_absorb_proxy_progress_drift` banks the last drift into PeerDb instead.

Two rules follow:
- Credit is measured as drift, not counted per event. A death is deferred to the victim's next
  update, and attack reputation comes per hit, so a hook on the hit or on the death misses part of it.
- On a peer, `CEntityAlive::Die` skips the KILL cascade for a mirror (`entity_alive.cpp`), because
  the host already ran it and forwards the drift. Credit is therefore given once.

**Kill counters are counted on the peer, as in solo.** `NPC_DIED` carries the host's killer, so the
peer's own death callbacks (`xr_motivator` → `game_statistics`, `bind_monster`) count a kill by its
player. When the killer is an avatar on the host, `game_relations.online_npc_on_death` runs under the
`IsStalker` swap (`xrr_patch_common.script`). Helicopter kills are the exception: the heli lives on the
host, so `patch_heli_kill_attribution` sends `STAT_INCREMENT` to the peer for `helicopters_downed`.

**`OnPeerStatsRestore` sets counts; it never increments them.** It writes `actor_statistics[k].count`
as `game_statistics.load_state` does (`xrr_net_client.script`). `increment_statistic` would award the
rank and reputation of every counted event again.

**The PDA ranking reads the CSE rank, which a peer never refreshes.** Vanilla refreshes the server
entity's rank from the client's only on save, and a peer never saves.
`xrr_sync_actor_se_progress` writes the CSE's rank and reputation. `CUIRankingsCoC::Update` queries a
row only when it enters the list, so `xrr_patch_pda.script` forces a refresh by making `can_show` false
for one frame (`_forced_dirty`). Rank titles come in wide bands (`game_relations.ltx`), so a rising
rank can look stuck.

The authority model, and the fixes behind it, are in
[peer_rep_rank_persistence.md](../designs/session/peer_rep_rank_persistence.md).

## Faction, goodwill and disguise

### Faction

**A peer's true faction is peer-reported and host-persisted.** `xrr_patch_disguise.script` polls
`get_actor_true_community()` on the peer and sends a permanent change as `PEER_FACTION_CHANGE`. The host
stores it in `PeerPlayerData::faction` and applies it to the avatar's community
(`sync/xrr_disguise_sync.cpp`).

**A faction change granted by a host quest is sent to its owner.** The DRX faction task
(`__drx_cf`) runs on the host. `xrr_patch_quest_drx.script` redirects its `drx_sl_change_factions` to
the peer who took the task, as `HOST_FACTION_SET`. The peer calls `gameplay_disguise.update_default`.
Two details:
- The task id is captured before the original give runs: vanilla `drx_sl_give_cf_task` clears
  `dialogs.last_task_id` after giving, and without the id there is no owner to redirect to.
- The peer applies only the community, not `set_actor_true_community`, which would recycle DRX
  questlines that live on the host.

### Goodwill and relations

**Community goodwill is shared by the party.** `xrr_on_community_goodwill_written`
(`sync/xrr_relation_sync.cpp`) sees every community-goodwill write toward an actor:
- On the host, a write toward the host's actor is applied to every connected peer: to its avatar if it
  is live, otherwise to its PeerDb row (`share_with_peers`).
- On a peer, a write toward its own actor goes up as `PEER_GOODWILL`. A shared write lands on the host's
  actor, whose hook shares it again with everyone, the sender included. An own-scope write lands on that
  peer's avatar only.
- A condlist effect that ran on both machines is not forwarded from the peer (`in_condlist_replay`).

`RELATION_SYNC` brings the avatar's resulting goodwill, rank and reputation back to its peer. The
design is [xrr_peer_faction_goodwill.md](../designs/features/xrr_peer_faction_goodwill.md).

**An avatar inherits the actor's personal goodwill, rebased.** A squad's `relationship = friend` is
written as a personal-goodwill offset toward actor id 0, and the offset is correct only against the
actor's own community overlay. `xrr_proxy_goodwill_fallback` (called from `relation_registry.cpp`)
gives the avatar the actor's entry, with the actor's community term swapped for the avatar's.
The community-to-community term is deliberately not compensated: a peer of another faction keeps its
own faction's standing.

**The community matrix and NPC communities are host-authored.** The matrix changes at runtime (quests,
goodwill thresholds), so a peer starting from the ltx defaults would disagree.
- `COMMUNITY_RELATIONS` sends the full matrix at the avatar spawn, then each change from the
  `SetCommunityRelation` hook.
- When an NPC changes community (`SetCharacterCommunity` → `xrr_on_npc_community_change`, stalkers
  only), `NPC_COMMUNITY_CHANGE` carries it. Mirror spawn payloads carry the live community too.
- An NPC that comes online gets its personal goodwill toward each avatar pushed
  (`xrr_send_npc_goodwill_on_online`).

The `[rel-dbg]` goodwill tracers in `sync/xrr_relation_sync.cpp` are kept on purpose; they are
throttled.

### Disguise

**Vanilla `gameplay_disguise` works in co-op, with the authority split.** A mirror NPC's binder never
ticks on a peer, so vanilla's suspicion in `npc_on_update` is dead there. Hostility is the host's
anyway. So:
1. **Peer:** once a second (`peer_report`), it reports its disguise community (`PEER_DISGUISE`) and
   its half of the suspicion formula (`PEER_DISGUISE_INPUT`): the item factor and the spike, from its
   own MCM weights.
2. **Host:** `xrr_disguise_host_tick` (`sync/xrr_disguise_sync.cpp`) runs vanilla's formula, ported
   to C++, at 4 Hz: awareness, distance, stay time, the best-enemy discount, and speed from the
   avatar's own movement. The weights come from Lua `refresh_host_config` (`xrr_patch_disguise.script`).
3. **Host:** at the break point it applies the faction penalties through `XrrDisguiseExposePenalty`
   (vanilla's `expose_actor` hits), reverts the avatar's community, and sends `DISGUISE_EXPOSE`.
4. **Peer:** `OnDisguiseExpose` runs the local half: `set_comm(default)`, the reputation hit, the
   banner.
5. **Host → peer:** `DISGUISE_SUSPICION` feeds the vanilla suspicion bar. The peer overrides
   `gameplay_disguise.hud_update` only while `XrrIsConnected()`.
6. **Host → others:** `DISGUISE_MIRROR` puts a player's community on every other copy of its body.

Companions are left out of suspicion and pinned friendly toward a disguised avatar
(`ForceSetGoodwill`, `XRR_DISGUISE_ALLY_GW`); `disg_unpin_allies` undoes it on revert.

**A disguise survives a rejoin.** A rejoining peer starts a fresh game from its true faction, and
vanilla disguise state is not restored on a peer. So:
- PeerDb keeps `disguise_faction` apart from `faction`, so a disguise never bakes in as the true one.
- The host sends `DISGUISE_RESTORE` at every avatar spawn, even when empty. The peer applies it with
  `gameplay_disguise.set_comm`. An empty restore still arms the peer's reporter, so a stale first report
  cannot wipe the restored disguise.
- The restore waits for the actor-update tick (`apply_pending_restore`), because vanilla seeds
  `default_comm` only at `actor_on_first_update`.
- The host does not judge a restored disguise until this avatar's first `PEER_DISGUISE_INPUT`
  (`disguise_input_seen`). The load-time item factor is 100, which would expose it at once.

## Wounded and rescue

**A player who would die is downed instead, and another player can revive them.** The state machine is
`sync/xrr_wounded.cpp`; input blocks, news and the medkit consume are in `xrr_wounded.script`. The
design is [xrr_wounded_rescue.md](../designs/features/xrr_wounded_rescue.md).

1. **Owner:** a lethal drop clamps health to a floor and enters the wounded state. It sends an `ENTER`
   edge on `WOUNDED_STATE`, and sets `XRR_MSTATE_WOUNDED` in its `PLAYER_STATE` movement word.
2. **Everyone:** the movement bit is absolute on every packet and the heartbeat re-states it. The
   receiver assigns it rather than toggling it, so it cannot stick. The avatar crawls; the party
   panel tints that player's portrait and name red.
3. **Rescuer:** holds the use key (F) on the downed player, within 2.5 m, for 3 s. It sends
   `RESCUE_REQUEST`, routed through the host to the wounded player's machine.
4. **Owner:** grants the request if it is still downed, and answers `RESCUE_RESULT`. A grant exits
   the wounded state, so a second rescuer's request is denied. The owner revives at a flat health and
   applies the medkit's effects (`CActorCondition::ApplyItemEffects(sect)`, the effects without the
   item).
5. **Rescuer:** consumes its medkit only on a grant, so a rescuer who lost a race keeps it. The
   kneeling gesture (`xrr_leer_rescue_3rd`, with an injector prop and the rescue sound) rides
   `PEER_ANIM`.

**What the rescuer sees** ([xrr_rescue_first_person.md](../designs/features/xrr_rescue_first_person.md)):
in first person, `sync/xrr_wounded_view.cpp` plays Leer's left-hand injector clip (the skin of the
medkit being spent), a camera shake, a zoom toward the body and the sound, and blends the HUD FOV.
For the hold, movement, look and the actor's keys are locked beside `IsTalking()`. Once armed, the
hold is kept by distance to the downed player, not by the crosshair. Releasing F cancels it.

The downed player bleeds out on a wounded-scaled clock, capped so a full budget lasts at least 60 s of
real time (`XRR_WND_BLEED_OUT_S`).

**Two session rules, host-authored:** `xrr_rescue` (the feature) and `xrr_rescue_medkit` (whether a
rescue spends and applies a medkit). Both default on and ride the MCM authority overlay; no message of
their own. With `xrr_rescue_medkit` off, a rescue never spends or applies a medkit, even when the
rescuer carries one. The design is [xrr_rescue_options.md](../designs/features/xrr_rescue_options.md).
How a peer's options panel shows these rules locked is in
[locked option panels](coop_ui.md#locked-option-panels).

## Decisions that stand

These are the project owner's decisions. Do not reverse them unprompted.

- **The "proxy" vocabulary stays.** Renaming the post-`CProxyStalker` names is not worth it. The
  blocker is the Lua-visible binding names (`IsProxySafemode`, `IsProxyWeaponStrapped`), which fail
  silently at runtime if a call site is missed. Only `resolve_proxy_weapon` → `resolve_avatar_weapon`
  was renamed.
- **No global `IsStalker` flip.** The site audit backs the per-site swap
  ([xrr_isstalker_avatar_sweep.md](../audits/xrr_isstalker_avatar_sweep.md)).
- **No per-item body rig.** The outfit visual replaces the whole body.
- **No faction-ID card for avatars.** The mod's card does not render when driven from outside its own
  flow; revisit only on a complaint.
- **The calm bolt hold is for the bolt only.** Do not extend it to the other slots that file the same
  fidget clip.
- **Ladder facing rides the receiver.** Since the body yaw is `-r_model_yaw`, the wire carries camera
  yaw on a ladder, and the receiver's own `g_LadderOrient()` restores the facing. Tested, accepted.
- **The cross-faction community term is not compensated** in the goodwill fallback.
- **Rescue rules:** no give-up action; no one-shot deaths; the feature needs at least 2 connected
  players and exits at current health when the session drops below that; vanilla NPC targeting of a
  downed player; rescue on held F; a flat revive health, not scaled by medkit tier; fully disarmed
  while wounded; no special PvP or friendly-fire rules; the only failure clock is the bleed-out.
  The Bar arena keeps vanilla death.
- **The disguise "exposed" news tip is not needed.**

## Known gaps

Behaviour:
- **A standing turn's legs step.** `make_Interpolation` never lerps `o_model` (the `r_model_yaw` lerp is
  commented out in `Actor_Network.cpp`), so the legs turn at packet cadence: about 22° per packet at
  60 ms, since a standing turn runs at 360°/s. A higher send rate does not fix it. The fix is a
  per-frame orientation smoother in `CXrrPeerAvatar::UpdateCL` that writes `NET_Last.o_model`, and
  `unaffected_r_torso` only when `!m_bInInterpolation`.
- **After a packet gap, the body may need more than one correction.** The prediction step count comes
  from lag only; it should add the time since the previous packet.
- **With three or more players, relayed state underestimates its lag.** `gns_lag_ms` misses the owner →
  host hop. A relay age stamp would fix it.
- **A start from standing slides a little.** An immediate send on the `mcAnyMove` edge would remove it.
- **An edge can reach the avatar before the equip that gives it the weapon.** `PLAYER_EQUIPPED` is a
  250 ms poll; edges go at once. It converges on the next equip.
- **Belt and backpack placement do not follow** on the avatar; only weapon, outfit, helmet and torch
  reconcile by id.
- **The first launcher shot after a fresh equip can be a dud** (the asynchronous rocket attach).
- **Disguise:** the peer's re-disguise block after an exposure checks `anybody_see` (what mirrors
  perceive), not the host's `anybody_remember`, so the host can expose it again at once. Per-NPC
  suspicion memory resets on save and load, which errs in the player's favour. Another player's
  disguise community on a copy resets to the true faction across a level change until that player's
  next disguise change.
- **Faction change:** a peer joining a new faction gets the membership (reactions, relations, disguise
  base, persistence) but not the new faction's DRX storyline or the old one's cleanup. Those scripts
  are host-delegated and blind to the peer's a-life.
- **Reputation drift during a peer's arena fight is dropped.** Vanilla `game_statistics.increment_reputation`
  returns while `bar_arena_fight` is given, so the peer discards the delta and its next
  `PEER_PROGRESS` report overwrites what the host banked.
- **Peer-side Lua can still write its own community matrix** mid-session; the host's deltas re-assert
  it only on its next change. If drift shows, mute the peer-side writers in `xrr_patch_client.script`.

Code:
- `FLAG_FIRING`, `FLAG_RELOAD`, `FLAG_MENTAL_LO` and `FLAG_CROUCH` are set by `derive_player_flags`
  but nothing on the avatar reads them; crouch reaches it through the movement word.
- On the host, `finish_player_state` builds a nickname string and does a string-keyed `XrrPeerDb::find`
  for every inbound `PLAYER_STATE`. PeerDb has no netid-keyed lookup.
- The 60 ms send period was not re-derived after the interpolation window was restored.
- Deferred: remove the 14 STogether detector motions from the OMF merge (the XRMPE set covers them).

## Where the code lives

| Module | What it does |
|---|---|
| `player/xrr_player_sync.*` | `PLAYER_STATE` mask and tick, `send_full`, the equip poll, the weapon view, flags, `PEER_PUSH`, `PLAYER_DIED` |
| `net/xrr_rpc_player_sync.cpp` | Most receivers, the host relay, `finish_player_state`; the `WPN_STATE_EDGE` and `PEER_ANIM` senders |
| `net/xrr_rpc_npc_hit.cpp`, `sync/xrr_grenade_send.cpp`, `net/xrr_item_intent_send.cpp` | Avatar hits, grenade throws, item intents |
| `player/xrr_peer_avatar.*` | `CXrrPeerAvatar`: `apply_player_state`, `apply_equipped`, `apply_weapon_edge`, `play_use_anim`, `Hit`, `Die` |
| `player/xrr_player_dummy_registry.*` | netid ↔ avatar ids, the parked `PLAYER_EQUIPPED` |
| `player/xrr_peer_proxy.cpp` | The host's avatar spawn and the restores sent with it; the host actor's wire id |
| `player/xrr_peer_db.*`, `player/xrr_peer_data.h` | PeerDb and its sidecar |
| `sync/xrr_peer_report.*` | Rank, reputation, money, statistics, condition and vars: reports, restores, drift |
| `sync/xrr_relation_sync.*` | Goodwill sharing, the fallback, the community matrix, NPC communities |
| `sync/xrr_disguise_sync.*` + `xrr_patch_disguise.script` | Disguise and true faction |
| `sync/xrr_wounded.*` + `xrr_wounded.script` | Wounded state and rescue |
| `mirror/xrr_device_torso.*`, `player/xrr_phased_gesture.*` | Hand-device torso, phased gestures |

## Log lines

- `[xrRazom][player-sync] send_full to peer=…` (host) and `send_full to host (reliable)` (peer): the
  join seed ran.
- `[xrRazom][avatar-interp] lvInterpSteps=N (fixed_step=…, blend window ~… ms)`: logged when the window
  changes. N is 10 when healthy; 0 means the interpolation window is gone.
- `[xrRazom][progress] fwd peer=… rank+… rep+…` (host): drift forwarded. `absorb id=…`: drift banked on
  a disconnect.
- `[xrRazom][goodwill] … -> host actor, shared|own`, `shared: N avatar(s), M saved row(s)`: a goodwill
  write and where it went.
- `[xrRazom][disguise] restored disguise as …` (peer): the restore applied.
- `[xrRazom][wounded] ENTER cause=…`, `RESCUE_REQUEST -> …`, `RESCUE_REQUEST from … -> granted|denied`,
  `EXIT reason=…`.
- `PLAYER_STATE: no avatar` while a join bulk applies is noise: the host's avatar spawns a few seconds
  after the peer's world is ready.
