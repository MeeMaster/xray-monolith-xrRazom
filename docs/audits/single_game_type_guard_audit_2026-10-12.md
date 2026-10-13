# Single-player game-type guards: what sits behind them

Audit of every `IsGameTypeSingle()` / `GameID() == eGameIDSingle` (and `Type()`,
`GameType()`, `GameID() & eGameIDSingle` variants) in `src/xrGame` and
`src/xrServerEntities`, asking whether xrRazom should switch the game type, or enable
individual MP branches.

About 290 grep hits, about 260 live sites after dropping `extern` declarations,
tables and commented-out code. xrRazom itself never touches the game type (no
`m_e_game_type` / `m_game_type` / `eGameID` use under `src/xrGame/xrRazom/`).

## Verdict

**Keep the game type "single". Do not enable any MP branch wholesale.** The flag is
not a "multiplayer features" switch: it selects a different game. No individual MP
branch is worth porting today; two are worth remembering if a matching symptom shows
up (see *Candidates*).

## Why a global switch is impossible

The type string is the second token of the start options (`IGame_Persistent::params`).
A non-`single` value:

| Site | Effect |
|---|---|
| `Level_start.cpp:169` | `xrGameSpyServer` instead of `xrServer` |
| `game_base.cpp:247`, `xrServer_Connect.cpp:61` | `game_sv_Deathmatch`/`TDM`/`AHunt`/`CTA` instead of `game_sv_Single`, the only one that owns ALife. `dominationzone`/`teamdominationzone` have no class at all and fail the connect. |
| `object_item_client_server_inline.h:56,65` | `CActorMP` + `CSE_ActorMP` instead of `CActor` + `CSE_ALifeCreatureActor` |
| `Actor_Network.cpp:63` | `Actor()` hits `R_ASSERT2` (single only) |
| `script_binder.cpp:190` | every script binder object is deleted, so no Lua binders at all |
| `InventoryOwner.cpp:128` | actor loads the `mp_actor` character, skips trader/profile init |
| `GamePersistent.cpp:266` | `_mp` keygroup |
| `console_commands.cpp:643-718,1099,1373,1730` | alife console commands, `save`, `ph_*` float commands, `ph_gravity` disabled |
| `level_script.cpp:2794` | `IsGameTypeSingle` is bound to Lua, so vanilla and mod scripts branch on it too |

