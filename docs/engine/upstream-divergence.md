# Engine divergence from upstream

Every engine change that runs without a co-op session, measured against upstream MT `871e24912`
(release 2026.10.11). The kinds — co-op hook, engine fix, engine feature, and the stricter format
rule — are defined in `CLAUDE.md` ("Engine edits: three kinds"). Gated co-op hooks are not listed;
everything ungated is, so this page is both the record of what solo play does differently and the
checklist for an upstream merge.

A new ungated change adds its row in the same commit. **Status:** `accepted` (decided, stays),
`proposed` (classified, awaiting a decision), `owed` (must be gated, moved or restored).

Inventory: 334 changed engine files outside `src/xrGame/xrRazom/` and `src/3rd party/`, read hunk by
hunk against the base; about 430 hunks are gated co-op hooks and about 450 have no behavioural effect
(added methods only co-op calls, includes, logging). Classification confidence is noted where it is
not high.

## Contents

- [Formats](#formats) — save, spawn and wire layout changes.
- [Features](#features) — intended changes a solo player can notice.
- [Co-op runtime that also runs in solo](#co-op-runtime-that-also-runs-in-solo) — infrastructure cost
  with no visible effect.
- [Fixes](#fixes) — defects corrected for everyone.
- [Owed](#owed) — ungated edits that must be gated or restored.
- [Open decisions](#open-decisions)

## Formats

| Id | Change | Function (file), commit | Effect | Status |
| --- | --- | --- | --- | --- |
| S1 | Modular scope index in the weapon spawn state | `CSE_ALifeItemWeapon::STATE_Write` / `STATE_Read` (`xrServer_Objects_ALife_Items.cpp`), `SPAWN_VERSION` (`xrServer_Objects.h`), `peek_graph_vertex` (`spawn_packs.cpp`); `af1ec8f78`, merge `91ae14ff9` | `STATE_Write` appends `u8 m_cur_scope`; `STATE_Read` takes it for version > 128 with bytes left (a Lua-built `utils_stpk` packet ends at the grenade byte); pre-129 saves load with one roll. `SPAWN_VERSION` is 129 (upstream 128) and `peek_graph_vertex` accepts 128–129. **Spends an upstream version number**, which the format rule forbids: an upstream 129 with another field would be misread both ways. Whether an upstream 128 exe reads a 129 save is unverified. Decided 2026-11-10: `SPAWN_VERSION` back to 128, the byte written always and read whenever bytes remain; saves stamped 129 keep loading | owed |
| S2 | Map marks in the save | `CMapMarkManager::save` / `load` (`map_marks.cpp`), `CALifeStorageManager::save` / `load` (`alife_storage_manager.cpp`); `3957c0eef` | Writes `m_data.map_marks` (marks, `next_id`, selection, followed object) only when a mark exists or an object is followed; the binary layout is unchanged. A solo load resets the followed object | accepted |
| S3 | PeerDb sidecar on a solo save | `CALifeStorageManager::save` → `xrr_on_alife_save`; `cefab0eca` | A world with co-op history (PeerDb holds characters) writes `<save>.xrr_peers` beside a solo save, otherwise deletes a stale one; `xrr_reserve_gear_ids_after_load` reserves peer gear ids on load. Gated on history, not on a live session, so a later co-op session finds the peers' characters. User decision 2026-11-10 | accepted |

## Features

| Id | Change | Function (file), commit | Solo effect | Status |
| --- | --- | --- | --- | --- |
| E1 | Relaxed stance and binocular torso slot | `CActor::g_SetAnimation` (`ActorAnimation.cpp`); `9bb4c2e4c`, `f0539eac1`, `fa63c5331` | The third-person body uses the relaxed `norm_*_1` overlays and the relaxed-safemode torso; the binocular torso slot is fixed at 13. A strapped active weapon also poses as unarmed, but only stalkers, mirrors and avatars set `strapped_mode`. User decision 2026-07-09 | accepted |
| E2 | Modular scope survives an offline switch | `CWeapon::net_Spawn`, `sync_cur_scope_to_server`, `set_cur_scope` (`Weapon.cpp`), `CWeaponMagazined::Attach` / `DetachScope`; `af1ec8f78` | A modular optic keeps its index instead of re-rolling when the item goes offline and back; save/load already kept it through `CWeapon::save` / `load`. Format in S1 | accepted |
| E3 | Outfit-change gesture | `CCustomOutfit::OnMoveToSlot` / `OnMoveToRuck` → `xrr_on_outfit_worn_changed` (`CustomOutfit.cpp`), `Spin1Callback` / `ShoulderCallback` (`ActorAnimation.cpp`), `CHudItem::renderable_Render` (`HudItem.cpp`), `CActor::OnChangeVisual`; `247dd6de9`, `36d70cc5e` | Moving an outfit between slot and ruck plays the dressing clip as a torso overlay; while it plays, spine and shoulder pitch are zeroed and the held item's world model is hidden (third-person and shadow). User decision 2026-11-10, same reasoning as E1 | accepted |
| E4 | Seated driver poses | `SActorVehicleAnims::Create`, `play_seated_idle`, `steer_Vehicle` (`ActorAnimation.cpp`, `actor_anim_defs.h`), `CCar::ParseDefinitions` (`Car.cpp`, `Car.h`); `9c8be60ac` | The driver plays `steering_legs_idle` / `steering_torso_*` instead of `steering_idle_<type>_*`. `driver_animation_type` is no longer read, which drops upstream's per-car hook. The lookups are asserting `ID_Cycle`, so an actor visual without these clips is fatal. User decision 2026-11-10: keep the poses, fall back to upstream's `driver_animation_type` set when the clips are missing | accepted; fallback owed |
| E5 | Car exit, chase camera, passenger seats | `CActor::detach_Vehicle`, `attach_Vehicle`, `renderable_Render` (`Actor.cpp`), `GEG_PLAYER_ATTACH_HOLDER` (`Actor_Events.cpp`), `CCar::ParseSeats` (`Car.cpp`); `d306febb5`, `6c1fba545`, `e230ced38` | Exit is box-tested and placed at a door spot, refused if none fits; the chase camera draws the seated body. Every car gets `seat_right,seat_back` passenger places by default; a passenger is seated only when a script attaches the actor to a car someone else drives (low confidence). User decision 2026-11-10 | accepted |
| E6 | PDA map marks, sticky pointers, follow-spot | `CMapMarkManager` (`map_marks.cpp`), `sticky_pointers` (`map_sticky_pointers.cpp`), `CPointMapLocation` (`map_location.cpp`), `CUIMapWnd::SpotSelected` / `ActivatePropertiesBox` / `AddRightClickMapProperties` (`UIMapWnd.cpp`), `CLevel::OnFrame`, `HUDManager.cpp`; `3957c0eef`, `79652b072`, `234d1345f`, `950310068`, `21b616865` | Players can place marks with their own menu; left-clicking a followable non-task spot makes it the arrow target in place of the task arrow; `map_marks.*`, `sticky_pointers.list` and `on_level_map` reach Lua. Two extra per-frame updates. Save in S2. User decision 2026-11-10 | accepted |
| E7 | Debug and tuning commands in release | `CCC_XrrGoto`, `CCC_XrrWoundedDebug`, `CCC_XrrNetSim` (`console_commands.cpp`), the attachment tuner (`UIGameSP.cpp`, `attachable_item.cpp`, `dbg_adjust_attachable_item`); `49c6562cd`, `12ba633d7`, `ddea217ee` | The release console gains a teleport, a forced wounded state and a network simulator; the tuner hooks every key press and render, inert until an item is picked (upstream keeps it under `#ifdef DEBUG`). `xrr_*` settings persist in `user.ltx`. User decision 2026-11-10: available everywhere, like any console cheat | accepted |
| E8 | Crash and window tooling | `xrDebug::do_exit` / `show_fatal_window` (`xrDebugNew.cpp`), `UnhandledFilter` / `save_mini_dump`, `-no_focus` (`xrParams.h`, `HW.cpp`, `dx10HW.cpp`, `Device_create.cpp`, `device.cpp`, `Device_Initialize.cpp`); `54014043d`, `989aad481`, `315ec0877` | The fatal dialog has selectable text and a Copy button; `-full_dumps` and `-no_focus` are opt-in launch flags. User decision 2026-11-10 | accepted |
| E9 | Lua surface | `adopt_dx10sampler` (`dx10ResourceManager_Scripting.cpp`), `ApplyItemEffects` (`ActorCondition.h`); `a7af67769` | 17 shader sampler methods upstream left commented out, and a new actor-condition binding; nothing calls them unless a script does. User decision 2026-11-10 | accepted |
| E10 | auto_load miss cache | `CScriptEngine::no_file_exists` / `add_no_file` (`script_engine.cpp`); `b99d05f98` | Remembers every missing global name, not only the last: fewer registry probes, but the set grows without bound until the VM unloads. User decision 2026-11-10 | accepted |
| E11 | Branding and key actions | `CStringTable::Init` (`string_table.cpp`), `kXRR_TAG` / `kXRR_CHAT` (`xr_level_controller.h`) | The version line and load header carry the xrRazom version; two bindable actions sit before `kLASTACTION`, no-ops off-session | accepted |

## Co-op runtime that also runs in solo

One exe serves solo and co-op, so some co-op machinery runs in every game. None of it changes what a
solo player sees. R1–R4 were accepted 2026-11-10 as the cost of one exe; one Optick capture of a solo
session is owed to confirm the cost is noise. R3 cannot be session-gated: scripts load before any
session exists, and host and peer must run identical sources.

| Id | What runs | Function (file), commit | Cost | Status |
| --- | --- | --- | --- | --- |
| R1 | Steam and GNS start at every launch | `InitEngine`, `destroyEngine`, `Startup` (`xrEngine/x_ray.cpp`); `d26df4753`, `f41361e3d` | Steam API init with `+connect` parsing, GNS init with an async relay warm-up, both shut down at exit; `XrrNetManager` exists in solo, so `xrr_is_host()` (true only without a manager) reads false there | accepted |
| R2 | The per-frame tick | `xrr_tick` in `CActor::UpdateCL` (`Actor.cpp`), `xrr_menu_tick` in `CMainMenu::OnFrame`; `cefab0eca` | `XrrNetManager::update` every solo frame and every main-menu frame; each sub-tick returns early off-session. `xrr_apply_world_create` also runs on every load (resets the id-space generation) | accepted |
| R3 | Mod script rewrites | `CScriptStorage::reinit` / `do_file` (`script_storage.cpp`) → `xrr_rewrite_script_source`; `1819f105b` | Every script load applies the `configs\xrr_rewrites\*.ltx` exact-string rewrites (gamma_ai, nta_brain_game, silent_kills, trader_autoinject, useful_idiots) and adds a `package.loaders` searcher. The rewritten text keeps solo semantics, but solo runs rewritten mod source with a Lua call per rewritten check | accepted |
| R4 | Per-event bookkeeping | `xrr_vehicle_is_kinematic` per `PhDataUpdate` step, car / car-weapon / damage maps (`Car.cpp`), `xrr_on_alife_entity_release`, `xrr_on_object_net_spawn`, missile / heli / artifact sets, `TransferInfo` → `send_info_portion` | A hash lookup or set insert per event; the actor's info portions build a writer addressed to zero peers | accepted |
| R5 | Name-translation map | `TranslateName` (`xrServer_Objects_ALife_Monsters.cpp`) → `xrr_note_name_translation`; `bca999231` | A lock and a map insert per translated name (capped at 8192); names translate at NPC load, often before a session starts, so the map must fill regardless | accepted |

## Fixes

Correct with no co-op at all; each is portable to upstream as-is.

| Id | Defect fixed | Function (file), commit |
| --- | --- | --- |
| X1 | Off-thread visual create/delete race in the model pool | `CModelPool` (`Layers/xrRender/ModelPool.cpp`, `.h`); `2455735d6` |
| X2 | x64 stack overwrite: LZO wrote an 8-byte length into a `u32` | `rtc9_compress` / `rtc9_decompress` (`xrCore/rt_compressor9.cpp`); `a241ff0a8` |
| X3 | CRC32 differed across CPUs (the SSE4.2 path computes CRC-32C), so the HELLO fingerprint could not compare; costs a slower CRC and one shader-cache rebuild | `crc32` (`xrCore/crc32.cpp`); `80fccc934` (accepted earlier) |
| X4 | Use-after-free of four cached best-item pointers after a drop | `CAI_Stalker::OnItemDrop` (`ai_stalker_fire.cpp`); `46937320f` |
| X5 | Dangling dialog in the main-menu render list | `CUIDialogWnd::~CUIDialogWnd` (`UIDialogWnd.cpp`), `CDialogHolder::CleanInternals` (`UIDialogHolder.cpp`); `bae7a52a3` |
| X6 | Tutorial sequencer forwarded input to a receiver cached at start | `CUISequencer` `ForwardTarget` (`UIGameTutorial.cpp`), `~CLevel` (`Level.cpp`), `start_tutorial` (`level_script.cpp`); `059b4ab01` |
| X7 | A detached child kept keyboard capture | `CUIWindow::DetachChild` (`ui/UIWindow.cpp`); `1b081e0fe` |
| X8 | Release `R_ASSERT(attached_objects().empty())` when a torch's parent dies first | `CTorch::net_Destroy` (`Torch.cpp`); `26d061aac` (medium confidence) |
| X9 | Null deref when a weapon owner has no kinematics | `CWeapon::UpdateXForm` (`Weapon.cpp`); `9a008ec94` |
| X10 | Crash on hybrid-GPU gamma when `GetContainingOutput` fails | `CGammaControl::Update` (`xr_effgamma.cpp`); `f4f1c5d87` |
| X11 | Null deref on a trade or reject event for a vanished object | `CAI_Trader::OnEvent` (`ai_trader.cpp`); `97f29d5c8` |
| X12 | `erase(end())` and null deref on a reject for an unknown item | `CInventoryBox::OnEvent` (`InventoryBox.cpp`); `ea1ce7f19` |
| X13 | Dangling car `Owner` after the driver is relcased | `CCar::net_Relcase` (`Car.cpp`); `e230ced38` (medium confidence) |
| X14 | Over-read of malformed event packets; destroy cascades overrunning the 16 KB pack (large-stash crash) | `NET_Event::import`, `NET_Queue::insert` (`NET_Queue.h`), `CLevel::ClientReceive` `M_EVENT_PACK` (`Level_network_messages.cpp`), `xrServer::Process_event_destroy` (`xrServer_process_event_destroy.cpp`); `17577c849` |
| X15 | Path strings freed while level-load readers held them (now leaked, a few bytes per level change) | `FS_Path::_set` (`LocatorAPI_defs.cpp`); `8c21404f6` |
| X16 | Null derefs: script file list `Size()`, `__game_time` with no level, uninitialised `CUIMap::hoveredMap` | `fs_registrator_script.cpp`, `xr_time.cpp`, `ui/UIMap.h`; `0c1fcdb4f`, `8385f8992`, `fee04c037` |
| X17 | Optick builds registered a scope per pool task (Optick UAF); empty in shipping builds | `PROF_WORKER_THREAD` (`profiler.h`); `b69d32dcd` |
| X18 | A negative `DamageStaggerTimeFactor` wrapped to a huge lock time | `CBaseMonster::HitEntity` → `CActor::lock_accel_from_monster_hit` (`base_monster_feel.cpp`); `0fbaa748c` |
| X19 | Mass set on an active body never reached ODE | `CPHElement::setMass` (`PHElement.cpp`); `4b1c6f38a` (medium confidence) |
| X20 | `start` accepted while a quit was queued | `start` command (`xr_ioc_cmd.cpp`); `bf3e15315` |
| X21 | `clear()` logged a Lua error per pending key despite `no_warning` | `CClientSpawnManager::remove` (`client_spawn_manager.cpp`); `5857c05f8` |
| X22 | hud_adjust zoom and scope suppression applied to every rebuilt weapon, not the one in hand (3DSS) | `CWeapon::HudAdjustTargetsThis` (`Weapon.cpp`); `4527af13b` |
| X23 | Windowed `rsAlwaysActive` load ended in a pause nothing released | `CRenderDevice::End` (`device.cpp`); `9bd968234` |
| X24 | Map locations updated twice a frame when the save dialog double-pushed its delegate | `CMapManager::Update` (`map_manager.cpp`); `5592e77ac` |
| X25 | Hit-redirect fields uninitialised; the bias setter reset them | `CEnemyManager` ctor, `set_visible_enemy_bias` (`enemy_manager.cpp`); `8f0b48544` |
| X26 | A click elsewhere left an edit box uncommitted | `CDialogHolder::IR_UIOnKeyboardPress` (`UIDialogHolder.cpp`); `dcacad3ac` (medium confidence) |
| X27 | A dead actor's sight turned a poltergeist into a crow | `CPoltergeist::UpdateCL` (`poltergeist.cpp`); `53c875c4c` (medium confidence) |
| X28 | An NPC-held flare or flashlight could attach to the player HUD | `CFlare::OnStateSwitch` (`flare.cpp`), `CFlashlight::OnStateSwitch`; `5e2d602e5` (low confidence) |

## Owed

| Id | Edit | Function (file), commit | Solo / host effect | Fix |
| --- | --- | --- | --- | --- |
| L1 | Monster override animations | `CControlAnimationBase::update` (`control_animation_base_update.cpp`), `select_animation` (`control_animation_base.cpp`); `f91c15cdf`, `fafbefdb5` | Attack no longer early-returns while an override animation is set, and `SelectVelocities()` is skipped whenever one is: burer gravi/shield/tele, chimera, controller, bloodsucker sleep, attack-on-run | Gate the override term on `xrr_mirror_anim` |
| L2 | Disabled zone particles | `CCustomZone::net_Spawn` (`CustomZone.cpp`); `fdddf4c77` via merge `450270b66` | `\|\| !xrr_zone_state_is_remote()` is always true off-peer, so a zone loaded disabled plays idle particles in solo and on the host; on MT it undoes upstream's `034bcccb9` | Restore plain `if (IsEnabled())` |
| L3 | Poltergeist telekinesis target | `CPolterTele::update_schedule`, `tele_raise_objects`, `tele_fire_objects` (`poltergeist_telekinesis.cpp`); `150863434` | Needs `EnemyMan.get_enemy()`: a polter with no registered enemy stops throwing, one with an NPC enemy throws at the NPC. `tele_find_objects` already falls back to `Actor()` | Fall back to `Actor()` at the other three |
| L4 | Poltergeist detection, controller psy-hit | `CPoltergeist::update_detection`, `get_post_process_factor`, `apply_local_detection_effect` (`poltergeist.cpp`; `3029e05a5`); `CControllerPsyHit::check_start_conditions`, `tube_can_target` (`controller_psy_hit.cpp`; `e0d83b836`), `CController::net_Relcase` (`17f7d3036`); `CMonsterEnemyMemory::update` (`e0d83b836`) | `m_last_actor_pos` is not refreshed during an ignore window; the tint threshold moved from `level > 0.01` to `factor > 0.001` and a failed `check_work_condition` also sets `SetActorVisibility(0)`. Psy-hit targets `xrr_pick_player_target` (in solo, the actor if alive) and deactivates when its target is released. A dead actor no longer feeds monster sound memory | Review against upstream |
| L5 | Money on spawn | `CActor::net_Spawn` (`Actor_Network.cpp`); `9e5571a32` | Money is set only when the balance is 0, so a balance Lua gave earlier beats the saved one | Gate on session |
| L6 | Weapon schedule distance | `CWeapon::shedule_Scale` (`Weapon.cpp`); `e71553f5d` | Any held weapon schedules by its owner's distance, not its own; near-zero visible effect | Owner path only when `xrr_nearest_peer_dist_sq() >= 0` |
| L7 | ini CRC on every load | `CInifile::record_loaded_file` (`xrCore/Xr_ini.cpp`); `9c5fdf4fe` | Every ini load CRCs the file and inserts into a map, used only by the HELLO config diff | Gate or make lazy |
| L8 | Last-chance values overwritten every tick | `xrr_wounded_on_condition_update` → `CEntityCondition::xrr_set_last_chance` (`EntityCondition.h`, `ActorCondition.cpp`); `12ba633d7` | Every solo actor condition tick sets `m_fKillHitTreshold`, `m_fLastChanceHealth` and `m_fInvulnerableTimeDelta` to 0. Anomaly's ltx has them at 0, so vanilla is unaffected, but a mod that sets them loses its values | Save the configured values at spawn and restore those instead of 0, or write only while armed |
| L9 | Artefact shell activation | `CArtefact` `UpdateOnFrame` (`Artefact.cpp`); `f32d720af` | `Activate(false, true)` on an inactive shell before the path-follow acceleration; probably unreachable in solo (low confidence) | Gate on peer world, or confirm unreachable |
| L10 | Actor can-save flag | `CSE_ALifeCreatureActor::can_save` (`xrServer_Objects_ALife_Monsters.cpp`); `0ebd30605` | Returns `flCanSave` instead of `true`. Nothing outside xrRazom clears the flag on the real actor, but it is read from spawn and save data, so an actor record with it clear would silently stop saving | Verify, or return `true` off-session |

## Open decisions

None: every row has a status. Work the decisions left behind:
- S1: move the scope byte off the version number.
- E4: the fallback to upstream's driver animation set.
- R1–R4: one Optick capture of a solo session.
- L1–L10.
