# Ledger: docs/guides/peer_world_actions.md (the existing guide's own claims)

Package A. Every mechanism claim in the guide checked against the tree (2026-10-30). Scripts are
`xrRazom/gamedata/scripts/`; C++ is `src/xrGame/xrRazom/` unless stated.

## 1. Verdict

The guide is accurate in almost every claim. One wrong claim (G1), one stale link (G2), and a
set of missing mechanisms (G5–G9) the fold should add. No Decisions section yet (the A designs supply
it, see `xrr_peer_use_intent_seam.md` §3, `xrr_peer_monster_use_seam.md` §3,
`xrr_peer_workshop_release_forwarding.md` §2).

## 2. Verb table — complete and correct

Every `xrr_use_intent.register` call in the tree (grep `xrr_use_intent\.register`) against the table:

| Verb | Registered in | Guide row |
|---|---|---|
| `hf:lamp_toggle`, `hf:lamp_refuel`, `hf:pickup` (always), `hf:place` (if `placeable_furniture.create_object`), `hf:workshop_stash` (if `ui_furniture_workshop.GetStash`) | `xrr_patch_hideout_furniture` `on_game_start` | ✓ |
| `hf:stove_stash` | `xrr_patch_hf_expansion` | ✓ |
| `hf:harvester_stash`, `hf:showcase_mount` (each only if its feature exists) | `xrr_patch_hf_gadgets` | ✓ |
| `hf:radio_power`, `hf:radio_volume`, `hf:radio_channel` | `xrr_patch_hf_radio` | ✓ |
| `xrr:stash_pickup` | `xrr_net_server` (file scope) | ✓ |
| `gs:throw`, `gs:pickup` | `xrr_patch_glowstick` | ✓ |
| `anomstash:place`, `anomstash:pickup` | `xrr_patch_anomalous_stash` | ✓ |
| `campfire:place` | `xrr_patch_campfire_placeable` | ✓ |
| `mags:eject`, `mags:unload`, `mags:drop`, `mags:eject_ground` (last three conditional) | `xrr_patch_mags_redux` | ✓ |
| `wpo:fieldstrip`, `wpo:replace_part` | `xrr_patch_wpo` (file scope) | ✓ |
| `pba:corpse`, `pba:bleed` | `xrr_patch_pba` | ✓ |
| `drx_da:flash_time` | `xrr_patch_drx_da` | ✓ |
| `aysd:advance` | `xrr_patch_aysd` | ✓ |
| `gso:corpse_stash` | `xrr_patch_gso` (file scope) | ✓ |
| `skills:scavenge` | `xrr_patch_skills` | ✓ |
| `autolooter:delete` | `xrr_patch_autolooter` (file scope) | ✓ |
| `dropper:spawn` | `xrr_patch_model_dropper` | ✓ |
| `xrr_comp` | `xrr_patch_companions` | ✓ (the one un-namespaced verb) |

