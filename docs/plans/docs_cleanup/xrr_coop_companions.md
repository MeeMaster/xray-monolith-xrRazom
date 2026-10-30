# Ledger: docs/designs/features/xrr_coop_companions.md

Package N, target `docs/guides/npc_mirror_sync.md` (new section "Companions" + Decisions). The guide has
no companion content today.

Paths: `PC` = `xrRazom/gamedata/scripts/xrr_patch_companions.script`; `UI` =
`xrr_patch_useful_idiots.script`; `IRC` = `xrr_patch_individually_recruitable_companions.script`; `NIS`
= `src/xrGame/xrRazom/sync/xrr_npc_info_sync.cpp`.

## 1. Verdict

**FOLD → `guides/npc_mirror_sync.md`** (confirmed). Every mechanism named is in the tree (PR 96, merged
per memory). The design's "Open" and "Known gaps" lists are gaps, not unbuilt design. Not TRIM. The
status line "implemented on `feat/coop-companions`" is stale (merged into develop-mt).

## 2. Facts to fold

### Model
- One host-owned roster shared by every player (vanilla's `axr_companions.companion_squads`); co-op adds
  a **leader** per companion. Comment header of `PC`.
- Solo installs nothing: `PC` `apply()` installs the host half only when `XrrIsHost() and
  XrrWillHost()`; `XrrIsHost()` is true solo. Same gate in `UI` `apply()`. Install timing:
  `xrr_callbacks.script` `on_game_start` calls `xrr_patch_companions.apply()` then
  `xrr_patch_useful_idiots.apply()` (the latter registers its ops on the former). At that moment `PC`
  installs the host half, the quest-accept handlers, and the peer's recruit/dismiss/special-dialog/paid
  forwarders and `tasks_guide` stubs; the peer's **order** wrappers (`install_peer_orders`) and both
  Useful Idiots halves wait for `actor_on_first_update` (after every mod's `on_game_start`: VA Refined
  redefines the setters, `z_idiots_patches` installs Useful Idiots late). `IRC` installs from its own
  `on_game_start`.

### Info portions (`NPC_INFO_PORTION`)
- Slot `NPC_INFO_PORTION` (`net/xrr_msg_table.h`, join-flow 0), host → peers. Wire: `u16 n`, then per
  entry `u16 id, u8 add, str name`. One shape for deltas and snapshot.
- Filter: names with prefix `npcx_` only (`is_npcx`, `NIS`).
- **Host send** `xrr_on_npc_info_portion` (`NIS`), called from `CInventoryOwner::TransferInfo`
  (`inventory_owner_info.cpp`) in the synchronous apply, only when the info actually changed
  (`had_info != add_info`) and the owner is not a `CActor`. Sends only on a host with active peers, via
  `send_rpc_all_incl_joining`.
- **Join snapshot** `XrrNpcInfoSync::send_snapshot`, called from `xrr_send_actor_snapshot`
  (`sync/xrr_join_sync.cpp`), which `xrr_level_send_world_create` (`net/xrr_net_send_level.cpp`) sends
  right after `WORLD_CREATE` on the same reliable stream. Chunked (`JoinBulkChunker`). First entry is the
  clear-all sentinel id `0xFFFF` (name ""). Then every `npcx_` info from the host's
  `CInfoPortionRegistry` whose id resolves to a **live** `CSE_ALifeCreatureAbstract` that is also a
  `CSE_ALifeTraderAbstract`; released ids (registry keeps infos on a recycled id) and dead companions are
  skipped. Logs `[xrRazom][companion] npcx snapshot: N infos (M chunks) -> peer …` when N > 0.
- **Peer store** `XrrNpcInfoSync::handle` (dispatched in `net/xrr_rpc_npc_trade.cpp`): drops on a host;
  clear-all clears `s_peer_infos`; otherwise updates the per-id set and, if `online_mirror(id)` resolves
  (`xrr_host_creature_at(id)` or a local dummy id, and a live `CInventoryOwner` object), applies at once
  through `TransferInfo` under `s_applying`. Apply is skipped when the mirror already has/lacks it.
- **Offline arrival:** `XrrNpcInfoSync::on_mirror_net_spawn`, called from `xrr_on_object_net_spawn`
  (`sync/xrr_alife_send.cpp`, peer branch), applies the stored set on spawn.
- **Host authority:** `xrr_npc_info_write_blocked` (`NIS`), checked first in
  `CInventoryOwner::TransferInfo`: on a non-host with an active session, a write of an `npcx_` info to a
  host creature (`xrr_host_creature_at`) returns early unless `s_applying`. This also drops vanilla
  `xr_motivator`'s `npcx_is_companion` strip at net_spawn. The predicate (`remote_owned`) also tests
  local dummy ids, but that clause is inert: `CXrrPeerAvatar::TransferInfo`
  (`player/xrr_peer_avatar.cpp`) forwards to the local actor, and on the host a `CActor`-derived owner
  takes the actor branch (`xrr_on_actor_info_portion`), so no avatar entry is ever sent, applied or
  blocked. Do not fold "avatar npcx_ writes are dropped" as behaviour.
- **Talk refresh:** after each apply `refresh_talk_with` calls `TalkMenu->NeedUpdateQuestions()` when
  the peer's open talk window's partner is that NPC (as `CActor::OnReceiveInfo` does for the actor).
- **Forget/reset:** `ENTITY_RELEASED` → `xrr_teardown_mirror` (`net/xrr_rpc_alife.cpp`) →
  `XrrNpcInfoSync::forget(id)`; session end → `XrrNetManager::reset_session_modules` →
  `XrrNpcInfoSync::reset()`.

### Roster readers (peer)
- `XrrMirrors():CompanionCount()` / `CompanionIdAt(i)` (0-based) / `CompanionKnownCount()`
  (`net/xrr_net_script.cpp` → `XrrNpcInfoSync::companion_count` etc.). `CompanionCount` rebuilds a
  snapshot roster of ids with `npcx_is_companion` whose mirror is online and `xrr_peer_world_live`;
  `CompanionIdAt` indexes that snapshot (65535 out of range). `CompanionKnownCount` counts flagged ids
  whether online or not, excluding a registered host creature that is not live (dead).
- `peer_roster()` (`PC`): live online companion objects, cached 500 ms (`ROSTER_MS`).
- Vanilla readers replaced in `install_peer_orders` (`PC`): `list_actor_squad_by_id` (roster ids),
  `get_companion_count` → `CompanionKnownCount()`, `get_nearby_companion` (target object if flagged and
  ≤ 8 m, else `#peer_roster() > 0`). Useful Idiots `NPC.getCompanions` (`UI` `install_peer`) filters
  `peer_roster()` through `NPC.isCompanion`, rebuilt only when the roster table changes.

### Orders (verb `xrr_comp`)
- Verb `"xrr_comp"` on the use-intent channel (`xrr_use_intent.register` on host, `forward(op, npc)` →
  `xrr_use_intent.request{verb, obj_id, args=op}` on peer). `obj_id` = NPC id, or 65535 (`ALL`) for every
  companion. `args` = `op|field|…`.
- Host `on_order` (`PC`), in order: unknown op → `printe` "unknown — dropped"; for a specific id, the
  object must be online, alive and `has_info("npcx_is_companion")` else logged and dropped; `ALL` with a
  `needs_npc` op returns silently; the requester must have a live avatar
  (`xrr_use_intent.requester_avatar(sender)`) else logged and dropped. Then `actor_menu.set_msg` is
  NOOPed, `applying=true`, `issuer=` sender's lowercase nick, op runs in `pcall`, both restored.
- Op table (`register_op(name, fn, needs_npc)`, public for mod patches):
  - `set|<name>`: `is_setter` accepts an `axr_companions` function named `set_companion_to_*`,
    `switch_companion_*`, `set_companion_combat_type_*` or exactly `set_companion_hide_in_cover`;
    otherwise `printe` refused. Runs `utils_obj.execute_script_on_squad(npc, fn)`; follow also assigns
    the leader.
  - `squad|<kind>|<mode>`: kinds move/combat/stealth/loot/distance → `set_companion_squad_<kind>_mode`.
  - `cycle|<kind>|<state>`: `cycle_companions_<kind>_mode(state, true)`.
  - `move|<lvid>`: `move_all_to` (vanilla `move_to_point` loop: follow state + `fight_from_point` per
    live member, `rally_lvid` on the commander's beh unless a hostage).
  - `wp_add`: `XrrPlayerIdentityCall(avatar, companion_add_waypoints, npc)`; `wp_clear`: plain.
  - `UI` adds `idiots|group|action|0/1` (needs_npc false; host checks `NPC.isStateful`),
    `idiots_move|x|y|z`, `idiots_look|x|y|z`, `idiots_away` (identity call), `idiots_reload|w|e`,
    `idiots_reset` (host's `GLOBAL_STATE`), `idiots_unstick` (saves states, `teleport_object` in place).
- Peer wrappers, installed by `install_peer_orders` at `actor_on_first_update` (once, flag
  `axr_companions._xrr_orders_forwarded`): every `is_setter` function becomes a tagged forwarder
  `set|<name>`; the five `set_companion_squad_*_mode` forward `squad|…`; `get_companion_<kind>_mode(nil)`
  reads the first roster companion; `cycle_companions_<kind>_mode` computes the next state from that,
  shows `actor_menu.set_msg` locally, forwards `cycle|kind|state` with `ALL`; `move_to_point` forwards
  `move|lvid` from the camera ray (`level.get_target_dist` + `vertex_in_direction`) only when Useful Idiots
  (`illish.lib.npc`) is not loaded; `companion_add/remove_waypoints` forward.
- `utils_obj.execute_script_on_squad` is wrapped on the peer: a tagged forwarder (`forwarders[fn]`) is
  called once with the original NPC; any other fn takes vanilla's member walk.
- Useful Idiots peer (`UI` `install_peer`, at `actor_on_first_update`): `NPC.setState` forwards
  `idiots|…`; a no-op for a specific NPC (enabled == current state) is not sent except movement/follow;
  for `npc == nil` the local `GLOBAL_STATE` is updated before forwarding. `NPC.setStates(npc,
  GLOBAL_STATE)` → `idiots_reset`; other `setStates` run locally. `moveToPoint`, `lookAtPoint`,
  `moveOutOfTheWay`, `setReloadModes` forward. Wheel `OnClickButton` "unstick" forwards
  `idiots_unstick` with `self.ID`.

### Recruit, dismiss, special dialogs (via `SendQuestAccept` pseudo-ids)
- Peer: `dialogs_axr_companion.become_actor_companion` → `forward_quest("__companion_add")`;
  `remove_companions_from_squad` → tagged forwarder `forward_quest("__companion_remove")`;
  `axr_companions.add_to_actor_squad` / `remove_from_actor_squad` aliased to those. `forward_quest` reads
  the NPC from `xrr_pending_npc_lock_host_id()` (the talk lock) and drops with a log if none.
- Host handlers in `_G.xrr_story_quest_handlers` (registered on every side in `apply()`):
  `__companion_add` → `host_recruit(npc, _G.xrr_quest_accept_conn, …)` (member ids read **before**
  `become_actor_companion`, because Useful Idiots splits the squad; each member's leader = the
  sender's nick); `__companion_remove` → `remove_companions_from_squad(db.actor, npc)`. Both log and
  return if the NPC is not online host-side. **No squad-cap re-check** on the host.
- `SPECIAL_DIALOGS` rows (`PC`): `dialogs_lostzone` living-legend / dismiss / degtyarev taskforce,
  `dialogs_agr_u.set_speaker_as_companion`, `dialogs_escape.set_esc_2_12_stalker_fanat_as_companion`,
  `dialogs.rescue_hostage`. Peer forwards `__companion_dlg:<module>.<fn>`; host runs `module[fn](db.actor,
  npc)`. Only rows whose function exists are installed.
- Paid escort (`txr_paid_companions`, if loaded): peer wraps `take_guard_money_1/2` to remember the days;
  peer `register_paid_companion` forwards `__paid_companion:<days>` (once: `take_paid_days` clears it);
  money is taken on the peer by the dialog. Host `host_register_contract` runs vanilla
  `register_paid_companion(db.actor, npc)` then sets `paid_companions[squad.id].guard_period = days*86400`.
- IRC (`IRC`, own `on_game_start`, requires `individually_recruitable_companions` +
  `stalker_cloning_utility`): peer (gated `XrrIsConnected()`) forwards `__irc_recruit` /
  `__irc_recruit_paid:<days>`. Host `recruit_on_host`: clone, `alife_release` the original, then a
  time event (`xrr_irc`) waits for the clone online and calls `host_recruit(clone, conn, "irc")` (+
  contract). The original mod's dialog reopen never runs on the host (the wrapper does not call it).
- Peer `tasks_guide.is_guider_companion` → always false, `is_not_guider_companion` → always true (`PC`).

### Leader and the swap (host)
- `leaders[npc_id] = lowercase nick` (PeerDb key; absent = host). Saved via `save_state` under
  `m_data.xrr_companion_leaders`, pruned at save to ids with `alife():has_info(id,
  "npcx_is_companion")`; `load_state` restores and clears the key.
- `install_leader_swap` wraps `axr_beh.action_beh.execute`: if the NPC's leader resolves to a live
  avatar (`leader_object`: per-nick avatar ids rebuilt ≤ 1/s, re-validated by section), `db.actor` and
  `story_objects.object_id_by_story_id["actor"]` point at the avatar for the call (restored after, error
  rethrown). Missing `axr_beh.action_beh.execute` → `printe` and nothing installed.
- Leader moves only on an order (`install_follow_tracking`): `set_companion_squad_move_mode(2, npc)`,
  `cycle_companions_move_mode` resulting in mode 2 (not while `recruiting`), dialog
  `set_companion_to_follow_state`, the `set` op with follow; Useful Idiots host `NPC.setState(movement,
  follow, true)` only inside a keybind/wheel click (`as_order`) or a forwarded order. Leader = `issuer`
  (nil = host player). `remove_from_actor_squad` clears it. A rename re-keys (`OnNameChanged` in
  `xrr_net_client.script` → `rename_leader`, host only).

### Map spot, defence
- `ui_pda2_companion_location` is in `xrr_pda_role.cpp`'s replicated role-spot list (label
  `st_ui_pda_companion`), so it rides `MAP_SPOT_DELTA`.
- `xrr_patch_common.script` wraps `xr_combat_ignore.action_process_enemy.enemy_callback`: with
  `XrrPeerCount > 0` and an avatar enemy, raises `npc_on_fighting_actor` once per NPC per fight
  (`fighting_players`, cleared on a false result, `npc_on_death_callback`, `server_entity_on_unregister`).

### Companion inventory
- Host `install_host_inventory` (`PC`): item se var `xrr_companion_item` = companion id, published by
  `publish_assignment` (vanilla `is_assigned_item` → set or nil). Three writers:
  `_G.xrr_companion_item_moved` (called by C++ `xrr_host_process_buy` after a successful transfer and
  `xrr_host_process_sell`, `sync/xrr_trade_sync.cpp`; runs `OnItemAfterMove(…,"loot",bag)` then
  publishes); `ActorMenu_on_item_after_move` in loot mode; wrapped `axr_companions.transfer_item`.
- `_G.xrr_companion_item_take_allowed(npc_id, item_id)`: consulted by `xrr_host_process_buy` before the
  transfer; true unless the holder is a companion and the item unassigned, except a weapon with se var
  `strapped_item`. Refusal logs `[xrRazom][companion] trade-buy: … is not assigned … — refused` and
  sends nothing back.
- Replication: `host_voices_item` (`net/xrr_item_intent_send.cpp`) includes `xrr_companion_held_item`
  (holder has `npcx_is_companion`, any place) beside `xrr_npc_ruck_item` (any live NPC's ruck), so
  `xrr_tick_pending_parts_resync` broadcasts `INV_F_SE_DATA` for them.
- Peer `install_peer_inventory`: `is_assigned_item` reads the marker, then falls through to the previous
  (Useful Idiots) wrap; `is_assigned_companion` and `is_overweight` (30 kg, `MAX_CARRY_KG`) read the
  marker; `transfer_item` just calls `npc_from:transfer_item` (engine routes it); an
  `ActorMenu_on_item_before_move` callback refuses a loot-mode move from the actor bag into an overweight
  companion.

## 3. Decisions worth keeping
- Shared host roster, not per-player: per-player would need an owner dimension in
  `companion_squads`, `non_task_companions`, `_current_states`, Idiots `companionStates` and the cap
  (user decision per memory).
- Leader is implicit in "follow"; last write wins; no new UI.
- Leader keyed per NPC, because Useful Idiots splits squads into singles.
- One `db.actor` swap around `action_beh.execute` instead of patching each follow/cover/look reader.
- Setter names on the wire are pattern-checked, never called blind.
- Host does not re-check the squad cap: story recruits (`lazarus_join_companion`) skip it on purpose and
  the handler cannot tell which dialog sent the recruit.
- Per-mod roster patch over mirror squad identity (memory, user decision).
- Every player's mirror death callback counts `killed_companions` (vanilla rept −75) — intended (memory:
  user decision).

## 4. Open items / known gaps (→ guide known gaps unless noted)
- Mod dialog preconditions past `is_actor_companion` that index `get_object_squad(npc)` unguarded can
  crash a peer if the mirror's squad is not held; `tasks_guide` two are patched. Since squad rows the
  window is only a parked/dropped row (see contradiction N3) — writer to state it that way.
- Useful Idiots `GLOBAL_STATE` display on a peer does not follow host global orders.
- Snapshot clear-all does not strip flags already applied to a mirror that stays online across it
  (same-level save load edge).
- Refused companion take: no feedback, no corrective to the peer.
- No companion mirror online: peer cycle forwards stale local state (harmless).
- Two peers recruiting at once can both pass the cap.
- Useful Idiots `LOOT_SHARED_ITEMS` host-only; a peer's sell over the cap is checked on the peer only;
  `BUY` from a live non-companion NPC unchecked on the host (separate gap; memory open item too).
- Idiots `follow_sprint`/`follow_crouch` read host local keys; Idiots combat positioning near actor and
  gather-items `near_actor` use the host; VA voice for a peer's order plays on the host; kill credit
  `who:id()==0 or companion`.
- Companion-to-avatar goodwill outside a disguise: see contradiction N2 (unsettled).

## 5. Contradictions
- **N1** Doc: join snapshot "goes behind every `LOAD_LEVEL`". Code: sent from `xrr_send_actor_snapshot`
  right behind `WORLD_CREATE` (`xrr_level_send_world_create`). Settled by code; minor.
- **N2** Doc (§D): "Avatar goodwill is already forced to ally by `xrr_disguise_sync`." Code:
  `disg_eval_proxy` `ForceSetGoodwill(companion, avatar, 1000)` runs only for an avatar whose peer wears a
  disguise (`xrr_disguise_host_tick` calls it only when `xrr_proxy_disguise_faction` is non-empty);
  `disg_unpin_allies` touches only the actor. No other companion→avatar goodwill write found. Whether a
  companion stays friendly to an undisguised avatar of a hostile faction is **not settled from code**
  — ask the user.
- **N3** Memory (`project-coop-companions` durable fact): "A companion mirror has no squad
  (`get_object_squad` returns nil)". Code/guide: since squad rows (`sync/xrr_squad_rows.*`,
  `world_sync_creatures.md` "Squads") a peer holds a squad whenever it holds a member, so a mirror has
  its squad except while its row is parked or dropped. Memory fact stale; design wording ("whose squad
  the peer does not hold") is the accurate one. `PC`'s comment above the `tasks_guide` patch ("a
  squadless mirror would index nil") is now an edge case only.
- **N4** Doc: "`xrr_tick_pending_parts_resync` now also broadcasts for items whose holder has
  `npcx_is_companion`", framed as the only live-NPC case. Code: `host_voices_item` also covers every live
  NPC's ruck items (`xrr_npc_ruck_item`); the companion predicate adds non-ruck (slot/belt) items.
  Settled by code; write both.
- Additions the doc omits (not contradictions): `set_companion_hide_in_cover` is an accepted setter;
  `on_order` drops an order whose requester has no live avatar.

## 6. Test status
- Design: "Phases B, C, A, D and E were verified in-game on base Anomaly and GAMMA, with a host and one
  peer." Memory: same (PR 96, `fbf687401`, Useful Idiots on GAMMA). Records agree. No †.
- Not stated as tested: IRC recruit, paid escort, special-squad dialogs, the inventory cap callback.
  Writer may ask whether these were in the E/C runs.

## 7. Suspected code defects (list only)
- `xrr_patch_companions.script` `install_peer_orders` `get_mode(nil)` with an empty roster calls
  `orig_get(nil)`; vanilla `get_companion_*_mode(nil)` reads `_current_states` (no crash expected) —
  matches the documented "stale local state" gap. Low.
- None others found.

## 8. Wrong code comments
- `xrr_patch_companions.script`, comment above the `tasks_guide` patch: "a squadless mirror would index
  nil" — since squad rows a mirror normally has its squad; true only for a parked/dropped row. Low
  priority; suggest "A guide squad is the host's task, so a mirror is never one."
