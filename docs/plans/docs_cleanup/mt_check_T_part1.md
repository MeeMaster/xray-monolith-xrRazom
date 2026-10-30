# Check T part 1 — `docs/mt/upstream/known_defects.md` against HEAD

HEAD = `27ab18a62` (branch `docs/cleanup`). Read-only check; nothing in the
target doc or code was changed. Verdicts: **holds** / **fixed (sha)** /
**withdrawn** / **changed**. Anchors are file + function (no line numbers).

## SHAs cited by the doc

All exist and are ancestors of HEAD: `6ac9c0f4c` `7594083f7` `91ae14ff9`
`29181062f` `e28e42ec6` `6e9b4041c` `ae249aca5` `c4e70f846` `6bbd8a28f`
`081ebf453` `8f0b48544` `0fbaa748c` `74771081c` `892ce8213` `4f17ea961`
`eb74ec4c1` `526e19a93` `968b6d19d` `0dc5fb8e3` `92aea874f` `66549d2fa`
`72c949813` `5656a9375` `2455735d6`.

## Upstream engine rows

| id | verdict | anchors (file + function) | wrong / stale claims |
| --- | --- | --- | --- |
| U1 | holds | `Layers/xrRenderDX10/dx10SH_Texture.cpp` `CTexture::~CTexture` (calls `Unload()` then `_DeleteTexture`); `Layers/xrRender/ResourceManager.cpp` `CResourceManager::EvictStalledTextures` (holds `creationGuard`, calls `tex->Unload()` on `dwReference <= 1`); `Layers/xrRenderDX10/dx10ResourceManager_Resources.cpp` `CResourceManager::_DeleteTexture`; `xrCore/xr_resource.h` `resptr_base::_dec` (last-ref `xr_delete`, any thread); `xrEngine/device.cpp` `CRenderDevice::on_idle` (launches `GameThread` on `secondary_tasks`); `xrEngine/EngineThreading.cpp` `XRay::Engine::GameThread`; `Layers/xrRenderPC_R4/r4_R_render.cpp` `CRender::Render` (calls the pass every `r__tex_evict_interval` frames); `Layers/xrRender/Shader.cpp` `STextureList::~STextureList` | Imprecise: `GameThread` does not run the Lua GC steps itself — it posts a `LuaGC` lambda to `Device.secondary_tasks` (another worker, still concurrent with render). Scheduler runs inside `GameThread` as stated. `r__tex_evict_enabled` default 0 confirmed (`xrRender_console.cpp`). |
| U2 | holds | `dx10SH_Texture.cpp` `CTexture::apply_load` (tests `flags.bLoading`, queues `textures_load_tasks.run([self]…)`), `CTexture::Load` (sets `bLoading`), `CTexture::Unload` (waits only while `bLoading`); `dx10ResourceManager_Resources.cpp` `CResourceManager::_CreateTexture` (`[=]` captures raw `T`), `CResourceManager::_FindTexture` (returns raw unreferenced pointer); `ResourceManager.cpp` `CResourceManager::DeferredUpload` / `DeferredUnload` (`e28e42ec6` snapshot of raw `CTexture*`); `ResourceManager_Loader.cpp` `StoreNecessaryTextures` (key snapshot); `xrGame/level_script.cpp` `get_texture_size` → `dxUIRender.cpp` caller of `_FindTexture` | None. No `textures_load_tasks.wait()` anywhere (grep: only `.run`). Also `_CreateTexture` returns the registered entry under the lock without touching its refcount — the same resurrection shape as candidate U30(i) below. |
| U3 | holds | `dx10SH_Texture.cpp` `CTexture::Apply` (only writer of `dwLastUsedFrame`; also `Layers/xrRender/SH_Texture.cpp` `CTexture::Apply` for the DX9 path); `ResourceManager.cpp` `CResourceManager::EvictStalledTextures` (age test); `SH_Texture.h` `dwLastUsedFrame = 0` | None. |
| U5 | holds | `xrGame/ui/UIPropertiesBox.cpp` `CUIPropertiesBox::AddSubmenu` (`R_ASSERT2(GetParent())`, `SetAutoDelete(true)`), `CUIPropertiesBox::ClearSubmenus`, `CUIPropertiesBox::RemoveAll`, `CUIPropertiesBox::RemoveItem` (also detaches); `ui/UIPropertiesBox_script.cpp` `script_register` `.def("AddSubmenu")` (no `adopt`) | "No caller in vanilla, companion or xrRazom scripts" still true (only `lua_help_ex.script` documents it). Add `RemoveItem` as a second detach path. |
| U6 | holds | `xrGame/visual_memory_manager.h` `CVisualMemoryManager::set_vision_speed`; `visual_memory_manager.cpp` `CVisualMemoryManager::get_visible_value` (both the Lua-functor and the C++ return multiply by `m_vision_speed`); `ai/stalker/ai_stalker_inline.h` `CAI_Stalker::set_aim_params` (no validation) | None. |
| U7 | holds | `xrGame/Car.cpp` `CCar::CCar` (no `m_car_drone` init in the `CAR_NEW` block), `CCar::~CCar` (`xr_delete(m_car_drone)`); `Car.h` member `CCar::m_car_drone`; `xrCore/xrMemory_subst_msvc.h` `xr_new` (zero-fills unless `NoZeroMemoryNew`) | Line cite `Car.h:775` drifted (member now further down); content unchanged. |
| U8 | holds | `xrGame/CarDrone.cpp` `CCar::CCarDrone_SetPowerEfficiency(int)`; `CarDrone.h` `CCarDrone::SetPowerEfficiency(float)`; `gamedata/scripts/lua_help_ex.script` entry `CCarDrone_SetPowerEfficiency(float)` | `lua_help_ex.script:609` drifted (the entry is now ~:733). |
| U9 | holds | `xrGame/CarNew.cpp` `CCar::SVisualCamera::OnMouseMove` (second block still `if (dx)`) | None. |
| U10 | holds | `xrGame/CarDrone.cpp` `CCarDrone::Load` (rotor `I.E->set_DynamicLimits` deref without null check; `R_ASSERT3` on empty `m_rotor_bones` / `m_drive_bones`) | Line cites (:120, :125, :145) drifted by a few lines; content unchanged. |
| U11 | holds | `xrGame/CarDrone.cpp` `CCarDrone::ControlReset` (`m_control_rol = eControlPit_NA`) | None. |
| U16 | holds | `xrGame/ui/UIWindow_script.cpp` `script_register` (`AttachChild` with `adopt<2>`, `AttachChildKeepOwner` without); `ui/UIWindow.cpp` `CUIWindow::DetachChild` (auto-delete child queued in `m_ChildWndToDelete`), `CUIWindow::CollectGarbage`, `CUIWindow::~CUIWindow` (`VERIFY(!(GetParent()&&IsAutoDelete()))`) | The `VERIFY` sits in `~CUIWindow`, not at a separate guard site; `UIWindow.cpp:163` / `:329-331` drifted. |
| U17 | holds | `xrGame/player_hud.h` `attachable_hud_item` ctor (no `final_anim_speed` in init list) and member; `player_hud.cpp` `attachable_hud_item::anim_play` (only writer); `HudItem.cpp` `CHudItem::UpdateCL` (cvar branch reads it), `CHudItem::HudItemData` (lazy `xr_new`); cvar `scale_hud_motion_marks_by_speed` (`HudItem.cpp`, `console_commands.cpp`, default `FALSE`) | None. Note `08_2026.10.11.md` says `b86d733f4` "reverts the additive-animation / motion-mark-cvar set" — the cvar and this branch are still present at HEAD, so that revert did not remove this cvar. |
| U18 | holds | `xrGame/Actor.cpp` `CActor::GetVisibility` (integrates per call), free `GetActorVisibility` (UI); `script_game_object_inventory_owner.cpp` `CScriptGameObject::GetActorVisibility`; binds in `script_game_object_script3.cpp` (`get_actor_ui_luminosity`, `get_actor_visibility`) | The doc names `script_game_object_inventory_owner.cpp:2700-2710` as the binding; that is the implementation — the `.def` rows are in `script_game_object_script3.cpp`. |
| U19 | holds | `xrGame/ui/UIMainIngameWnd.cpp` `CUIMainIngameWnd::Draw` (`!IsGameTypeSingle()` branch) | None. |
| U20 | holds | `xrGame/ui/UIWindow.cpp` `CUIWindow::FindChild`; `UIWindow.h` `CUIWindow::WindowName` (returns `shared_str` by value); `xrCore/xrstring.h` `operator==(shared_str, shared_str)`; `xrCore/xrstring.cpp` `str_container::dock` (`nullptr` for null) | Line cites drifted (`FindChild` now ~:772). |
| U21 | holds | `xrGame/console_registrator_script.cpp` static `console_execute` (≤8 `lua_getstack`/`lua_getinfo` + `xr_sprintf`) | None. |
| U22 | holds | `xrGame/ui/uiscriptwnd_script.h` `CWrapperBase<T>::OnMouseAction` (`call_member<bool>(this, "OnMouse", …)`) | None. |
| U24 | holds | `xrGame/Car.cpp` `CCar::AlwaysTheCrow` (`CAR_NEW` → `TRUE`) | None. |
| U25 | holds | `xrGame/ui/UIMapWnd.cpp` `CUIMapWnd::SendMessage` (replays `AddSpotProperties` into `m_UIScratchBox`), `CUIMapWnd::AddSpotProperties` (calls `pda.property_box_add_properties`) | None. Side note (not in the row): the replay calls `m_UIScratchBox->RemoveAll()`, which runs `ClearSubmenus`, so a listener calling `AddSubmenu` on the scratch box detaches an auto-delete child each click — same lifetime class as U5. |
| U28 | **changed** — fix `2455735d6` (ancestor of HEAD; no later commit touches `ModelPool.cpp` / `modelpool.h`) is in the tree; residuals still hold, one is wider than written | `xrGame/Level.cpp` `CLevel::ProcessPrefetchEvents` (calls `::Render->models_PrefetchOne`), `CLevel::CLevel` (`thread_spawn`), `CLevel::~CLevel`; `Layers/xrRenderPC_R4/r4.cpp` `CRender::models_PrefetchOne` → `Layers/xrRender/ModelPool.cpp` `CModelPool::Prefetch_One`, `CModelPool::Create`, `CModelPool::Instance_Find`, `CModelPool::Instance_Duplicate`, `CModelPool::Instance_Register`, `CModelPool::CreateChild` (reads `bAllowChildrenDuplicate`), `CModelPool::DeleteInternal`, `CModelPool::Delete`, `CModelPool::DeleteQueue`, `CModelPool::Discard`, `CModelPool::ClearPool`, `CModelPool::Destroy`; `modelpool.h` `CModelPool::PoolLock` / `ModelsLock`; third writer `xrGame/ai/monsters/bloodsucker/bloodsucker.cpp` `CAI_Bloodsucker::predator_start` / `predator_stop` (`cNameVisual_set`) on `XRay::Engine::GameThread` (`EngineThreading.cpp`, scheduler block) | Code now does: `PoolLock` (critical section) around every `Pool` / `Registry` / `ModelsToDelete` operation, never held with `ModelsLock`; `bForceDiscard` / `bAllowChildrenDuplicate` are file-static `thread_local`; `Discard`, `Instance_Register`, `Destroy` destroy visuals outside `ModelsLock`; `Instance_Duplicate` takes `refs++` under the exclusive `ModelsLock` (after `N->Copy(V)` and `N->Spawn()`). Residuals re-read: (1) no ref on `Base` between `Instance_Find` (shared lock, released on return) and `Instance_Duplicate` — holds, and the window includes `Copy` + `Spawn` of the base before `refs++`; (2) `~CLevel` not joining — holds and is wider than "a `Prefetch_One` in flight overlaps the unload": `~CLevel` `xr_delete`s `spawn_events`, `spawn_events_data`, `prefetch_events`, `prefetched_models` without `prefetch_lock` and only then sets `closeSignal` + signals; a thread mid-batch writes `prefetched_models->insert` and `spawn_events->insert` / `spawn_events_data->emplace` into freed objects, and `closeSignal` / `prefetch_lock` themselves are `CLevel` members (`Level.h`) the thread dereferences after the level is gone; (3) double count of the duplicate-path instance (`Instance_Register` `M.refs++` + `Instance_Duplicate` `refs++`) — holds. The "Fix applied 2026-10-01, not yet built or run" wording: no doc records a build or run (`docs/audits/upstream_contribution_candidates_2026-10-12.md` also says "never built/run"); **but** the memory note for the 2026-10-05 3DSS peer CTD says that exe (PE ts `6AC2C1E9`) included `2455735d6` — see contradictions file. Line cites all drifted. |
| U29 | holds | `xrEngine/SkeletonMotions.cpp` `motions_container::dock` (`container.find` + `insert`, no lock), `motions_container::clean`, `motions_container::has`; caller `shared_motions::create` ← `Layers/xrRender/SkeletonAnimated.cpp` `CKinematicsAnimated::Load` | None. No commit has touched `SkeletonMotions.cpp/.h` since the 1.5.2 import except `7746a8a2b` / `346756931` (pre-merge, unrelated). |

