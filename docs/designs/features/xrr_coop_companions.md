# Co-op companions

**Status:** implemented on `feat/coop-companions`. Phases B, C, A, D and E were
verified in-game on base Anomaly and GAMMA, with a host and one peer.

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
  (id 0xFFFF), because a host save-load changes the registry with no deltas. It
  carries only live NPC records: the registry keeps a released NPC's infos on its
  recycled id, and a dead companion keeps its flag.
- **Peer store:** the peer keeps the host's set per NPC (`sync/xrr_npc_info_sync`).
  It applies an entry at once if the mirror is online, and applies a set that
  arrived while the mirror was offline when the mirror spawns.
- **Host authority:** on a peer, `TransferInfo` drops every local write to a
  mirror's `npcx_` infos (`xrr_npc_info_write_blocked`); only the host's apply
  gets through. That includes the `xr_motivator.script:155` strip of
  `npcx_is_companion` at net_spawn.
- **Release:** `ENTITY_RELEASED` forgets the id's set.
- **Open dialog:** an apply to the NPC in the peer's talk window asks it to rebuild its
  options, as `CActor::OnReceiveInfo` does for the actor's own infos. A forwarded recruit's
  flag lands after the dialog rebuilt its topics, so without it the command menu showed only
  on reopening.

**Roster.** Readers walk `companion_squads`, which is empty on a peer: only host-only
recruit and load code fills it. So the roster readers are patched per mod, through
`XrrMirrors():CompanionCount()` / `CompanionIdAt(i)` (`peer_roster()`):

| Mod | Readers patched |
|---|---|
| Vanilla | `list_actor_squad_by_id` (HUD), `get_nearby_companion`; `get_companion_count` uses `CompanionKnownCount()`, offline companions included |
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
| `set` | every `set_companion_to_*` / `switch_companion_*` / combat-type setter (dialog menu, VA wrappers) | `execute_script_on_squad(npc, setter)`: the peer's dialog reaches one NPC, and the host expands the order to its squad |
| `squad` | `set_companion_squad_*_mode` (wheel, one NPC) | the same function |
| `cycle` | `cycle_companions_*_mode` (keys, wheel "all"). The peer reads the "all" mode off the first companion's replicated infos (its own `_current_states` never moves), shows the message, and forwards the next state. | `cycle_…(state, true)` |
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
function. The fanat (`dialogs_escape`) and `dialogs.rescue_hostage` actions are rows of the
same table.

**Forwarders and the squad walk.** Online squads exist on a peer, so
`utils_obj.execute_script_on_squad` would call a forwarder once per member, and the host would expand
each forward to the squad again. A peer forwarder is therefore tagged: the ones `install_peer_orders`
makes for the setters, and the `__companion_remove` forwarder. The peer's wrap of
`execute_script_on_squad` calls a tagged forwarder once with the original NPC; any other function takes
vanilla's walk. The host op is unchanged and still expands the order to the squad.

**Squad cap and paid contracts.** The cap is a dialog precondition (`is_room_in_actor_squad`), which
the peer evaluates. The host's `__companion_add` does not re-check it: story recruit dialogs
(`lazarus_join_companion`) leave it out on purpose, and the handler cannot tell which dialog sent the
recruit. The peer's `get_companion_count` counts every companion the host has flagged, offline ones
too (`CompanionKnownCount`), as the host's `non_task_companions` does. Two peers recruiting at once can
both pass the cap. The escort contract (`txr_paid_companions`) takes its money on the peer, as the dialog does, and
the contract registration goes to the host as `__paid_companion:<days>`. The host runs vanilla's
`register_paid_companion` and sets the contract period (`host_register_contract`).

**G_FLAT's Individually Recruitable Companions** clones the NPC out of its squad, releases the original,
recruits the clone and reopens the dialog on it. A peer forwards `__irc_recruit` (or
`__irc_recruit_paid:<days>`); the host clones and releases, then recruits the clone through
`host_recruit` with the peer as its leader, and skips the reopen, which would open on the host's
screen. On the peer the dialog closes with the released original.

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

## Map spots