Beyond that, roughly 100 sites are SP gameplay that MP switches *off*: satiety, power
leak by weight, overweight, alcohol/psy effectors, death effector and death camera,
boosters on game time, `eActorBeforeDeath` veto, `CActor::Hit` Lua callbacks and
`xrr_wounded_note_hit` (`Actor.cpp:671`), upgrade armor (`BoneProtections.cpp:79`),
weapon/item upgrades at spawn, weapon bore and hide animations, magazine-empty
callbacks, talk/loot on use key, focus hints (`Actor.cpp:2046`, which carries
xrRazom's `xrr_npc_*` gates), PDA tasks/ranking/logs, map-spot task borders,
relation-based crosshair and binocular colours, money and trade tips in the UI,
seniority/squad registration, fight/kill relation updates, `GE_KILL_SOMEONE` →
`CBaseMonster::on_kill_enemy`, and the loading-screen key prompt callbacks.

## Why the replication branches don't help either

The ~40 sites that look like replication plumbing fall into three groups. None is
usable as-is, because they assume the engine's own client/server NET layer, and
xrRazom has none: every xrRazom process owns a local `xrServer` (`OnServer()` true,
`OnClient()` false on host *and* peer) and talks over GNS/Steam, never
`SendBroadcast`/`SendTo`.

**Dead regardless of the game type** — co-guarded by `OnClient()` or needing a remote
client on the engine's NET layer:

- `xrServer.cpp:349` `SendUpdatesToAll` — the whole server→client update pump
  (`MakeUpdatePackets`, `M_UPDATE_OBJECTS`). There is no engine client to receive it.
- `xrServer_updates_compressor.cpp:109`, `Level_start.cpp:412` — PPMD/LZO for those
  packets.
- `Level_network.cpp:190` bandwidth throttle, `Level_network_spawn.cpp:107`
  `NETFLAG_MINIMIZEUPDATES`, `Level.cpp:1006`, `Inventory.cpp:717` (`GE_INV_ACTION`
  send) — all `OnClient()`. Also `Level_network.cpp:582` (MP downgrades the
  parented-object `FATAL` in `ClearAllObjects` to a log): both callers are `OnClient()`.
- `game_cl_base.cpp:152,168,210,255`, `game_sv_base.cpp:786,898` — the MP
  `players` map and player-state event queue; xrRazom's equivalent is
  `player/xrr_player_manager`.

**Already reimplemented by xrRazom, on its own wire:**

| Vanilla MP branch | xrRazom |
|---|---|
| `inventory_item.cpp:258,378,652`, `PhysicObject.cpp:397,593`, `Weapon.cpp:1418`, `WeaponAmmo.cpp:227`, `Grenade.cpp:303` — dropped-item/prop `net_Export` + `Interpolate` | `sync/xrr_physics_sync` (host-clock playback), item facts/snapshot, `xrr_grenade_send`. `xrr_possession.cpp:146` already works around `net_Export` being a no-op. |
| `Actor_Network.cpp:126,617` — actor PH state export, remote actor enabled | `player/xrr_player_sync.cpp:539` (PLAYER_PHYS), `CXrrPeerAvatar`. The avatar derives from `CActorMP` and reuses its CrPr/interpolation, which is *not* game-type gated. |
| `ActorInput.cpp:256` `ClientEat`, `eatable_item.cpp:146` `GEG_PLAYER_USE_BOOSTER` | `xrr_on_actor_item_use`; `CXrrPeerAvatar::OnEvent` deliberately skips `CActorMP`'s booster path. |
| `Hit.cpp:100,126` — SP adds `aim_bullet` to `SHit` | `core/xrr_hit_wire.h` always carries it. |
| `WeaponMagazinedWGrenade.cpp:92` — rebuild GL rocket from `a_elapsed_grenades` | `xrr_item_snapshot.cpp:224` (fills `m_magazine2` to the real count; MP pushes one). |
| `Inventory.cpp:350,386,493,520`, `xrServer_process_event_ownership.cpp:72` — ownership checks | intents + facts (`xrr_item_intent_send`, `xrr_possession`, `xrr_container_intent`). |
| `Level.cpp:995` — MP disables crows: every active object `UpdateCL`s every frame | scoped instead, host side only: `AlwaysTheCrow` overrides on stalker/monster/weapon (peer bubble). On the peer, mirrors still run the SP crow model; `xrr_mirror_apply.cpp:662,743` work around a mirror whose `UpdateCL` isn't running. If those workarounds grow, a peer-side mirror crow bubble is the aligned fix, not the global flag (every object, every frame). |
| `PHDestroyable.cpp:156` — MP never spawns debris locally | already edited in place: `peer_skip_debris`. This is the pattern for any future adoption. |

**SP-only plumbing xrRazom relies on** — flipping would *remove* it:
`entity_alive.cpp:350` / `Entity.cpp:374` `GE_ASSIGN_KILLER` (the avatar's `Die`
depends on it), `Actor_Events.cpp:73` failed-take `GE_OWNERSHIP_REJECT`,
`xrServer_process_event.cpp:247` `GE_KILL_SOMEONE`.

## Where these guards already cost us

Each was found mid-task and recorded only in that task's notes:

- **Item CSE placement is never refreshed** (shared-id Wave 2): `CInventoryItem::net_Export`
  bails under the guard (`inventory_item.cpp:652`), so `CSE_ALifeInventoryItem::UPDATE_Read`'s
  `o_Position` write never runs. `xrr_transfer_item` and `xrr_possession.cpp:146` write
  `o_Position`/node/graph themselves. Creature CSEs do track.
- **No MP update-rate knobs** (avatar standing-turn snap): `net_cl_update_rate` /
  `net_sv_update_rate` live in `register_mp_console_commands()`, which is commented out
  (`console_commands.cpp:3599`), and `psNET_ServerUpdate` is read only past the
  `SendUpdatesToAll` early return (`xrServer.cpp:349,360`). Avatar rate is xrRazom's own cvar.
- **No vanilla auto-select on pickup** (Wave 6 re-parent): `CActor::SelectBestWeapon` returns
  under the guard (`Actor_Weapon.cpp:181`), and the dead-parent take refusal
  (`xrServer_process_event_ownership.cpp:72`) is MP-only.
- **Script binders** (`script_binder.cpp:190`): MP deletes the binder object; xrRazom sessions
  rely on the SP branch.

## Candidates (port behind an xrr predicate only on a matching symptom)

- **Teleport damage grace** — `Actor.cpp:2591`, `CustomMonster.cpp:1482`: MP calls
  `BlockDamageSet(2 s)` after `ForceTransform`, so a teleported body takes no
  fall/impact damage while physics settles. xrRazom has no equivalent. If a peer or
  a mirror ever takes damage on a sync-driven teleport, gate this branch on
  `xrr_session_active()` rather than writing a new guard.
- **Ragdoll integration** — `CharacterPhysicsSupport.cpp:1222`: MP uses
  `SetIgnoreDynamic()` instead of `SetPrefereExactIntegration()` + `SetDeadBody()`, so a
  ragdoll ignores dynamic objects. `xrr_corpse_sync` streams the pose anyway; only
  relevant if mirror corpses fight dynamic props on the peer.

Everything else on the MP side is DM/TDM/AH/CTA rules (spectator, team bases, votes,
radmin, weapon-usage statistics, reward generator, item/corpse auto-removal timers,
MP bullet manager section, first-bullet accuracy, lean blocks fire, respawn
invincibility) and has no co-op use.
