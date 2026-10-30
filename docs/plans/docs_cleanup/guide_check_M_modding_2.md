# Guide check M — modding_guide.md §6, §8–§11 (part 2)

Scope: `docs/guides/modding_guide.md` from "## 6. Changing the world from a peer"
to the end, minus §7 (`xrr_script_event`, checked elsewhere). Authority = code.
Anchors are file + function; no line numbers.

## §6 — `xrr_use_intent`

### Confirmed

- `register(verb, handler)`; handler called as `handler(obj_id, state, args, sender_netid)` —
  `xrr_use_intent.script` `register` / `dispatch`. Re-registering overwrites with a printf.
- `state` is the raw wire u8 pushed as a Lua number — `xrr_rpc_world.cpp` `handle_use_intent`
  (`lua_pushnumber(L, state)`); `state ~= 0` advice matches the `register` comment.
- `sender_netid` is a decimal string — `handle_use_intent` uses `xrr_lua_push_u64_str`.
- Dispatch is host-only, twice over: C++ `handle_use_intent` drops with
  `![xrRazom][use] intent reached a peer — dropped` when not host; Lua `dispatch` returns
  unless `XrrIsHost()`. So registering on every machine is safe.
- Unknown verb: `dispatch` → `printe("![xrRazom][use] unknown verb '%s' (obj=%s) — dropped")`.
- `on_flash_time_intent` (`xrr_patch_drx_da.script`) parses `^(%d+):(%d+)$`, range-checks
  h≤12 / m≤59, printe-and-drop on garbage — matches the "parse, range-check, log-and-drop" text.
- `request{verb, obj_id, state, args, resolve, on_ready, timeout_ms, poll_s}` — `request`.
  Boolean `state` → 1/0, a number is passed through; `args` defaults to `""`.
- Resolve-or-request: `resolve(obj_id)` is called first; a non-nil value runs `on_ready` and
  sends nothing. Otherwise `XrrWorld():SendUseIntent` (→ `xrr_world_send_use_intent`,
  `send_to_host_reliable`), then a `CreateTimeEvent("xrr_use_intent", act_id, poll_s, …)` poll.
- Defaults `timeout_ms = 12000`, `poll_s = 0.5` — `request`. Timeout logs
  `![xrRazom][use] '%s' on obj %s never resolved — giving up`.
- In-flight dedup keyed `verb..":"..obj_id` — `request` (`inflight[act_id]`); `is_inflight` exported.
- `host_bridge(owner_id, key, value)` writes `se_save_var(owner_id, nil, key, value)` and skips an
  unchanged value — `host_bridge`. Peer read via `se_load_var(owner_id, nil, key)` matches
  `linked_box_resolver`.
- `linked_box_resolver(key, mirror_fn)`; validation `IsInvbox(nil, se:clsid())` before answering;
  `mirror_fn(owner_id, stash_id)` runs on every hit — `box_resolver`.
- `xrr_patch_hf_expansion.script` passes a mirror_fn writing `m_data.stove_stashes[stove_id]`.
- `mdata_box_resolver(table_key)` reads `alife_storage_manager.get_state()[table_key][owner_id]`
  (no mirror_fn parameter) — `mdata_box_resolver`.
- `open_box_when_online(stash_id)` waits for `level.object_by_id`, then
  `hide_hud_inventory(); box:use(db.actor)` — `open_box_when_online`.
- `requester_avatar(sender_netid)` → `XrrPlayers():PeerAvatarId` (`-1` when unknown, C++
  `lua_players_peer_avatar_id`) → `level.object_by_id`, nil otherwise.
- Shipped verbs exist: `hf:lamp_toggle`, `hf:lamp_refuel`, `hf:pickup`, `hf:place`,
  `hf:workshop_stash` (`xrr_patch_hideout_furniture.script` `on_game_start`);
  `hf:stove_stash` (`xrr_patch_hf_expansion.script`); `hf:harvester_stash`
  (`xrr_patch_hf_gadgets.script`, `linked_box_resolver(KEY)` + `host_bridge`);
  `drx_da:flash_time` (`xrr_patch_drx_da.script` `flash_time_travel` sends `"h:m"` args,
  fire-and-forget; host applies via `level.change_game_time`).