## Upstream companion-script rows

| id | verdict | anchors (file + function) | wrong / stale claims |
| --- | --- | --- | --- |
| U4 | holds | `gamedata/scripts/options_modded_exes_optimizations.script` option table rows `r__tex_evict_age_frames` / `r__tex_evict_batch_size` (`def = 1024`); C++ defaults + ranges in `Layers/xrRender/xrRender_console.cpp` (`ps_r__tex_evict_age_frames = 1800`, 300..36000; batch 200, 10..1000); `xrEngine/xr_ioc_cmd.h` `CCC_Integer::Execute` | None; still no `r__tex_evict_interval` row. |
| U12 | holds | `gamedata/scripts/lua_help_ex.script` HUD-inertia entries (`bool set_hud_inertion_enabled()`, `void hud_inertion_enabled(bool)`); `xrGame/script_game_object_script3.cpp` `.def("hud_inertion_enabled")` / `.def("set_hud_inertion_enabled")`; `script_game_object.h` `CScriptGameObject::hud_inertion_enabled` (getter) / `set_hud_inertion_enabled` | Line cites drifted (`lua_help_ex.script` ~:1110, bind ~:581). |
| U13 | holds | `gamedata/scripts/aaaa_script_fixes_mp.script` `ActorMenu_on_item_focus_receive` (`if not ((#focus_tbl > 0) or (inventory and …))`) | Line cite drifted (~:682). |
| U14 | holds | `aaaa_script_fixes_mp.script` the `item_weapon.attach_scope` and `item_weapon.on_item_drag_dropped` wrappers (no `pcall`), `item_weapon.check_scope` wrapper (reads the stash) | None. |
| U15 | holds | `xrGame/script_game_object_script3.cpp` `.def("move_to_slot", &CScriptGameObject::MoveItemToSlot)`; caller `aaaa_script_fixes_mp.script` (2-arg `db.actor:move_to_slot(obj, 14)`, PDA-open helper); `xrEngine/stdafx.h` `LUABIND_NO_ERROR_CHECKING` under `#ifndef DEBUG` | Vanilla callers (`ui_inventory.script`, `ui_pda_npc_tab.script`) are base-game files, not in the repo — not re-read. |
| U23 | holds | `gamedata/scripts/callbacks_gameobject.script` `_G.COnBeforePlayScriptSound` (builds `{ volume_mult = 1 }` per call); `xrGame/script_sound.cpp` static `script_sound_hook_volume_mult` (called from `CScriptSound::Play*` / `PlayNoFeedback`) | Line cites drifted (callbacks ~:752). |
| U26 | holds | `gamedata/configs/text/` — only `eng/`, `rus/` (both carry `ui_mm_modded_exes.xml`) | None. |

