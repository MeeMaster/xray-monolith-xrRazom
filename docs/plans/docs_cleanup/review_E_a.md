# Package E, phase 4: review A (code-reading)

Scope: uncommitted diff of `docs/engine/actor-avatar-npc.md`, `docs/engine/lua-script-env.md`,
`docs/engine/networking.md`. In progress; rewritten as findings accumulate.

## Findings

### R-E1 (error): actor-avatar-npc.md, Class tests, keep-excluding list
Text: "The hit-side `IsStalker(who) and who:alive()` gate in `xr_motivator.motivator_binder`: inert in
vanilla."
Code: the only `IsStalker(who) and who:alive()` gate in `xr_motivator.script` is in
`motivator_binder:death_callback`, not `hit_callback` (`hit_callback` has only `IsHelicopter(who)`). It
is the `s_kill_count` block: loads, clamps at 254, saves, never increments, so it is inert. The ledger
(`xrr_isstalker_avatar_sweep.md` fact 6, "hit-side") carried the error; the deleted audit names it by
its line in the death path.
Fix: "The `s_kill_count` gate in `xr_motivator.motivator_binder:death_callback`
(`IsStalker(who) and who:alive()`): inert in vanilla, since it loads, clamps and saves the count without
incrementing it."

### R-E2 (error): lua-script-env.md, Callbacks and registries, `lua_use_functor_cache` paragraph
Text: "xrRazom's own C++ → Lua calls use `lua_getglobal` (`core/xrr_lua_call.h`), so only a wrap
installed later ... is exposed †."
Code: several xrRazom C++ calls go through `ai().script_engine().functor`, which is exactly the cached
path: `raise_before_hit` (`net/xrr_rpc_npc_hit.cpp`, `_G.CAI_Stalker__BeforeHitCallback` /
`_G.CBaseMonster__BeforeHitCallback`), `xr_sound.set_sound_play` (`net/xrr_rpc_world.cpp`),
`_G.xrr_avatar_on_footstep/jump/land` (`player/xrr_peer_avatar.cpp`), `xrr_give_actor_item`,
`xrr_net_client.on_container_ui_refresh`, `xrr_on_stash_cleaned` (`sync/`). The conclusion survives,
because the before-hit wrap is installed in `xrr_patch_common.apply()`, but the stated reason is false.
Fix: "Wraps installed in `apply()` precede every lookup of that VM, including xrRazom's own
`CScriptEngine::functor` calls (`raise_before_hit` resolves the before-hit dispatchers that way; the
`core/xrr_lua_call.h` helpers use `lua_getglobal` and are not cached), so only a wrap installed later
... is exposed †."

### R-E3 (nit): actor-avatar-npc.md, "the engine looks the before-hit dispatcher up by name on every hit"
True by default (verified at `ai_stalker_fire.cpp` / `base_monster.cpp`), but with
`lua_use_functor_cache 1` the lookup is cached per VM. The doc now states that caveat in
lua-script-env.md; add a link so the two don't read as contradicting.
Fix: append "(unless `lua_use_functor_cache` is on: [lua-script-env.md](lua-script-env.md#callbacks-and-registries))".

### R-E4 (nit): lua-script-env.md, time events, "The queue (`ev_queue`) is a file-local, so a pending event dies with the VM"
True as shipped, but `_g_patches.script` defines `_G.ProcessEventQueueState(m_data, save)` that would
save/restore `ev_queue`; its only callers (`alife_storage_manager.script`, base and GAMMA Alife fixes)
are commented out. Worth one clause so a reader who finds the function doesn't think the queue is saved.
Fix: "... drops it without running it (`ProcessEventQueueState` would save it, but its calls in
`alife_storage_manager.script` are commented out)."

### R-E5 (nit): actor-avatar-npc.md, Class tests, patched gates intro
Text: "Each engages only when `XrrPlayers():IsPlayerDummy` holds for the killer or target".
Code: `patch_combat_ignore_proxy_bypass`'s `is_enemy` / `ignore_enemy_by_overrides` also require
`XrrPeerCount > 0`. Not wrong (the extra gate only narrows), optional to state.

## Verified correct (sample)
- `ADD(CXrrPeerAvatar, CSE_ALifeCreatureActor, CLSID_XRR_PEER_AVATAR, "xrr_avatar")` in
  `object_factory_register.cpp`; vanilla `pda.calculate_rankings` and repo-root
  `aaaa_script_fixes_mp.script` both use `IsStalker(nil, se_obj:clsid())`.
- `IsStalker` is the only `Is*` naming actor clsids (`IsTrader` names trader clsids only);
  `utils_obj.is_actor` tests `clsid.actor`.
- `patch_character_community_avatar` non-empty fallback; avatar community `actor_<faction>`
  (`xrr_apply_disguise_community`, `xrr_disguise_sync.cpp`).
- `avatar_entry_obj` + its CSE comment; kill tracker wraps `safename` only; stealth patch gated on
  `stealth_mcm`; `heli_sync_proxy_targets` writes `db.storage`.
- corpse-detection scan, `bind_heli` / `bind_physic_object` killer branches, `xrs_facer.check_enemy`
  refusing the avatar (id != AC_ID, not `script_stalker`, not monster).
- `patch_motivator_death_dispatch` (after original, `death_time` + `death_by_id`),
  `patch_game_relations_avatar_killer` (swap + re-register), `patch_dynamic_news_avatar`
  (`monster_on_death_callback`, `RadioInHeli`; peer stubs in `xrr_patch_client.script`).