- Peer lamp toggle consumes matches/degrades tools locally, refuel relocates fuel locally —
  `peer_toggle_light`, `peer_refuel`.
- `hf:workshop_stash` resolves via `mdata_box_resolver("workshop_stashes")` and the host wrap
  `host_get_stash` calls `XrrWorld():TouchWorldMData("workshop_stashes")`.
- `host_place` calls the mod's own `placeable_furniture.create_object` (`_orig_create_object`) and
  deliberately does not fire `hf_on_furniture_place` (comment above `host_place`) — matches both
  §6.5 bullets.
- `host_pickup` ends with `XrrPlayers():SendGiftSection(sender_netid, item_section, condition)`;
  binding `SendGiftSection(pcstr target_netid, pcstr section, float condition)` —
  `xrr_net_script.cpp` `lua_players_send_gift_section`.
- `xrr_patch_wpo.script` (`wpo:fieldstrip` handler) uses `requester_avatar` then
  `pcall(XrrPlayerIdentityCall, avatar, orig_fieldstrip, …)`; `XrrPlayerIdentityCall` =
  `call_with_player_identity` in `xrr_patch_common.script`. §4.2 does describe it.
- §5.6 heading ("World registries in `m_data`: the world manifest") exists.

### Wrong / imprecise

1. §6.4 "While a request for the same verb+object is in flight, repeat calls are no-ops — a
   double-click can't ask the host twice." — only for requests **with** `resolve`. A
   fire-and-forget `request` (no `resolve`) never enters `inflight` and sends every time
   (`request`: the `inflight` check and set are both inside `if resolve`). Also a repeat call
   re-runs `resolve` first and, if it now answers, runs `on_ready`.
   → "While a waiting request (one with `resolve`) for the same verb+object is in flight, a
   repeat call sends nothing. Fire-and-forget requests are not deduplicated."
2. §6.4 "If yes, done — no network traffic at all (which also makes the same code correct on the
   host and solo)." + "make sure your host/solo path creates the thing before calling request" —
   with the bridge-key carrier this does not hold solo: `host_bridge` returns unless
   `XrrIsHosted()`, so solo never writes the key and `linked_box_resolver` misses; the request then
   goes to `send_to_host_reliable` with no host and times out after 12 s. Every shipped user gates
   the request on `XrrIsClient()` and calls the mod's function directly otherwise.
   → state that `host_bridge` writes only while hosting, and that solo/host should take the mod's
   own path (as the shipped patches do) rather than rely on `request` resolving.
   Confidence high (code), practical impact low.

### Missing

- `open_box_when_online(stash_id, timeout_ms)` has a second argument, default 10000 ms, after
  which it logs `box %s never onlined — not opening`.