## xrRazom rows

| id | verdict | anchors (file + function) | wrong / stale claims |
| --- | --- | --- | --- |
| X1 | holds | `xrRazom/gamedata/scripts/xrr_patch_effects.script` `apply_level_hooks` (the `level.add_cam_effector` wrapper sends `fov` only), `OnWorldEffector` (peer replay, `K_CAM` branch); `xrGame/level_script.cpp` `add_cam_effector` overloads (4–8 args) + their `def` rows | None. |
| X2 | holds | `xrGame/xrRazom/mirror/xrr_mirror_apply.cpp` `apply_firing_state` (raw `SetState(eReload)` / `SetState(eIdle)`), `apply_weapon_state_sync` (raw `SetState(eReload)` + `SetReloadState`); `xrGame/HudItem.h` `CHUDState::SetState`; `xrGame/Weapon.cpp` `CWeapon::OnStateSwitch` (fires `_G.CAI_Stalker__OnWeaponReloadStart/Stop` for a `CAI_Stalker` parent) | "Both mirror reload transitions" — there is now a third raw site, `apply_weapon_state_sync`, and a raw `SetState(eIdle)` before `FireStart` in the same file. "No subscriber today" still true: only `callbacks_gameobject.script` (definition) and `lua_help_ex.script` mention `npc_on_weapon_reload_start/stop`. |
| X3 | holds | `xrRazom/gamedata/scripts/xrr_net_client.script` `OnPlaySound` (`snd:play_no_feedback(anchor, …)`); `xrGame/script_sound.cpp` `CScriptSound::PlayNoFeedback` → `script_sound_hook_volume_mult` | Line cites drifted. |
| X4 | holds | `xrGame/xrRazom/net/xrr_rpc_npc_hit.cpp` `xrr_handle_npc_hit_peer` (self fallback `attacker = ea`; fx only when `smart_cast<CBaseMonster*>(attacker)`), `xrr_apply_monster_hit_fx` | The `**new**` tag is stale (recorded 2026-09-30). |
| X5 | holds | `gamedata/scripts/aaaa_script_fixes_mp.script` `anomaly_restrictor_update` (`device().cam_pos`, `150 + radius * 2`), registered on `actor_on_update` inside the `on_loading_screen_dismissed` callback | Line cite drifted. |
| X6 | holds | `xrGame/ai/monsters/pseudogigant/pseudo_gigant.cpp` `CPseudoGigant::actor_dodges_stomp`; `xrRazom/net/xrr_rpc_monster_ability.cpp` `xrr_apply_monster_ability_effect`; `xrGame/Actor_Movement.cpp` `isActorAccelerated` (`AllowAccelDuringLookOut`); `xrGame/step_manager.cpp` `CStepManager::update` (peer bubble at `g_step_sound_distance`); cvar rows in `console_commands.cpp` (`step_sound_distance`, `step_particle_distance`, `snd_max_distance_multiplier`, `snd_max_ai_distance_multiplier`, `npc_relaxed_idle_mode`, `npc_dont_drop_weapons_on_death`) | "the NPC relaxed-torso idle cvar" is `npc_relaxed_idle_mode` — name it. |
| X8 | holds | `xrRazom/gamedata/scripts/xrr_ui_peer_faction.script` (char-select loadout tooltips); mod `D:\GAMMA\mods\279- Crafting Info in Tooltips - Utjan\gamedata\scripts\zzz_craft_use_in_tooltip_mcm.script`: file-scope `utils_ui.UIInfoItem.Update` wrapper → `getCraftableItems` (`ini_craft:section_for_each`), `ini_craft` assigned only in `on_game_start` | None; no xrRazom patch for the mod exists. Mechanism refined: the tooltip wrapper is installed at file load, the ini only at `on_game_start`. |
| X10 | retire (user) | `xrGame/xrRazom/sync/xrr_container_sync.cpp` `xrr_defer_item_props` (deadline = `Device.dwTimeGlobal + deadline_ms`), `xrr_defer_child_props` (120 s `HOLDER_ONLINE_PROPS_DEADLINE_MS` when the holder is `awaiting_online`), `xrr_tick_pending_item_props` (the `pending item props EXPIRED` `Msg`; also `DROPPED … recycled id`); default `deadline_ms = 2000` in `sync/xrr_container_sync.h` declaration; 120 s literal in `player/xrr_pending_restore.cpp` `XrrPendingRestore::inject_at_world_create`; ticked from `net/xrr_net_manager.cpp` `XrrNetManager::run_frame_polls` | The row's sites are stale: `xrr_item_join.cpp` no longer defers, the `xrr_container_sync.cpp:651` 120 s site is gone (it is `xrr_defer_child_props` now), `drain_deferred_online` and `reconcile_set` no longer exist, and the tick now drops a missing-CSE entry silently (release). Proposed "Fixed since recorded" text is accurate as written; see the X10 section. |
| X11 | holds (not root-caused) | `xrGame/xrRazom/sync/xrr_possession.cpp` the promote path that logs `[possess] promote: id … in no lease record but free — adopted` (lease-less branch beside the `TAKEN on host` and `spawn … FAILED` branches) | None checkable statically. |
| X12 | changed wording | `xrRazom/gamedata/scripts/xrr_core.script` `_G.alife_release` (prints `!ERROR: alife_release \| no server object!` after `callstack()`), `_G.alife_release_id` (`alife_release(alife_object(id), msg)`); `xrGame/xrServer_process_event_reject.cpp` `xrServer::Process_event_reject`; `xrServer_process_event.cpp` `xrServer::Process_event` (`GE_TRADE_SELL` / `GE_OWNERSHIP_REJECT` / `GE_LAUNCH_ROCKET`); `xrServer_process_event_destroy.cpp` `xrServer::Process_event_destroy` (inline reject, `send_message = false`) | `xrr_core.script:149` `alife_release_id`: the error line is printed by `_G.alife_release`; `alife_release_id` is a one-line wrapper that hands it `alife_object(id)` (nil once the CSE is gone). "preceded by `ERROR on rejecting`" reads as cause; the engine doc shows it is an independent vanilla reject for an already-gone id. See the X12 section. |

