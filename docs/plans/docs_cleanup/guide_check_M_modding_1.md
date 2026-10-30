# Guide check M — modding_guide.md §1–§5

Scope: `docs/guides/modding_guide.md` from the top through §5.7 (the line before
"## 6. Changing the world from a peer"). Every claim checked against code; anchors are
file + function. "Unverified" = not read this pass.

---

## Top matter + §1 The big picture

**Confirmed**
- Link `lua_api.md#changes-since-13` resolves (`lua_api.md` heading "## Changes since 1.3").
- Model claims (host owns world, mirrors, avatars, peers never save) — consistent with
  CLAUDE.md runtime topology; no concrete API claim to check.

**Wrong** — none.

---

## §2 Which machine am I on?

**Confirmed**
- `XrrIsConnected` = `XrrNet():IsConnected()` → `XrrNetManager::is_connected_to_host`;
  `XrrIsHosted` = `IsListening` → `is_listening` (socket open, true before anyone joins)
  (`xrr_core.script` file scope; `net/xrr_net_script.cpp` `lua_IsListening`/`lua_IsConnected`).
- `XrrIsHost` true solo (returns `not (XrrPeerWorldOrphaned and level.present())` outside a
  session), else `XrrNet():IsHost()`; `XrrIsClient` = `not XrrIsHost()` (`xrr_core.script`).
- `XrrWillHost` → `XrrNetManager::will_host` = `is_listening() || host_session_intended()`;
  `host_session_intended` = hosting setting on, not host yet, not connected as peer
  (`net/xrr_net_manager.h`). Header comment confirms the socket opens off `CActor::UpdateCL`,
  so `is_listening()` is false through `on_game_start` — the timing trap holds.
- `xrr_patch_game_setup.script` uses `XrrWillHost` (`if XrrIsClient() or not XrrWillHost() then return end`).
- `XrrSessionActive` / `XrrHosting` / `XrrPeerCount`: seeded at file scope in `xrr_core.script`,
  rewritten on change by `XrrNetManager::sync_lua_session_flags` (`active = is_session_active()`,
  `hosting = is_listening()`, `peers = m_dummies.host_ids().size()`).
- Helper locations: session helpers in `xrr_core.script`; `XrrAnyPlayerWithin`, `XrrIsPlayerId`,
  `XrrAvatarAwareCall`, `XrrPlayerIdentityCall` exported as `_G.*` in `xrr_patch_common.script`.
- Seven accessors — matches CLAUDE.md table.

**Wrong** — none.

**Note (not wrong)**: `XrrIsHosted()` reads the socket (`is_listening`) while `XrrSessionActive`
reads `is_session_active()` = `m_is_host || peer connected`; the guide's "On a peer" =
`XrrSessionActive and not XrrHosting` holds.

---

## §3 Golden rules

**Confirmed**
- Rule 2: peer create/release gated (see §4.4 rows).
- Rule 3: `XrrPlayers():IsPlayerDummy(obj:id())` exists (`xrr_net_script.cpp` `.def("IsPlayerDummy")`).
- Rule 5: every named `xrr_patch_*` in §1–5 exists (all 26 files present under
  `xrRazom/gamedata/scripts/`, plus `xrr_dialog_delegate`, `xrr_item_mdata`,
  `xrr_patch_restrictor_logic`, `configs/xrr_rewrites/xrr_trader_autoinject.ltx`).

**Wrong** — none.

---

## §4.1 "The actor" is not the only player

**Confirmed**
- `XrrAnyPlayerWithin(target, range)` — `nearest_player_dist_sqr(target:position()) <= range*range`;
  inclusive; nil target/range → false (`xrr_patch_common.script` `XrrAnyPlayerWithin`).
  Alive filter comes from `visit_alive_players` (`player/xrr_player_manager.cpp`), which tests
  `g_Alive()` for the actor and each avatar — "dead player counts as absent" holds solo and in session.
- `alive_players()` returns `db.actor` first (if alive) then `alive_proxies()`
  (`xrr_patch_common.script`).
- `GetPeerCount` / `GetPeerLocalIdAt` exist (`xrr_net_script.cpp` `lua_players_peer_count`).
- `AnyPlayerInside` / `AllPlayersInside`: `hosting_in_level()` requires `mgr->is_host()`
  (false solo, `m_is_host`), alive players incl. local (`xrr_players_any_inside`/`_all_inside`).
- `NearestPlayerDistSqr`: no host gate, alive-only, works solo (`xrr_players_nearest_dist_sq`).
- `NearestPlayerInRangeXZ`: host-only (`is_host()`), returns `""`/`"host"`/netid string
  (`lua_players_nearest_in_range_xz`). Used by `xrr_patch_warfare.script`.
- `AnyPeerBeyond`: distance from `Level().CurrentEntity()` to each avatar (`XrrNetManager::any_peer_proxy_beyond`).
- `patch_actor_in_zone_team` wraps `actor_in_zone` / `actor_inside_zone` with `AnyPlayerInside`
  under `XrrIsHosted()` (`xrr_patch_common.script`).
