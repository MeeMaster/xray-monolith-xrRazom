# Known defects after the 2026.7.6 → 2026.9.12 merges

Every defect claim from `01_…07_*.md` and the upstream-callback notes in
`docs/gamma/HOOK_SURFACE.md`, re-derived from the code at `6ac9c0f4c`
(`upstream/modded-exes-2026.9.12`), 2026-09-30. Line numbers are current.

Exposure: **solo** = also vanilla single-player; **host** / **peer** = a co-op
machine; **GAMMA** = only matters with the mod set. Default-on unless a cvar or
opt-in is named. "xrR" = whether xrRazom code sits on the path.

## Still holds

### Upstream engine

| id | where | mechanism | exposure | severity | xrR | from |
| --- | --- | --- | --- | --- | --- | --- |
| U1 | `dx10SH_Texture.cpp:58-64` `~CTexture`; `ResourceManager.cpp:547-650` `EvictStalledTextures` | The dtor runs `Unload()` unguarded and only then takes `creationGuard` in `_DeleteTexture` (`dx10ResourceManager_Resources.cpp:664`). The eviction pass holds the guard while it calls `tex->Unload()` (:636) on a texture with one reference; the last-ref release (`xr_resource.h:72`, any thread) can run at the same time. `GameThread` (`device.cpp:508`, body `EngineThreading.cpp:246`: scheduler + Lua GC steps) runs in parallel with the main-thread render that calls the pass (`r4_R_render.cpp:98`), so a luabind UI window collected there is a concrete concurrent deleter. `~STextureList` (`Shader.cpp:15-18`) holds the guard only inside `_DeleteTextureList`; its `ref_texture` members destruct after it returns, so the `CTexture` delete is unguarded. | solo/host/peer; cvar `r__tex_evict_enabled`, default off | latent crash (double `_RELEASE`) | no | B1, B4 |
| U2 | `dx10SH_Texture.cpp:159-192` `apply_load`; `dx10ResourceManager_Resources.cpp:645-655` `_CreateTexture` | `apply_load` tests `bLoading` on the calling thread, but only `Load()` (:481-486) sets it on the worker, so binds between queue and start queue duplicate loads and `Load`'s own check is not atomic. Both task lambdas hold a raw `CTexture*`; no `textures_load_tasks.wait()` exists anywhere, and `~CTexture` waits only while `bLoading` is already true, so a texture released between queue and start is used after free. The `_CreateTexture` capture predates the merges (`29181062f`) and is default-on. | solo/host/peer; default-on for new textures, evicted ones behind the cvar | latent UAF / duplicate load | no | B4 (widened) |
| U3 | `ResourceManager.cpp:625`; `dx10SH_Texture.cpp:294` | `dwLastUsedFrame` is written only in `CTexture::Apply`, so a precached texture never bound reads 0 and is evicted on the first pass once `dwFrame ≥ age`; precache work is thrown away and the first bind reloads. | solo/host/peer; cvar, default off | perf (hitch) | no | B1 |
| U5 | `UIPropertiesBox.cpp:78-96` `AddSubmenu`; `UIPropertiesBox_script.cpp:25` | Returns a raw pointer bound without `adopt`; the child is `SetAutoDelete(true)` and `RemoveAll` → `ClearSubmenus` (:155-166) detaches it, so the next `CollectGarbage` frees an object Lua may still hold. `R_ASSERT2(GetParent())` (:80) is a release-mode fatal when called before attach. No caller in vanilla, companion or xrRazom scripts. | any machine, Lua API misuse | latent UAF / fatal | no | B1 |
| U6 | `visual_memory_manager.h:131` `set_vision_speed`; `ai_stalker_inline.h:144-150` `set_aim_params` | `(value < 0.f) ? 0.f : value` passes NaN, which poisons `get_visible_value` (:368, :378) so the NPC never sees. `set_aim_params` has no validation at all (the doc's "debug-only VERIFY" does not exist), so max < min is stored as given. | host (NPC brain), Lua-caller error | latent wrong behaviour | no | B1 |
| U7 | `Car.cpp:95-122` ctor, `Car.h:775` | `m_car_drone` is not initialised under `CAR_NEW`; `xr_delete` in the dtor and every `if (m_car_drone)` rely on `xr_new` zero-fill (`xrMemory_subst_msvc.h:20-33`, `xrMemory_subst_msvc.cpp:39`). No class opts out today. | cars only (no vanilla/GAMMA cars) | latent | no | B2 |
| U8 | `CarDrone.cpp:518` | `CCarDrone_SetPowerEfficiency(int)` while `lua_help_ex.script:609` says float; `0.5` from Lua becomes 0. | drone mods only | wrong behaviour | no | B2 |
| U9 | `CarNew.cpp:215-233` `SVisualCamera::OnMouseMove` | The second block tests `dx` again instead of `dy`; vertical-only mouse movement is ignored. | cars only | wrong behaviour | no | B2 |
| U10 | `CarDrone.cpp:84-125` `Load` | `R_ASSERT3` on an empty `rotors` / `drive_bones` list (:125, :145); a rotor bone without a physics element gets NULL from `get_Element` and dereferences it at :120. | cars only, bad drone config | crash | no | B2 |
| U11 | `CarDrone.cpp:319` | `m_control_rol = eControlPit_NA` — same value as `eControlRol_NA`. | — | cosmetic | no | B2 |
| U16 | `UIWindow_script.cpp:205, 208`; `UIWindow.cpp:329-331` | `AttachChildKeepOwner` leaves ownership with Lua; a `SetAutoDelete(true)` child is queued for C++ deletion on detach, then Lua frees it again. The guard is `VERIFY` (`UIWindow.cpp:163`), a no-op in Release. | any machine, Lua API misuse | latent double free | no | B5 |
| U17 | `player_hud.h:316`, `HudItem.cpp:574-583` | `final_anim_speed` is not in the ctor init list (zero-filled) and is set only by `anim_play` (`player_hud.cpp:647`). `HudItemData()` (`HudItem.cpp:970-984`) lazily allocates for any weapon, so with the cvar on a non-HUD weapon (NPC, mirror, avatar) multiplies its mark times by 0 and its motion marks never fire. | solo/host/peer; cvar `scale_hud_motion_marks_by_speed`, default off | wrong behaviour | mirrors/avatars share the NPC path | B6 |
| U18 | `Actor.cpp:2149-2176` `GetVisibility` | Integrates toward the target on every call. Besides the per-frame `UIMotionIcon` read it is bound to Lua (`get_actor_visibility` / `get_actor_ui_luminosity`, `script_game_object_inventory_owner.cpp:2700-2710`), so each script poll advances the meter. | solo/host | cosmetic | no | B6 |
| U19 | `UIMainIngameWnd.cpp:289-299` | `!IsGameTypeSingle()` branch writes 0..100 into a 0..1 field; unreachable in Anomaly. | — | dead code | no | B6 |
| U20 | `UIWindow.cpp:715-730` `FindChild` | `WindowName() == name` builds a `shared_str` per visited node (only `shared_str == shared_str` exists, `xrstring.h:278`; dock = hash + SRW lock). `dock(NULL)` returns nullptr (`xrstring.cpp:53`), so `FindChild(nil)` matches the first unnamed window — `this` when it is unnamed. | any machine | perf (low) / wrong result on nil | no | B7 |
| U21 | `console_registrator_script.cpp:41-62` | Every `exec_console_cmd` walks up to 8 Lua frames with `lua_getinfo` plus a sprintf. No garbage. | host, a mod writing cvars per frame | perf (low) | our calls are event-driven | B7 |
| U22 | `uiscriptwnd_script.h:19-22` | `OnMouseAction` on every Lua-subclassed dialog is a `call_member("OnMouse")`, MOUSE_MOVE included. | GAMMA host with inventory/PDA open | perf | no | B5 |
| U24 | `Car.cpp:542-549` | `AlwaysTheCrow` returns TRUE under `CAR_NEW`; every car updates every frame on every machine. | cars only | perf | peer-side world objects | B2 |
| U25 | `UIMapWnd.cpp:558-582` `SendMessage` | A click replays `AddSpotProperties` for the clicked owner into a scratch box, so `map_spot_menu_add_property` listeners run at menu open and again at click. Vanilla listeners only populate rows and state, so benign; a listener with side effects runs twice. | solo/host/peer, PDA map menu | latent | no (`xrr_patch_fasttravel` wraps the click, not this) | B2 |

### Upstream companion scripts

| id | where | mechanism | exposure | severity | xrR | from |
| --- | --- | --- | --- | --- | --- | --- |
| U4 | `options_modded_exes_optimizations.script:56-64` | `def = 1024` for both eviction tracks: age default is 1800 in C++, batch default 200 with console max 1000; `CCC_Integer::Execute` (`xr_ioc_cmd.h`) rejects an out-of-range value with `InvalidSyntax`, so Default leaves the console at its old value while the UI shows 1024. No `r__tex_evict_interval` row. | solo; options page | cosmetic | no | B1 |
| U12 | `lua_help_ex.script:887-888` | The inertion pair is listed swapped against `script_game_object_script3.cpp:541-542`. | — | doc | no | B3 |
| U13 | `aaaa_script_fixes_mp.script:682-683` | `or` where `and` is meant; with focus entries and no `GetActorMenu()` the loop indexes nil. Reached only if `ActorMenu_on_item_focus_receive` fires without an actor menu. | solo/host/peer | latent Lua error | no | B4 |
| U14 | `aaaa_script_fixes_mp.script:612-628` | The `attach_scope` / drag-drop wrappers stash item and weapon with no `pcall`; a raise inside leaves them for a later `check_scope` (:641-660). | solo/host/peer, after a Lua error | latent | no | B4 |
| U15 | `script_game_object_script3.cpp:272`; callers `aaaa_script_fixes_mp.script:39`, vanilla `ui_inventory.script:1181, 3093`, `ui_pda_npc_tab.script:67` | `move_to_slot` binds only the 3-arg `MoveItemToSlot`. The 2-arg calls work because `LUABIND_NO_ERROR_CHECKING` (`xrEngine/stdafx.h:92-94`, `#ifndef DEBUG`, included by `xrGame/stdafx.h:13`) skips arity and the missing bool reads false. A DEBUG build or a second overload breaks them all. | solo/host/peer | latent | our `CInventory::Slot` calls pass the flag | B5 |
| U23 | `callbacks_gameobject.script:665-671` | `_G.COnBeforePlayScriptSound` builds a table per script-sound play with no subscriber; C++ enters Lua per play (`script_sound.cpp:30-45`). Per play, not per frame. | host | perf (low) | no | B7 |
| U27 | `xrRender_console.cpp:457, 1600` (`d29da9241`, `0b45831b4`, 9.12) | `ssfx_gloss_minmax` became a `CCC_Vector4`, whose parser requires exactly 4 values; GAMMA's SSS 23 writes 3 (`ssfx_wetness.script:50`), so every write fails with "Invalid syntax" and the cvar stays at its default — the SSS gloss sliders do nothing. Seen in the 2026-09-30 GAMMA session on both machines. Not ours to fix: SSS has to follow the new format. | solo/host/peer, GAMMA (SSS 23) | wrong behaviour (visual) | no | session log |
| U26 | `gamedata/configs/text/` | Only `eng` and `rus` exist, so every companion string — the two new `ui_mm_modded_exes` entries included — shows English under the UA locale. Pre-existing for the whole companion. | solo, UA locale | cosmetic | no | B6 |

### xrRazom

| id | where | mechanism | exposure | severity | from |
| --- | --- | --- | --- | --- | --- |
| X1 | `xrr_patch_effects.script:216-227` | The relay sends only `fov` (arg 5); the engine binds 5–8 args (`level_script.cpp:2676-2681`: fov, b_hud, power, speed), so the peer replays with default hud/power/speed. | peer, host-with-peers | wrong behaviour | B7 follow-up |
| X2 | `xrr_mirror_apply.cpp:267, 290`; `Weapon.cpp:3296-3308` | Both mirror reload transitions use raw `SetState` (`HudItem.h:83`, no `OnStateSwitch`), so no `npc_on_weapon_reload_start` fires; the stop fires when the mirror weapon's own `SwitchState` leaves `eReload` (anim end → idle, or an NPC_SHOTS `FireStart` → `eFire`) with a `CAI_Stalker` parent. No subscriber today. | peer | latent | HOOK_SURFACE |
| X3 | `xrr_net_client.script:303-313`; `script_sound.cpp:109-117` | Relayed NPC speech goes through `sound_object:play_no_feedback`, so `on_before_play_script_sound` fires on the peer with the mirror as `obj`; the host's own NPC speech never raises it. A muting subscriber acts on peers only. | peer | latent asymmetry | HOOK_SURFACE |
| X4 **new** | `xrr_rpc_npc_hit.cpp:226-240` | The monster-hit fx gate needs `resolve_obj(attacker_id)` to yield a `CBaseMonster`; when the attacking monster has no mirror the self fallback (`attacker = ea`) applies damage without the claw effector or movement lock. | peer | minor wrong behaviour | this review |
| X5 | `aaaa_script_fixes_mp.script:1016-1024` | Restrictor evasion is evaluated on the host inside `actor_on_update` and gated on `device().cam_pos` (150 m + radius), so monsters near a far peer never evade anomalies; the peer's copy runs on mirrors, which skip the brain. Pre-existing. | host with peers | wrong behaviour (minor) | B3 |
| X6 | `pseudo_gigant.cpp:403-407`, `xrr_rpc_monster_ability.cpp:465`; `Actor_Movement.cpp:610` | Per-machine cvars outside the HELLO fingerprint: `pseudogiant_dodge_stomp_while_falling` is read on whichever machine runs `actor_dodges_stomp` (host for the real gigant, peer for the relayed stomp), so host and peer can disagree on whether a falling peer was hit; `allow_accel_during_lookout` is read on the observing machine, so a leaning avatar can play walk at run speed. | host + peer with differing cvars | wrong behaviour (minor) / cosmetic | B2, B6 |

| X8 | `xrr_ui_peer_faction` (char-select loadout) × `zzz_craft_use_in_tooltip_mcm.script:288` | The char-select UI shows item tooltips at menu time, before that mod's `on_game_start` sets `ini_craft`; each tooltip raises a Lua error (76 in 4 min on the 2026-09-30 peer). Tooltip just lacks craft info. | peer, GAMMA (Crafting Info in Tooltips) | Lua error spam | session log |

## Fixed since recorded

- `FS_Path::_set` NULL window / UAF — merge resolution in `081ebf453` (`LocatorAPI_defs.cpp:88-105`, publish-then-leak).
- `CEnemyManager` hit-redirect fields uninitialised, bias setter wiping them — `8f0b48544` (`enemy_manager.cpp:55-56, 67-68`).
- `UIMotionIcon.cpp` `#include "../actor.cpp"` — `8f0b48544` (forward declaration at :6).
- Negative stagger factor wrapping through the `u32` cast — `0fbaa748c` (`Actor.h:731-737`, `_max(time, 0.f)`).
- `xrr_patch_effects` `add_cam_effector` wrapper dropping the length — `74771081c` (`:226`).
- Peer hit relay applying monster fx for any Wound/Strike — `892ce8213` (`xrr_rpc_npc_hit.cpp:235-236`, `CBaseMonster` gate).
- `on_loading_screen_dismissed` re-firing on a mid-game device reset — upstream `526e19a93` (in `968b6d19d`): `doOnce` per VM (`callbacks_gameobject.script:12`, `_g_patches.script:267`). A load or level change rebuilds the VM (`MakeReconnect` → `KERNEL:disconnect`/`start` → new `CALifeSimulator` → `restart_all` → `script_engine().init()` → `lua_newstate`), so it still fires once per load. Caveat: under the dev flag `-keep_lua` (`alife_simulator.cpp:31-32`) the VM survives, `doOnce` then blocks every later load, and `aaaa_script_fixes_mp.script:1634` never re-registers the restrictor update.

## Not a defect / withdrawn

- `dwReference == 1` textures evictable on age (B1) — that is the mechanism's criterion; reload on the next bind is the design.
- `CCar::Use` returning early on `m_remote_control` (B2) — the flag replaces the old fly-type gate for the same purpose; a remote-controlled car is not entered.
- `db_online_monsters` dangling after a NetSpawn without destroy (B3) — `CGameObject::net_Destroy` fires `_G.CGameObject_NetDestroy` unconditionally (`GameObject.cpp:119`), the pair is registered together (`aaaa_script_fixes_mp.script:1631-1633`), and the table lives in a per-load VM.
- Script-sound hook `set_volume(mult)` replacing a script-set volume (B7) — direction is backwards: `ref_sound::set_volume` acts only on a live feedback (`Sound.h:526-529`), so a script can set volume only after `play()` returns, and the hook's call lands first on a fresh emitter (= ×1.0). The real limitation is the reverse: a script's post-play `.volume =` discards the hook's attenuation (subscriber-only).
- `CUIComboBox` registered in `seqRender` for its lifetime (B7) — `OnRender` (`UIComboBox.cpp:315-325`) early-outs unless the list is open; one virtual call per combobox per frame.
- `set_aim_params` guarded by a debug-only `VERIFY` (B1) — there is no check at all; folded into U6.
- Three peer NOPs in `xrr_patch_client.script` missing by-value callbacks (GAMMA scan) — the assignments are dead but nothing leaks: `xr_logic.create_items`'s only caller `spawn_items` is NOP'd by name (resolved at call time, also in Warfare's copy); the leaked `bind_anomaly_field.load_state` fills `dyn_anomalies`, which on the peer only NOP'd functions read (vanilla and SSS 23); the leaked ZCP `pda.npc_on_net_spawn` writes `last_seen_*` into the peer's own `se_object`, and `xrr_mark_se_object_dirty` ships nothing for a non-item id from a peer. The three lines can go.

## Unverifiable statically

- U1 race — a DEBUG build with `r__tex_evict_enabled 1`, `[TexEvict]` output on, while opening and closing Lua dialogs.
- U2 UAF — a texture released between queue and worker start; the likely trigger is a fast level unload with `r__clear_resources_on_unload` right after a bind.
- U22 cost — Optick on a GAMMA host with the inventory open and the mouse moving.
- U3 hitch size — needs the cvar on and a frame-time trace across an eviction pass.