- `mdata_box_resolver` takes no `mirror_fn` (the mirrored manifest is already the mod's table).
- Several shipped patches register at module load, not in `on_game_start`
  (`xrr_patch_wpo.script`, `xrr_patch_gso.script`, `xrr_patch_autolooter.script`,
  `xrr_net_server.script` `xrr:stash_pickup`) — harmless; the guide's advice is still fine.

### Stale links

None in §6 (§4.2, §5.6 resolve).

### Code comments / defects

Suspected defects in `xrr_use_intent.script` `request` (code reading, high confidence; not
reproduced in-game):

- **A later caller's `on_ready` is dropped.** The in-flight key is `(verb, obj_id)` only. In
  `xrr_patch_hf_expansion.script`, `peer_warm_stash` (from `start_dialog`, no `on_ready`) starts a
  poll; a click on the stash button before the host's answer replicates calls
  `peer_access_inventory` with `on_ready = open_box_when_online`, hits `inflight` and returns. The
  first poll then resolves with no `on_ready`, so the box never opens and the click is swallowed.
  Same shape, less likely, between `peer_use_workshop` and `peer_access_stash`
  (`xrr_patch_hideout_furniture.script`).
- **`on_ready` can run twice.** A repeat call whose `resolve` already answers runs its `on_ready`
  directly but leaves the first poll armed; that poll runs the first caller's `on_ready` on its next
  tick. So the guide's "runs at most once" is not strict. Low impact in shipped users
  (`open_box_when_online` keys its time event on the box id).

(`XrrIsHosted` = `XrrNet():IsListening()` — `xrr_core.script` — false solo, so the MG2-2 solo
reading stands; a host with no peers is listening and does write the bridge key.)

## §8 — Smaller tools

### Settled: "Your mod changes which squads the PDA shows" / `xrr_squad_pda_shows`

- Caller: C++ only, `src/xrGame/xrRazom/sync/xrr_squad_sync.cpp`, `render()` via
  `lua_pda_rule_present` (is the global a function?) and `lua_pda_rule_shows(L, fac)`
  (`lua_pushstring(fac)`, `xrr_lua_pcall(L, 1, 1, …)`, result read with `lua_toboolean`; a failed
  pcall → hidden).
- Frequency: `update()` runs `render()` on a **peer** only (host branch returns earlier), only while
  the session is active and the peer's registry `s_reg` is non-empty, at most every
  `RENDER_INTERVAL_MS = 500`. Inside one pass the answer is memoised per faction id
  (`pda_verdict[256]`), so it is called at most once per distinct faction per pass.
- Argument: one string, the squad's faction name `faction_id_to_name(e.fac_id)` — a stalker
  community name. Never `"monster"`/`"zombied"`: `classify_squad` (host side, feeding `collect` /
  the chunked scan) returns false for a squad whose first member community is `monster` or
  `zombied`, for an empty squad, an unknown faction id, or an invalid commander/squad game vertex,
  so those squads never enter the replicated registry.
- When it is asked: only for registry entries that have a valid gvid, whose commander carries no
  role spot (`XrrPdaSync::role_spot_on_srv`), that are **not** warfare-registered (warfare squads go
  to `warfare_visible`, the peer's own warfare display options), and that are on the peer's own
  level. When the global exists it replaces the PDA-tier rule (`actor_pda_tier`: tier 2 own
  community, tier 3 not enemy) completely, including for a peer with no PDA.
- Guide wording vs code: the guide paragraph itself contains no "monster" wording and is right in
  substance. Imprecisions: "drawn … from the host's squad registry, using vanilla's PDA rule" omits
  that warfare squads use warfare's rule and never reach the hook, and that the registry holds only
  non-monster, non-zombied squads. The stale "monster" wording lives in **`docs/guides/lua_api.md`**
  (`xrr_squad_pda_shows` row: "with every monster squad passed as `"monster"`") and in the code
  comment of `xrr_patch_milspec_pda.script` `on_game_start` ("the registry folds them into
  'monster'"), whose `faction ~= "monster"` test is dead.
- Suggested guide wording: "On a peer, squad markers are drawn by the engine from a replicated copy
  of the host's stalker-faction squads (monster and zombied squads are not in it). Warfare squads
  follow Warfare's own map rule; for the rest the engine applies vanilla's PDA rule — or, if your
  mod replaces `sim_squad_scripted:show()`'s PDA rule, the global below, asked once per faction
  name every 500 ms for squads on the player's level. An error hides that faction for the pass."

### Confirmed

- `XrrPda():SendStatIncrement(netid_str, key, count, rank, rep)` → `lua_pda_send_stat_increment`
  (`u8 count, s16 rank, s16 rep`); `SendStatIncrementAll(key, count, rank, rep)` = target 0 =
  everyone (`lua_pda_send_stat_increment_all`). Heli-kill credit: `xrr_patch_common.script`, the
  `bind_heli.heli_binder.on_hit` wrap (`credit("helicopters_downed")`, passing the stat's rank/rept,
  not 0, 0).
- `BlockInfoPortion` → `xrr::infofilter::block`; `IsLocalInfoPortion` → `is_local`
  (`src/xrGame/xrRazom/net/xrr_info_filter.cpp`): the `ui_` prefix is local, plus the built-in
  `kLocalInfoPortions` list, plus blocked extras.
- `xrr_mcm_authority.declare(prefix, "host"|"local")`; longest whole-component prefix wins
  (`resolve`); `key_bind` and `cmd`-backed options skipped even under a host declaration
  (`collect`); the keybind-modifier radio and trigger-checkbox carve-outs are exactly the seed
  list's `fftd/gen/squad_tp_mod`, `skill_system/modifier`, `drx_da/delete_dynamic_anomalies`,
  `extra_level_transitions/delete_level_transitions`. `_G.XrrMcmDeclare = declare`.
- `XrrNet():PackI18nText` / `UnpackI18nText` (`lua_net_pack_i18n_text` / `lua_net_unpack_i18n_text`,
  prefix `XRRI18N1:`; unmarked input passes through unpack unchanged).
- News: host news is broadcast only when hosting with peers and inside a share scope or with a
  shared origin on the stack (`xrr_rpc_world.cpp` `xrr_queue_game_news`, `news_is_shared`);
  `xrr_with_news_broadcast` / `xrr_without_news_broadcast` (`lua_news_scope`),
  `xrr_share_news_from(script_name | fn)` (`lua_share_news_from`). The lua_api "Global free
  functions" section does hold the time-event / tail-call rules.
- `XrrWorld():BeginOwnGoodwill` / `EndOwnGoodwill` → `xrr_own_goodwill_enter/leave`
  (`xrr_relation_sync.cpp`, depth counter, nests). `xrr_patch_killing_friends.script` uses it.
- `xrr_on_actor_revived(reason, section)`: `xrr_wounded.script` `on_wounded_exit` sends it only for
  reason 0 (rescued) / 1 (self-recovery), section `""` when none; fired from the local
  `xrr_wounded.cpp` exit path, i.e. on the revived machine. `xrr_patch_bhs.script`,
  `xrr_patch_arszi_psy.script` register it.
- `xrr_on_peer_new_character(avatar_id)`: host-only, `xrr_rpc_join.cpp` `fire_peer_new_character`
  fires once (`pd->fresh_character` cleared) when the peer has a live avatar;
  `xrr_net_server.script` comment "its gear is already in the avatar".
  `xrr_patch_mags_redux.script` `host_starter_mags` registers it.
- `ArmTimeForward(reason)` / `DisarmTimeForward()` (`xrr_time_authority.cpp`); host accepts only
  `XRR_TIME_ADV_FAST_TRAVEL = 1`, `XRR_TIME_ADV_WAIT_ITEM = 2` (`xrr_time_advance_host_apply`); then
  `handle_time_advance_request` in `xrr_rpc_world.cpp` calls Lua `OnTimeAdvanced(minutes, reason)` →
  `SendScriptCallback("xrr_on_time_advanced", minutes, reason)` (`xrr_patch_weather.script`).
  `call_armed` exists in `xrr_patch_fasttravel.script`.
- `cond:ApplyItemEffects(sect)` (`ActorCondition.cpp` `CActorCondition::ApplyItemEffects`, bound in
  `ActorCondition_script.cpp`): required keys exactly `eat_health, eat_power, eat_satiety,
  eat_radiation, wounds_heal_perc` + `boost_time` when any booster line; else
  `![xrRazom] ApplyItemEffects: [%s] is not a complete eatable section` and `false`. Returns
  `ApplyInfluence`'s result, which is `false` when `m_curr_medicine_influence.InProcess()` (whole
  medicine part dropped, sound not played); boosters still applied. `use_sound` played for the
  local current-view actor. No Lua callback raised.
- `xrr_spawn_actor_item(section)` → `xrr_spawn_section_into_actor`, returns id or -1
  (`xrr_send_to_peer.h`).
- `XrrWorld():RequestContainerContents(id, kind)` → `xrr_request_container_open(id, kind == 1)`.
- `xrr_patch_effects.relay_sound / relay_cam(anm, id, loop) / relay_stop_cam(id)` all go through
  `bcast`, which sends only when `XrrIsHosted()`. Tier-1 wraps of `xr_effects.run_cam_effector*`,
  `run_postprocess`, `stop_*`, `play_sound_on_actor` relay always (`apply_xr_effects_wraps`).
  `xrr_patch_nta.script` calls all three (via a local alias `fx`).
- `xrr_patch_encyclopedia.mute_during_apply(tbl, key)` swaps `tbl[key]` for a no-op during the
  synced unlock (`silently`); `xrr_patch_encyclopedia_messages_restored.script` registers
  `set_article`.
- `xrr_hand_offset_pos` / `xrr_hand_offset_rot` (degrees; vanilla `attach_angle_offset` radians is
  converted) — `xrr_avatar_detector.cpp` `ensure_detector`, `xrr_avatar_prop.cpp`; `light_section`
  (point or spot) rides the model — `make_item_light`. `dbg_adjust_attachable_item` doc exists
  (`docs/guides/attachment_tuner.md`).
- `XrrPda():RegisterMapSpot(type, "object"|"npc"|"stash")` (`lua_pda_register_map_spot`, unknown
  family logs and is ignored). Defaults: stash = `TREASURE_SPOTS` (`treasure`, `treasure_unique`,
  `treasure_searched`, `treasure_all`, `treasure_all_opened`, `treasure_player`,
  `ui_pda2_actor_sleep_location` for beds) — `xrr_pda_stash.cpp`; sterrain = fixed `circle_*` list +
  `primary_object` + `fast_travel` — `xrr_pda_sterrain.cpp`; npc = `IMPORTANT_SPOTS` —
  `xrr_pda_role.cpp` `is_role_spot`. `xrr_patch_anomalous_stash.script` registers `anombp` as stash.
- `map_marks.add(level, pos, icon, text, argb)` → `0` when the board is full (`max_marks = 256`),
  bad icon, empty level or invalid pos; `requested = u32(-1)` = 4294967295 when forwarded to the
  host (`CMapMarkManager::add`, `xrr_map_mark_forward`). `map_marks.palette`, `list`,
  `takes_arrow` (`hides_active_task`) exist (`map_marks.cpp` `script_register`).
  `on_map_mark_right_click` callback exists (`gamedata/scripts/callbacks_gameobject.script`).
- `sticky_pointers.list()` entries carry `level`, `pos`, optional `gvid` (`map_manager_script.cpp`
  `script_sticky_list`).
- `xrr_patch_wearable_devices.script` `install_marks` + `build_mark_entries`
  (`MARK_ID_BASE = 65536` + `mark.id`: above the u16 range, as the guide says).
- Links: `lua_api.md#xrrmcm--host-authored-mcm-settings`, `#global-free-functions`,
  `#map_marks--map-marks`, `#sticky_pointers--the-engines-extra-arrows` all match headings.

### Wrong / imprecise

1. Time-forward paragraph: "The host applies the jump for everyone and then fires
   `xrr_on_time_advanced`" — fires only for a **peer-forwarded** jump (`TIME_ADVANCE_REQUEST`
   handler); the host's own fast travel/wait never fires it. Also missing: the arm is consumed by
   the next blocked jump only (`xrr_time_advance_blocked`), jumps of 0 or > 43200 min
   (`XRR_TIME_ADV_MAX_MIN`) are not forwarded, and the host debounces an identical
   (reason, minutes) request from the same connection within 4 s (`ADVANCE_DEBOUNCE_MS`).
   → "…then fires `xrr_on_time_advanced(minutes, reason)` on the host — only for jumps a peer
   forwarded, not the host's own."
2. `RequestContainerContents(box_id, 0)` — the guide never says what `0` is. → "(`0` = inventory
   box, `1` = corpse; peer-only, a no-op elsewhere — `xrr_request_container_open` self-gates.)" Also:
   an actor `use` of an inventory box already requests contents (`xrr_callbacks.script`
   `physic_object_on_use`), so only a path that opens the box UI without the engine's use callback
   needs this.