The host's companion spot, `ui_pda2_companion_location`, comes from the beh
scheme's `level_spot` and so is set only on the host. It is now one of
`xrr_pda_role.cpp`'s replicated role spots. The existing `MAP_SPOT_DELTA` path
covers the rest: add and remove, the join snapshot, and death cleanup.

## D. Defending every player

`xr_combat_ignore`'s enemy callback raised `npc_on_fighting_actor` only for
`ene_id == AC_ID`, and `axr_companions` is its only listener. The callback is now
raised for a fight with an avatar too (`xrr_patch_common`), so companions turn on
whoever fights any player. Avatar goodwill is already forced to ally by
`xrr_disguise_sync`.

## E. Companion inventory

The companion inventory is Tronex `ui_inventory` "loot" mode, which lists only
items `axr_companions.is_assigned_item` admits. A peer's item moves already route
through `XRR_INTENT_SELL`/`BUY`, with no money. What was missing is
`assigned_items`: a file-local table on the host, which a peer's moves never
wrote.

**Host.** The host keeps vanilla's table and mirrors each assignment into an item
se var, `xrr_companion_item` (the companion's id). Item facts replicate it.

Item se data used to go out only for player-, box- and corpse-held items, which
left an item in a live NPC's inventory silent. So `xrr_tick_pending_parts_resync`
now also broadcasts for items whose holder has `npcx_is_companion`.

Three paths write the marker:

- **Peer moves:** `xrr_host_process_sell` / `buy` call `xrr_companion_item_moved`
  after the transfer. That runs `axr_companions.OnItemAfterMove` and then
  publishes the marker.
- **The host player's UI:** our `ActorMenu_on_item_after_move`, which runs after
  vanilla's.
- **The host's give-all / take-all:** a `transfer_item` wrapper.

Before a peer takes an item from a companion, `xrr_companion_item_take_allowed`
refuses one that is not assigned (strapped weapons excepted, as in vanilla).

**Peer.** `is_assigned_item`, `is_assigned_companion` and `is_overweight` read the
marker. Useful Idiots' `showAll` wrap stays underneath. `transfer_item` just moves
the item, and the engine routes the move to the host. A before-move callback
applies the 30 kg cap, because vanilla's callback is gated on an se var a peer
never has.

**Open:**
- Useful Idiots' `LOOT_SHARED_ITEMS` lives on the host only.
- A peer's sell that goes over the cap is checked on the peer only.
- `BUY` from a live non-companion NPC is still unchecked on the host; that is a
  separate gap fix.

## Known gaps

- With `npcx_is_companion` on a mirror, a peer evaluates every companion-dialog
  precondition past `is_actor_companion`. One that indexes `get_object_squad(npc)`
  unguarded crashes on a mirror whose squad the peer does not hold.
  `tasks_guide.is_(not_)guider_companion` are patched on the peer; a mod's new one would need the same.

- Solo play installs none of this. The host half installs only when
  `XrrWillHost()` is true.
- A peer's Useful Idiots `GLOBAL_STATE` display does not follow the host's
  global orders.
- The snapshot's clear-all resets the peer's store but does not strip flags
  already applied to a mirror that stays online across it. A `LOAD_LEVEL`
  rebuilds the mirrors, so only a same-level edge case is left.
- A refused take from a companion gives the peer no feedback and no corrective.
- With no companion mirror online, the peer's cycle key forwards its stale local
  state. Harmless: there is no companion to apply it to.
- Leaders are keyed by the lowercase PeerDb nick. A rename re-keys them
  (`OnNameChanged` → `rename_leader`).
- A shared companion's death costs every player: each peer's mirror death
  callback (`xr_motivator.script:335-339`) counts `killed_companions` for that
  player, as the host's does. This is intended.

- Idiots `follow_sprint` / `follow_crouch` read the host's local input keys.
- Combat positioning near the actor (Idiots `combat.lua:146`) and gather-items
  `near_actor` still use the host.
- VA voice on the host: a peer's order runs VA's setter wrappers on the host.
- Kill credit `who:id()==0 or companion`.
