# Ledger: single_game_type_guard_audit_2026-10-12.md

Source: `docs/audits/single_game_type_guard_audit_2026-10-12.md` (121 lines). Package E.

## Verdict

**MOVE → `docs/engine/networking.md`, new top-level section "The game type stays single"** (add a
Contents bullet). Confirmed: living reference, every structural claim still holds against today's
tree; only anchor names drifted (see Corrections) and the census moved by +2 upstream sites.

## Why networking.md

The rule's mechanism is "the engine's own client/server NET layer is dormant on every xrRazom
process; xrRazom replicates on its own wire". No engine doc states that as a rule today — only its
consequences, scattered:
- `alife-objects-ids.md` "Create, spawn, register": "the peer runs its own server, so `OnClient()`
  protects nothing" (spawn consequence) → give it a one-line pointer to the new section.
- `networking.md` "The inbound queue and the dispatch pumps": `Actor()` asserts
  `GameID() == eGameIDSingle` (`Actor_Network.cpp`) — already there, keep, the new section can cite it.
- `networking.md` "The host's NPC stream rates": the host force-crow set (`crow_classify`,
  `mirror/xrr_mirror_registry.cpp`) — the audit's crow row leans on it; point, don't repeat.
- `guides/player_sync.md` "Movement and interpolation": `M_CL_UPDATE` handlers gated on `OnClient()`.
- `ui-dxml-fonts.md` "The main menu": the `MainMenu.cpp` co-guard.
`actor-avatar-npc.md` "Which predicate a site asks" is about xrr predicates, not the game type — no
split there. One home only; the others get at most a pointer.

## Facts to fold (all verified against HEAD)

**F1. xrRazom never touches the game type.** No `m_e_game_type` / `m_game_type` / `eGameID` /
`IsGameTypeSingle` use in code under `src/xrGame/xrRazom/` (one comment in
`sync/xrr_possession.cpp` `xrr_transfer_item` only). Every xrRazom process runs a single-player game
with its own local `xrServer`.

**F2. A non-`single` type selects a different game, not "MP features".** The type is the second
token of the start options (`IGame_Persistent::params`; parsed in `GamePersistent.cpp`). A
non-`single` value:
- `CLevel` start (`Level_start.cpp`) creates `xrGameSpyServer` instead of `xrServer`;
- `game_base.cpp` / `xrServer::Connect` (`xrServer_Connect.cpp`) builds `game_sv_Deathmatch`/TDM/AHunt/CTA
  instead of `game_sv_Single`, the only one that owns ALife;
- `CSObjectItemClientServerSingleMp::client_object` / `server_object`
  (`xrServerEntities/object_item_client_server_inline.h`) construct `CActorMP`/`CSE_ActorMP`;
- `Actor()` (`Actor_Network.cpp`) `R_ASSERT2`s single;
- `script_binder.cpp` (the binder's `IsGameTypeSingle` branch) deletes every script binder object;
- `CInventoryOwner` (`InventoryOwner.cpp`) loads the `mp_actor` character, skips trader/profile init;
- `GamePersistent.cpp` picks the `_mp` keygroup;
- `console_commands.cpp`: alife commands, `save`, `ph_*` gated on single;
- `IsGameTypeSingle` is bound to Lua (`level_script.cpp`), so vanilla and mod scripts branch on it.

**F3. Classes of sites** (present the classes, not the dated counts):
1. *Game selection* — F2.
2. *SP gameplay that MP switches off* — satiety, power leak, overweight, alcohol/psy and death
   effectors, boosters on game time, `eActorBeforeDeath`, `CActor::Hit`'s SP block (`Actor.cpp`; it
   also carries `xrr_wounded_note_hit`), `BoneProtections.cpp` upgrade armor, spawn upgrades, weapon
   bore/hide, PDA tasks/ranking/logs, `CMapManager` map-location callbacks, relation crosshair colours,
   trade/money UI, `GE_KILL_SOMEONE` → `CBaseMonster::on_kill_enemy`, focus hints in `Actor.cpp` (which
   carry `xrr_npc_is_busy` / `xrr_npc_talk_allowed`).
