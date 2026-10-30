# Squads as host rows: scope B

Status: proposed. Scope A, where the peer holds a squad while it holds one of its members, is built and
described in [world_sync_creatures.md](../../guides/world_sync_creatures.md#squads), with the engine facts it
rests on. This doc holds what is not built: scope B, and the companion items left open after scope A.

## Scope B: every squad

B changes inputs, not mechanism:
- **The cut carries squads.** Drop squads from the cut's root filter (`filter_root`,
  `src/xrGame/xrRazom/sync/xrr_world_rows.cpp`); the peer build registers them through scope A's create
  path. A squad with no member held is kept.
- **Members link as they arrive,** through `xrr::squadrows::peer_member_registered` (built).
- **The host sends offline changes too:** the flush drops its "online or sent online" filter.
- **The squad record replaces the beacon.** A `SQUAD_REGISTRY` MOVE writes the record's position; offline
  members follow it through a peer branch in `update` that copies the squad's position onto them and returns
  before the brain. Beacons and `IsTrackedSquad` retire; the registry shrinks to a position feed and drops
  the member list from UPSERT.
- **Story ids and `SIMBOARD.squads` are revisited:** with every squad real, `squad_exist` /
  `get_story_squad` can answer, and the story-effect gates (`kill_squad`, `teleport_squad*`, `heal_squad`,
  `set_squads_enemies`) become necessary.

Open cost: an empty or partial squad's `commander_id()` is the lowest linked id, which differs from the
host's commander whenever that commander is not held.

## Open after scope A

Known, not fixed; no in-game report so far. The engine-side gaps (the Debug-only `THROW2`, a possibly stale
mod spot) are in the guide's known gaps.

- The peer's companion cap (`CompanionKnownCount`, `XrrNpcInfoSync::companion_known_count`) counts task
  companions (escort, hostage, guide): `add_special_task_npc_to_actor_squad` flags them
  `npcx_is_companion` without entering the host's `non_task_companions`. During such a task a recruit
  dialog can be hidden on the peer while the host would accept. A fix needs a host signal that tells task
  companions apart.
- The host does not re-check the cap (deliberate: story recruit dialogs such as `lazarus_join_companion`
  omit it, and the peer's count already includes the host's offline companions), so two peers recruiting at
  the same moment can exceed it.
- Vanilla never removes a companion released without a dismiss or a squad death from
  `non_task_companions`; a long save can carry phantom companions against the cap, on the host as in solo.
- The vanilla info registry keeps a released NPC's npcx infos on a recycled id (the join snapshot filters to
  live NPCs).
- G_FLAT Individually Recruitable Companions: recruit-one closes the peer's dialog with the released
  original; the mod's reopen on the clone is skipped.
- Not run in-game: the paid escort contract, the fanat and `rescue_hostage` delegates, one host order per
  companion click, the command menu after a peer recruit, a Useful Idiots squad split, a Tasks QoL squad
  teleport refused on the peer.