3. Map-spot defaults: "stash markers (`treasure*`)" omits the bed spot
   `ui_pda2_actor_sleep_location`; "smart-terrain circles" is a fixed list, not every `circle_*`.
   Minor.
4. `map_marks.add` comment "refused (full board, bad icon)" — also empty level name or invalid
   position. Minor.
5. Squad-marker paragraph — see "Settled" above.

### Missing

- `xrr_on_actor_revived` is also not sent for reason 3 (state dropped on actor recreate) — fine,
  just a note that the guide's "0/1" is the full set it can see.
- `SendStatIncrement`'s `count` is a `u8` (≤ 255 per call).

### Not verified

- That `cond.ApplyItemEffects` reads `nil` (not an error) on a luabind object of an executable
  without the method — relies on luabind's `__index` behaviour; not checked.
- "a change one player earns is applied for everyone" (goodwill sharing) — only the scope side was
  read (`xrr_relation_sync.cpp` `write_community_goodwill` not traced).

### Code comments / defects

- `xrr_patch_milspec_pda.script` `on_game_start`: comment "the registry folds them into
  'monster'" is wrong — `classify_squad` drops monster/zombied squads; the
  `faction ~= "monster"` clause is dead. Harmless (high confidence).
- `xrr_net_script.cpp` `lua_pda_block_info_portion` comment "No caller in our own scripts" — true
  (grep: no `BlockInfoPortion` in any `.script`).

