# Package E — §6 rows (phase-1 check)

Rows handed to E in `docs_cleanup_scope.md` §6, checked against the tree on branch `docs/cleanup`.
Anchors are file + symbol; vanilla scripts are the base archive (`D:\Playground\anomaly_unpacked`),
"repo-root" is the companion `gamedata/`. Contradictions also go to `contradictions_E.md` `## §6 rows`.

## docs/engine/alife-objects-ids.md

### Row 1 — id exhaustion discriminator and reuse order (closeout_I (f)) — **corrected**

Checked: `id_generator.h` (`CID_Generator::tfGetID`, `tfGetFromBlock`, `vfFreeID`,
`SID_Block::operator<`, ctor), `xrServer.h` (`id_generator_type`, `FreeID`, `PerformIDgen`),
`xrServer.cpp` (`xrServer::entity_Destroy`), `alife_simulator_script.cpp` (`CALifeSimulator__create`
online branch), `alife_switch_manager.cpp` (`remove_online`), `core/xrr_id_space.cpp`
(`HOST_ID_RESERVE`, `host_free_id_count`, `host_mint_into_lease`, `host_mint_possession_id`).

What the doc already has (§Ids, "freed ids come back slowly", "reserving a taken id is a CTD"): the
lowest-stamp `min_element` pick and the `R_ASSERT` in `tfGetFromBlock`. Missing, and fold:

- **Two asserts, two meanings.** `m_available_count` counts *non-empty blocks*; `tfGetID` raises
  `R_ASSERT2 "Not enough IDs"` only for a fresh mint (`0xffff`) when that count is 0, i.e. every block is
  empty. `"Requesting ID has already been used!"` (`tfGetFromBlock`) fires for a *requested* id that is
  not in its block's free list (including a request into an empty block): a collision, i.e. a
  reservation/bookkeeping bug, not exhaustion. Both are `R_ASSERT2`, so both are live in release.
- **The stamp values.** A block's stamp is rewritten on every free (`vfFreeID` sets `m_tTimeID`). An
  engine release (`xrServer::entity_Destroy`) stamps `Device.TimerAsync()`, which puts that block behind
  every untouched block. `FreeID(id, 0)` stamps 0, the same as every never-freed block (`tStartTime` 0):
  it ties with them, and `min_element` takes the lowest-index block among ties. The comparator skips
  empty blocks.
- **Within a block the free list is LIFO** (`vfFreeID` appends, `tfGetFromBlock` pops the end). So an id
  freed with stamp 0 into the block the generator is currently drawing from is the very next fresh mint.
  Vanilla relies on this: `CALifeSimulator__create`'s online branch mints, `Spawn_Write`s,
  `FreeID(id, 0)`s, and `Process_spawn` re-reserves the exact id. xrRazom's `FreeID(id, 0)` callers:
  `host_free_lease`, `peer_clear_lease_pool` / `peer_pool_withdraw` (`core/xrr_id_space.cpp`),
  `xrr_proxy_spawn` (`player/xrr_peer_proxy.cpp`), `xrr_spawn_item_with_snapshot`
  (`sync/xrr_item_snapshot.cpp`), `sync/xrr_possession.cpp`.
- **`HOST_ID_RESERVE` (1024) is xrRazom policy, not a generator property.** `host_free_id_count`
  (`core/xrr_id_space.cpp`) is `0xFFFF − xrr_id_used_count()` minus 1024; `host_mint_into_lease` clamps a
  grant to it (logs `generator has only %u free — short grant`) and `host_mint_possession_id` refuses at 0
  (logs `possession mint: id generator exhausted`). The reserve leaves vanilla's own mints headroom so a
  co-op mint never drives the generator into `"Not enough IDs"`.
- Side fact (vanilla): both switches free and re-take the id — `CALifeSwitchManager::add_online`
  (`entity_Destroy`, then `Process_spawn` on the existing entity) and `remove_online` (`Perform_destroy`,
  then `PerformIDgen(object_id)`) — so every online/offline switch restamps that block with
  `TimerAsync()` and pushes it to the back of fresh-mint order.

Target: §Ids, after "Vanilla: freed ids come back slowly" (one paragraph for the stamps/LIFO) and after
"Vanilla: reserving a taken id is a CTD" (the discriminator + the reserve).

### Row 2 — modular-scope `m_cur_scope` STATE byte (closeout_I (f)) — **confirmed**