- `player_holder_id` answers from `alife_object(id).parent_id` vs actor and every
  `GetPeerLocalIdAt`; `player_holding` returns `db.actor` or `level.object_by_id(p)`
  (`xrr_patch_common.script`). Fate quest uses `player_holder_id` by id, comment "By id, not
  section: broken_pda is common junk loot" (`xrr_patch_quests.script` `fate_peer_holds`).

**Wrong** — none.

**Unverified detail**: `NearestPlayerInRangeXZ` and `AnyPeerBeyond` have no alive filter — the
guide only claims "only living players" for the first three, so this is consistent; a mod author
might still want to know that the other two count dead avatars (minor, optional).

---

## §4.2 When vanilla asks "is this a stalker?"

**Confirmed**
- `XrrAvatarAwareCall` = `call_with_proxy_isstalker`: swaps `_G.IsStalker` at depth 0, `pcall(fn, ...)`,
  returns `(ok, result)` — pcall-shaped, first return only (`xrr_patch_common.script`).
- `XrrPlayerIdentityCall` = `call_with_player_identity`: swaps `db.actor` and `_G.AC_ID`, runs
  through `call_with_proxy_isstalker`, restores, `error(result)` on failure — re-raises; returns
  first result.
- Kill-tracker example matches `xrr_patch_kill_tracker.script` (wraps `ish_kill_tracker.safename`
  only; comment explains why not `new_kill`).
- `patch_game_relations_avatar_killer` unregisters `game_relations.online_npc_on_death` from
  `npc_on_death_callback` and registers the wrapper (`xrr_patch_common.script`).
- Common's AvatarAware sites: dynamic news (`patch_dynamic_news_avatar`), faction relations
  (`patch_game_relations_avatar_killer`), anomaly activation (`CCustomZone_BeforeActivateCallback`
  wrap), plus combat/heli/danger sites.
- `XrrPlayerIdentityCall` users: `xrr_patch_ai_rework`, `xrr_patch_night_mutants`, `xrr_patch_wpo`,
  `xrr_patch_mags_redux` all call it (also companions, oleh_movement, useful_idiots, common).
- `character_community` avatar fix: `patch_character_community_avatar` (`xrr_patch_common.script`).