## Fixed since recorded / withdrawn / unverifiable

| item | verdict | anchors | notes |
| --- | --- | --- | --- |
| `FS_Path::_set` | still fixed (`081ebf453`) | `xrCore/LocatorAPI_defs.cpp` `FS_Path::_set` (publish new strings, old ones leaked) | — |
| `CEnemyManager` hit-redirect | still fixed (`8f0b48544`) | `xrGame/enemy_manager.cpp` `CEnemyManager::CEnemyManager` (inits), `set_visible_enemy_bias` (no longer touches redirect), `set_hit_redirect` | — |
| `UIMotionIcon.cpp` include | still fixed (`8f0b48544`) | `xrGame/ui/UIMotionIcon.cpp` file head (`float GetActorVisibility();`) | — |
| negative stagger | still fixed (`0fbaa748c`) | `xrGame/Actor.h` `CActor::lock_accel_from_monster_hit` (`_max(time, 0.f)`) | — |
| `add_cam_effector` length | still fixed (`74771081c`) | `xrr_patch_effects.script` `apply_level_hooks` (returns `length`) | — |
| monster-fx gate | still fixed (`892ce8213`) | `xrr_rpc_npc_hit.cpp` `xrr_handle_npc_hit_peer` | — |
| X9 | still fixed (`4f17ea961`) | `xrr_patch_common.script` `patch_minigun_avatar_target` | — |
| X13 | still fixed (`eb74ec4c1`) | `net/xrr_msg_table.h` row `MOUNTED_GUN_STATE`; `sync/xrr_mounted_gun_sync.cpp` | — |
| `on_loading_screen_dismissed` | still fixed (`526e19a93` in `968b6d19d`) | `gamedata/scripts/callbacks_gameobject.script` `_G.OnLoadingScreenDismissed = doOnce(…)`; `_g_patches.script` `_G.doOnce`; `xrGame/alife_simulator.cpp` free `restart_all` (returns early under `keep_lua`); restrictor registration in `aaaa_script_fixes_mp.script` inside the `on_loading_screen_dismissed` callback | line cites drifted |
| U27 | still fixed (`0dc5fb8e3`) | `Layers/xrRender/xrRender_console.cpp` `CMD4(CCC_Vector3, "ssfx_gloss_minmax", …)` | — |
| vid_modes / open-file lock / THM loader | still fixed (`92aea874f`, `66549d2fa`, `72c949813`, `5656a9375`) | not re-traced beyond SHA ancestry | — |
| "Not a defect" B1 `dwReference == 1` | still withdrawn | `EvictStalledTextures` | — |
| B2 `CCar::Use` | still withdrawn | `xrGame/Car.cpp` `CCar::Use` (`if (m_remote_control)` branch) | — |
| B3 `db_online_monsters` | still withdrawn | `xrGame/GameObject.cpp` `CGameObject::net_Destroy` (`_G.CGameObject_NetDestroy`); `aaaa_script_fixes_mp.script` `track_monsters_on_spawn` / `track_monsters_on_destroy` registration | line cites drifted |
| B7 script-sound volume | still withdrawn | `xrSound/Sound.h` `ref_sound::set_volume` (acts only on `_feedback()`) | — |
| B7 `CUIComboBox` | still withdrawn | `xrGame/ui/UIComboBox.cpp` `CUIComboBox::OnRender` (early-out unless list shown) | — |
| B1 `set_aim_params` VERIFY | still withdrawn | folded into U6 | — |
| three peer NOPs | still withdrawn, lines still present | `xrRazom/gamedata/scripts/xrr_patch_client.script` (`xr_logic.create_items`, `bind_anomaly_field.load_state`, `pda.npc_on_net_spawn` = `NOP`) | "The three lines can go" still applies. |
| Unverifiable: U1, U2, U22, U3 | unchanged | — | still runtime-only questions |