## §9 — catalog table

All 30 named files exist (`xrRazom/gamedata/scripts/`, `configs/xrr_rewrites/`). Row checks:

- `patch_actor_in_zone_team`, `player_holder_id` (`xrr_patch_common.script`), `fate_peer_holds`
  (`xrr_patch_quests.script`) — exist and match.
- `xrr_patch_kill_tracker.script` — 29 lines; its own header says it is about avatar
  classification ("a peer's kills and body read as 'The Zone'") — "credit peer kills" is a fair
  summary.
- `xrr_useful_idiots.ltx` rewrites `dangerObject:id() == 0` / `~= 0`; `xrr_trader_autoinject.ltx`
  rewrites the `distance_to(db.actor:position()) > 20` test; `xrr_silent_kills.ltx` has two file
  sections (`stealth_kill_detection`, `gameplay_silent_kills`); `xrr_gamma_ai.ltx` gates on
  `XrrPeerCount` — all match.
- `xrr_patch_skills.script` (89 lines) / `xrr_patch_pba.script` (497 lines) both call
  `DeclareHitScale` — match.
- `register_effect` is **defined** in `xrr_patch_restrictor_logic.script` and **called** by
  `xrr_patch_new_storylines.script` (`R.register_effect(...)`). The row is right as "read this
  example"; it could name the definer.