3. *Engine NET-layer replication* — dead regardless of the type because it is co-guarded by
   `OnClient()` or needs an engine client: `xrServer::SendUpdatesToAll` (`M_UPDATE_OBJECTS`),
   `xrServer_updates_compressor.cpp` / `Level_start.cpp` PPMD/LZO, `Level_network.cpp` throttle,
   `Level_network_spawn.cpp` `NETFLAG_MINIMIZEUPDATES`, `CLevel` disconnect clear (`Level.cpp`),
   `CInventory::Action` `kDROP` → `SendActionEvent` (`Inventory.cpp`, inside `OnClient()`),
   `CLevel::ClearAllObjects` MP log-instead-of-FATAL (`Level_network.cpp`), the MP `players` map in
   `game_cl_base.cpp` / `game_sv_base.cpp` (xrRazom's equivalent: `player/xrr_player_manager`).
4. *DM/TDM/AH/CTA rules* — spectator, teams, votes, radmin, reward generator, auto-removal timers,
   respawn invincibility, lean-blocks-fire: no co-op use.

**F4. MP branches xrRazom already reimplements on its own wire** (compact table earns its place):

| Vanilla MP branch | xrRazom |
|---|---|
| `CInventoryItem::net_Export` / `Interpolate` (`inventory_item.cpp`), `CPhysicObject` (`PhysicObject.cpp`), `CWeapon`, `CWeaponAmmo`, `CGrenade` (`make_Interpolation`) | `sync/xrr_physics_sync` (host-clock playback), item facts/snapshot, `xrr_send_grenade_throw` / `xrr_send_player_grenade_throw` (`sync/xrr_grenade_send.cpp`) |
| Actor PH-state export, remote actor (`Actor_Network.cpp`) | `PLAYER_PHYS` bit: `compute_player_delta_mask` / `write_player_state` (`player/xrr_player_sync.cpp`), read in `handle_player_state` (`net/xrr_rpc_player_sync.cpp`); `CXrrPeerAvatar` derives from `CActorMP` and reuses its CrPr/interpolation — no `actor_mp_*` file carries a game-type guard |
| `ClientEat` (`ActorInput.cpp`), `GEG_PLAYER_USE_BOOSTER` (`eatable_item.cpp`, `actor_mp_client.cpp`) | `xrr_on_actor_item_use` (`player/xrr_player_sync.cpp`, called from `Inventory.cpp`); `CXrrPeerAvatar::OnEvent` (`player/xrr_peer_avatar.h`) skips `CActorMP`'s booster path by calling `actor_inherited::OnEvent` |
| `SHit` SP `aim_bullet` (`Hit.cpp`) | `core/xrr_hit_wire.h` always carries `aim_bullet` |
| `CWeaponMagazinedWGrenade` net_Spawn GL rebuild (`WeaponMagazinedWGrenade.cpp`) | `XrrItemSnapshot::apply_to` (`sync/xrr_item_snapshot.cpp`) fills `m_magazine2` to the real count |
| Ownership checks (`Inventory.cpp`, `xrServer_process_event_ownership.cpp`) | intents + facts: `net/xrr_item_intent_send.cpp`, `sync/xrr_possession.cpp`, `sync/xrr_container_intent.cpp` |
| MP disables crows globally: `rsDisableObjectsAsCrows` (`CLevel` frame, `Level.cpp`) | host-side scoped: `CAI_Stalker::AlwaysTheCrow`, `CCustomMonster::AlwaysTheCrow`, `CWeapon::AlwaysTheCrow` → `xrr_peer_wants_crow_id` (see networking.md NPC stream rates). Peer mirrors stay on the SP crow model; `xrr_apply_npc_state_bulk` (`mirror/xrr_mirror_apply.cpp`) pushes position onto a mirror whose `UpdateCL` isn't running (`updatecl_stale`), and `xrr_mirror_add_script_anim` clears a dormant mirror's queue |
| MP never spawns debris locally (`PHDestroyable.cpp`) | edited in place: `peer_skip_debris` |

**F5. SP-only plumbing xrRazom relies on** (flipping would remove it): `CEntityAlive::Die`
`GE_ASSIGN_KILLER` (`entity_alive.cpp`; `CXrrPeerAvatar::Die` calls `CEntityAlive::Die` for it),
`Entity.cpp` killer event, `Actor_Events.cpp` failed-take `GE_OWNERSHIP_REJECT`,
`xrServer_process_event.cpp` `GE_KILL_SOMEONE`, script binders (`script_binder.cpp`).

**F6. The co-guard pattern** (under-stated in the audit, now three instances): xrRazom narrows an SP
branch with an `&&`-conjoined xrr predicate; it never flips the type.
- `PHDestroyable.cpp`: `IsGameTypeSingle() && !peer_skip_debris`;
- `CEntityAlive::Die` (`entity_alive.cpp`): `IsGameTypeSingle() && !xrr_is_remote_authored_or_corpse(this)`
  before `RELATION_REGISTRY().Action(... KILL)`;
- `MainMenu.cpp`: `IsGameTypeSingle() && !xrr_has_active_peers()` (pause; documented in ui-dxml-fonts.md).

**F7. Where the guards already cost us** (known consequences, each with the xrRazom workaround):
- `CInventoryItem::net_Export` bails under the guard, so `CSE_ALifeInventoryItem::UPDATE_Read`'s
  `o_Position` write never runs → `xrr_transfer_item` and `xrr_move_item` (`sync/xrr_possession.cpp`)
  write `o_Position` / node / graph themselves. Creature CSEs do track.
- No MP update-rate knobs: `register_mp_console_commands()` is commented out in `console_commands.cpp`,
  and `psNET_ServerUpdate` is read only past `xrServer::SendUpdatesToAll`'s single early return →
  the avatar rate is xrRazom's own `xrr_player_sync_ms` (`g_xrr_player_sync_ms`, `console_commands.cpp`).
- No vanilla auto-select on pickup: `CActor::SelectBestWeapon` (`Actor_Weapon.cpp`) returns under the
  guard; the dead-parent take refusal (`xrServer_process_event_ownership.cpp`) is MP-only.

## Decisions worth keeping (→ new section's Decisions block)

- **Keep the game type "single"; never enable an MP branch wholesale.** The type selects a different
  game (F2), not a feature set.
- **Adopt a single MP branch only on a matching symptom, by co-guarding it with an xrr predicate in
  place** (`peer_skip_debris` is the pattern), never by a new global flag.
- **A peer-side mirror crow bubble, not the global crow flag**, is the aligned fix if the
  `UpdateCL`-not-running workarounds in `xrr_mirror_apply.cpp` grow.

## Open items

- **Teleport damage grace** — `CActor` / `CCustomMonster` MP branch after `ForceTransform` calls
  `BlockDamageSet` (`Actor.cpp`, `CustomMonster.cpp`). Not ported, no symptom reported; no
  `BlockDamageSet` under `xrRazom/`. If a peer/mirror takes damage on a sync-driven teleport, gate
  this branch on `xrr_session_active()`. → new section's known gaps (candidates).
- **Ragdoll integration** — `CharacterPhysicsSupport.cpp`: MP `SetIgnoreDynamic()` instead of
  `SetPrefereExactIntegration()` + `SetDeadBody()`. Not ported, no symptom; relevant only if mirror
  corpses fight dynamic props (`sync/xrr_corpse_sync` streams the pose). → same known-gaps list.

## Census delta since 2026-10-12 (base `1867cd57f`)

- 303 → 305 grep hits (`IsGameTypeSingle|eGameIDSingle`, `src/xrGame` + `src/xrServerEntities`);
  the audit's "about 290" was approximate.
- Only `map_manager.cpp` changed: +2 from upstream `8c1b95dd7` (merged via `91ae14ff9`) —
  `CMapManager::AddRelationLocation` now raises `eMapLocationAdded` under `IsGameTypeSingle() && g_actor`,
  and `CMapManager::QueueRemovedNotify` returns early on `!IsGameTypeSingle()`. Both class 2.
- `WeaponSSRS.cpp`: re-indent of an existing site, not a new guard.
- `entity_alive.cpp`: predicate renamed `xrr_is_mirror_or_corpse(ID())` → `xrr_is_remote_authored_or_corpse(this)`.

## Corrections (anchor drift, not contradictions)

- Audit's `xrr_grenade_send` is a file (`sync/xrr_grenade_send.cpp`); the functions are
  `xrr_send_grenade_throw` / `xrr_send_player_grenade_throw`.
- Audit's `xrr_mirror_apply.cpp:662,743` → `xrr_apply_npc_state_bulk` and
  `xrr_mirror_add_script_anim`.
- Audit's `player/xrr_player_sync.cpp:539` (PLAYER_PHYS) → `compute_player_delta_mask` /
  `write_player_state`; reader `handle_player_state`.
- Audit omitted the `CEntityAlive::Die` and `MainMenu.cpp` co-guards (F6).

## Contradictions

None. Every behavioural claim checked holds at HEAD.

## Tested / untested

Static audit: no claim is an in-game test result. The reimplementations in F4 are each tested in
their own guides; nothing here carries a `†`. The two candidates are unported, not untested.

## Inbound links (outside docs/plans/docs_cleanup and docs/audits)

- `docs/README.md` (audits table row) — the only one. `.claude/worktrees/*/docs/README.md` copies
  are other worktrees, not this checkout. No memory note and no `.claude/commands/*` file cites it.