## X10 — retirement text confirmed

Proposed "Fixed since recorded" line is accurate:

> X10 — no `pending item props EXPIRED` in any peer log since creation rows (2026-10-21); retired by
> the user 2026-10-30. The queue (`xrr_defer_item_props`) and its wall-clock deadline remain in code.

Code check: `xrr_defer_item_props` and `xrr_tick_pending_item_props` are in
`src/xrGame/xrRazom/sync/xrr_container_sync.cpp` (declared in `xrr_container_sync.h`, default
`deadline_ms = 2000`); the deadline is `Device.dwTimeGlobal + deadline_ms`, 120 s via
`HOLDER_ONLINE_PROPS_DEADLINE_MS` in `xrr_defer_child_props` and the literal in
`XrrPendingRestore::inject_at_world_create` (`player/xrr_pending_restore.cpp`). The `EXPIRED` `Msg` is
in `xrr_tick_pending_item_props`. "Creation rows" = `976f8fa55` (2026-10-21, stage 7b-2). Optional
addition to the line: "anchor: `sync/xrr_container_sync.cpp` `xrr_tick_pending_item_props`". The X10 row's
mechanism text should go with the row — its anchors (`xrr_item_join.cpp` defer, `drain_deferred_online`,
`reconcile_set`) no longer exist.