Checked: `xrServerEntities/xrServer_Objects_ALife_Items.cpp` (`CSE_ALifeItemWeapon::STATE_Write`,
`STATE_Read`, `UPDATE_Read/Write`), `xrServer_Objects_ALife_Items.h` (`m_cur_scope`),
`xrServer_Objects.h` (`SPAWN_VERSION` 129 + its history row), `spawn_packs.cpp` (`static_assert` on 129),
`Weapon.cpp` (`CWeapon::sync_cur_scope_to_server`, `set_cur_scope`, `net_Spawn`, `save`/`load`),
`WeaponMagazined.cpp` (`Attach`, `DetachScope`), vanilla `Weapon.cpp` at the parent of af1ec8f78.

Fact text to fold (§Items, beside the addon paragraph):
- **Vanilla:** the modular scope index lived only in the client object (`CWeapon::save` / `load`
  `m_cur_scope`). `CWeapon::net_Spawn`, for a modular weapon whose scope bit is set and index is 0 with
  more than one scope, rolled `::Random.randI(1, m_scopes.size())` — so any re-spawn from the CSE (offline
  and back, a transfer between machines) re-rolled the optic.
- **xrRazom:** `CSE_ALifeItemWeapon::m_cur_scope` is the last byte of `STATE_Write`; `STATE_Read` reads
  it only when `m_wVersion > 128` and the packet has bytes left (`utils_stpk.set_weapon_data` builds
  script packets that end at the grenade byte). `SPAWN_VERSION` is 129. Not in `UPDATE_*`.
  `CWeapon::sync_cur_scope_to_server` copies the client value onto the weapon's own CSE from
  `CWeaponMagazined::Attach`, `DetachScope`, `CWeapon::set_cur_scope` (the item-snapshot apply,
  `sync/xrr_item_snapshot.cpp`) and the end of `net_Spawn` for every modular weapon. `net_Spawn` takes the
  CSE index when it is in `(0, size)` and rolls only otherwise (a pre-129 save or an all.spawn weapon).