**Wrong**
- "More `XrrAvatarAwareCall` users to crib from: `xrr_patch_stealth.script`,
  `xrr_patch_paw.script`, and several sites inside `xrr_patch_common.script`"
  → **`xrr_patch_paw.script` does not use it** (no `XrrAvatarAwareCall`/`IsStalker` in the file;
  PAW's patch switches PAW off in a session, `switch_off_in_session`). Corrected:
  "More `XrrAvatarAwareCall` users to crib from: `xrr_patch_stealth.script` and several sites
  inside `xrr_patch_common.script` (death news, faction relations, anomaly activation)."
  Only `xrr_patch_common`, `xrr_patch_kill_tracker`, `xrr_patch_stealth` call it.

**Unverified**: "info portions … act on the local player under the swap" — not read
(`call_with_player_identity` does not touch `give_info`, so plausible).

---

## §4.3 Player state you can query

**Confirmed (existence)**: `IsProxySafemode` (`lua_players_proxy_safemode`, `CActor::is_safemode`),
`IsProxyWeaponStrapped` (`lua_players_proxy_strapped`, `xrr_weapon_strapped`), `GetPeerHealthAt`,
`GetPeerFactionAt`, `IsPeerWoundedAt` — all bound in `xrr_net_script.cpp`.

**Unverified**: value ranges / semantics of `GetPeerHealthAt` (0..1), `GetPeerFactionAt`, `IsPeerWoundedAt`.

**Missing (minor)**: `IsProxySafemode` / `IsProxyWeaponStrapped` take the avatar's **local id**
while the `*At(i)` trio takes a 1-based index — the snippet's `id` vs `i` hints at it but does not say.

---

## §4.4 Peer side: keep your hands off the world

**Confirmed**
- `xrr_patch_drx_da.script` `PEER_NOP` lists exactly nine functions, gated by `gate_peer_lifecycle`.
- `RequestEntityDespawn` bound (`lua_alife_request_despawn` → `xrr_world_request_entity_despawn`).
- `xrr_release_entity` (global, `lua_gated_release_entity`) → `xrr_release_entity`
  (`sync/xrr_entity_release.cpp`): online non-squad → `GE_DESTROY`, else `alife release` — "safe
  removal path for online objects" holds.
- Row create: `xrr_gated_create` / `_spawn_item` / `_spawn_item2/3` / `_spawn_ammo` / `_register`
  return nil on a connected peer via `xrr_client_alife_create_blocked`; `id_parent == 0` (local actor)
  exempt for parented forms and `register` (`alife_simulator_script.cpp`).
- Row release: `xrr_gated_release`, `CScriptGameObject` destroy_object (`script_game_object3.cpp`),
  `lua_gated_release_entity`, `lua_gated_force_destroy_object` → `xrr_peer_release_blocked(_se)`,
  logged `[xrRazom][release] … blocked on peer` (`sync/xrr_entity_release.cpp`).
- Row health: `xrr_script_health_write_refused` (`mirror/xrr_mirror_registry.cpp`) refuses on
  `xrr_is_remote_authored_or_corpse` (avatar class or host creature) — covers mirror NPC, mirror
  corpse, avatar; applies on the host for avatars too (avatar class test). Call sites
  `script_game_object.cpp`, `script_game_object4.cpp`.
- Row explode: `CScriptGameObject::explode` returns early for `xrr_is_peer_session() && xrr_is_explosive_item`
  (`script_game_object2.cpp`); replay via `EXPLOSIVE_EXPLODE` (`sync/xrr_destroyable_sync.cpp`).
- Row buy_supplies: `CScriptGameObject::buy_supplies` returns on `xrr_is_peer_session()` (`script_game_object3.cpp`).
- Row change_game_time: blocked with log `[xrRazom][time] blocked peer-local change_game_time`
  (`net/xrr_time_authority.cpp`); §8 has "An action that spends game time on a peer".
- Row task on_init: `xrr_patch_quests.script` sets `self.on_init = nil` when `XrrIsClient()`.
- Row unload/detach: `xrr_route_weapon_unload` / `xrr_route_container_addon_detach`
  (`sync/xrr_container_intent.cpp`) route box/corpse unload and detach, ground unload when
  `xrr_item_rides_world_channel`.
- `create_squad` stubbed on peers (`xrr_patch_client.script`: `utils_obj.create_squad = NOP`,
  `sim_board.simulation_board:create_squad`).
- `xrr_dialog_delegate.run_on_host(module, fn)`: missing function → logged, not delegated; peer
  sends `SendQuestAccept("__dlg:<mod>.<fn>", talk-lock host id)`; host handler runs
  `module[fn](db.actor, npc)`; solo/host run the original (`xrr_dialog_delegate.script`).
  Shipped rows: `xrr_patch_quest_story_dialogs.script` (4), `xrr_patch_new_storylines.script` (1).

**Wrong / imprecise**
- Release row "on an item inside a box, corpse or NPC, on a mirror NPC or avatar" — `host_owns`
  (`sync/xrr_entity_release.cpp`) refuses **anything parented to something other than the local
  actor** (incl. another player's avatar inventory) and parentless entities the host voiced:
  static world-seed fixtures (`xrr_is_static_world_seed_se`), world rows (`xrr_world_rows_peer_owns`),
  host creatures, host squads, avatars. Corrected cell: "on anything not in your own inventory that
  the host owns — an item in a box, corpse, NPC or another player's inventory, a world fixture,
  a squad, a mirror NPC or an avatar". The following note "does **not** cover an item lying loose on
  the ground" stays true for host-dropped loose items (comment in `host_owns`: "Host-dropped ground
  items are deliberately not covered"), but world-seed fixtures lying parentless ARE covered.
- Ammo row "on an ammo box in a shared box or a corpse" — `xrr_script_ammo_write_refused` →
  `xrr_is_host_owned_entity` → same `host_owns`: any host-owned parent (NPC inventory, another
  player, box, corpse) or world fixture; also logs a rate-limited line ("script ammo write on %u
  refused"). Corrected cell: "`ammo_set_count` on an ammo box not in your own inventory (a box,
  corpse, NPC or world fixture) | ignored, with a log line".
- Unload row: for a weapon held by a **live NPC**, `xrr_route_weapon_unload` returns true without
  sending (comment: "a live NPC's weapon is refused") — i.e. silently swallowed. Suggest the cell
  read "… on a weapon in a box or corpse (unload also on the ground) | sent to the host …; on a live
  NPC's weapon, refused".

**Missing (worth a row)**
- `alife():teleport_object` is routed in a session (`xrr_gated_teleport` → `xrr_alife_teleport_routed`,
  `alife_simulator_script.cpp`; bridge comment: "the host makes it and tells the peers, a peer asks
  the host") — a peer's teleport of a world fixture is sent to the host, not done locally.
- `create_on_level` is gated like `create` (`xrr_gated_spawn_on_level(2)`) — could be named in row 1.
- Escape hatch exists: `alife():xrr_create_direct` / `xrr_release_direct` (ungated) — deliberately
  not documented to mods? (open question for the owner; leave out unless intended.)

**Unverified**: which further health setters (`change_health`, `set_health_ex`) route through the two
call sites seen.

---

## §4.5 `xrr_rewrites`

**Confirmed** against `core/xrr_script_rewrite.cpp`
- Folder `$game_config$\xrr_rewrites\*.ltx`, sections lowered for lookup (`lowered(sect.Name)`);
  `require` modules via a `package.loaders[2]` searcher (`xrr_install_lua_rewrite_searcher`,
  `searcher`) mapping dots to `\`; `*.script` via `xrr_rewrite_script_source` called from
  `script_storage.cpp`.
- `from_N`/`to_N` paired by N through `std::map<int, Rewrite>` → ascending N (`load_rewrites`).
- Empty `from`/`to` or `to` containing `\n` → `INSTALL FAILED: %s pair %d is empty or multi-line;
  section dropped` — drops that file's section only.
- Same-script sections across files merged into one vector (`g_rewrites[lowered(name)]`) and applied
  as one; file order = FS list order.
- Each `from` exactly once: `lacks '%s'; file runs untouched` / `matches '%s' more than once; file runs
  untouched`; all-or-nothing (`apply_rewrites` returns false, caller loads the original).
- Log texts `"%s: %u site(s) registered from %s"` (once per launch, `g_loaded`) and
  `"%s: %u site(s) rewritten"` match the guide's example lines.
- Fingerprint: `xrr_rewrite_files_fingerprint` folds sorted lowered names + bytes into the HELLO
  config CRC (`xrr_net_handshake.cpp` `xrr_local_config_fingerprint`); mismatch waived by
  `XRR_SET_SKIP_MOD_CHECK` (`xrr_net_handshake.cpp`, "config mismatch IGNORED").
- Read once per launch (`g_loaded` static) — restart needed.
- Not `loadfile`/`dofile`: only the two hooks exist.
- `XrrIsPlayerId`: `id == 0 or (id ~= nil and XrrSessionActive and IsPlayerDummy(id))` — solo exactly `id == 0`.
- `configs/xrr_rewrites/xrr_trader_autoinject.ltx` exists, rewrites
  `npc:position():distance_to(db.actor:position()) > 20` → `(not XrrAnyPlayerWithin(npc, 20))`.
- "xrRazom already does this for the danger evaluator and the before-hit dispatch":
  `xr_danger.evaluator_danger.evaluate` wrap runs `call_with_player_identity` for a peer-sourced
  danger; `patch_before_hit_identity_swap` wraps `CAI_Stalker__BeforeHitCallback` /
  `CBaseMonster__BeforeHitCallback` (`xrr_patch_common.script`).

**Wrong** — none.

**Minor**: the rewrite also fails (`INSTALL FAILED: … not found on package.path` / `… does not
compile`) for require modules; the guide's "every failure starts with INSTALL FAILED" covers it.
Additional log once per launch: `"%u file(s) folded into the config fingerprint"` — harmless to omit.
The example `illish.patches.xr_danger` section matches a shipped file (`configs/xrr_rewrites/xrr_useful_idiots.ltx`).

---

## §4.6 `xrr_on_peer_item_take` / `_drop`

**Confirmed**
- Callbacks declared in `xrr_net_server.script` (`AddScriptCallback`), raised by
  `xrr_host_on_peer_item_take` / `_drop`. Take fires from `xrr_peer_take_item`
  (`sync/xrr_possession.cpp`) **only when the item has a live object** (`net_Find(item_id)` →
  `CInventoryItem`), before the transfer; a bake is diffed (`xrr_inv_fields_diff`) and broadcast
  (`xrr_broadcast_item_state`) ahead of the move.
- Drop fires from `xrr_handle_player_item_drop` (`net/xrr_rpc_player_sync.cpp`) after
  `xrr_transfer_item` succeeds, or after a leased-id promotion; `avatar_id` is `u16(-1)` = 65535
  when the sender has no avatar.
- `xrr_patch_release_item_manager.script` registers both, matches the snippet (drop handler checks
  `parent_id == 65535` and writes `items_marked_for_removal`).
- `bake()` in `xrr_patch_game_setup.script` writes `bind_item.item_uses` / `item_condition` and
  `item_device.dev_condition`.
- `SetItemCondition` / `SetAmmoCount` → `host_bake_item` returns false on a peer in session
  (`xrr_net_script.cpp`); true solo/host.
- `xrr_patch_drx_da.script` `on_peer_item_take` calls `drx_da_main.actor_on_item_take(obj)` directly;
  `xrr_patch_anomalies.script` `on_peer_artefact_take`.

**Wrong** — none.

**Unverified**: "Never release, reparent or destroy the item from the handler. The transfer refuses,
loudly." — `xrr_peer_take_item` checks `live->getDestroy()` after the call, but the refusal path
was not read.

---

## §4.7 `avatar_on_*`

**Confirmed**
- Five callbacks added in `xrr_callbacks.script`; args `(avatar, material, power, mstate)`,
  `(avatar)`, `(avatar, speed)`, `(avatar, car, seat)` ×2; seat 0 = driver.
- Engine raises: footstep from `step_manager.cpp` for `xrr_is_player_dummy(object->ID())`, with
  `actor->MovingState()` (`player/xrr_peer_avatar.cpp`); jump/land likewise; vehicle from
  `sync/xrr_vehicle_sync.cpp` only for non-local actors (`if (!local) raise_avatar_vehicle(...)`).
- Worked example `xrr_patch_oleh_movement.script` registers footstep/jump/land and uses
  `XrrPlayerIdentityCall`; vehicle pair used by `xrr_patch_oleh_misc_sounds.script`.

**Unverified**: slot numbers 7/12 follow equips; "belt and backpack do not follow yet"; "speed is the
last airborne speed" (comment in `xrr_callbacks.script` says so — code not read).

---

## §4.8 `DeclareHitScale` / `RelayedHitScale`

**Confirmed** (`net/xrr_rpc_npc_hit.cpp`)
- `MAX_HIT_SCALES = 4`; a fifth key → `"hit scale '%s' dropped: %u consumers already declared"`
  (`xrr_hit_scale_declare`).
- Re-declaring the same key multiplies (`s->factor[at] *= factor`).
- `DeclareHitScale` no-op when `s_declared` is null (outside a peer's hit on a mirror);
  `RelayedHitScale` returns 1 outside a relayed hit and for an undeclared key (`xrr_hit_scale_relayed`).
- `xrr_patch_skills.script` example matches (wraps `haru_skills.creature_on_before_hit`, re-registers
  on both before-hit callbacks); `xrr_patch_pba.script` uses `DeclareHitScale`.

**Unverified**: after-hit callback timing ("only for a hit the host actually applied, and never for a
monster's killing hit") and "before-hit chain runs again under the shooter's identity" beyond
`patch_before_hit_identity_swap` existing.

---

## §4.9 `register_effect`

**Confirmed** (`xrr_patch_restrictor_logic.script`)
- `register_effect(name, mode)` refused with `"restrictor effect %s refused: mode=%s applied=%s"` once
  `applied` (set in `apply`) — file-scope rule holds; duplicate names ignored; MOVES joins `GATHERS`.
- Modes `R.GATED` / `R.ALWAYS` / `R.MOVES` exist (`GATED, ALWAYS, MOVES, ROUTED, SOUND, PEER = 1..6`).
- `xrr_patch_new_storylines.script` registers Hidden Threat effects at file scope.

**Wrong** — none. (Modes ROUTED/SOUND/PEER exist but are internal; omission is fine.)

---

## §5.1 Why peers lose your mod's data

**Confirmed**
- Caps: key 64 B, value 4 KB, 256 keys, 64 KB total (`sync/xrr_peer_pstor.h`
  `XRR_PEER_PSTOR_*_MAX`); depth 3 (`snapshot_capturable` → `pstor_write_value(w, L, -1, 3)`;
  deeper tables write `PSTOR_NIL` in `pstor_write_value`).
- Value over 4 KB keeps the previous baseline (`snapshot_capturable`: `prev->second` re-emplaced),
  so the host keeps its last value.
- Host-owned shapes: task ids (+ `_fetch`/`_fetch_count`), `*_target_id`, six literals, `drx_sl_*`,
  `drx_df_*_relations` (`sync/xrr_pstor_essentials.cpp` `is_essential`, per session_lifecycle.md
  "The host's pstor keys"). The `mymod_target_id` warning holds.
- Sidecar name `<save>.xrr_peers` (`player/xrr_peer_db.cpp` `XRR_PEERS_EXT`).

**Wrong / imprecise**
- "xrRazom automatically stores those values per player in a sidecar file next to the host's save
  (`<save>.xrr_peers`, so it follows the host's save/load) and restores them at the next rejoin"
  → the peer reports changed keys every 5 s (`xrr_peer_pstor.cpp` `report`) into the host's
  in-memory PeerDb; PeerDb reaches disk only at a host save (session_lifecycle.md "PeerDb reaches
  disk only in the sidecar, at a host save", `xrr_on_alife_save`). Corrected: "xrRazom collects the
  peer's values every 5 seconds into the host's per-player record and restores them at the next
  rejoin; the record is written to a sidecar next to the host's save (`<save>.xrr_peers`) whenever
  the host saves, so it follows the host's save/load. What changed since the host's last save is
  lost if the host quits without saving."
- "with a line in the peer's log" — `report` logs a **count** (`"%u key(s) over cap at capture — not
  reported"`), not the key name. Corrected: "with a count line in the peer's log
  (`[xrRazom][PeerPstor] N key(s) over cap`)".
- "A key over the limit stops updating — the host keeps its last value that fit" holds only for the
  4 KB value cap. A key past the 256-count cap or over 64 B key length is not kept in the capture
  (see suspected defect D1), so a previously sent key can read as **deleted**.

---

## §5.2 Mod data in `m_data`: the manifest

**Confirmed**
- `manifest` table and `register(key, subs)` (`xrr_peer_mdata.script`): idempotent; `subs` → `sub_filter`;
  apply merges listed subs into the live table instead of replacing (`xrr_peer_mdata_apply`).
- Peer sweep every 5 s (`REPORT_PERIOD_MS = 5000`, `xrr_peer_mdata_tick`), no `save_state` fire;
  `dump_sends` read each sweep (`read_flags`) and logs the key names when set.
- Caps: 32 KB/key (`XRR_PEER_MDATA_VALUE_MAX`), 64 KB total, 256 keys — mirrored before the cache
  commits; over-cap logged once per key until it shrinks (`sweep`, `s_over_cap`). Host stores
  with the same caps (`xrr_peer_mdata_handle`).
- `CTime` → `{ __xrr_ctime = … }` encode / `decode_value` rebuild; other userdata dropped
  (`pstor_write_mdata_value`, session_lifecycle.md "Values are encoded in C++").
- Restore fires `load_state` on the live `m_data` after `xrr_item_mdata_ensure_tables`
  (`xrr_peer_mdata_apply`) — when the blob is non-empty.
- Restore timing: `XrrPendingRestore::inject_at_world_create` (`player/xrr_pending_restore.cpp`) is
  called from `xrr_inject_peer_gear` inside `CLevel::xrr_net_start_world` (`Level_start.cpp`) right
  before `Server->SLS_Default()`. `on_game_start` runs from `start_game_callback` in the
  `CALifeSimulator` constructor (`alife_simulator.cpp`), i.e. during net_start2's connect, which
  precedes `xrr_net_start_world` (its comment: "the tail of net_start2, split off so the hold above
  sits between the connect and the first consumer"). So "after every mod's `on_game_start`" holds
  (medium confidence on the server-create ordering, by the comment, not traced).
- `save_state` fires on a peer: `xrr_peer_mdata_prime` from `xrr_peer_mdata_send` (level change,
  session end) and from `xrr_peer_mdata_fire_if_ready` (once, when the channel arms after join).
- `xrr_patch_wearable_devices.script` `refresh_peer_mdata` exists and is registered on `actor_on_update`;
  `xrr_patch_experience_framework.script` registers `experience_framework_savedata` with a sub-key list.
- Default manifest entries named in the guide (Skill System `skills_levels`, `psy_table`, `head_tbl`,
  `disguise_state`, `RF_freq`, SortingPlus `rax_*`) are present.

**Wrong / imprecise**
- "The restore runs after every mod's `on_game_start` and before the peer's gear is placed."
  → The gear is already spawned (as offline actor children, with its se blobs and item riders read)
  when the restore runs; what follows is the actor coming online. Corrected: "The restore runs after
  every mod's `on_game_start` and before the peer's actor and gear come online, so a mod that reads
  `m_data` from `actor_item_to_slot` (raised as the gear comes online) sees the restored value."
- Rule "It must not be keyed by item id … this blob applies last, at join, and would beat the live
  per-item channel that already carries the same ids." → The blob applies **first**, once, at world
  creation: right after the peer's own gear has written its per-item riders into `m_data`
  (`inject_at_world_create`: `xrr_read_item_se_data` per item with `apply_mdata` = true, then
  `apply_mdata()`), and before any other item reaches the peer. `xrr_peer_mdata_apply` assigns the
  key wholesale (`m[key] = decode_value(v)`), and afterwards the 5 s sweep keeps re-sending the whole
  table — two writers for one value. Corrected: "**It must not be keyed by item id.** A table of
  `[item_id] = state` belongs to the items, not to the player holding them today. This blob is
  assigned whole at world creation, over the entries the peer's gear just restored, and the sweep
  then keeps a second, stale copy of every id on the host — one value with two writers. Declare it in
  `xrr_item_mdata` instead (section 5.7)."
- "a peer fires `save_state` only at level change and session end" → also once right after join,
  when the channel arms (`xrr_peer_mdata_fire_if_ready` → `xrr_peer_mdata_prime`), and once per
  session from `xrr_item_mdata`'s prime when any item key is declared (`prime`, from
  `actor_on_update`). Corrected: "a peer fires `save_state` only when the channel arms after a join,
  at level change and at session end".
- "Plain data only: … up to 8 levels of nesting" → the value is encoded at depth 7
  (`MDATA_VALUE_DEPTH = 7`, `xrr_peer_mdata.cpp`); the script's `MAX_DEPTH = 8` counts the
  enclosing `m_data`. Deeper tables arrive as nil. Corrected: "up to 7 levels of tables inside the
  key's value (8 counting `m_data` itself)". (World and item channels give the value 8 — see §5.6/§5.7.)

**Missing (worth one line)**
- `register` after the channel has armed (the first world-ready tick after join, `arm_channel`)
  is ignored for that session — the manifest is read once per arm (`read_manifest`), and
  re-read only after a level change disarms (`xrr_peer_mdata_on_level_change`). Keys longer than
  64 B are silently skipped (`read_manifest`: `klen <= XRR_PEER_PSTOR_KEY_MAX`).
- On a first join (empty blob) `xrr_peer_mdata_apply` (C++) skips `apply_blob`, so xrRazom fires
  **no** `load_state` and no `ensure_tables` — vanilla new-game parity, but "fires your mod's
  `load_state`" is true only for a rejoin with stored keys.

---

## §5.3 Peer Vars

**Confirmed** (`net/xrr_net_script.cpp`, `sync/xrr_peer_report.cpp`)
- Key ≤ 64, value ≤ 4096 refused on the writer with `[xrRazom][PeerVar]` lines
  (`lua_players_set_peer_var`).
- `""` deletes (`xrr_local_peer_var_store`); `GetPeerVar` returns `""` when unset.
- 32 per player enforced on the host only: `"%s: var cap reached, '%s' dropped"` in the host's log
  (`PEER_VAR_SET` handler in `xrr_peer_report.cpp`); the peer's local store has no cap, so the var
  reads fine until the next rejoin — matches the guide.
- On the host, `SetPeerVar` stores locally only (sent only when `!is_host() && is_session_active()`).
- `SetPeerVarOf` host-only, by nickname, pushes to a connected peer (`xrr_send_peer_var_push`);
  `GetPeerVarOf` returns `""` off the host. Shared store `PeerPlayerData::vars`.
- Exemplar `arena_deposit` in `xrr_patch_common.script` uses `SetPeerVar("arena_deposit")` on a peer.

**Wrong** — none.

---

## §5.4 Machine-local pstor keys

**Wrong**
- "prefix it with **`xrr_local_`**. Keys in that namespace never cross the wire in either direction;
  on the host they still ride the savegame like any pstor key" → The prefix is tested only by
  `pstor_strip_key` (`sync/xrr_pstor_serialize.cpp`; header: "Filter for the NPC-pstor dialog-lock
  snapshot only"; sole caller `net/xrr_rpc_npc_trade.cpp`). The peer's own-pstor capture
  `snapshot_capturable` (`sync/xrr_peer_pstor.cpp`) has no prefix filter: a peer's `xrr_local_` key
  goes to the host's PeerDb every 5 s, reaches disk at the next host save, and comes back in the
  rejoin `RESTORE`. Host→peer it never travels — but only because no non-allowlist host key does.
  Same finding in session_lifecycle.md "The `xrr_local_` prefix does nothing for the actor pstor"
  and quest_task_sync.md. Corrected section:
  "There is no machine-local namespace for the actor pstor. A host key outside the host-owned shapes
  (5.1) never reaches a peer, whatever its name, and rides the host's savegame. A peer's key — any
  name — is that player's own and is kept and restored by the host like the rest. State that must not
  persist for a peer at all belongs in a module-local variable, not the pstor."
  The shipped `xrr_local_arena_deposit` is written **only on the host** (`xrr_patch_common.script`,
  the peer branch uses `SetPeerVar`), so its behaviour is right for the wrong stated reason; the
  example line `save_var(db.actor, "xrr_local_arena_deposit", csv) -- stays on this machine` should go
  or say "host only".
- **Stale sibling**: `lua_api.md` (Peer Vars section, "The **`xrr_local_`** … rides the savegame")
  repeats the claim — outside this package, flag to its owner.

---

## §5.5 Choosing, at a glance

**Confirmed** — rows consistent with 5.2/5.3/5.6/5.7 limits (4 KB pstor value, 32 KB manifest key).

**Wrong** — none (inherits the §5.1 "persist automatically" nuance: persistence to disk is per host save).

---

## §5.6 World manifest

**Confirmed** (`xrr_world_mdata.script`, `sync/xrr_world_mdata.cpp`)
- `manifest` contains `player_created_stashes`, `workshop_stashes`, `anomalous_hidden_stash`,
  `anomalous_stashes`, `multifetch_data`.
- Rotation: host with peers (`has_active_peers`), one key per 5 s (`REPORT_PERIOD_MS`, `s_rot`),
  read straight from `m_data` (no `save_state`), sent only when bytes changed (`push_if_changed`).
- Peer apply wholesale (`xrr_world_mdata_apply`: `m[key] = xrr_mdata_decode(value, 8)` or nil), then
  the `on_apply(key, fn)` hook with `m[key]`.
- `TouchWorldMData` bound (`lua_world_touch_world_mdata`) → `xrr_world_mdata_touch`: nothing off the
  host or with no peers; unlisted key logged `"touch '%s': not on the manifest — ignored"`.
- Over 64 KB (`XRR_PEER_PSTOR_TOTAL_MAX`) → `"%s: '%s' %u B over cap — not sent"` (`over_cap`).
- Depth 8 for the value (`VALUE_DEPTH = 8`) — "8 levels" is right here.
- `xrr_patch_hideout_furniture.script` touches `workshop_stashes`; `xrr_patch_anomalous_stash.script`
  calls the mod's `save_state` before touching and registers `on_apply` for both its keys.

**Wrong / imprecise**
- "xrRazom reads the manifest once per session, when the first peer joins" → `ensure_armed`
  (`sync/xrr_world_mdata.cpp`) arms from whichever of these runs first: the first rotation tick on a
  host with a peer connected (`xrr_world_mdata_tick`), a `TouchWorldMData` with a peer connected
  (`xrr_world_mdata_touch`), or the first join push (`xrr_world_mdata_send_join`, from the join flow
  in `xrr_player_manager.cpp`). Cleared at session end (`xrr_world_mdata_reset`). Corrected:
  "xrRazom reads the manifest once per session, the first time the host has a peer to send to — the
  first rotation tick, touch or join push, whichever comes first — so a load-time insert is always
  early enough. An insert after that is ignored until the next session, without a log line."
- "A touch that changed nothing sends nothing" — except the touch that arms the rotation, which is
  forced (`push_if_changed(..., force = !was_armed)`). Harmless; optional to mention.
- "`xrr_patch_anomalous_stash.script` does this for The Anomalous Stash's hidden box id" — it hooks
  both `anomalous_hidden_stash` and `anomalous_stashes`. Minor.

**Memory note** `project-anomalous-stash-and-map-spot-seams.md` cites "`modding_guide.md` §5.6
(`on_apply`)" — still holds (§5.6 documents `xrr_world_mdata.on_apply`).

---

## §5.7 Per-item state

**Confirmed** (`xrr_item_mdata.script`, `sync/xrr_item_se_data.cpp`)
- `declare(key, { apply = fn })`: idempotent, a second call may add/replace `apply`.
- Hook runs after the entry is stored (`store`), under `pcall`, `value` nil on a delete
  (`apply_set` walks the manifest, so an omitted key stores nil).
- Change detection: `actor_on_update`, `POLL_MS = 1000`, `poll` over `db.actor:iterate_inventory`
  with a content signature (`sig`) → `XrrWorld():MarkSeObjectDirty(id)`.
- Item value depth 8 (`MAX_DEPTH = 8`; item_sync.md: "depth 9 so each value keeps 8").
- Built-in declares gated on the owning module (`declare_builtins`), from `on_game_start`, comment
  "Not at file scope: the module globals these read are not loaded yet there".
- Inbound undeclared key dropped with one warning (`xrr_item_mdata_apply`).
- se_object riders via `se_save_var` (`xrr_read_item_se_data`).

**Wrong / imprecise**
- Rules: "**Never also list the key in the per-player manifest** (5.2). That blob applies last, at
  join, and would overwrite what the item's own channel just delivered." → Same mechanism as §5.2:
  the per-player blob is assigned whole at world creation, right after the peer's gear has written
  its riders (so it does overwrite those), and the sweep then makes it a second writer for every
  id. Corrected: "**Never also list the key in the per-player manifest** (5.2). That blob is assigned
  whole at world creation, over the entries the peer's own gear just restored, and its sweep keeps a
  second copy of every id on the host — one value with two writers."
- "An item sitting in a container the host has open is the one gap: it converges when the container
  is reopened." → The poll covers only the local actor's inventory; the gap item_sync.md names is
  the other way round: "A host player editing a declared m_data entry of an item in a box a **peer**
  has open leaves it stale on the peer until the box is reopened". Corrected: "An entry changed for
  an item outside the changing machine's own inventory — the host editing an item in a box a peer
  already has open — is not picked up; the peer's copy converges when the box is reopened."

---

## Stale cross-links

None in §1–§5: the only external anchors are `lua_api.md#changes-since-13` (exists) and
`lua_api.md`. Internal anchors (Contents) match the headings. Inbound link
`session_lifecycle.md` → `modding_guide.md#52-mod-data-in-m_data-add-it-to-the-manifest` resolves.

## Wrong code comments noticed

- `alife_simulator_script.cpp`, comment above `xrr_gated_create`: "On a connected peer every
  Lua-facing alife():create / create_ammo / register is refused" — then exempts `id_parent == 0`
  two lines later. Self-correcting but the first sentence is false as stated; low.
- `xrr_peer_mdata.script` `register` comment "Call from on_game_start: the engine reads the manifest
  when the sweep arms" — correct; no issue. (Listed to record it was checked.)

## Suspected code defects

- **D1 — peer pstor count/key-length cap reads as a delete** (`sync/xrr_peer_pstor.cpp`
  `snapshot_capturable` + `report`). When `out.size() >= XRR_PEER_PSTOR_COUNT_MAX` or
  `klen > XRR_PEER_PSTOR_KEY_MAX`, the key is counted `over_cap` but not re-emplaced from
  `s_baseline` (only the value-size branch does that). `report` then diffs the baseline against
  `now` and sends a DELETE for any such key the host already held. With `lua_next` order not stable,
  which keys fall past 256 can change between captures. Contradicts session_lifecycle.md "an over-cap
  key keeps its previous baseline instead of reading as a delete". Confidence: medium (needs >256
  non-essential actor pstor keys on a peer).
- **D2 — peer pstor total cap not mirrored at capture** (`snapshot_capturable` checks value size and
  count, not the 64 KB total). If the host refuses on total (`xrr_pstor_store_delta_entries` caps),
  the peer's baseline still records the bytes as sent and never retries until the value changes.
  The m_data sweep explicitly guards this case (`sweep`: "an entry the host would refuse must never
  be recorded as sent"). Confidence: low (host-side total handling not read).
- **D3 — live-NPC weapon unload logs an intent it never sends** (`sync/xrr_container_intent.cpp`
  `xrr_route_weapon_unload`): for a host-owned weapon whose parent is not a container, nothing is
  sent but the line `UNLOAD intent: weapon=%u (script thunk)` still prints. Misleading log only.
  Confidence: high that it logs; low impact.
