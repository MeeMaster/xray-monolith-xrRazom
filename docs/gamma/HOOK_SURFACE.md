# xrRazom vanilla hook surface (for GAMMA compat investigation)

Inventory of every point where xrRazom touches vanilla Anomaly, ordered by how badly a GAMMA
mod colliding with it would hurt. Generated 2026-07-02 from the repo; regenerate the monkey-patch
list with:

```
grep -oE '^[ \t]*[a-z_0-9]+\.[A-Za-z_0-9:.]+[ \t]*=[ \t]*function|local[ \t]+_?orig[a-zA-Z_0-9]*[ \t]*=[ \t]*[a-z_0-9]+\.[A-Za-z_0-9.]+' xrRazom/gamedata/scripts/xrr_patch_*.script
```

## Collision model (read first)

Three distinct failure modes, in decreasing severity:

1. **Full-file script override collision.** Two gamedata sources ship the same `.script` filename;
   only one wins (deployment/VFS order decides). The loser's behaviour vanishes silently.
2. **Monkey-patch target drift.** xrRazom patches `module.func` at runtime. If a GAMMA mod
   *replaces the module file* with one where the function is renamed, resignatured, or semantically
   different, our patch either errors at load (`nil` target) or silently wraps the wrong logic.
   If a GAMMA mod *also monkey-patches* the same function, chaining is usually fine — unless it
   overwrites without calling the original, or ordering matters (who wraps whom).