## X12 — reconciled wording (proposal)

| id | where | mechanism | exposure | severity | from |
| --- | --- | --- | --- | --- | --- |
| X12 | `xrr_core.script` `_G.alife_release` (via `_G.alife_release_id`) | Two host releases of an id whose CSE is already gone: `_G.alife_release_id` passes `alife_object(id)`, nil, and `_G.alife_release` prints `ERROR: alife_release \| no server object!`. Callers: `state_mgr_animation.process_special_action` and `item_weapon.ammo_aggregation`. The second is preceded by vanilla's `! ERROR on rejecting: entity not found` (`xrServer::Process_event_reject`), which is a reject naming an id already destroyed — logged and ignored, and not produced by an online release ([alife-objects-ids.md](../../engine/alife-objects-ids.md)). Both lines name an already-released id; who released it first and who sent the reject are untraced. | host with peers | latent | session log |

## Candidate new rows

### Car-gun bones-thread race — do not add (moot)

- How a model gets onto the bones thread: `XRay::Engine::CalculateBonesThread` (`xrEngine/EngineThreading.cpp`)
  runs `g_SpatialSpace->q_sphere` over `STYPE_RENDERABLE | STYPE_RENDERABLESHADOW` around the camera
  (plus xrRazom's per-peer spheres) and takes every renderable whose visual `dcast_PKinematics()`s. A
  car is a renderable with a `CKinematics` visual, so the car's IKinematics (which the car gun drives,
  `m_object->Visual()`) **is** on the list.