- `xrr_patch_killing_friends.script`, `host_starter_mags`, `requester_avatar` in
  `xrr_patch_wpo.script`, fasttravel/wait `ArmTimeForward`, `PEER_NOP` in drx_da — match.
- `xrr_patch_release_item_manager.script` (37 lines, take+drop) and `xrr_patch_game_setup.script`
  (`xrr_on_peer_item_take`) — match.
- `xrr_patch_oleh_movement.script` registers `avatar_on_footstep/jump/land` — match.
- `xrr_patch_bhs.script`, `xrr_patch_arszi_psy.script` — revive callback — match.
- `xrr_item_mdata.declare` in `xrr_patch_mags_redux.script` — match.
- hideout_furniture (toggle, refuel, pickup, place, workshop stash) / hf_expansion (102 lines) — match.
- `xrr_patch_anomalous_stash.script`: `xrr_world_mdata.on_apply` + `TouchWorldMData` registry,
  `RegisterMapSpot("anombp")`, place/pickup verbs — match.
- `xrr_patch_milspec_pda.script`, `xrr_patch_wearable_devices.script` `install_marks` /
  `refresh_peer_mdata`, `arena_deposit` (Peer Vars) in `xrr_patch_common.script`,
  `xrr_peer_mdata.script`, `xrr_mcm_authority.script` — match.

No wrong rows.

## §10 — Testing

- Log path `<install>\appdata\logs\xray_<username>.log`, `[xrRazom]` prefix, truncation per launch —
  consistent with CLAUDE.md "Logs".
- Loud logs confirmed: unknown verb (`xrr_use_intent.dispatch`), oversized Peer Vars
  (`xrr_net_script.cpp` SetPeerVar "value over 4096 bytes — refused";
  `xrr_peer_report.cpp` "malformed/oversized … dropped").
- **Wrong/overstated:** "A mod that ships any config file must be on both machines — the host
  refuses a peer whose configs differ." The HELLO check (`xrr_net_handshake.cpp`) compares:
  the merged `pSettings` CRC + script-rewrite files (`xrr_local_config_fingerprint`), the task-ltx
  CRC (`XrrPstorEssentials::sections_crc`) and the spawn fingerprint. Configs outside those (XML:
  dialogs, character_desc, UI, string tables; ltx files read through their own `CInifile`) are not
  compared, and the host can waive the config check (`xrr_skip_mod_check`, logged as UNSUPPORTED).
  → "A mod that ships configs must be on both machines — the host refuses a peer whose merged
  system configs (`system.ltx` and everything it includes) differ. XML and other separately loaded
  files are not checked, so a mismatch there is not caught for you." (Confidence high on what is
  compared; medium on which concrete ltx families fall outside `pSettings`.)

## §11

Policy statements only; nothing to check against code.