3. **Additive callback registration.** `RegisterScriptCallback` is multi-subscriber; other mods
   registering the same callbacks is normal and safe. Risk is only semantic (a mod firing a
   callback in a non-vanilla context we didn't anticipate).

### Capture timing audit

Failure mode 2 has a load-order half: a patch that captures its original at file scope binds
before the `zz*` mods have replaced it. The rule (capture inside `apply()`) is in
[lua-script-env.md](../engine/lua-script-env.md#monkey-patching-and-capture-timing). A sweep of
every capture in `xrr_patch_*.script` against the GAMMA mod set found one real exposure:
`task_manager.task_callback` in `xrr_patch_quests.script` against Fair Autocomplete Tasks
([mods/fair_autocomplete_tasks.md](mods/fair_autocomplete_tasks.md)). It now captures inside
`apply()`, behind an `_installed` guard.

- **Grep shapes a first sweep misses.** `^local X = mod.fn$` finds only about three quarters of the
  captures. Also search for `local X = mod and mod.fn`, captures inside a top-level `if` block
  (not at column 0), captures split across two lines, and captures inside `apply()`.
- **Guard the installs, not the whole `apply()`.** An `apply()` that also does per-load work
  (`xrr_patch_quests` runs `axr_task_manager.generate_cache()` on the peer every load) keeps that
  work above the guard; only the captures and installs sit below it. A memo helper that re-runs
  the installs was rejected: it drops any wrapper a mod layered on in between. Before adding such
  a guard, check the `apply()` for `RegisterScriptCallback`, `xrr_register_cleanup` and
  `_G.x = {}` resets; they belong above it. The guard matters only under `-keep_lua`
  ([lua-script-env.md](../engine/lua-script-env.md#the-script-vm-and-its-lifetime)).
- **Deliberate file-scope captures.** `xrr_patch_quest_drx.script` captures `dialogs.drx_sl_*` at
  file scope on purpose: `xrr_patch_client.apply()` runs first and NOPs
  `dialogs.drx_sl_give_sl_task` on the peer, so a capture inside `apply()` would bind the NOP.
- **Refuted, do not re-flag.** `z_surge_crow_killer_fix.script` patches only
  `kill_crows_at_pos`, not `CSurgeManager.start`; real `surge_manager` overrides replace the whole
  file and load before us. Every `z_taskboard_overrides.script` installs its `mob_trade.GetTalkingNpc`
  wrap from `on_game_load`, which runs after our `apply()`, so it wraps ours.
- **Empty stubs.** Only Serious Workshop optimization's `ui_workshop.script` ships
  `--MONKEY PATCHED` empty bodies in all of GAMMA. Don't test for stubs by grepping that comment:
  read the winning body in the flattened peer install's `gamedata\scripts\` (`$XrrGammaPeerRoot`),
  which is the resolved MO2 merge.

## Session gating contract (read second)

Every patch decides twice: whether to install, and whether to act. Which predicate is legal
depends on which of the two you are answering.

| Predicate | True at `on_game_start`? | Use for |
| --- | --- | --- |
| `XrrIsConnected()` / `XrrIsClient()` | yes on a peer — it connected at the main menu | install-time *and* call-time peer gates |
| `XrrIsHosted()` | **no on the world entry you load into** | call time only |
| `XrrWillHost()` | yes | install-time host gates |

`XrrIsHosted()` reads the listen socket, which `maybe_host_auto_start` opens off
`CActor::UpdateCL` — measured 25.6 s after `on_game_start` on a GAMMA load, and never before it.
The failure is intermittent rather than absent: the script VM is rebuilt on every world entry
while the socket outlives a level change, so an install-time `if not XrrIsHosted() then return end`
skips entry 1 and installs on entries 2, 3, 4… Behaviour then depends on whether the player has
changed level since loading.

**Prefer gating at call time**, inside the wrapper — the house convention (`xrr_patch_zcp.script`,
~30 sites in `xrr_patch_common.script`); it leaves the mod's callback registration and dispatch
order alone and is immune to the above. `XrrWillHost()` (`XrrNet():WillHost()`, intent + state,
sharing its test with `maybe_host_auto_start`) is for installs that cannot be gated per call.

## Tier 0 — engine and session-level (breaks the session, not a feature)

- **Modded exes.** xrRazom IS a xray-monolith fork; GAMMA ships its *own* modded exes with
  engine additions many GAMMA mods depend on. Any GAMMA mod requiring an engine feature absent
  from our fork breaks regardless of sync. First investigation task: diff GAMMA's modded-exes
  feature set against ours (see `README-modded-exes.md` at repo root for our baseline).
- **Config fingerprint.** HELLO carries CRC32 over the entire merged `pSettings`
  (`xrr_local_config_fingerprint()`, `src/xrGame/xrRazom/net/xrr_net_handshake.cpp`). Host
  hard-rejects a peer with a different fingerprint. Consequence: both installs must have a
  *byte-identical merged config set* — same GAMMA version, same addon selection, same MO2 load
  order. This is a safety net (config-divergent installs can't even join), not a compat risk —
  but any MCM/runtime-*generated* ltx that differs per machine would make joining impossible.
  Verify GAMMA produces no machine-local config that lands in `pSettings`.
- **DXML.** GAMMA uses DXML (runtime XML injection) heavily. We have `DXML.md` at repo root —
  check whether our engine build carries the DXML hooks GAMMA's version expects.

## Tier 1 — full-file vanilla script overrides (silent-loser collisions)

Files in `xrRazom/gamedata/scripts/` that replace vanilla scripts wholesale:

| File | Why we override | Collision likelihood in GAMMA |
| --- | --- | --- |
| `ui_main_menu.script` | Host/Join UI + `PendingError()` polling in `Update` | **High** — menu rework mods are common |
| `tasks_stash.script` | Stash-task functor sync | Medium — task mods may ship it |
| `tasks_pump_station_defense.script` | Defense-mission sync | Low |

For each: determine whether any GAMMA mod ships the same file, which copy wins under the actual
deployment model (xrRazom deploys loose into `gamedata/`; GAMMA runs through MO2's VFS — resolve
the priority question empirically, don't assume), and whether our override must be rebased onto
GAMMA's version.

## Tier 2 — monkey-patched vanilla functions in GAMMA-rework hotspots

These vanilla modules are **known to be replaced or heavily rewritten by GAMMA itself**
(repair/crafting/parts economy is GAMMA's core identity). Our patches here are the most likely
to hit target drift:

- `xrr_patch_workshop.script` → the `InitCallBacks` of six dialogs:
  `ui_workshop.UIWorkshopCraft` / `UIWorkshopRepair` / `UIWorkshopUpgrade`,
  `item_cooking.UICook`, `item_repair.UIRepair` and `grok_artefacts_melter.UIRepair`
  (GAMMA-only, bound when the module exists). Each wrapper re-registers the dialog's own
  click callback (`button_craft` / `button_repair` / `button_upgrade` / `btn_cook` /
  `btn_repair`) after the original `InitCallBacks` ran; the engine replaces a callback for
  the same control and event, so ours is the last word, and the body it calls is resolved
  on `self` at click time. No class method is overridden, so a mod that binds after us is
  inside the gate rather than outside it.
  (It does **not** wrap `item_parts.set_parts_con`: that write is observed through the
  `se_save_var` wrap below, which every `set_parts_con` call goes through.)
- `xrr_patch_se_store.script` → **`_G.se_save_var`** — both roles, the runtime voice for the
  Lua per-object store; C++ classifies each write into the channel owning the entity class
  (`docs/guides/item_sync.md#the-runtime-voice-of-se-data`). Wraps the global, so a mod that *replaces*
  `se_save_var` after us silently removes the voice.
- `xrr_patch_client.script` → `item_parts.evaluate_parts` (peer-side ownership gate: evaluate only
  actor-parented items; host-owned tables arrive over the wire — mods that *replace*
  `evaluate_parts`, e.g. Anti Savecum / Loot Stabilizer, are why the original is captured in
  `apply()` rather than at file scope), `item_parts.func_disassembly`,
  `trade_manager.update`, `itms_manager.new_game_equippment`
- `xrr_patch_currency.script` → `inventory_upgrades.prereq_functor_a` / `question_repair_item`,
  `utils_ui.UICellItem.Check_TradeMode`, `ui_inventory.UIInventory`, `ui_companion_inv`,
  `ui_mm_faction_select.UINewGame.UpdateMoney`, `pda.get_stat`
- `xrr_patch_common.script` → `death_manager.decide_items_to_keep` (GAMMA loot economy),
  `xr_combat_ignore.is_enemy` / `ignore_enemy_by_overrides` (GAMMA combat/AI addons),
  `xr_sound.set_sound_play` (ordering fix — sound-activator mods touch this),
  heli `is_enemy`/`on_hit`, `sr_timer.set_scheme`, `dialogs.relocate_money_to_actor`
- `xrr_patch_quest_story_effects.script` → **`xr_logic.pick_section_from_condlist`** — the
  hottest function in the scripting layer; many mods wrap it. Chain-order sensitive.

## Tier 3 — monkey-patched quest/dialog/task surface

Quest sync rides these; GAMMA's added questlines (DRX-based, Arrival, etc.) run *through* the
same functions, so drift here breaks quest sync for modded quests specifically:

- `xrr_patch_quests.script` → `axr_task_manager.generate_available_tasks`,
  `task_manager.task_callback`, `news_manager.send_task`, ~12 `dialogs.*` task functors,
  `xr_conditions.actor_has_item*`, `task_giver_alive`, `mob_trade.GetTalkingNpc`,
  `actor_menu.set_fade_msg`
- `xrr_patch_quest_drx.script` → `dialogs.drx_sl_give_*`, `xr_effects.drx_sl_*` (GAMMA uses DRX
  heavily — verify GAMMA's DRX version matches what we patched)
- `xrr_patch_quest_story_dialogs.script`, `xrr_patch_task_guards.script` (`xr_effects.setup_bounty_task`)
- `xrr_quest_reward.script`, `xrr_quest_serialize.script` — serialise task state; new GAMMA task
  types with non-vanilla task-table shapes are the risk.

**Class: host-only task logic that reads the host's actor.** Task functors and story scanners
run on the host alone (on a peer, the `check_task` wrap in `xrr_patch_quests` clears the task's
status functor), so a gate on `db.actor:position()` or `db.actor:object(sec)` sees only the host.
Shared answers exist; use them before writing a new one:
- Position: `nearest_player_dist_sqr(pos)`, `XrrAnyPlayerWithin(target, range)`,
  `alive_players()` and `nearest_player_obj(pos)` in `xrr_patch_common.script`
  ([mods/new_tasks_itheon.md](mods/new_tasks_itheon.md)).
- Inventory by item id: `player_holding(id)` / `player_holder_id(id)` in `xrr_patch_common.script`.
- Inventory by section, inside a mod's own function: a `db` view whose `actor:object(sec)` counts
  party holdings (`see_party_holdings` in `xrr_patch_new_storylines.script`,
  [mods/new_storylines.md](mods/new_storylines.md)). Move it into a shared module at the second
  mod that needs it.

## Tier 4 — monkey-patched world/interaction surface

- `xrr_patch_activatables.script` → `bind_campfire.campfire_go_on/off`,
  `itms_manager.use_guitar/use_harmonica`, `ph_button.ph_button:__init/use_callback`,
  `ph_door.action_door:use_callback`; all wrapped, vanilla still runs
- `xrr_patch_anomalies.script` → `bind_anomaly_zone.anomaly_zone_binder.net_spawn` (dynamic-anomaly
  mods in GAMMA touch this binder)
- `xrr_patch_mines.script` → `txr_mines.mine_killer`; `xrr_patch_routes.script` → `txr_routes.list_map`
- `xrr_patch_effects.script` → `level.add/remove_cam_effector`, `add/remove_pp_effector`,
  `set_pp_effector_factor`, ~10 `xr_effects.*` (cam/postprocess/sound replication)
- `xrr_patch_weather.script` → `bind_stalker_ext.anabiotic_callback*`, `ui_sleep_dialog.dream_callback*`
- `xrr_patch_pda.script` / `xrr_patch_encyclopedia.script` → `pda.calculate_rankings` + rankings
  functors, `ui_pda_npc_tab`, `actor_menu.set_notification`, `enc.set_article`
- `xrr_patch_companions.script` → `dialogs_axr_companion.become_actor_companion` /
  `remove_companions_from_squad` (GAMMA companion overhauls exist)
- `xrr_patch_disguise.script` → `gameplay_disguise.hud_update`
- `xrr_patch_meet.script`, `xrr_patch_warfare.script`, `xrr_patch_client.script` AI-adjacent bits
  (`utils_obj.try_go_*`, `task_functor.spy_task_target_functor`, `xr_effects.bar_arena_teleport`,
  `game_relations.reset_all_relations`, binder `update`/`save_state` wrappers)

## Tier 5 — additive script callbacks (safe; listed for completeness)

`RegisterScriptCallback` subscriptions across xrr scripts: `actor_on_update` (×8),
`actor_on_first_update` (×4), `actor_on_item_use/drop/take_from_box`, `actor_on_interaction`,
`actor_on_before_hit`, `actor_on_info_callback`, `actor_on_sleep`, `actor_on_stash_remove`,
`actor_on_weapon_zoom_in`, `actor_on_net_destroy`, `actor_on_achievement_earned`,
`npc_on_death_callback`, `on_game_load`, `on_level_changing`, `on_option_change`,
`on_before_save_input`, `on_before_load_input`, `on_console_execute`, `on_localization_change`,
`GUI_on_show`, `save_state`/`load_state`.

In a session, every `actor_on_first_update` handler a mod registers runs inside its own `pcall`
(`xrr_callbacks.script` wraps `axr_main.callback_set`; see
[lua-script-env.md](../engine/lua-script-env.md#callbacks-and-registries)). One mod's error
therefore no longer cancels the first update for every mod after it. A log line
`actor_on_first_update callback isolated:` (host or peer) names the next mod to triage.

**Box-open listeners on the host.** For a peer's `CONTAINER_OPEN` the host fires
`physic_object_on_use_callback` with the peer's avatar as `who` (`xrr_net_server.script`), so
mods that generate container loot run on the host. Listeners are not contained by checking
`who:id() == AC_ID`: only `ui_inventory` does. The containment is `IsInvbox`, the open-sound mute,
the `xrr_host_box_open_for_peer()` flag, and per-mod shims ([mods/zcp.md](mods/zcp.md)).

xrRazom also *emits* callbacks of its own (`AddScriptCallback` in `xrr_net_server.script`),
for events vanilla has no contract for. The one mod patches most often need:

- `xrr_on_peer_item_take(avatar_id, item_id)` — host only, a peer's ground pickup, fired
  **before** the possession transfer on the live free-standing item. For host bookkeeping a
  mod keys on the item (loot-spot tables, trackers, quest latches); a handler may bake the
  item synchronously (`set_condition` / `set_remaining_uses` / `ammo_set_count`) and the
  change reaches the taker ahead of its take. Never replay `actor_on_item_take` from it:
  the taker's own machine already ran everything actor-local. How it works:
  `docs/guides/item_sync.md#takes`.
- `xrr_on_peer_item_before_pickup(avatar_id, item_id, flags)` — host only, a peer's ground
  pickup, before any take; `flags.ret_value = false` refuses it. The home for a mod's pickup veto
  that reads host-only state (display or decoy tables), which the peer's own
  `actor_on_item_before_pickup` cannot see. Never forward an animation-delay handler (FDDA's).
- `avatar_on_footstep(avatar, material, power, mstate)`, `avatar_on_jump(avatar)`,
  `avatar_on_land(avatar, speed)`, `avatar_on_attach_vehicle(avatar, car, seat)`,
  `avatar_on_detach_vehicle(avatar, car, seat)` (`xrr_callbacks.script`) — every machine, for each other
  player's avatar: the `actor_on_*` counterparts a mod's body-presentation layer (servo,
  rattle, jump sounds) ports to, playing positionally on the avatar. Modding guide §4.7.

Upstream NPC callbacks and where they reach mirrors (mirrors skip the stalker brain):

- `npc_on_combat_action_switch`, `npc_on_best_cover_repick`, `npc_on_weapon_reload_start` —
  host only; never fire for a mirror or an avatar.
- `npc_on_weapon_reload_stop` — host, **plus unpaired on the peer**: mirror apply enters
  `eReload` with a raw `SetState`, so the later state switch out of it fires a stop with no
  start. No GAMMA mod subscribes yet.
- `on_before_play_script_sound` (9.12) — fires on the **peer** for relayed NPC speech, with
  `obj` = the mirror (the SOUND relay replays through `sound_object`); the host's own NPC
  speech goes through `CSoundPlayer` and never raises it. A subscriber that mutes or
  attenuates speech therefore acts on peers only. The weather-effect, thunderbolt, rain,
  ambient-bed and level-music hooks are unrelayed: each machine vetoes its own plays.

## Tier 6 — C++ sync-domain assumptions (what "custom mechanics" can violate)

Each `src/xrGame/xrRazom/sync/xrr_<domain>_sync.*` replicates one vanilla subsystem: container,
trade, pda, physics, artifact, telekinesis, heli, relation, route, encyclopedia, achievement,
world objects. Plus `ai/xrr_ai_broadcast.*` (per-tick NPC state) and mirror/ + player/. A GAMMA
mod that adds a *new* stateful mechanic outside these domains simply won't replicate (peer
desync, not crash). A mod that changes *how* a covered domain works (e.g. new item interaction
path that bypasses the callbacks we ride) breaks the sync silently.

**Mirror-brain containment (AI mods):** peer-side mirrors are local clones of the host's creatures
(stalkers and monsters), driven by host state; host is authoritative. AI mods on the host are captured
by the outcome sync. The danger is peer-side: any GAMMA AI/scheme mod whose Lua logic activates on mirror
NPCs runs a second brain. Investigate how mirrors suppress vanilla scheme activation (`xrr_peer_world()`
inside creature classes, `xrr_is_npc_mirror(obj)` in generic code; `core/xrr_engine_bridge.h`) and
whether GAMMA AI mods hook NPC binders/schemes at points those guards don't cover.
Same for `xrr_is_player_dummy` and host-side proxy stalkers (e.g. mods that loot corpses, give
items to companions, or iterate all stalkers).

**Engine files with xrRazom injection points:** every engine file that includes
`xrRazom/core/xrr_engine_bridge.h` (grep for it); a GAMMA engine-feature diff must preserve those calls.