- When it runs: `CRenderDevice::on_idle` (`xrEngine/device.cpp`) calls `FrameMove()` (→ `seqFrame` →
  `IGame_Level::OnFrame`, registered on `seqFrame` in `IGame_Level::Load`, not on `seqFrameMT` → `CObjectList::Update` → `CCar::UpdateCL` → `CCarWeapon::UpdateCL`) first,
  and only afterwards posts `CalculateBonesThread` (or runs it inline when `mt_calc_bones` is off) to
  `secondary_tasks`; `secondary_tasks.wait()` joins it before the frame ends. So the main-thread
  `CalculateBones(TRUE)` and the bones thread never overlap in time.
- Re-entry guard anyway: `CKinematics::CalculateBones` (`Layers/xrRender/SkeletonRigid.cpp`) takes the
  per-model `UCalc_Mutex` around `Bone_Calculate`; the `UCalc_Time` early-out before the lock is a
  benign read. `CCarWeapon::UpdateCL`'s `CalculateBones_Invalidate` writes `UCalc_Time` unlocked, and
  `UpdateBarrelDir` reads `LL_GetTransform` unlocked, but neither has a concurrent writer under the
  frame order above.
- Residual (not a row): a scheduler (`GameThread`) path that touched the car's bones would race, but
  `CCarWeapon` work is all in `UpdateCL`. Recommend closing the `code_issues_to_revalidate.md` row as
  "moot: frame order + `UCalc_Mutex`".

### U30 — shader-registry resurrection race (add)

| id | where | mechanism | exposure | severity | xrR | from |
| --- | --- | --- | --- | --- | --- | --- |
| U30 | `Layers/xrRender/ResourceManager.cpp` `CResourceManager::_CreateElement`, `_CreateShader`, `_DeleteElement`, `Delete(const Shader*)`; `Layers/xrRenderDX10/dx10ResourceManager_Resources.cpp` `_CreatePass`, `_DeletePass`, `_CreateTexture` / `_DeleteTexture`; `xrCore/xr_resource.h` `resptr_base::_dec` | The last `_dec` drops the count to 0 outside any lock and only then deletes; the destructor (`Shader::~Shader` → `Delete(this)`, `ShaderElement::~ShaderElement` → `_DeleteElement`, `SPass::~SPass` → `_DeletePass`, all in `Shader.cpp`) takes `creationGuard` to unregister. Between those two points a `_Create*` on another thread (holding `creationGuard`) still finds the entry by `equal()` / name, returns it, and the caller's `resptr` increments 0 → 1; the destructor then completes and the caller holds a freed object. Nothing in the create path checks the refcount. Concurrent creators exist: visual loads on the prefetch thread (U28) and on the `GameThread` scheduler, while the main thread releases. Same shape as U2's texture side. | solo/host/peer; MT build | latent UAF (render) | no | code-issue table; session log 2026-10-05 |

### U31 — immediate shader swap during a render (add)