Nothing missing, nothing extra. Optional: mark the conditional registrations ("only if the mod
function exists").

## 3. Claims confirmed (anchor → claim)

- Wire / host-only / never relayed: `xrr_world_send_use_intent`, `handle_use_intent`
  (`net/xrr_rpc_world.cpp`); dispatch `xrr_use_intent.dispatch`. ✓
- `state ~= 0` trap: `xrr_use_intent.script` `register` comment. ✓
- `strformat` substitutes `%s` only: `_g.script` `strformat` (`string_gsub(text,"%%s",sr)`). ✓
- `inflight` only with `resolve`: `xrr_use_intent.request`. ✓
- Gifts: `XrrPlayers():SendGiftSection` → `xrr_item_intent_gift_section`
  (`net/xrr_item_intent_send.cpp`). ✓
- `hf:place`: `peer_create_object` forwards only with a pending item; `peer_func_place_item` withholds
  the id; args frame `section|x|y|z|ax|ay|az|lvid|gvid` + `key=T…` (`encode_place`); host
  `_orig_create_object` + `update_data`, no `hf_on_furniture_place`; peer resolve by
  `iterate_nearest` (radius `PLACE_SEARCH_R = 3`), same section, id unseen before the send; release in
  `on_ready`. ✓ (`xrr_patch_hideout_furniture.script`)
- `hf:pickup` entry sites and `_routable_pickup`: ✓. Host refuses netid "0" before releasing; workbench
  teardown of `workshop_stashes`. ✓
- `se_object[id]` needs no cleanup: vanilla `alife_storage_manager.script`
  `server_entity_on_unregister` nils `m_data.se_object[id]`. ✓
- Lamps: toggle peer side never writes `is_on`; refuel keeps local `wrapper.fuel = 1.0`; host binder or
  `update_data{condition=1.0}`. ✓
- Linked stashes table, `RemoveTimeEvent` cancel, harvester `harvester_save_state(m_data)` first,
  harvester resolver without `mirror_fn`, `open_box_when_online` 10 s, stove dialog `SetAutoDelete`. ✓
- Showcases: `obj_id` = item; host publishes the map from spawn and remove; `respawn_weapon_displays`
  inert on the peer; `game_object_on_net_spawn` refresh within 5 m; `XRR_ROW_FIXED`
  (`sync/xrr_creation_rows.h`); `xrr_item_is_fixed` tests every element's `isFixed()`
  (`sync/xrr_item_facts_host.cpp`). ✓
- Placed stashes: `actor_on_stash_remove` cancel + empty check (`xrr_patch_client.script`); host
  `host_stash_pickup` requires `player_created_stashes`, online, empty; removes `treasure` /
  `treasure_player` spots, releases, gifts at condition 1 (`xrr_net_server.script`). ✓
- Glowsticks: `gs:throw` state 1/0, host releases the dropped item by its shared id; `gs:pickup`
  refuses burnt-out; applies from own `on_game_start`, gated on `zz_glowstick_mcm`;
  `configs/unlocalizers/unlocalizer_xrr_glowstick.ltx` exists; in the `G.A.M.M.A` profile
  `G.A.M.M.A. Starting Loadouts` (modlist 383) outranks `396- Glowsticks Reanimated` (465), both ship
  `zz_glowstick_mcm.script`. ✓
- Beds: sleeping-bag stub `XRR_SLEEPBAG_STUB_ID = 65535`, `map_add_object_spot_ser` wrap keyed on the
  stub id, tent override 3 m ahead + `itm_tent_bag` (`xrr_patch_client.script`); `OnPeerStashDeploy`
  records in `item_tent` tables; `patch_sleepbag_packup` both roles, `StashHostId` →
  `RequestEntityDespawn`, host removes spot first; `OnEntityDespawnRequest` clears spot + tables;
  `get_nearby_tent` override (`xrr_patch_common.script`); `is_bed_section` (`sync/xrr_pda_stash.cpp`). ✓
- Mines: `PEER_MINE_PLANT` / `SendPeerMinePlant`, `host_create_planted_mine`; `trigger_mine` and
  `mine_killer` host-only; `actor_on_update` feeds `GetPeerLocalIdAt(i)` 1..`GetPeerCount()` through
  `generic_on_update`; `EXPLOSIVE_EXPLODE` row exists (`xrr_patch_mines.script`,
  `net/xrr_msg_table.h`). ✓
- Clock: `level_script.cpp` calls `xrr_time_advance_blocked` / `xrr_on_engine_time_advanced` and
  `xrr_time_factor_blocked` / `xrr_on_engine_time_factor_changed`; `xrr_device_time_factor_blocked`
  in `console_commands.cpp` (both slow-mo commands), session-active, host too; `ArmTimeForward`
  armed by `xrr_patch_fasttravel` and `xrr_patch_wait` only; host apply: known reasons
  (`XRR_TIME_ADV_FAST_TRAVEL`, `XRR_TIME_ADV_WAIT_ITEM`), cap `XRR_TIME_ADV_MAX_MIN`, 4 s debounce on
  identical (reason, minutes) per connection; then Lua `OnTimeAdvanced` →
  `xrr_on_time_advanced` (`xrr_patch_weather.script`). ✓
- Group actions: `xrr_gather_radius` 5–250 (`console_commands.cpp`), default 10
  (`core/xrr_settings.cpp`), host overlay wins (`xrr_group_action.gather_radius`);
  `xrr_party_fast_travel` gates fast travel only; `pda.property_box_clicked` + FFT
  `advance_trip_time` + `on_try_fast_travel`; `SLEEP_RADIUS = 4.0` (`xrr_patch_weather.script`). ✓
- RF receiver: host wraps `add_target` / `add_stash`; full replace at each join
  (`broadcast_bulk`, called from `xrr_net_server.script`); C++ carries the blob opaque; 2 s reconcile
  (`actor_on_update`, `_recon_tg + 2000`); `host_clear_pocketed_target` on `actor_on_item_take` and
  `xrr_on_peer_item_take`. ✓
- Known gaps "mine credits host" / witness `db.actor` (`host_create_planted_mine` witnesses use
  `npc:see(db.actor)`) ✓; "burnt-out glowstick keeps glowing" (patch header) ✓; "guide travel without
  FFT" ✓.

## 4. Stale / wrong

- **G1 (wrong).** "Picking up → Empty first. A fixture with a linked box is picked up only when the
  box is empty, and the host checks again." Only the **workbench** is checked (`peer_pickup` resolves
  `workshop_stashes` only; `host_pickup` reads only `workshop_stashes`). Stove and harvester fixtures
  are not. Rewrite as "A workbench is picked up only when its box is empty …" and add the known gap
  (harvester contents go to the host player, see `xrr_peer_use_intent_seam.md` D-A1).