- `is_enemy` bypass dispatches `on_enemy_eval` under the swap, honours `flags.override`; vanilla
  `xr_combat_ignore` is the sole `on_enemy_eval` sender; rostok_peace_zone / pba hook it.
- Peer `is_enemy` relation-only in `xrr_patch_client.apply`, run after `xrr_patch_common.apply()` in
  `xrr_callbacks.on_game_start` (E-VS1 fix correct).
- PDA rankings wrapper / `on_ranking_request`; rank-name gap (`ranks.get_obj_rank_name` on the avatar at
  `coc_rankings_set_description` and `on_ranking_request`).
- `call_with_player_identity` (saves current values, `(ok,result)`, `error(result)`);
  `patch_before_hit_identity_swap` two wraps + log lines; `if (!funct(...)) return;` in both `Hit`s;
  `CXrrPeerAvatar::Hit` relays; `CActor__` / `CPseudoGigant__` dispatcher sites; `to_shit` sets
  `h.weaponID`; `xrr_silent_kills.ltx` uses `XrrIsPlayerId`; decline patch files all exist.
- `eva_evaluate` skips the original while `meet_sync_active()`; PBA wraps both `evaluate` and
  `process_npc_usability` (GAMMA Artefacts Reinvention copy).
- Companion `axr_main` intercepts identical to base 1.5.3 (140 names); `callbacks_gameobject` /
  `dxml_core` `AddScriptCallback` lists; xrRazom's companion-only registrations and their senders
  (`OnLoadingScreenDismissed`, `CGameObject_NetSpawn/Destroy` from `GameObject.cpp`, `COnRightClickMap`,
  `pda.property_box_clicked`); `doesn't exist!` + `callstack()` in base and companion `callback_set`;
  ten file-scope `AddScriptCallback` names; `axr_main.on_game_start` loads all files before any
  `on_game_start`.
- `lua_debug` block in `CScriptStorage::reinit`; `-_g` → `file_header_new`; `-ldbg` → `DebuggerAttach`;
  unlocalizer `FS_RootOnly` + cleared in `CScriptEngine::init`; `lua_use_functor_cache` default 0,
  `g_bootComplete`, `invalidate_functor_cache` in init.
- `RPC_UpdateTaskName`: `snprintf(..., xr_ToUTF8(translate(title)))` as format; `xr_ToUTF8` `strlen` no
  check; `rsDiscord` set TRUE in `console_commands.cpp`.
- Time events: `time_global() + timer*1000`, `sleep_active` push-back, `tg <= node.timer` break (0 delay =
  next frame), Reset/Remove.
- `UIInventory:Action_Custom` `_G[m][f]` per use; `ProcessPropertiesBoxClicked` `useN_action_functor`
  via functor; `add_functor` in `xrr_patch_mags_redux.script` (†, Mags Redux untested: correct).
- `xr_logic.load_obj` blank `active_section` → `"nil"`; `xrr_patch_logic_heal` gen1/gen2,
  `resolve_logic_ini` cfg, `logic_can_reach_nil` text scan, `carried_save_obj`; `PEER_QUICKSAVE_REQUEST`
  exists.
- networking: `is_actor_state_msg` six types, hold condition `!is_host && !(is_game_loaded && g_pGameLevel)`;
  `xrr_level_change_refused` / `xrr_block_host_save_load` both queue "waiting".
- networking: `xrr_level_any_peer_in_flight` (no PeerDb character → skipped, `is_live` → skipped);
  `xrr_level_handle_peer_request` refuses and sends `PEER_SCREEN_MSG` kind 2 to the requester.
- Game type section: no game-type use in `src/xrGame/xrRazom/` code (only a comment in
  `xrr_possession.cpp`); `peer_skip_debris` co-guard (`PHDestroyable.cpp`); `MainMenu.cpp`
  `IsGameTypeSingle() && !xrr_has_active_peers()`; `entity_alive.cpp`
  `xrr_is_remote_authored_or_corpse`; `register_mp_console_commands` commented out;
  `xrr_player_sync_ms`; `SelectBestWeapon` single-type return; three `AlwaysTheCrow` →
  `xrr_peer_wants_crow_id`; `CXrrPeerAvatar::OnEvent` → `actor_inherited::OnEvent`; `BlockDamageSet`
  absent from xrRazom; grenade / player-sync / mirror-apply / item-snapshot anchors exist.
- No dates, commit refs or line numbers in the added text. Known gaps carried (rank name, low-confidence
  AI sites incl. the `npc_on_hear_callback` table row, factionID card, post-hit dispatch, Soulslike,
  `eva_evaluate`, two unported MP branches). Writer omissions (E-IS5 reason, census history, E-LS11)
  are right.
- Anchors exist: `#class-tests`, `#the-identity-swap`, `#meet-talk-and-conditions`, `#the-peer-avatar`,
  `#what-a-mirror-still-runs`, `npc_mirror_sync.md#player-owned-hit-perks`,
  `session_lifecycle.md#who-starts-a-transition`, `ui-dxml-fonts.md#dxml-and-xml-loading` /
  `#the-options-store` / `#the-main-menu`, `alife-objects-ids.md#deferred-and-id-keyed-queues`.
- † use matches `E_user_answers.md` (kill tracker only in actor-avatar-npc; identity swap unmarked).