| id | where | mechanism | exposure | severity | xrR | from |
| --- | --- | --- | --- | --- | --- | --- |
| U31 | `Layers/xrRender/FBasicVisual.cpp` `dxRender_Visual::SetShaderTexture` / `ResetShaderTexture`; callers `xrGame/script_game_object.cpp` `CScriptGameObject::SetShaderTexture` / `ResetShaderTexture` (Lua `set_shader` / `reset_shader`), `script_attachment_manager.cpp` `script_attachment::SetShaderTexture` / `ResetShaderTexture`, `ModelPool.cpp` `CModelPool::DeleteInternal` (pooling a registered visual); draw lists `Layers/xrRender/r__dsgraph_types.h` `DSGraphItem::pSE` (raw `ShaderElement*`), consumed in `r__dsgraph_render.cpp` `CDSGraphManager::r_dsgraph_render_graph_sorted` (`RCache.set_Element(item.pSE)`) | `shader.create(...)` replaces the visual's `ref_shader` at once (`resptr_core::_set`: new `_inc`, then the old `_dec` inline); when that visual held the last reference the old `Shader` and its `ShaderElement`s are freed immediately, with no `g_bRendering` check (contrast `CModelPool::Delete`, which defers to `ModelsToDelete` while rendering). Draw lists captured at the start of `CRender::Render` keep the raw `ShaderElement*` until the pass that draws them. Concurrent swappers exist during `Render()`: Lua on the `GameThread` scheduler (an NPC slot change → `actor_on_changed_slot` → `z_3dss_shader_switcher`, per `docs/gamma/mods/3dss.md`) and the prefetch thread's `Delete` → `DeleteInternal` → `ResetShaderTexture` (its `g_bRendering` test and the render start are not ordered). Matches the 2026-10-05 peer CTD (`CBackend::set_Element` ← `r_dsgraph_render_ScopeSorted` ← `CRenderTarget::phase_3DSSReticle`, freed `pSE`), but no swap is shown at that moment. | solo/host/peer; mods calling `set_shader` (GAMMA 3DSS) | crash (UAF in a render pass) | no | session log 2026-10-05; code-issue table |

### U32 — scope-lens shaders queued without an `fl_hud` check (add, low)

| id | where | mechanism | exposure | severity | xrR | from |
| --- | --- | --- | --- | --- | --- | --- |
| U32 | `Layers/xrRender/r__dsgraph_build.cpp` `CDSGraphManager::r_dsgraph_insert_dynamic` (`switch (sh->flags.iScopeLense)`); consumers `r__dsgraph_render.cpp` `CDSGraphManager::r_dsgraph_render_hud` (`mapHUD`, `mapScopeHUD`), `CDSGraphManager::r_dsgraph_render_ScopeSorted` (`mapScopeHUDSorted`) ← `r4_R_render.cpp` `CRender::render_Reticle` ← `CRenderTarget::phase_3DSSReticle` | Cases 1, 2 and 3 push the visual into the HUD / scope lists and `return` without testing `i_mask[fl_hud]`, so a lens shader on a world visual (an NPC's or a dropped weapon, which `z_3dss_shader_switcher` gives reticle shaders) is drawn in a HUD-projection pass with its world matrix. That puts world-object shader elements — whose shaders the scheduler can swap (U31) — into the reticle pass. Not just case 3: all three cases lack the check. Whether a world visual carries `iScopeLense != 0` in practice depends on the mod's shaders (unchecked). | solo/host/peer with `r__3Dfakescope 1` and 3DSS lens shaders on world models | wrong render; widens U31 | no | session log 2026-10-05 |

Note on U32: `mapScopeHUDSorted` is cleared only by its own draw (`r_dsgraph_render_graph_sorted(…, true)`),
which runs only when `scope_3D_fake_enabled`; `mapScopeHUD` likewise only inside that branch. Turning the
option off mid-session would leave entries (raw `pSE`) queued across frames. Not traced further.

## Cross-check with `08_2026.10.11.md`

- "Upstream defects found": U27 fixed, U1/U2/U3, U15, U26, the three newly-fixed items — all reflected
  in `known_defects.md`. **Missing:** the duplicated `PROF_EVENT("CBaseMonster::feel_sound_new")`
  (`xrGame/ai/monsters/basemonster/base_monster_feel.cpp`, still twice at HEAD) and "`thread_spawn_ex`
  left with no callers" (`xrCore/_math.cpp`, still defined, no caller). Both harmless; suggest one
  cosmetic line under "Upstream engine" or leave them in `08` only.
- "Our follow-up commits" (`c7d582ea6`, `e16586e58`, `42d25822f`, `94dcc7ef9`, `81886cb97`) are
  fixes, not defects — no known_defects row expected. "Later gaps" (aura-params sync, melee-strike
  mirroring, `dynamic_items_by_level` fallback, SSRS `ReloadMagazine` / `AddCartridge` never calling
  `xrr_on_weapon_reload`) have no row; only the `npc_dont_drop_weapons_on_death` corpse gap is in X6.
  They are xrRazom gaps, so they belong in the guides' known gaps rather than here — decide where.
- U17 vs `08`: `08` says `b86d733f4` reverts "the additive-animation / motion-mark-cvar set". The
  revert ("Invert scale_hud_motion_marks Cvar; additive animations; and item motion marks") undoes
  the inversion to `disable_scale_hud_motion_marks_by_speed` (`ce04d1ff6`) and restores the original
  `scale_hud_motion_marks_by_speed` (default off), so U17 stands as written.