- **G2 (link).** "The design and its review are in `xrr_peer_use_intent_seam.md`." The design is being
  deleted; replace with the Decisions section.
- **G3 (precision).** "Host: refuses an unresolved netid *before* releasing anything, checks the
  object …" — also refuses when the workbench's box is offline host-side (needs the live box to test
  emptiness). Add.
- **G4 (precision).** Showcases: besides the `game_object_on_net_spawn` refresh, a 5 s
  `display_pump` re-reads maps within 30 m (`xrr_patch_hf_gadgets.script`). Add one clause.

## 5. Missing mechanisms (fold)

- **G5.** Live-monster use / the rat kick (`PEER_NPC_USE`) — from `xrr_peer_monster_use_seam.md`.
- **G6.** Backpack deploys: `item_backpack.UICreateStash:OnAccept` and Quick Release
  (`actor_on_item_use` for `itm_actor_backpack`) send `PEER_STASH_DEPLOY` `inv_backpack` with spot
  `treasure`; Quick Release releases the backpack first (loss-favouring), then polls 0.25 s × 60 for an
  `inv_backpack` within 2 m it had not seen before, and moves items with vanilla's filter verbatim
  (`xrr_patch_client.script`). `itms_manager.use_place` forwards with the `__no_spot` sentinel (no
  spot, no bookkeeping, facing angle dropped; host `OnPeerStashDeploy`). The "Placed stashes" section
  covers only pickup today.
- **G7.** Workshop / cooking / repair dialogs: one-line pointer to `item_sync.md` "Container-held
  writes: the chain window".
- **G8.** Presence: the stove and harvester stash verbs and `xrr:stash_pickup` refuse when the host
  does not hold the object online; a fixture on a level the host is not on cannot be served. Known gap.
- **G9.** Decisions section (authority split, single-authority pickup, failure policy per class + the
  save-rollback limit, presence contract, per-mod hook site, names on the wire, INTERACT /
  PEER_STASH_DEPLOY stay, the take/intent ordering trap, monster use rejected alternatives).
- **G10 (check with the user).** Peer sleep (`SLEEP_BEGIN`, the clock via `OnTimeChanged` during the
  fade, `xrr_patch_weather.script`) is documented only in `gamma/mods/immersive_sleep.md`; the guide's
  clock section mentions only the sleep radius. Either a line here or leave it to the mod note.

## 6. Wrong code comments

- **WC1.** `sync/xrr_join_sync.cpp` `time_sync()`: current "The periodic TIME_SYNC omits it." →
  proposed "The event-driven TIME_SYNC omits it." (no periodic sender exists; the only other sender
  is `xrr_world_send_time_changed`, from `xrr_on_engine_time_advanced` /
  `xrr_on_engine_time_factor_changed`). Already owed per `project-time-authority-chokepoint.md`.

## 7. In-game status claims to confirm

The guide carries no † marks. Collected from the sources for one batch (details in the per-source
ledgers): HF lamp refuel, piano/radio pickups, stove/harvester stashes, glowstick drop, rat kick
(all six gates), workshop G1/G4/G6 + re-run of G2/G3/G5 on the click-gate shape, Upgrade / field repair
/ melter, time-authority unverified list. If unconfirmed, the matching guide paragraphs get a †.
