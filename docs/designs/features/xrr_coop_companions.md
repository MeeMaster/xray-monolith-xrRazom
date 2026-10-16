# Co-op companions

**Status:** in-progress. Phases B, C, A and D are implemented on
`feat/coop-companions` and untested in-game. Phase E (inventory) is not started.

## Model

There is one companion roster, owned by the host and shared by every player. This
is already how vanilla works: `axr_companions` keeps one global
`companion_squads` table, and every squad in it follows the story id `"actor"`.

Co-op adds one concept vanilla lacks, a **leader**: the player a companion
follows. Any follow order makes its issuer the leader, so "follow me" needs no new
UI. Every other order behaves as in vanilla, whoever issues it. Conflicting
orders resolve as last write wins. A recruit's leader is the recruiter. While the
leader is absent, the companion follows the host.

Per-player rosters are rejected. They would need a second owner dimension in
every global table (`companion_squads`, `non_task_companions`, `_current_states`,
Useful Idiots' `companionStates`) and in the squad cap.

## B. Companions visible on peers

Mirrors run no logic, and nothing replicated NPC info portions. So on a peer:

- the dialog's command menu (`is_actor_companion` = `has_info("npcx_is_companion")`)
  never opened;
- the wheel, the HUD list and Useful Idiots' roster saw nothing.

**Info portions.** `NPC_INFO_PORTION` carries every NPC give or disable whose name
starts with `npcx_`, host → peers. That covers the companion flag and every order
state, for vanilla and Useful Idiots alike.

- **Send:** from the `TransferInfo` seam in `inventory_owner_info.cpp`, the same
  synchronous-apply rule as the actor's sync.
- **Join:** a snapshot of the host's info registry goes behind every `LOAD_LEVEL`
  (`XrrNpcInfoSync::send_snapshot`). It opens with a clear-all sentinel entry
  (id 0xFFFF), because a host save-load changes the registry with no deltas.
- **Peer store:** the peer keeps the host's set per NPC (`sync/xrr_npc_info_sync`).
  It applies an entry at once if the mirror is online, and re-applies the set a
  frame after the mirror spawns. The re-apply exists because
  `xr_motivator.script:155` strips `npcx_is_companion` at net_spawn.
- **Release:** `ENTITY_RELEASED` forgets the id's set.

**Roster.** Readers walk `companion_squads`, which is empty on a peer because a
mirror has no squad. So the roster readers are patched per mod, through
`XrrMirrors():CompanionCount()` / `CompanionIdAt(i)` (`peer_roster()`):

| Mod | Readers patched |
|---|---|
| Vanilla | `list_actor_squad_by_id` (HUD), `get_companion_count`, `get_nearby_companion` |
| Useful Idiots | `NPC.getCompanions` |

## C. Orders forwarded to the host

There is one use-intent verb, `xrr_comp`. Its `obj_id` is the NPC, or 65535 for
all companions, and `args` is `op|…`. A peer forwards and runs nothing locally:
order state comes back as replicated infos.

On the host, `on_order`:

1. checks that the target is a live companion;
2. dispatches through an op table — setter names are checked against the
   companion-setter name patterns, never called blind;
3. silences `actor_menu.set_msg` during the apply.

| Op | Peer entry point | Host apply |
|---|---|---|
| `set` | every `set_companion_to_*` / `switch_companion_*` / combat-type setter (dialog menu, VA wrappers) | `execute_script_on_squad(npc, setter)`: a mirror has no squad, so the peer's dialog reaches one NPC |
| `squad` | `set_companion_squad_*_mode` (wheel, one NPC) | the same function |
| `cycle` | `cycle_companions_*_mode` (keys, wheel "all") | `cycle_…(nil, true)`: relative, because the next state comes from the host's `_current_states` |
| `move` | vanilla `move_to_point` (not installed under Useful Idiots, which disables it) | vanilla's loop, with the lvid from the requester's camera ray |
| `wp_add` / `wp_clear` | `companion_add_waypoints` / `_remove_waypoints` | `wp_add` runs under `XrrPlayerIdentityCall`: it reads `db.actor:position()` |
| `idiots` | `NPC.setState` (covers `toggleState`, `cycleActiveState`, `setStates`). A no-op for one NPC is not sent, except follow. | `NPC.setState` |
| `idiots_reset` | `NPC.setStates(npc, GLOBAL_STATE)`: the peer's copy of `GLOBAL_STATE` is stale | `NPC.setStates(npc, host GLOBAL_STATE)` |
| `idiots_move` / `_look` / `_away` / `_reload` / `_unstick` | `NPC.moveToPoint`, `lookAtPoint`, `moveOutOfTheWay`, `setReloadModes`, the wheel's unstick button | the same; `_away` runs under the identity call |

**Install timing.** The peer wrappers install at `actor_on_first_update`, after
every mod's `on_game_start`. VA Refined redefines the setters, and Useful Idiots
installs from `z_idiots_patches`.

**Special squads.** The lostzone and agr_u special-squad dialog functions forward
their own pseudo-id (`__companion_dlg:<module>.<fn>`). The host runs the original
function.

## A. Leader and the per-tick swap

- **State:** `leaders[npc_id] = nick`, kept on the host. Nick is the lowercase
  PeerDb key, stable across sessions. It is saved in `m_data` under
  `xrr_companion_leaders` and pruned at save to NPCs that are still companions.
- **Keyed per NPC:** Useful Idiots splits squads into singles.
- **Swap:** the host wraps `axr_beh.action_beh.execute`. For an NPC with a live
  leader avatar, `db.actor` and `story_objects.object_id_by_story_id["actor"]`
  point at that avatar for the call. That one swap covers:
  - vanilla's `"actor"` target;
  - the cover and look queries;
  - Useful Idiots' formation, cover and follow code, which reads `db.actor`
    directly.
- **Condlists under the swap:** actor-scope `+info` checks read
  `db.actor:has_info`. The avatar forwards `HasInfo` to the host actor.

**Who moves the leader.** Only an order moves it. The issuer is either a
forwarded peer or the host player at an order entry point:
- vanilla `set_companion_squad_move_mode(2)`, `cycle_companions_move_mode` (→ 2),
  and the dialog's follow;
- Useful Idiots `NPC.setState(movement, follow)` from a keybind or a wheel click.

Recruit re-applies the global modes and Idiots restores states on spawn, but
neither is an order, so neither moves the leader. A dismiss clears the leader.

## D. Defending every player

`xr_combat_ignore`'s enemy callback raised `npc_on_fighting_actor` only for
`ene_id == AC_ID`, and `axr_companions` is its only listener. The callback is now
raised for a fight with an avatar too (`xrr_patch_common`), so companions turn on
whoever fights any player. Avatar goodwill is already forced to ally by
`xrr_disguise_sync`.

## E. Companion inventory (not started)

The companion inventory is Tronex `ui_inventory` "loot" mode, not
`ui_companion_inv`. A peer's item moves already route through
`XRR_INTENT_SELL`/`BUY` with no money. What is missing is the host-only
`assigned_items` table. The planned fix:

- the host records assignment on arrival, from `xrr_host_process_sell`/`buy`;
- the host re-checks the 30 kg cap and refuses a `BUY` of an unassigned item;
- the peer reads a replicated copy.

`BUY` from any live NPC is unchecked on the host today; that is a separate gap fix.

## Known gaps

- Solo play installs none of this. The host half installs only when
  `XrrWillHost()` is true.
- A peer gets no message for a forwarded order, and its Useful Idiots
  `GLOBAL_STATE` display does not follow the host's global orders.
- A shared companion's death costs every player: each peer's mirror death
  callback (`xr_motivator.script:335-339`) counts `killed_companions` for that
  player, as the host's does. This is intended.

- Idiots `follow_sprint` / `follow_crouch` read the host's local input keys.
- Combat positioning near the actor (Idiots `combat.lua:146`) and gather-items
  `near_actor` still use the host.
- VA voice on the host: a peer's order runs VA's setter wrappers on the host.
- Kill credit `who:id()==0 or companion`; the host-side squad-cap re-check on
  `__companion_add`.