- Solo changes too (offline keeps the optic) — signed off as an ungated SP edit (row T in §6, not E's).

Not folded: `CScriptGameObject::Weapon_SetCurrentScope` writes `m_cur_scope` without the sync, but no
`.def` binds it (grep of `src/xrGame`), so no caller exists.

### Row 3 — `! ERROR on rejecting: entity not found` is vanilla noise (closeout_I (f)) — **corrected / partly unsettled**

Checked: `xrServer_process_event_reject.cpp` (`xrServer::Process_event_reject`; the message is in the
1.5.1 import commit d404b95d9, so vanilla), `xrServer_process_event.cpp` (`GE_OWNERSHIP_REJECT` /
`GE_TRADE_SELL` / `GE_LAUNCH_ROCKET` → `Process_event_reject`), `xrServer_process_event_destroy.cpp`
(`Process_event_destroy`), `alife_simulator_script.cpp` (`CALifeSimulator__release`), vanilla
`_g.script` `alife_release`, `item_weapon.script` `ammo_aggregation`.

What is certain:
- The line is a `Msg` behind a `VERIFY2` (compiled out in release); `Process_event_reject` returns false
  and changes nothing. It means a reject event named an entity id with no CSE.
- The close-out's mechanism is wrong as worded: vanilla `alife_release` → `alife():release(se, true)` →
  `CALifeSimulator__release` does **not** free an online entity server-side under a live object; it sends
  `GE_DESTROY`. `Process_event_destroy` then rejects the child from its parent inline (that call cannot
  log this line: it has just found `e_dest`), destroys the CSE at once and broadcasts. The live client
  object lingers until the broadcast drains (doc §Release "Online release is asynchronous").
- So the line is a *later* `GE_OWNERSHIP_REJECT` (or trade-sell) for an id already destroyed. Who sends
  it is untraced; a double release in that window (e.g. `item_weapon.ammo_aggregation` releasing and
  re-creating ammo) is the likely shape, matching memory/known_defects X12.

Fold only the certain half, without "noise": §Release and destroy, after "Online release is
asynchronous": "**Vanilla: `! ERROR on rejecting: entity not found` is a reject for an id whose CSE is
already gone** (`xrServer::Process_event_reject`): logged and ignored, nothing changes. It is vanilla
code; its sender in a given log is untraced (see `mt/upstream/known_defects.md` X12)." Contradiction
logged (X12 vs closeout_I).

### Row 4 — "the peer mints ids only for its own actor's items" (closeout_W2 (f)) — **confirmed, wider than stated**

Checked: `xrServer::PerformIDgen` → `xrr_lease_draw` (`core/xrr_id_space.cpp`), `CALifeSimulatorBase::spawn_item`
(`alife_simulator_base.cpp`, default `xrr_requested_id = 0xffff`), `xrr_create_task_shadow`
(`mirror/xrr_mirror_registry.cpp`), `ensure_beacon` / `BEACON_SECTION "xrr_squad_beacon"`
(`sync/xrr_squad_sync.cpp`), `CXrrPeerAvatar::mint_local_bolt` (`player/xrr_peer_avatar.cpp`, peer-only,
`Level().spawn_item`).

The doc is stale in §Ids and contradicts its own §Release line ("Only the avatar's local bolt is
minted"). Replacement for §Ids: "The peer never mints a host object; every fresh mint it does make
(`PerformIDgen(0xffff)`) draws from the host's lease first, whatever asks: its actor's items, the local
bolt of each remote avatar (`CXrrPeerAvatar::mint_local_bolt`), task shadows (`xrr_create_task_shadow`)
and squad beacons (`ensure_beacon`, section `xrr_squad_beacon`)." Keep the three bullets. Adjust the
§Release sentence to "An NPC mirror never gets a minted weapon" (the bolt clause then points to §Ids).

Squad engine facts (`world_sync_creatures.md` "The engine facts squads rest on") and the host-actor
stand-in lifecycle ("Records, not rows"): both verified to the code they name (`register_member`,
`CSE_ALifeOnlineOfflineGroup::STATE_Read`, `host_actor_wire_id` via `host_mint_possession_id`, dropped
by `xrr_proxy_drop_host_actor_wire_id`). **Recommendation:** E links now, moves nothing — one link in §Ids
under the stand-in bullet (`../guides/world_sync_creatures.md#records-not-rows`) and one in §Online and
offline for squads (`#the-engine-facts-squads-rest-on`). The squad block is vanilla and belongs in
`engine/` by the docs rule; move it at the structure step, when its owner can cut the guide.

### Row 5 — W1 F5 vanilla save/offline facts — **corrected (first fact wrong)**

Placement: all five go to `alife-objects-ids.md`; `vanilla-game-logic.md` has no saving or
online/offline section (its subjects are info portions, encyclopedia, relations, transitions, level sizes).

- **`keep_saved_data_anyway()` — wrong as stated.** C++: base `CSE_ALifeObject::keep_saved_data_anyway`
  (`alife_object.cpp`) is false, `CSE_ALifeAnomalousZone` (`alife_anomalous_zone.cpp`) true; campfires
  are that class (`object_factory_register.cpp`: `CZoneCampfire` ↔ `CSE_ALifeAnomalousZone`,
  `CLSID_Z_CAMPFIRE`). But it is a luabind virtual (`xrServer_script_macroses.h`), and vanilla script
  classes return true: `se_car`, `se_heli`, `se_item.se_physic` (CPhysicObject, CDestroyablePhysicsObject),
  `se_item.se_lamp`, `se_item.se_eatable` (CFoodItem), `se_stalker.se_trader`, `se_zones.se_restrictor`
  (ce_script_zone) — all registered in `class_registrator.script` — plus repo-root `se_projector` /
  `se_stmgun`. Fact text: "**Vanilla: `client_data` survives only where `keep_saved_data_anyway()` is
  true.** `CSE_ALifeDynamicObject::clear_client_data` (`switch_offline`, an off-level `on_register`, a
  failed switch-online, offline-adding children) and the connect spawn (`xrServer_CL_connect.cpp`)
  clear it otherwise. True for anomalous zones (campfires included) in C++ and, through the script
  overrides, for cars, helis, physic objects, lamps, food, traders, script restrictors, and the companion
  projector / stationary gun." Target: §Online and offline.
- **Smart-terrain job state rides the row — confirmed.** `se_smart_terrain:STATE_Write` / `STATE_Read`
  (`smart_terrain.script`) have the `USE_MARSHAL` early return commented out, so `arriving_npc`,
  `npc_info` (job section, `begin_job`, `need_job`), the respawn bookkeeping (`already_spawned`,
  `last_respawn_update`) and `smart_alarm_time` are in the packet. Target: §Saving.
- **Statics have no persisted pstor — confirmed, with the mechanism.** `USE_MARSHAL` is
  `marshal ~= nil` (`_g.script`); under it `xr_logic.pstor_save_all` writes nothing to the packet, and
  `CALifeStorageManager_before_save` (`alife_storage_manager.script`) copies `db.storage[id].pstor` only
  for ids with an `m_data.game_object` entry, which only `get_game_object_state(obj, true)` creates —
  called from `bind_stalker`, `bind_monster`, `bind_trader`, `xr_motivator`. Target: §Saving.
- **The tail id block holds 255 ids — confirmed.** `[0, 0xFFFE]` in 256-id blocks = 256 blocks; the last
  covers `0xFF00..0xFFFE` (`CID_Generator::tfInitialCount`). On the host `host_reserve_wire_sentinels`
  takes `0xFFFD` and `0xFFFE` from it. Target: §Ids, the "covers `[0, 0xFFFE]`" paragraph.
- **Zones never switch offline — confirmed.** `CSE_ALifeSpaceRestrictor::can_switch_offline`
  (`xrServer_Objects_ALife.cpp`) returns false, inherited by `CSE_ALifeCustomZone` / anomalous zones,
  smart zones and level changers; no vanilla or repo-root script class overrides it for a restrictor.
  Target: §Online and offline.

## docs/engine/vanilla-game-logic.md

### Row 6 — "every row is 0.0 … changes no faction goodwill" (closeout_P (f)) — **corrected**

Checked: `game_relations.ltx` `[communities_sympathy]` (all 0.0, true), `relation_registry_actions.cpp`
(`stalker->Sympathy()` scales the community change), `sim_squad_scripted.script` (`create_npc` path →
`self.sympathy = r_float_ex(settings_id, "sympathy")`, `set_squad_sympathy` from the constructor setup and
`init_squad_on_load`; repo-root `gamedata/scripts/sim_squad_scripted.script` has the same code),
`game_relations.set_npc_sympathy` (clamps 0..1, `npc:set_sympathy` → `CScriptGameObject::SetSympathy` →
`CCharacterInfo::SetSympathy`), `xr_motivator.script` net_spawn (applies `db.goodwill.sympathy[id]`),
`squad_descr_{marsh,jupiter,zaton}.ltx` (`sympathy = 1`).

Replacement bullet: "An NPC's sympathy defaults to its faction's `[communities_sympathy]` row
(`CCharacterInfo`, `character_info.cpp`), and every row is 0.0. A squad description can override it:
`sim_squad_scripted:set_squad_sympathy` (on creation and load) sets its `sympathy` on each member,
directly when online and through `db.goodwill.sympathy`, applied at the member's `xr_motivator` net
spawn, when offline. Several base squads set `sympathy = 1` (Marsh base, Jupiter Yanov leaders, a Zaton
squad). The engine's attack and kill cascade scales its faction-goodwill change by sympathy
(`relation_registry_actions.cpp`), so it changes faction goodwill only for those NPCs. Personal goodwill
always changes." Target: "Goodwill limits and dead fields".

## docs/engine/networking.md

### Row 7 — actor-state hold and the loading-peer barrier (closeout_S (f)) — **confirmed**

Checked: `is_actor_state_msg` / `dispatch_typed` (`net/xrr_net_rpc.cpp`), `xrr_msg_table.h`
(`JOIN_INFO_PORTIONS`, `INFO_PORTION_DISABLE`; `NPC_INFO_PORTION` is not held),
`xrr_level_any_peer_in_flight`, `xrr_level_change_refused`, `xrr_block_host_save_load`,
`xrr_level_handle_peer_request` (`net/xrr_net_level_change.cpp`).

- Hold: the type list is six — `JOIN_INFO_PORTIONS`, `INFO_PORTION_DISABLE`, `JOIN_ACTOR_PSTOR`,
  `PEER_PSTOR` (every sub-action), `JOIN_TASK_BULK`, `JOIN_PRE_COMPLETE`. The hold condition is
  `!(is_game_loaded() && g_pGameLevel)` on a non-host. Replace "(info portions, …)" with the six names;
  live info gives reach a joining peer through `JOIN_INFO_PORTIONS`-routed sends (`send_info_portion`,
  `include_joining`; `session_lifecycle.md` covers that). Target: "The inbound queue and the dispatch
  pumps".
- Barrier: `xrr_level_any_peer_in_flight` skips a peer with no PeerDb record or `!has_character` (the
  faction screen never blocks) and one that `is_live`. And it gates three refusals, not two: the doc
  omits `xrr_level_handle_peer_request`, which refuses a peer's `PEER_LEVEL_REQUEST` and answers the
  requester with `PEER_SCREEN_MSG` kind 2. Fact text: "A peer is in flight while it is connected, has a
  character in PeerDb and has not sent `PEER_LIVE`; a peer without a character never blocks. While one is,
  three gates refuse …" + a third bullet for `xrr_level_handle_peer_request`. Target: "Gates around a
  transition", the `PEER_LIVE` paragraph; link `../guides/session_lifecycle.md#who-starts-a-transition`.
