# Engine bridge cleanup: `core/xrr_engine_bridge.h`

**Status: built and confirmed in-game; [Decisions](#decisions) says what was built and the one decision
left open.** A table-first audit of the one header engine files include (one row per bridge function: kind, engine call sites, what
gates it, what shares its site, whether it runs in a solo game), and the units that follow from it.
Tracked as issue 119.

Every figure was measured on the tree at `cdb9ce70d`, before any unit was built, so the table lists the
functions the merges later removed. Engine diff base: upstream MT `871e24912` (the merge base with
`themrdemonized/all-in-one-vs2022-wpo-mt`). Code is cited by file + function. "counted" = a script
counted it; "read" = verified at the site or definition.

## 0. Method and how far to trust the table

- **Scripts** (kept outside the repo): `collect.py` parses the bridge (254 functions,
  19 other declarations) and runs one `git grep -n -p -w -F -f <names>` over `src` with git's `cpp` funcname
  driver. `analyze.py` drops the bridge itself, comment lines and
  string-only hits, splits declarations / definitions / calls, and for every engine call reads the
  enclosing function's span, its enclosing `if`s, the added lines of that function against `871e24912`,
  and the other bridge calls in the same body. `virtuals.py` marks the enclosing method virtual from the
  class's header. `bucket.py` classifies each definition by what it tests first. `level_one.py` builds the
  include graph (basename-matched) and sizes the headers of section 2. `build_table.py` / `slim.py` /
  `summaries.py` print the tables. Hand-judged columns (KIND, area, hot list, L2, L3) live in
  `judgments.py` / `slim.py` and are merged over the script output, so a rerun keeps them.
- **Reconciled:** for all 254 names, sites + engine declarations + engine definitions equal plain
  `git grep -w` line counts outside xrRazom, except 22 names whose surplus is entirely comment lines or the
  trailing comment of an `#include` line (listed and read; e.g. `xrr_is_peer_session` 35 vs 34 = the
  include comment in `HelicopterWeapon.cpp`).
- **Rows hand-checked at their call sites (read, 17, of every kind):** `xrr_npc_info_write_blocked` +
  the three info notifications (`CInventoryOwner::TransferInfo`); `xrr_on_world_item_offline` /
  `_object_offline` / `xrr_on_alife_npc_offline` (`CALifeSwitchManager::remove_online`);
  `xrr_reveal_keepalive` (all four detector loops); `xrr_vehicle_is_kinematic` (`CCar::PhDataUpdate`);
  `xrr_nearest_peer_dist_sq` + `xrr_stat_sched_bubble_hit` (`CCustomMonster::shedule_Scale`);
  `xrr_on_entity_die` (`CEntityAlive::Die`); `xrr_on_npc_sound_play` (both `CSoundPlayer` sites);
  `xrr_npc_talk_allowed` (`CActor::shedule_Update`); `xrr_map_mark_forward` / `_applied`
  (`CMapMarkManager::add/change/remove`); `xrr_lease_draw` (`xrServer::PerformIDgen`);
  `xrr_on_engine_time_advanced` (`change_game_time`); `xrr_peer_world` (`CCustomMonster::invulnerable`);
  `xrr_arena_walkin_active` (both callers); `xrr_on_car_weapon_destroy`; `xrr_peer_build_*`;
  `xrr_block_host_save_load` (`CLevel::ClientReceive`); the five render calls; and every veto / consuming
  relay site (36 functions, dumped with context and read: `vetoes.txt`).
- **Where the script was off (and what was done):**
  1. Inline methods in class bodies were named after the class head (`xrr_lease_draw` showed
     `class xrServer`, the `CCC_*` commands `class CCC_X`): fixed by scanning up for the method head.
  2. The hot-path regex missed `shedule_Scale`, `AlwaysTheCrow`, `try_switch_*`, the enemy managers, the
     bone thread, `CStringTable::translate`: replaced by a curated list of the 362 enclosing functions.
  3. A trailing comment naming `MonsterAbility` in `base_monster.h` made it a false "needs creatures"
     header: type hits now ignore comments.
  4. Multi-line declarations in module headers (`xrr_on_phys_impulse`, `xrr_tele_on_fire_t`) were filed as
     definitions: the `.cpp` definition is taken.
  5. The body bucket marks some cheap bodies `w` (the `xrr_is_remote_authored*` family is a CLSID compare
     plus a static flag; `xrr_nearest_actor_distance` calls a role-checked function): read, corrected in
     the prose, left in the table as printed.
  6. The gate heuristic sees only enclosing `if`s, never an earlier `if (...) return;` in the same body.
     Every veto site was read: none is wrapped in a core predicate (each veto IS the gate).

## 1. Table A: every bridge function

**Legend.** Kind: **P** core predicate, **V** site veto, **Q** query, **N** notification, **A** action /
relay, **A\*** consuming relay (true = the caller skips its own path), **B** lifted body (a mirror or relay
substitute for an upstream block), **L** lifecycle, **R** render-UI, **X** reverse (defined in an engine
file; xrRazom or the engine calls it), **C** console command. Sites = engine call sites. Sites shown: two,
`+N` more (file: Class::method). xrr = callers inside xrRazom (a non-zero value = partly internal API).
Defined = xrRazom file (no `.cpp`), **engine** = defined in an engine file (cannot move without moving its
body). Gate (per site, `xN` = sites): **S** the call is itself the condition, **U** unconditional
statement, **E** under an engine condition only, **P(x)** under core predicate x, **#if** inside a
preprocessor block. Solo: `sites reached in a solo game / sites`, then the body's first test
(**r** returns at a role / session check, **f** reads a static flag, **m** a manager lookup —
`XrrNetManager` exists in solo, R1 — **w** does other work), then hot codes (**F** per frame, **T** per
think / scheduler / a-life tick per object, **P** physics step, **B** bone thread, **H** per hit or shot,
**S** per string lookup). Override (per site): **N** no extension point (free function, singleton manager,
Lua binding, or non-virtual), **M** inside a virtual of a creature class whose peer instances are mirrors,
**A** inside a virtual of `CActor` testing `this` (avatar), **A-nv** same but non-virtual, **X** in the
same body as a script callback, **Y** named in the L3 column. Area = the L1 header (section 2). L2: **S**
stays, **M1..M11** merge unit (section 3), **D** delete (inline), **D?** optional delete, **O** leaves the
bridge for a module header, **O?** the same, decided earlier to stay. L3: **S** stays, **CON** console
self-registration, **AV?** avatar override (needs a read), **MC** only with a peer-side mirror class.
The engine folder of each site and the CO-SITED column (other bridge calls in the same engine function)
are summarised, not repeated per row: folders in A.3, co-sited clusters in A.4.

| # | Function | Ret | Kind | Sites | Engine call sites | xrr | Defined | Gate | Solo | Override | Area | L2 | L3 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 1 | `xrr_on_actor_info_portion` | void | N | 1 | inventory_owner_info.cpp: CInventoryOwner::TransferInfo | 0 | net/xrr_rpc_join | E | 1/1 m | N | social | M4 | S |
| 2 | `xrr_on_actor_info_portion_disabled` | void | N | 1 | inventory_owner_info.cpp: CInventoryOwner::TransferInfo | 0 | net/xrr_rpc_join | E | 1/1 m | N | social | M4 | S |
| 3 | `xrr_on_npc_info_portion` | void | N | 1 | inventory_owner_info.cpp: CInventoryOwner::TransferInfo | 0 | sync/xrr_npc_info_sync | E | 1/1 r | N | social | M4 | S |
| 4 | `xrr_npc_info_write_blocked` | bool | V | 1 | inventory_owner_info.cpp: CInventoryOwner::TransferInfo | 0 | sync/xrr_npc_info_sync | S | 1/1 r | N | social | S | S |
| 5 | `xrr_is_player_dummy` | bool | P | 29 | Actor.cpp: CActor::SwitchNightVision; Actor.cpp: CActor::detach_Vehicle +26 | 17 | player/xrr_player_dummy_registry | Sx27 Ux2 | 29/29 m FHT | Nx21 Mx5 A-nvx3 | core | S | S |
| 6 | `xrr_peer_world` | bool | P | 30 | Actor_Network.cpp: CActor::net_Spawn; CustomMonster.cpp: CCustomMonster::UpdateCL +24 | 2 | mirror/xrr_mirror_registry | Sx29 U | 30/30 f FHT | Mx17 Nx13 | core | S | S |
| 7 | `xrr_peer_world_live` | bool | P | 14 | CustomMonster.cpp: CCustomMonster::UpdateCL; CustomMonster.cpp: CCustomMonster::shedule_Update +9 | 7 | mirror/xrr_mirror_registry | Sx14 | 14/14 f FT | Mx9 Nx5 | core | S | S |
| 8 | `xrr_is_npc_mirror` | bool | P | 1 | WeaponSSRS.cpp: CWeaponSSRS::UpdateCL | 19 | mirror/xrr_mirror_registry | S | 1/1 w F | N | core | S | S |
| 9 | `xrr_is_host_creature_se` | bool | P | 1 | alife_online_offline_group.cpp: CSE_ALifeOnlineOfflineGroup::xrr_peer_link_members | 7 | mirror/xrr_mirror_registry | S | 1/1 f | N | core | S | S |
| 10 | `xrr_is_remote_authored` | bool | P | 13 | Actor.cpp: CActor::Load; Bolt.cpp: CBolt::Throw +11 | 0 | mirror/xrr_mirror_registry | Sx9 Ex2 Ux2 | 13/13 w FHT | Nx7 Xx5 A | core | S | S |
| 11 | `xrr_is_remote_authored_or_corpse` | bool | P | 4 | Missile.cpp: CMissile::Throw; Missile.cpp: CMissile::spawn_fake_missile +2 | 3 | mirror/xrr_mirror_registry | Sx4 | 4/4 w H | Nx3 X | core | S | S |
| 12 | `xrr_is_remote_authored_or_corpse_se` | bool | P | 1 | alife_trader_abstract.cpp: add_offline_impl | 1 | mirror/xrr_mirror_registry | S | 1/1 w | N | core | S | S |
| 13 | `xrr_is_remote_authored_or_corpse_at` | bool | P | 2 | Explosive.cpp: CExplosive::SetInitiator; Explosive.cpp: CExplosive::xrr_remote_initiator | 0 | mirror/xrr_mirror_registry | Sx2 | 2/2 w | Nx2 | core | S | S |
| 14 | `xrr_on_avatar_footstep` | void | N | 1 | step_manager.cpp: CStepManager::update | 0 | player/xrr_peer_avatar | P(is_player_dummy) | 0/1 w F | N | player | S | S |
| 15 | `xrr_script_health_write_refused` | bool | V | 2 | script_game_object.cpp: xrr_health_writable; script_game_object4.cpp: CScriptGameObject::SetHealthEx | 0 | sync/xrr_entity_release | Sx2 | 2/2 w | Nx2 | world | S | S |
| 16 | `xrr_server_entity_lost` | bool | V | 1 | GameObject.cpp: CGameObject::shedule_Update | 3 | sync/xrr_entity_release | P(is_remote_authored) | 0/1 r T | N | world | S | S |
| 17 | `xrr_is_remote_actor` | bool | P | 4 | Actor.cpp: CActor::UpdateCL; ActorCameras.cpp: CActor::cam_Update +2 | 0 | player/xrr_player_dummy_registry | Sx3 U | 4/4 w F | Yx4 | core | D? | AV? |
| 18 | `xrr_avatar_weapon_in_hands` | bool | V | 1 | anti_aim_ability.cpp: anti_aim_ability::check_update_condition | 0 | player/xrr_peer_avatar | S | 1/1 w F | Y | player | S | AV? |
| 19 | `xrr_on_level_objects_removed` | void | L | 1 | Level_network.cpp: CLevel::remove_objects | 0 | net/xrr_net_manager | U | 1/1 m | N | session | S | S |
| 20 | `xrr_proxy_goodwill_fallback` | bool | Q | 1 | relation_registry.cpp: RELATION_REGISTRY::GetGoodwill | 0 | sync/xrr_relation_sync | S | 1/1 w | N | social | S | S |
| 21 | `xrr_debug_goodwill_write` | void | N | 2 | relation_registry.cpp: RELATION_REGISTRY::ForceSetGoodwill; relation_registry.cpp: RELATION_REGISTRY::SetGoodwill | 0 | sync/xrr_relation_sync | Ux2 | 2/2 r | Nx2 | social | S | S |
| 22 | `xrr_on_community_goodwill_written` | void | N | 2 | relation_registry.cpp: RELATION_REGISTRY::ChangeCommunityGoodwill; relation_registry.cpp: RELATION_REGISTRY::SetCommunityGoodwill | 0 | sync/xrr_relation_sync | Ux2 | 2/2 w | Nx2 | social | S | S |
| 23 | `xrr_change_goodwill_enter` | void | N | 0 | - | 0 | sync/xrr_relation_sync | - | - f | - | social | O | S |
| 24 | `xrr_change_goodwill_leave` | void | N | 0 | - | 0 | sync/xrr_relation_sync | - | - f | - | social | O | S |
| 25 | `xrr_own_goodwill_enter` | void | N | 0 | - | 1 | sync/xrr_relation_sync | - | - f | - | social | O | S |
| 26 | `xrr_own_goodwill_leave` | void | N | 0 | - | 1 | sync/xrr_relation_sync | - | - f | - | social | O | S |
| 27 | `xrr_on_community_relation_set` | void | N | 1 | relation_registry.cpp: RELATION_REGISTRY::SetCommunityRelation | 0 | sync/xrr_relation_sync | U | 1/1 r | N | social | S | S |
| 28 | `xrr_on_npc_community_change` | void | N | 1 | script_game_object_inventory_owner.cpp: CScriptGameObject::SetCharacterCommunity | 0 | sync/xrr_relation_sync | U | 1/1 r | N | social | S | S |
| 29 | `xrr_corpse_drag_capture` | bool | A* | 1 | ActorInput.cpp: CActor::ActorUse | 0 | sync/xrr_corpse_sync | S | 1/1 r | N | social | S | S |
| 30 | `xrr_corpse_drag_release` | bool | A* | 1 | ActorInput.cpp: CActor::ActorUse | 0 | sync/xrr_corpse_sync | U | 1/1 r | N | social | S | S |
| 31 | `xrr_relay_mirror_npc_use` | bool | A* | 1 | ActorInput.cpp: CActor::ActorUse | 0 | sync/xrr_npc_use | S | 1/1 r | N | social | S | S |
| 32 | `xrr_arena_walkin_active` | bool | X | 2 | enemy_manager.cpp: CEnemyManager::useful; monster_enemy_manager.cpp: CMonsterEnemyManager::is_enemy | 0 | **engine** ai/monsters/monster_enemy_manager | P(is_player_dummy)x2 | 0/2 w T | Nx2 | creatures | M11 | S |
| 33 | `xrr_send_grenade_throw` | void | A | 1 | Missile.cpp: CMissile::Throw | 0 | sync/xrr_grenade_send | E | 1/1 r | N | creatures | S | S |
| 34 | `xrr_on_mirror_hit` | void | B | 2 | ai_stalker_fire.cpp: CAI_Stalker::Hit; base_monster.cpp: CBaseMonster::Hit | 0 | net/xrr_rpc_npc_hit | P(peer_world)x2 | 0/2 r H | Yx2 | creatures | S | MC |
| 35 | `xrr_mirror_turn_animation` | void | B | 1 | control_animation_base_update.cpp: CControlAnimationBase::SetTurnAnimation | 0 | mirror/xrr_mirror_apply | E | 1/1 w | N | creatures | S | S |
| 36 | `xrr_mirror_monster_resnap` | void | B | 1 | base_monster.cpp: CBaseMonster::UpdateCL | 0 | mirror/xrr_mirror_apply | P(peer_world) | 0/1 w F | Y | creatures | S | MC |
| 37 | `xrr_mirror_stalker_update_cl` | void | B | 2 | ai_stalker.cpp: CAI_Stalker::UpdateCL | 0 | mirror/xrr_mirror_stalker | P(peer_world)x2 | 0/2 w F | Yx2 | creatures | S | MC |
| 38 | `xrr_missile_relay_actor_throw` | bool | A* | 1 | Missile.cpp: CMissile::Throw | 0 | sync/xrr_grenade_send | S | 1/1 w | N | items | S | S |
| 39 | `xrr_on_missile_destroy` | void | N | 1 | Missile.cpp: CMissile::net_Destroy | 0 | sync/xrr_grenade_send | U | 1/1 m | N | items | S | S |
| 40 | `xrr_on_vampire_start` | void | N | 1 | bloodsucker_vampire_execute_inline.h: CStateBloodsuckerVampireExecuteAbstract::initialize | 0 | net/xrr_rpc_monster_ability | E | 1/1 w | N | creatures | D | S |
| 41 | `xrr_on_vampire_end` | void | N | 1 | bloodsucker_vampire_execute_inline.h: CStateBloodsuckerVampireExecuteAbstract::cleanup | 0 | net/xrr_rpc_monster_ability | E | 1/1 w | N | creatures | D | S |
| 42 | `xrr_send_polter_detection` | void | A | 2 | poltergeist.cpp: CPoltergeist::send_proxy_detection | 0 | net/xrr_rpc_monster_ability | Ex2 | 2/2 w | Nx2 | creatures | D | S |
| 43 | `xrr_find_nearest_proxy` | CEntityAlive* | Q | 3 | poltergeist.cpp: CPoltergeist::UpdateCL; poltergeist.cpp: CPoltergeist::check_work_condition +1 | 0 | player/xrr_player_targeting | Sx2 E | 3/3 m FT | Nx2 M | creatures | S | S |
| 44 | `xrr_any_player_sees` | bool | Q | 2 | bloodsucker_predator_inline.h: CStateBloodsuckerPredatorAbstract::check_start_conditions; monster_enemy_memory.cpp: CMonsterEnemyMemory::update | 0 | player/xrr_player_targeting | Sx2 | 2/2 w T | Nx2 | creatures | S | S |
| 45 | `xrr_add_avatar_enemies` | void | B | 1 | monster_enemy_memory.cpp: CMonsterEnemyMemory::update | 0 | player/xrr_player_targeting | U | 1/1 w T | N | creatures | S | S |
| 46 | `xrr_pick_player_target` | const CEntityAlive* | Q | 4 | bloodsucker_vampire_execute_inline.h: CStateBloodsuckerVampireExecuteAbstract::check_start_conditions; controller_psy_hit.cpp: CControllerPsyHit::check_start_conditions +2 | 0 | player/xrr_player_targeting | Ux4 | 4/4 w T | Nx4 | creatures | S | S |
| 47 | `xrr_mirror_forget` | void | A | 1 | psy_dog.cpp: CPsyDogPhantom::Hit | 0 | mirror/xrr_mirror_registry | P(peer_world) | 0/1 m H | M | creatures | S | S |
| 48 | `xrr_send_entity_released` | void | A | 2 | psy_dog.cpp: CPsyDogPhantom::destroy_from_parent; psy_dog.cpp: CPsyDogPhantom::destroy_me | 0 | sync/xrr_alife_send | E U | 2/2 r | Nx2 | creatures | S | S |
| 49 | `xrr_nearest_peer_dist_sq` | float | Q | 5 | CustomMonster.cpp: CCustomMonster::shedule_Scale; CustomZone.cpp: CCustomZone::shedule_Scale +3 | 1 | net/xrr_sched_views | Ux3 Ex2 | 5/5 r FT | Nx4 M | world | S | S |
| 50 | `xrr_nearest_actor_distance` | float | Q | 5 | alife_dynamic_object.cpp: CSE_ALifeDynamicObject::try_switch_offline; alife_dynamic_object.cpp: CSE_ALifeDynamicObject::try_switch_online +3 | 0 | net/xrr_sched_views | Sx5 | 5/5 w T | Nx5 | world | S | S |
| 51 | `xrr_peer_wants_crow_id` | bool | V | 3 | CustomMonster.cpp: CCustomMonster::AlwaysTheCrow; Weapon.cpp: CWeapon::AlwaysTheCrow +1 | 0 | net/xrr_sched_views | Sx3 | 3/3 f T | Mx2 N | world | S | S |
| 52 | `xrr_stat_sched_bubble_hit` | void | N | 1 | CustomMonster.cpp: CCustomMonster::shedule_Scale | 0 | net/xrr_sched_views | E | 1/1 w T | M | world | S | S |
| 53 | `xrr_net_sim_cmd` | void | C | 1 | console_commands.cpp: CCC_XrrNetSim::Execute | 0 | net/xrr_transport | U | 1/1 w | Y | console | S | CON |
| 54 | `xrr_peer_anchors` | u32 | Q | 1 | EngineThreading.cpp: xrr_add_peer_bone_spatials | 0 | net/xrr_sched_views | U | 1/1 r B | N | world | S | S |
| 55 | `xrr_send_peer_destroyable_hit` | bool | A* | 5 | BreakableObject.cpp: CBreakableObject::Hit; Car.cpp: CCar::Hit +3 | 0 | sync/xrr_destroyable_sync | Sx5 | 5/5 r H | Nx3 Xx2 | world | S | S |
| 56 | `xrr_on_destroyable_destroyed` | void | N | 3 | BreakableObject.cpp: CBreakableObject::Break; DestroyablePhysicsObject.cpp: CDestroyablePhysicsObject::Destroy +1 | 0 | sync/xrr_destroyable_sync | Ux2 E | 3/3 r H | Xx2 N | world | S | S |
| 57 | `xrr_on_explosive_exploded` | void | N | 1 | Explosive.cpp: CExplosive::OnEvent | 0 | sync/xrr_destroyable_sync | E | 1/1 r | N | world | S | S |
| 58 | `xrr_is_explosive_item` | bool | X | 1 | script_game_object2.cpp: CScriptGameObject::explode | 1 | **engine** ExplosiveItem | P(is_peer_session) | 0/1 w | N | world | S | S |
| 59 | `xrr_force_destroy_object` | bool | X | 0 | - | 2 | **engine** DestroyablePhysicsObject | - | - w | - | world | S | S |
| 60 | `xrr_force_break_object` | bool | X | 0 | - | 2 | **engine** BreakableObject | - | - w | - | world | S | S |
| 61 | `xrr_force_explode_object` | bool | X | 0 | - | 1 | **engine** ExplosiveItem | - | - w | - | world | S | S |
| 62 | `xrr_hide_explosive_object` | bool | X | 0 | - | 1 | **engine** ExplosiveItem | - | - w | - | world | S | S |
| 63 | `xrr_force_kill_lamp` | bool | X | 0 | - | 2 | **engine** HangingLamp | - | - w | - | world | S | S |
| 64 | `xrr_is_peer_explosion` | bool | V | 2 | Explosive.cpp: CExplosive::Explode | 0 | sync/xrr_destroyable_sync | Sx2 | 2/2 f | Nx2 | world | S | S |
| 65 | `xrr_artifact_register` | void | N | 1 | Artefact.cpp: CArtefact::net_Spawn | 0 | sync/xrr_artifact_sync | U | 1/1 w | N | items | S | S |
| 66 | `xrr_artifact_unregister` | void | N | 1 | Artefact.cpp: CArtefact::net_Destroy | 0 | sync/xrr_artifact_sync | U | 1/1 w | N | items | S | S |
| 67 | `xrr_on_artifact_revealed` | void | N | 1 | Artefact.cpp: SArtefactDetectorsSupport::SetVisible | 0 | sync/xrr_artifact_sync | E | 1/1 r | N | items | S | S |
| 68 | `xrr_reveal_keepalive` | void | N | 4 | AdvancedDetector.cpp: CAdvancedDetector::UpdateAf; EliteDetector.cpp: CEliteDetector::UpdateAf +2 | 0 | sync/xrr_artifact_sync | Ex4 | 4/4 r F | Nx4 | items | S | S |
| 69 | `xrr_is_remote_reveal` | bool | V | 1 | Artefact.cpp: SArtefactDetectorsSupport::UpdateOnFrame | 1 | sync/xrr_artifact_sync | S | 1/1 w F | N | items | S | S |
| 70 | `xrr_on_detector_beep` | void | N | 2 | AdvancedDetector.cpp: CAdvancedDetector::UpdateAf; SimpleDetector.cpp: CSimpleDetector::UpdateAf | 0 | sync/xrr_artifact_sync | Ex2 | 2/2 r F | Nx2 | items | S | S |
| 71 | `xrr_on_actor_item_take` | void | N | 1 | Actor.cpp: CActor::OnItemTake | 0 | net/xrr_item_intent_send | U | 1/1 r | N | items | S | S |
| 72 | `xrr_on_actor_item_drop` | void | N | 1 | Actor.cpp: CActor::OnItemDrop | 0 | net/xrr_item_intent_send | E | 1/1 r | N | items | S | S |
| 73 | `xrr_on_actor_item_spent` | void | N | 1 | Grenade.cpp: CGrenade::State | 0 | net/xrr_item_intent_send | E | 1/1 r | N | items | S | S |
| 74 | `xrr_on_actor_item_use` | void | N | 1 | Inventory.cpp: CInventory::Eat | 0 | player/xrr_player_sync | E | 1/1 r | X | items | S | S |
| 75 | `xrr_on_weapon_addon_change` | void | N | 1 | Weapon.cpp: CWeapon::OnEvent | 0 | net/xrr_item_intent_send | E | 1/1 r | N | items | S | S |
| 76 | `xrr_on_weapon_addon_attached` | void | N | 2 | WeaponMagazined.cpp: CWeaponMagazined::Attach; WeaponMagazinedWGrenade.cpp: CWeaponMagazinedWGrenade::Attach | 0 | net/xrr_item_intent_send | E U | 2/2 r | Nx2 | items | S | S |
| 77 | `xrr_on_weapon_addon_detached` | void | N | 4 | WeaponMagazined.cpp: CWeaponMagazined::Detach; WeaponMagazinedWGrenade.cpp: CWeaponMagazinedWGrenade::Detach | 0 | net/xrr_item_intent_send | Ux4 | 4/4 r | Nx4 | items | S | S |
| 78 | `xrr_on_item_upgrade_installed` | void | N | 1 | inventory_upgrade_manager.cpp: Manager::test_all_upgrades | 0 | net/xrr_item_intent_send | E | 1/1 r | N | items | S | S |
| 79 | `xrr_on_remaining_uses_changed` | void | N | 2 | eatable_item.cpp: CEatableItem::UseBy; script_game_object3.cpp: CScriptGameObject::SetRemainingUses | 0 | net/xrr_item_intent_send | Ux2 | 2/2 r | Nx2 | items | S | S |
| 80 | `xrr_on_item_condition_set` | void | N | 2 | inventory_item.cpp: CInventoryItem::ChangeCondition; script_game_object.cpp: CScriptGameObject::SetCondition | 0 | net/xrr_item_intent_send | Ux2 | 2/2 r H | Nx2 | items | S | S |
| 81 | `xrr_on_item_ammo_set` | void | N | 3 | WeaponAK74.cpp: weapon_set_ammo_elapsed_script; script_game_object.cpp: CScriptGameObject::SetAmmoElapsed +1 | 0 | net/xrr_item_intent_send | Ux3 | 3/3 r | Nx3 | items | S | S |
| 82 | `xrr_on_alife_actor_item_release` | void | N | 2 | alife_simulator_base.cpp: CALifeSimulatorBase::release; alife_simulator_script.cpp: CALifeSimulator__release | 1 | net/xrr_item_intent_send | Ux2 | 2/2 r | Nx2 | world | S | S |
| 83 | `xrr_on_alife_entity_release` | void | N | 1 | alife_simulator_base.cpp: CALifeSimulatorBase::release | 0 | sync/xrr_alife_send | U | 1/1 w | N | world | S | S |
| 84 | `xrr_on_alife_object_added` | void | N | 1 | alife_simulator_base2.cpp: CALifeSimulatorBase::register_object | 0 | sync/xrr_creation_rows | E | 1/1 w | N | world | S | S |
| 85 | `xrr_on_weapon_reload` | void | N | 1 | WeaponMagazined.cpp: CWeaponMagazined::ReloadMagazine | 0 | net/xrr_item_intent_send | U | 1/1 r | N | items | S | S |
| 86 | `xrr_on_gl_grenade_change` | void | N | 1 | WeaponMagazinedWGrenade.cpp: CWeaponMagazinedWGrenade::LaunchGrenade | 0 | net/xrr_item_intent_send | E | 1/1 r | N | items | S | S |
| 87 | `xrr_on_weapon_fire_end` | void | N | 1 | WeaponFire.cpp: CWeapon::FireEnd | 0 | net/xrr_item_intent_send | U | 1/1 w | N | items | S | S |
| 88 | `xrr_on_actor_item_place_changed` | void | N | 3 | Inventory.cpp: CInventory::Belt; Inventory.cpp: CInventory::Ruck +1 | 0 | net/xrr_item_intent_send | Ux3 | 3/3 r | Nx3 | items | S | S |
| 89 | `xrr_on_weapon_shot` | void | N | 2 | WeaponMagazined.cpp: CWeaponMagazined::OnShot; WeaponMagazinedWGrenade.cpp: CWeaponMagazinedWGrenade::LaunchGrenade | 0 | ai/xrr_ai_broadcast | U E | 2/2 r H | X N | items | S | S |
| 90 | `xrr_send_local_weapon_state_edge` | void | A | 2 | Missile.cpp: CMissile::SwitchState; WeaponMagazinedWGrenade.cpp: CWeaponMagazinedWGrenade::OnStateSwitch | 1 | net/xrr_rpc_player_sync | Ex2 | 2/2 r | Nx2 | items | S | S |
| 91 | `xrr_on_weapon_state_switch` | void | B | 1 | Weapon.cpp: CWeapon::SwitchState | 0 | net/xrr_rpc_player_sync | U | 1/1 w | N | items | S | S |
| 92 | `xrr_on_object_net_spawn` | void | N | 1 | GameObject.cpp: CGameObject::net_Spawn | 0 | sync/xrr_alife_send | #if | 1/1 w | N | world | S | S |
| 93 | `xrr_on_box_item_added` | void | N | 1 | InventoryBox.cpp: CInventoryBox::OnEvent | 0 | sync/xrr_container_intent | E | 1/1 r | X | items | S | S |
| 94 | `xrr_on_npc_item_added` | void | N | 1 | ai_stalker_events.cpp: CAI_Stalker::OnEvent | 0 | sync/xrr_container_intent | E | 1/1 r | M | creatures | S | S |
| 95 | `xrr_on_item_created_in_parent` | void | N | 2 | alife_simulator_base.cpp: CALifeSimulatorBase::spawn_item; xrServer_process_spawn.cpp: xrServer::Process_spawn | 0 | sync/xrr_item_facts_host | Ex2 | 2/2 r | Nx2 | items | S | S |
| 96 | `xrr_on_weapon_magazine_unloaded` | void | N | 2 | script_game_object_inventory_owner.cpp: CScriptGameObject::ForceUnloadMagazine; script_game_object_inventory_owner.cpp: CScriptGameObject::UnloadMagazine | 2 | sync/xrr_item_facts_host | Ux2 | 2/2 r | Nx2 | items | S | S |
| 97 | `xrr_on_entity_die` | void | N | 1 | entity_alive.cpp: CEntityAlive::Die | 0 | sync/xrr_alife_send | U | 1/1 w | X | creatures | S | S |
| 98 | `xrr_on_crow_die` | void | N | 1 | ai_crow.cpp: CAI_Crow::Die | 0 | sync/xrr_alife_send | U | 1/1 r | M | creatures | S | S |
| 99 | `xrr_on_npc_sound_play` | void | N | 2 | sound_player.cpp: CSoundPlayer::play; sound_player.cpp: CSoundPlayer::update_playing_sounds | 0 | sync/xrr_sound_send | P(session_active)x2 | 0/2 r F | Nx2 | creatures | S | S |
| 100 | `xrr_on_campfire_toggle` | void | N | 2 | ZoneCampfire.cpp: CZoneCampfire::turn_off_script; ZoneCampfire.cpp: CZoneCampfire::turn_on_script | 0 | net/xrr_rpc_world | Ex2 | 2/2 r | Nx2 | world | S | S |
| 101 | `xrr_on_zone_state_switch` | void | N | 1 | CustomZone.cpp: CCustomZone::OnStateSwitch | 0 | sync/xrr_zone_state_sync | U | 1/1 w | N | world | S | S |
| 102 | `xrr_on_world_item_reject` | void | N | 1 | xrServer_process_event_reject.cpp: xrServer::Process_event_reject | 0 | sync/xrr_item_facts_host | U | 1/1 r | N | world | M3 | S |
| 103 | `xrr_on_world_item_taken` | void | N | 1 | xrServer_process_event_ownership.cpp: xrServer::Process_event_ownership | 0 | sync/xrr_item_facts_host | E | 1/1 r | N | world | S | S |
| 104 | `xrr_on_world_item_offline` | void | N | 1 | alife_switch_manager.cpp: CALifeSwitchManager::remove_online | 0 | sync/xrr_item_facts_host | U | 1/1 r | N | world | M1 | S |
| 105 | `xrr_on_world_item_destroy` | void | N | 1 | xrServer_process_event_destroy.cpp: xrServer::Process_event_destroy | 0 | sync/xrr_item_facts_host | U | 1/1 r | N | world | M2 | S |
| 106 | `xrr_on_item_shell_frozen` | void | N | 2 | physics_shell_scripted.cpp: cphysics_shell_scripted::freeze; physics_shell_scripted.cpp: cphysics_shell_scripted::unfreeze | 0 | sync/xrr_item_facts_host | Ux2 | 2/2 r | Nx2 | world | S | S |
| 107 | `xrr_on_world_object_offline` | void | N | 1 | alife_switch_manager.cpp: CALifeSwitchManager::remove_online | 0 | sync/xrr_world_objects | U | 1/1 r | N | world | M1 | S |
| 108 | `xrr_on_world_object_destroy` | void | N | 1 | xrServer_process_event_destroy.cpp: xrServer::Process_event_destroy | 0 | sync/xrr_world_objects | U | 1/1 r | N | world | M2 | S |
| 109 | `xrr_note_avatar_item_reject` | void | N | 1 | xrServer_process_event_reject.cpp: xrServer::Process_event_reject | 0 | sync/xrr_possession | U | 1/1 r | N | world | M3 | S |
| 110 | `xrr_on_alife_npc_offline` | void | N | 1 | alife_switch_manager.cpp: CALifeSwitchManager::remove_online | 0 | sync/xrr_alife_send | U | 1/1 r | N | world | M1 | S |
| 111 | `xrr_on_alife_npc_online` | void | N | 1 | alife_switch_manager.cpp: CALifeSwitchManager::add_online | 0 | sync/xrr_alife_send | U | 1/1 r | N | world | S | S |
| 112 | `xrr_on_alife_squad_changed` | void | N | 5 | alife_online_offline_group.cpp: CSE_ALifeOnlineOfflineGroup::register_member; alife_online_offline_group.cpp: CSE_ALifeOnlineOfflineGroup::switch_offline +2 | 0 | sync/xrr_squad_rows | Ux4 E | 5/5 r | Nx5 | world | S | S |
| 113 | `xrr_on_heli_spawn` | void | N | 1 | Helicopter.cpp: CHelicopter::net_Spawn | 0 | sync/xrr_heli_sync | U | 1/1 r | M | vehicles | S | S |
| 114 | `xrr_on_heli_destroy` | void | N | 1 | Helicopter.cpp: CHelicopter::net_Destroy | 0 | sync/xrr_heli_sync | U | 1/1 w | M | vehicles | S | S |
| 115 | `xrr_heli_mirror_update_cl` | void | B | 1 | Helicopter.cpp: CHelicopter::UpdateCL | 0 | sync/xrr_heli_sync | P(is_peer_session) | 0/1 w F | Y | vehicles | S | MC |
| 116 | `xrr_send_peer_heli_hit` | void | A | 1 | Helicopter2.cpp: CHelicopter::Hit | 0 | sync/xrr_heli_sync | P(is_peer_session) | 0/1 r H | M | vehicles | S | S |
| 117 | `xrr_on_heli_explode` | void | N | 1 | Helicopter2.cpp: CHelicopter::ExplodeHelicopter | 0 | sync/xrr_heli_sync | U | 1/1 r | N | vehicles | S | S |
| 118 | `xrr_on_car_weapon_spawn` | void | N | 1 | Car.cpp: CCar::net_Spawn | 0 | sync/xrr_mounted_gun_sync | E | 1/1 w | N | vehicles | S | S |
| 119 | `xrr_on_car_weapon_destroy` | void | N | 1 | Car.cpp: CCar::net_Destroy | 0 | sync/xrr_mounted_gun_sync | U | 1/1 w | N | vehicles | M5 | S |
| 120 | `xrr_local_actor_mans` | bool | V | 1 | Car.cpp: CCar::Hit | 2 | sync/xrr_mounted_gun_sync | S | 1/1 w H | N | vehicles | S | S |
| 121 | `xrr_car_gun_authority` | bool | V | 1 | CarWeapon.cpp: CCarWeapon::OnShot | 4 | sync/xrr_mounted_gun_sync | S | 1/1 r H | N | vehicles | S | S |
| 122 | `xrr_car_gun_shooter` | u16 | Q | 1 | CarWeapon.cpp: CCarWeapon::OnShot | 0 | sync/xrr_mounted_gun_sync | U | 1/1 w H | N | vehicles | S | S |
| 123 | `xrr_on_vehicle_attached` | void | N | 1 | Actor.cpp: CActor::on_vehicle_attached | 0 | sync/xrr_vehicle_sync | U | 1/1 w | X | vehicles | S | S |
| 124 | `xrr_on_vehicle_detached` | void | N | 1 | Actor.cpp: CActor::detach_Vehicle | 0 | sync/xrr_vehicle_sync | E | 1/1 w | X | vehicles | S | S |
| 125 | `xrr_saved_vehicle_seat` | int | Q | 1 | Actor.cpp: CActor::on_requested_spawn | 0 | sync/xrr_vehicle_sync | #if | 1/1 r | N | vehicles | S | S |
| 126 | `xrr_vehicle_on_car_spawned` | void | N | 1 | Car.cpp: CCar::net_Spawn | 0 | sync/xrr_vehicle_sync | U | 1/1 w | N | vehicles | S | S |
| 127 | `xrr_vehicle_on_car_destroyed` | void | N | 1 | Car.cpp: CCar::net_Destroy | 0 | sync/xrr_vehicle_sync | U | 1/1 w | N | vehicles | M5 | S |
| 128 | `xrr_vehicle_on_car_damage` | void | N | 3 | Car.cpp: CCar::ApplyDamage; CarDoors.cpp: CCar::SDoor::ApplyDamage +1 | 0 | sync/xrr_vehicle_sync | Ux3 | 3/3 r | Nx3 | vehicles | S | S |
| 129 | `xrr_vehicle_is_kinematic` | bool | V | 1 | Car.cpp: CCar::PhDataUpdate | 1 | sync/xrr_vehicle_sync | S | 1/1 w P | N | vehicles | S | S |
| 130 | `xrr_mod_version` | pcstr | R | 1 | string_table.cpp: CStringTable::Init | 0 | net/xrr_net_handshake | E | 1/1 w | N | session | S | S |
| 131 | `xrr_has_active_peers` | bool | P | 3 | GamePersistent.cpp: CGamePersistent::CanBePaused; MainMenu.cpp: CMainMenu::Activate +1 | 1 | net/xrr_net_manager | Sx3 | 3/3 r F | Nx2 M | core | S | S |
| 132 | `xrr_tick` | void | L | 1 | Level.cpp: CLevel::OnFrame | 0 | net/xrr_net_manager | U | 1/1 m F | N | session | S | S |
| 133 | `xrr_menu_tick` | void | L | 1 | MainMenu.cpp: CMainMenu::OnFrame | 0 | net/xrr_net_manager | E | 1/1 m F | N | session | S | S |
| 134 | `xrr_on_local_actor_net_spawned` | void | L | 1 | Actor_Network.cpp: CActor::net_Spawn | 0 | net/xrr_net_manager | E | 1/1 m | N | session | S | S |
| 135 | `xrr_script_register` | void | L | 1 | script_engine_export.cpp: export_classes | 0 | net/xrr_net_script | U | 1/1 w | N | session | S | S |
| 136 | `xrr_level_change_refused` | bool | L | 1 | alife_update_manager.cpp: CALifeUpdateManager::change_level | 0 | net/xrr_net_level_change | S | 1/1 r | N | session | S | S |
| 137 | `xrr_intercept_level_change` | bool | L | 1 | alife_update_manager.cpp: CALifeUpdateManager::change_level | 0 | net/xrr_net_level_change | S | 1/1 r | N | session | S | S |
| 138 | `xrr_set_level_change_hook_active` | void | L | 2 | alife_update_manager.cpp: CALifeUpdateManager::change_level | 0 | sync/xrr_alife_teleport | #ifx2 | 2/2 w | Nx2 | session | S | S |
| 139 | `xrr_on_level_change_holder` | void | L | 1 | alife_update_manager.cpp: CALifeUpdateManager::change_level | 0 | sync/xrr_alife_teleport | E | 1/1 w | N | session | S | S |
| 140 | `xrr_relocate_join_actor` | bool | L | 1 | alife_graph_registry.cpp: CALifeGraphRegistry::update | 0 | net/xrr_net_level_change | E | 1/1 m T | N | world | S | S |
| 141 | `xrr_seed_join_health` | void | L | 1 | Level_start.cpp: CLevel::xrr_net_start_world | 0 | net/xrr_net_level_change | E | 1/1 m | N | session | M7 | S |
| 142 | `xrr_apply_world_create` | void | L | 1 | Level_start.cpp: CLevel::xrr_net_start_world | 0 | net/xrr_net_level_change | E | 1/1 m | N | session | M7 | S |
| 143 | `xrr_send_monster_ability_effect` | void | A | 10 | anti_aim_ability.cpp: anti_aim_ability::start_camera_effector; burer.cpp: CBurer::StartGraviPrepare +8 | 3 | net/xrr_rpc_monster_ability | Ex5 P(is_player_dummy)x5 | 5/10 w HT | Nx9 M | creatures | S | S |
| 144 | `xrr_broadcast_monster_ability_effect` | void | A | 3 | burer_state_attack_gravi_inline.h: CStateBurerAttackGravi<Object>::ExecuteGraviFire; poltergeist_ability.cpp: CPolterSpecialAbility::on_die +1 | 0 | net/xrr_rpc_monster_ability | Ux2 P(is_host_session) | 2/3 w | Nx3 | creatures | S | S |
| 145 | `xrr_on_pseudogiant_stomp` | void | N | 1 | pseudo_gigant.cpp: CPseudoGigant::on_threaten_execute | 0 | net/xrr_rpc_monster_ability | U | 1/1 r | M | creatures | S | S |
| 146 | `xrr_send_monster_jump_ground` | void | A | 1 | control_jump.cpp: CControlJump::grounding | 0 | mirror/xrr_mirror_apply | E | 1/1 f | N | creatures | S | S |
| 147 | `xrr_send_monster_jump_end` | void | A | 1 | control_jump.cpp: CControlJump::stop | 0 | mirror/xrr_mirror_apply | E | 1/1 f | N | creatures | S | S |
| 148 | `xrr_send_monster_rotation_jump_end` | void | A | 1 | control_rotation_jump.cpp: CControlRotationJump::notify_end | 0 | mirror/xrr_mirror_apply | E | 1/1 f | N | creatures | S | S |
| 149 | `xrr_send_monster_psy_hit_end` | void | A | 1 | controller_psy_hit.cpp: CControllerPsyHit::deactivate | 0 | mirror/xrr_mirror_apply | E | 1/1 f | N | creatures | S | S |
| 150 | `xrr_send_monster_threaten_end` | void | A | 1 | control_threaten.cpp: CControlThreaten::notify_end | 0 | mirror/xrr_mirror_apply | E | 1/1 f | N | creatures | S | S |
| 151 | `xrr_send_zombie_fake_death_begin` | void | A | 2 | zombie.cpp: CZombie::Hit; zombie.cpp: CZombie::fake_death_fall_down | 0 | mirror/xrr_mirror_apply | Ex2 | 2/2 f H | M N | creatures | S | S |
| 152 | `xrr_send_zombie_fake_death_end` | void | A | 2 | zombie.cpp: CZombie::fake_death_stand_up; zombie.cpp: CZombie::shedule_Update | 0 | mirror/xrr_mirror_apply | E U | 2/2 f T | M N | creatures | S | S |
| 153 | `xrr_on_phys_impulse` | void | N | 1 | PhysicsShellHolder.cpp: CPhysicsShellHolder::PHHit | 0 | sync/xrr_physics_sync | E | 1/1 r H | N | world | S | S |
| 154 | `xrr_is_peer_kinematic_prop` | bool | V | 1 | PHCollisionDamageReceiver.cpp: CPHCollisionDamageReceiver::CollisionHit | 0 | sync/xrr_physics_sync | S | 1/1 m P | N | world | S | S |
| 155 | `xrr_npc_is_busy` | bool | V | 2 | Actor.cpp: CActor::shedule_Update; actor_communication.cpp: CActor::TryToTalk | 0 | sync/xrr_npc_lock | Sx2 | 2/2 f T | Nx2 | social | S | S |
| 156 | `xrr_npc_talk_allowed` | bool | V | 1 | Actor.cpp: CActor::shedule_Update | 0 | sync/xrr_npc_lock | S | 1/1 r T | N | social | S | S |
| 157 | `xrr_trade_request_stock_if_needed` | bool | A* | 1 | UIGameSP.cpp: CUIGameSP::StartTrade | 1 | sync/xrr_trade_sync | S | 1/1 r | N | items | S | S |
| 158 | `xrr_trade_acquire_lock` | bool | V | 1 | UIGameSP.cpp: CUIGameSP::StartTrade | 0 | sync/xrr_npc_lock | S | 1/1 r | N | items | S | S |
| 159 | `xrr_request_container_open` | void | A | 2 | UIGameSP.cpp: CUIGameSP::StartCarBody | 1 | sync/xrr_container_sync | E U | 2/2 r | Nx2 | items | S | S |
| 160 | `xrr_on_object_use` | void | N | 1 | UsableScriptObject.cpp: CUsableScriptObject::use | 0 | sync/xrr_container_sync | U | 1/1 r | X | social | S | S |
| 161 | `xrr_on_talk_dialog_opened` | void | N | 1 | UITalkWnd.cpp: CUITalkWnd::InitTalkDialog | 0 | sync/xrr_npc_lock | U | 1/1 r | N | social | S | S |
| 162 | `xrr_on_talk_dialog_closed` | void | N | 1 | UITalkWnd.cpp: CUITalkWnd::Show | 0 | sync/xrr_npc_lock | E | 1/1 r | N | social | S | S |
| 163 | `xrr_suppress_if_container` | void | A | 2 | UIActorMenuDeadBodySearch.cpp: move_item_from_to; script_game_object_inventory_owner.cpp: CScriptGameObject::TransferItem | 1 | sync/xrr_container_intent | Ux2 | 2/2 r | Nx2 | items | S | S |
| 164 | `xrr_notify_container_move` | void | N | 2 | UIActorMenuDeadBodySearch.cpp: move_item_from_to; script_game_object_inventory_owner.cpp: CScriptGameObject::TransferItem | 0 | sync/xrr_container_intent | Ux2 | 2/2 r | Nx2 | items | S | S |
| 165 | `xrr_route_transfer_item` | bool | A* | 2 | script_game_object_inventory_owner.cpp: CScriptGameObject::TakeItem; script_game_object_inventory_owner.cpp: CScriptGameObject::TransferItem | 0 | sync/xrr_container_intent | Sx2 | 2/2 r | Nx2 | items | S | S |
| 166 | `xrr_route_ground_pickup` | bool | A* | 1 | game_cl_base.cpp: game_cl_GameState::SendPickUpEvent | 0 | sync/xrr_container_intent | S | 1/1 r | N | items | S | S |
| 167 | `xrr_route_weapon_unload` | bool | A* | 2 | script_game_object_inventory_owner.cpp: CScriptGameObject::ForceUnloadMagazine; script_game_object_inventory_owner.cpp: CScriptGameObject::UnloadMagazine | 0 | sync/xrr_container_intent | Sx2 | 2/2 r | Nx2 | items | S | S |
| 168 | `xrr_route_container_addon_detach` | bool | A* | 1 | script_game_object_inventory_owner.cpp: CScriptGameObject::Weapon_AddonDetach | 0 | sync/xrr_container_intent | S | 1/1 w | N | items | S | S |
| 169 | `xrr_notify_trade_transfer` | void | N | 1 | script_game_object_inventory_owner.cpp: CScriptGameObject::TransferItem | 0 | sync/xrr_trade_sync | U | 1/1 r | N | items | S | S |
| 170 | `xrr_on_lua_spot_added` | void | N | 2 | level_script.cpp: map_add_object_spot; level_script.cpp: map_add_object_spot_ser | 0 | sync/xrr_pda_sync | Ux2 | 2/2 w | Nx2 | social | S | S |
| 171 | `xrr_on_lua_spot_removed` | void | N | 1 | level_script.cpp: map_remove_object_spot | 1 | sync/xrr_pda_sync | U | 1/1 w | N | social | S | S |
| 172 | `xrr_on_lua_spot_hint_changed` | void | N | 1 | level_script.cpp: map_change_spot_hint | 0 | sync/xrr_pda_sync | U | 1/1 w | N | social | S | S |
| 173 | `xrr_queue_game_news` | void | A | 1 | script_game_object_inventory_owner.cpp: _give_news | 0 | net/xrr_rpc_world | U | 1/1 w | N | social | S | S |
| 174 | `xrr_note_translation` | void | N | 1 | string_table.cpp: CStringTable::translate | 0 | sync/xrr_news_i18n | E | 1/1 r S | N | social | S | S |
| 175 | `xrr_note_name_translation` | void | N | 2 | xrServer_Objects_ALife_Monsters.cpp: TranslateName | 0 | sync/xrr_news_i18n | E U | 2/2 m S | Nx2 | social | S | S |
| 176 | `xrr_talk_peer_request` | XrrTalkResult | A* | 1 | actor_communication.cpp: CActor::RunTalkDialog | 0 | sync/xrr_npc_lock | E | 1/1 r | N | social | S | S |
| 177 | `xrr_talk_host_is_locked` | bool | V | 1 | actor_communication.cpp: CActor::RunTalkDialog | 0 | sync/xrr_npc_lock | S | 1/1 r | N | social | S | S |
| 178 | `xrr_talk_host_lock` | void | A | 1 | actor_communication.cpp: CActor::RunTalkDialog | 0 | sync/xrr_npc_lock | E | 1/1 r | N | social | S | S |
| 179 | `xrr_talk_release_pending` | void | A | 1 | actor_communication.cpp: CActor::ResumeTalkDialog | 0 | sync/xrr_npc_lock | E | 1/1 w | N | social | S | S |
| 180 | `xrr_is_peer_session` | bool | P | 34 | Car.cpp: CCar::ApplyDamage; CustomZone.cpp: CCustomZone::SwitchZoneState +30 | 11 | net/xrr_net_manager | Sx32 Ux2 | 34/34 r FHT | Nx28 Mx6 | core | S | S |
| 181 | `xrr_is_host_session` | bool | P | 3 | level_sounds.cpp: CLevelSoundManager::Update; poltergeist.cpp: CPoltergeist::send_proxy_detection +1 | 0 | net/xrr_net_manager | Sx2 E | 3/3 r F | Nx3 | core | S | S |
| 182 | `xrr_map_mark_forward` | bool | A* | 3 | map_marks.cpp: CMapMarkManager::add; map_marks.cpp: CMapMarkManager::change +1 | 0 | sync/xrr_map_mark_sync | Sx3 | 3/3 r | Nx3 | social | S | S |
| 183 | `xrr_on_map_mark_applied` | void | N | 3 | map_marks.cpp: CMapMarkManager::add; map_marks.cpp: CMapMarkManager::change +1 | 0 | sync/xrr_map_mark_sync | Ux3 | 3/3 r | Nx3 | social | S | S |
| 184 | `xrr_lease_draw` | u16 | Q | 1 | xrServer.h: xrServer::PerformIDgen | 0 | core/xrr_id_space | E | 1/1 r | N | world | O? | S |
| 185 | `xrr_client_alife_create_blocked` | bool | V | 7 | alife_simulator_script.cpp: xrr_gated_create; alife_simulator_script.cpp: xrr_gated_register +5 | 0 | sync/xrr_entity_release | Sx7 | 7/7 r | Nx7 | world | S | S |
| 186 | `xrr_note_client_alife_create` | CSE_Abstract* | Q | 3 | alife_simulator_script.cpp: xrr_gated_spawn_ammo; alife_simulator_script.cpp: xrr_gated_spawn_item2 +1 | 0 | sync/xrr_container_intent | Sx3 | 3/3 r | Nx3 | world | S | S |
| 187 | `xrr_peer_release_blocked_se` | bool | V | 1 | alife_simulator_script.cpp: xrr_gated_release | 1 | sync/xrr_entity_release | S | 1/1 r | N | world | S | S |
| 188 | `xrr_peer_release_blocked` | bool | V | 1 | script_game_object3.cpp: CScriptGameObject::DestroyObject | 2 | sync/xrr_entity_release | S | 1/1 r | N | world | S | S |
| 189 | `xrr_script_ammo_write_refused` | bool | V | 1 | script_game_object3.cpp: CScriptGameObject::AmmoSetCount | 0 | sync/xrr_entity_release | S | 1/1 w | N | items | S | S |
| 190 | `xrr_alife_teleport_routed` | bool | A* | 1 | alife_simulator_script.cpp: xrr_gated_teleport | 0 | sync/xrr_alife_teleport | S | 1/1 r | N | world | S | S |
| 191 | `xrr_net_unpause_for_multiplayer` | void | X | 0 | - | 1 | **engine** MainMenu | - | - w | - | session | S | S |
| 192 | `xrr_session_active` | bool | P | 17 | Actor_Network.cpp: CActor::net_Relcase; CarWeapon.cpp: CCarWeapon::OnShot +15 | 4 | net/xrr_net_manager | Sx13 Ux2 Ex2 | 17/17 r FH | Nx17 | core | S | S |
| 193 | `xrr_peer_blocks_online` | bool | V | 2 | alife_dynamic_object.cpp: CSE_ALifeDynamicObject::try_switch_online; alife_online_offline_group.cpp: CSE_ALifeOnlineOfflineGroup::try_switch_online | 0 | sync/xrr_entity_release | E S | 2/2 r T | Nx2 | world | S | S |
| 194 | `xrr_peer_online_waits` | bool | V | 2 | alife_dynamic_object.cpp: CSE_ALifeDynamicObject::try_switch_online | 0 | sync/xrr_entity_release | Sx2 | 2/2 r T | Nx2 | world | S | S |
| 195 | `xrr_should_hold_load` | bool | L | 1 | GamePersistent.cpp: CGamePersistent::game_loaded | 0 | net/xrr_net_level_change | S | 1/1 m | N | session | S | S |
| 196 | `xrr_boot_hold` | XrrBootHold | L | 1 | Level_start.cpp: CLevel::xrr_net_start_hold | 0 | net/xrr_net_level_change | U | 1/1 m | N | session | S | S |
| 197 | `xrr_await_world_cut` | XrrBootHold | L | 1 | Level_start.cpp: CLevel::xrr_net_start_await_cut | 0 | net/xrr_net_level_change | U | 1/1 m | N | session | S | S |
| 198 | `xrr_peer_build_begin` | void | L | 1 | alife_surge_manager.cpp: CALifeSurgeManager::spawn_new_objects | 0 | sync/xrr_alife_send | U | 1/1 r | N | world | S | S |
| 199 | `xrr_peer_build_rows` | void | L | 1 | alife_surge_manager.cpp: CALifeSurgeManager::spawn_new_objects | 0 | sync/xrr_world_rows | U | 1/1 w | N | world | M6 | S |
| 200 | `xrr_peer_build_end` | void | L | 1 | alife_surge_manager.cpp: CALifeSurgeManager::spawn_new_objects | 0 | sync/xrr_alife_send | U | 1/1 w | N | world | M6 | S |
| 201 | `xrr_peer_world_build_active` | bool | V | 2 | alife_object.cpp: CSE_ALifeObject::spawn_supplies; alife_trader.cpp: CSE_ALifeTrader::spawn_supplies | 1 | sync/xrr_alife_send | Sx2 | 2/2 f | Nx2 | world | S | S |
| 202 | `xrr_on_host_save_load` | void | L | 1 | Level_network_messages.cpp: CLevel::ClientReceive | 0 | net/xrr_net_level_change | E | 1/1 m | N | session | M8 | S |
| 203 | `xrr_block_host_save_load` | bool | L | 1 | Level_network_messages.cpp: CLevel::ClientReceive | 0 | net/xrr_net_level_change | S | 1/1 r | N | session | M8 | S |
| 204 | `xrr_broadcast_game_saved` | void | L | 1 | console_commands.cpp: CCC_ALifeSave::Execute | 0 | net/xrr_net_level_change | U | 1/1 r | N | session | S | S |
| 205 | `xrr_on_alife_save` | void | L | 1 | alife_storage_manager.cpp: CALifeStorageManager::save | 0 | net/xrr_net_level_change | U | 1/1 m | N | session | S | S |
| 206 | `xrr_on_alife_ids_restored` | void | L | 2 | alife_storage_manager.cpp: CALifeStorageManager::load; alife_update_manager.cpp: CALifeUpdateManager::new_game | 0 | net/xrr_net_level_change | Ux2 | 2/2 m | Nx2 | session | S | S |
| 207 | `xrr_on_alife_load` | void | L | 1 | alife_update_manager.cpp: CALifeUpdateManager::load | 0 | net/xrr_net_level_change | U | 1/1 m | N | session | S | S |
| 208 | `xrr_send_peer_load_last_save_request` | void | L | 1 | console_commands.cpp: CCC_LoadLastSave::Execute | 0 | net/xrr_net_level_change | P(is_peer_session) | 0/1 m | N | session | S | S |
| 209 | `xrr_send_peer_quicksave_request` | void | L | 1 | console_commands.cpp: CCC_ALifeSave::Execute | 0 | net/xrr_net_level_change | P(is_peer_session) | 0/1 m | N | session | S | S |
| 210 | `xrr_arm_host_menu_block` | void | L | 0 | - | 2 | net/xrr_net_manager | - | - w | - | session | O? | S |
| 211 | `xrr_clear_host_menu_block` | void | L | 1 | GamePersistent.cpp: CGamePersistent::game_loaded | 0 | net/xrr_net_manager | U | 1/1 w | N | session | S | S |
| 212 | `xrr_host_menu_blocked` | bool | L | 1 | MainMenu.cpp: CMainMenu::Activate | 0 | net/xrr_net_manager | S | 1/1 w | N | session | S | S |
| 213 | `xrr_set_peer_dialog_active` | void | A | 0 | - | 1 | net/xrr_net_manager | - | - f | - | social | O? | S |
| 214 | `xrr_peer_dialog_active` | bool | V | 1 | script_game_object_inventory_owner.cpp: CScriptGameObject::IsTalking | 0 | net/xrr_net_manager | S | 1/1 f | N | social | S | S |
| 215 | `xrr_tele_on_activate` | void | N | 3 | burer_state_attack_tele_inline.h: CStateBurerAttackTele<Object>::HandleGrenades; burer_state_attack_tele_inline.h: CStateBurerAttackTele<Object>::SelectObjects +1 | 0 | sync/xrr_telekinesis_sync | Ex3 | 3/3 r | Nx3 | creatures | S | S |
| 216 | `xrr_tele_on_fire_t` | void | N | 3 | burer_state_attack_tele_inline.h: CStateBurerAttackTele<Object>::ExecuteTeleFire; burer_state_attack_tele_inline.h: CStateBurerAttackTele<Object>::FireAllToEnemy +1 | 0 | sync/xrr_telekinesis_sync | Ex2 U | 3/3 w | Nx3 | creatures | S | S |
| 217 | `xrr_tele_on_deactivate` | void | N | 1 | burer_state_attack_tele_inline.h: CStateBurerAttackTele<Object>::deactivate | 0 | sync/xrr_telekinesis_sync | U | 1/1 r | N | creatures | S | S |
| 218 | `xrr_force_clear_override_animation` | void | X | 0 | - | 1 | **engine** ai/monsters/control_animation_base_update | - | - w | - | creatures | S | S |
| 219 | `xrr_on_npc_item_attach` | void | N | 1 | script_game_object_inventory_owner.cpp: CScriptGameObject::enable_attachable_item | 0 | sync/xrr_alife_send | E | 1/1 r | N | creatures | S | S |
| 220 | `xrr_send_npc_script_anim` | void | A | 3 | script_game_object2.cpp: CScriptGameObject::play_cycle; stalker_animation_script.cpp: CStalkerAnimationManager::add_script_animation | 0 | sync/xrr_alife_send | Ux2 E | 3/3 r | Nx3 | creatures | S | S |
| 221 | `xrr_send_npc_script_anim_clear` | void | A | 1 | stalker_animation_script.cpp: CStalkerAnimationManager::clear_script_animations | 0 | sync/xrr_alife_send | E | 1/1 r | N | creatures | S | S |
| 222 | `xrr_resolve_aim_target` | CObject* | Q | 1 | base_monster_script.cpp: CBaseMonster::GetCurrentEnemy | 1 | mirror/xrr_mirror_apply | P(peer_world_live) | 0/1 w | M | creatures | S | S |
| 223 | `xrr_render_nameplates` | void | R | 1 | Level.cpp: CLevel::OnRender | 0 | ui/xrr_nameplates | U | 1/1 m F | N | player | M10 | S |
| 224 | `xrr_render_net_health` | void | R | 1 | Level.cpp: CLevel::OnRender | 0 | net/xrr_net_health | U | 1/1 w F | N | player | M10 | S |
| 225 | `xrr_tag_keypress` | void | R | 1 | ActorInput.cpp: CActor::IR_OnKeyboardPress | 0 | sync/xrr_tag_sync | E | 1/1 r | N | player | S | S |
| 226 | `xrr_tag_place_from_map` | void | R | 1 | UIMapWnd.cpp: CUIMapWnd::PingAtCursor | 0 | sync/xrr_tag_sync | E | 1/1 r | N | player | S | S |
| 227 | `xrr_render_tags` | void | R | 1 | HUDManager.cpp: CHUDManager::RenderUI | 0 | ui/xrr_tag_render | E | 1/1 w F | N | player | M9 | S |
| 228 | `xrr_render_chat` | void | R | 1 | HUDManager.cpp: CHUDManager::RenderUI | 0 | ui/xrr_chat_render | E | 1/1 w F | N | player | M9 | S |
| 229 | `xrr_chat_toggle_input` | void | R | 1 | ActorInput.cpp: CActor::IR_OnKeyboardPress | 0 | sync/xrr_chat | E | 1/1 r | N | player | S | S |
| 230 | `xrr_wounded_on_external_health` | void | N | 1 | ActorCondition.cpp: CActorCondition::UpdateCondition | 0 | sync/xrr_wounded | U | 1/1 w T | N | player | S | S |
| 231 | `xrr_wounded_on_condition_update` | void | N | 1 | ActorCondition.cpp: CActorCondition::UpdateCondition | 0 | sync/xrr_wounded | U | 1/1 w T | N | player | S | S |
| 232 | `xrr_wounded_scale_staged_hit` | void | Q | 1 | ActorCondition.cpp: CActorCondition::ConditionHit | 0 | sync/xrr_wounded | U | 1/1 w H | N | player | S | S |
| 233 | `xrr_wounded_note_hit` | void | N | 1 | Actor.cpp: CActor::Hit | 0 | sync/xrr_wounded | E | 1/1 w H | X | player | S | S |
| 234 | `xrr_wounded_clamp_bleed` | void | Q | 1 | EntityCondition.cpp: CEntityCondition::UpdateHealth | 0 | sync/xrr_wounded | U | 1/1 w T | N | player | S | S |
| 235 | `xrr_wounded_full_body_clip` | pcstr | Q | 1 | ActorAnimation.cpp: CActor::g_SetAnimation | 0 | sync/xrr_wounded | S | 1/1 w F | N | player | S | S |
| 236 | `xrr_local_full_body_motion` | MotionID | Q | 1 | ActorAnimation.cpp: CActor::xrr_full_body_motion | 0 | player/xrr_player_sync | S | 1/1 w F | N | player | S | S |
| 237 | `xrr_on_outfit_worn_changed` | void | N | 2 | CustomOutfit.cpp: CCustomOutfit::OnMoveToRuck; CustomOutfit.cpp: CCustomOutfit::OnMoveToSlot | 0 | player/xrr_player_sync | Ex2 | 2/2 m | Nx2 | player | S | S |
| 238 | `xrr_wounded_move_scale` | float | Q | 1 | Actor_Movement.cpp: CActor::g_cl_CheckControls | 0 | sync/xrr_wounded | S | 1/1 f F | N | player | D | S |
| 239 | `xrr_wounded_rescue_locks_input` | bool | V | 5 | ActorInput.cpp: CActor::IR_OnKeyboardHold; ActorInput.cpp: CActor::IR_OnKeyboardPress +3 | 0 | sync/xrr_wounded | Sx5 | 5/5 w F | Nx5 | player | S | S |
| 240 | `xrr_is_player_downed` | bool | P | 7 | enemy_manager.cpp: CEnemyManager::change_from_wounded; enemy_manager.cpp: CEnemyManager::need_update +3 | 2 | sync/xrr_wounded | Sx7 | 7/7 w T | Nx7 | player | S | S |
| 241 | `xrr_wounded_rescue_hud_fov` | float | Q | 1 | ActorCameras.cpp: CActor::cam_Update | 0 | sync/xrr_wounded_view | E | 1/1 w F | N | player | S | S |
| 242 | `xrr_wounded_debug_cmd` | void | C | 1 | console_commands.cpp: CCC_XrrWoundedDebug::Execute | 0 | sync/xrr_wounded | U | 1/1 w | Y | console | S | CON |
| 243 | `xrr_goto_cmd` | void | C | 1 | console_commands.cpp: CCC_XrrGoto::Execute | 0 | sync/xrr_world_objects | U | 1/1 w | Y | console | S | CON |
| 244 | `xrr_peer_keeps_row_client_data` | bool | V | 2 | alife_dynamic_object.cpp: CSE_ALifeDynamicObject::on_failed_switch_online; alife_switch_manager.cpp: CALifeSwitchManager::try_switch_online | 0 | sync/xrr_world_rows | Sx2 | 2/2 f T | Nx2 | world | S | S |
| 245 | `xrr_render_wounded` | void | R | 1 | HUDManager.cpp: CHUDManager::RenderUI | 0 | ui/xrr_wounded_render | E | 1/1 w F | N | player | M9 | S |
| 246 | `xrr_message_box_xml_file` | LPCSTR | R | 1 | UIMessageBox.cpp: CUIMessageBox::InitMessageBox | 0 | ui/xrr_message_box_bridge | U | 1/1 w | N | player | S | S |
| 247 | `xrr_time_advance_blocked` | bool | V | 1 | level_script.cpp: change_game_time | 0 | net/xrr_time_authority | S | 1/1 w | N | session | S | S |
| 248 | `xrr_on_engine_time_advanced` | void | N | 1 | level_script.cpp: change_game_time | 0 | net/xrr_time_authority | U | 1/1 r | N | session | S | S |
| 249 | `xrr_time_factor_blocked` | bool | V | 1 | level_script.cpp: set_time_factor | 0 | net/xrr_time_authority | S | 1/1 w | N | session | S | S |
| 250 | `xrr_on_engine_time_factor_changed` | void | N | 1 | level_script.cpp: set_time_factor | 0 | net/xrr_time_authority | U | 1/1 r | N | session | S | S |
| 251 | `xrr_device_time_factor_blocked` | bool | V | 2 | console_commands.cpp: CCC_FreezeTime::Execute; console_commands.cpp: CCC_TimeFactor::Execute | 0 | net/xrr_time_authority | Sx2 | 2/2 r | Nx2 | session | S | S |
| 252 | `xrr_on_weather_fx_started` | void | N | 2 | level_script.cpp: set_weather_fx; level_script.cpp: start_weather_fx_from_time | 0 | net/xrr_rpc_world | Ux2 | 2/2 r | Nx2 | session | S | S |
| 253 | `xrr_rewrite_script_source` | bool | L | 1 | script_storage.cpp: CScriptStorage::do_file | 0 | core/xrr_script_rewrite | S | 1/1 w | N | session | S | S |
| 254 | `xrr_install_lua_rewrite_searcher` | void | L | 1 | script_storage.cpp: CScriptStorage::reinit | 0 | core/xrr_script_rewrite | U | 1/1 w | N | session | S | S |

### A.2 Types, externs, constants, includes (counted, read)

| Declaration | Engine users | Area header |
|---|---|---|
| `struct XrrCommunityGoodwillChangeScope` (inline, calls `xrr_change_goodwill_enter/leave`) | 1 file (`relation_registry.cpp`, `ChangeCommunityGoodwill`) | social |
| `struct XrrOwnGoodwillScope` (inline, calls `xrr_own_goodwill_enter/leave`) | 1 file (`relation_registry_actions.cpp`) | social |
| `struct XrrPeerAnchor` | 1 file (`xrEngine/EngineThreading.cpp`, `xrr_add_peer_bone_spatials`) | world |
| `constexpr u8 XRR_WSE_SUB_MISSILE` | 1 file (`Missile.cpp`) | items |
| `enum MonsterAbility` (wire codes) | enumerators in 5 engine files (`MA_NONE` x3, `MA_BURER_GRAVI_*`, `MA_CONTROLLER_PSY_0`, `MA_BLOODSUCKER_VAMPIRE`) | creatures |
| `enum MonsterEffectType` (wire codes) | 13 enumerators across the monster files | creatures |
| `enum XrrTalkResult` | `XRR_TALK_BLOCKED`, `XRR_TALK_REQUEST_SENT` in `actor_communication.cpp` | social |
| `enum XrrBootHold` | `XRR_BOOT_WAIT`, `XRR_BOOT_ABORT` in `Level_start.cpp` | session |
| 8 `extern int g_xrr_*` (`rpc_stats`, `rows_codec`, `rows_drop_chunk`, `pstor_dump_dropped`, `perf_probe`, `perf_stutter_ms`, `phase_assert`, `player_sync_ms`) | `console_commands.cpp` only (`CCC_RegisterCommands`) | console |
| `#include "xrr_settings.h"` | `console_commands.cpp` only: `g_xrr_flags` x16, `g_xrr_player_name` x4, `xrr_settings_on_flag_changed`, `xrr_settings_on_player_name_changed`, 16 `XRR_SET_*` masks (counted); 12 xrRazom files reach a settings symbol or an extern only through the bridge | console |
| `#include <string>` | `script_storage.cpp` (`xrr_rewrite_script_source`'s `std::string&`) | session |
| forward declarations (`CEntity`, `CObject`, `CSE_Abstract`, `CActor`, `SHit`, `lua_State`, ...; several repeated) | - | each header forward-declares what its signatures need |

Engine includers with no bridge use at all: `stalker_animation_torso.cpp` (a dead include; its only
`xrr_` text is the include line). Engine files that call the bridge without including it:
`xrEngine/device.cpp` (declares `bool xrr_session_active();` itself) and `xrServer.h` (declares
`u16 xrr_lease_draw();` itself).

### A.3 Summary tables (counted)

| Kind | Functions | Engine call sites |
|---|---|---|
| N notification | 97 | 135 |
| L lifecycle | 31 | 32 |
| V site veto | 28 | 48 |
| A action / relay | 23 | 42 |
| Q query | 18 | 34 |
| P core predicate | 15 | 163 |
| A* consuming relay | 13 | 21 |
| R render-UI | 10 | 10 |
| X reverse (engine-defined) | 9 | 3 |
| B lifted body | 7 | 9 |
| C console command | 3 | 3 |
| **total** | **254** | **500** |

| Engine folder | Call sites |
|---|---|
| xrGame | 380 |
| xrGame/ai | 105 |
| xrGame/ui | 7 |
| xrServerEntities | 6 |
| xrEngine | 2 |

| Engine class (or file, for free functions) | Call sites | Distinct bridge functions |
|---|---|---|
| CActor | 39 | 29 |
| CScriptGameObject (Lua bindings) | 24 | 19 |
| CHelicopter | 18 | 6 |
| CAI_Stalker | 14 | 5 |
| CSE_ALifeOnlineOfflineGroup | 14 | 5 |
| (free) alife_simulator_script.cpp (`xrr_gated_*` Lua thunks) | 14 | 6 |
| CLevel | 11 | 10 |
| CInventoryOwner | 10 | 6 |
| CCustomMonster | 10 | 5 |
| CBaseMonster | 10 | 5 |
| (free) level_script.cpp | 10 | 8 |
| CPoltergeist | 9 | 6 |
| CCar | 9 | 9 |
| CMapMarkManager | 9 | 3 |
| CEnemyManager | 8 | 3 |
| CStalkerAnimationManager, xrServer, CALifeUpdateManager | 7 each | 3, 7, 6 |
| CBurer, CPsyDogPhantom, CExplosive, CZombie, CWeapon, CWeaponMagazinedWGrenade, CMissile | 6 each | 2-6 |
| (114 more classes / files) | 228 | |

| Engine call sites per function | 0 | 1 | 2 | 3 | 4 | 5 | 7 | 10 | 13 | 14 | 17 | 29 | 30 | 34 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Functions | 13 | 165 | 42 | 15 | 5 | 5 | 2 | 1 | 1 | 1 | 1 | 1 | 1 | 1 |

The six functions with 13+ sites are all core predicates (`xrr_is_peer_session` 34, `xrr_peer_world` 30,
`xrr_is_player_dummy` 29, `xrr_session_active` 17, `xrr_peer_world_live` 14, `xrr_is_remote_authored`
13): 137 of the 500 sites. The 13 with no engine site are the 7 engine-defined callbacks xrRazom calls,
the 4 goodwill-scope halves, `xrr_arm_host_menu_block`, `xrr_set_peer_dialog_active`.

**Functions with exactly one engine call site: 165** (`xrr_` dropped). This is the shape CONTRIBUTING asks
for (a co-op branch beyond a few lines goes behind a function), so it is not a delete list; the delete
candidates are the thin wrappers of section 3.

| Kind | One-site functions |
|---|---|
| N (65) | artifact_register, artifact_unregister, note_avatar_item_reject, note_translation, notify_trade_transfer, on_actor_info_portion, on_actor_info_portion_disabled, on_actor_item_drop, on_actor_item_spent, on_actor_item_take, on_actor_item_use, on_alife_entity_release, on_alife_npc_offline, on_alife_npc_online, on_alife_object_added, on_artifact_revealed, on_avatar_footstep, on_box_item_added, on_car_weapon_destroy, on_car_weapon_spawn, on_community_relation_set, on_crow_die, on_engine_time_advanced, on_engine_time_factor_changed, on_entity_die, on_explosive_exploded, on_gl_grenade_change, on_heli_destroy, on_heli_explode, on_heli_spawn, on_item_upgrade_installed, on_lua_spot_hint_changed, on_lua_spot_removed, on_missile_destroy, on_npc_community_change, on_npc_info_portion, on_npc_item_added, on_npc_item_attach, on_object_net_spawn, on_object_use, on_phys_impulse, on_pseudogiant_stomp, on_talk_dialog_closed, on_talk_dialog_opened, on_vampire_end, on_vampire_start, on_vehicle_attached, on_vehicle_detached, on_weapon_addon_change, on_weapon_fire_end, on_weapon_reload, on_world_item_destroy, on_world_item_offline, on_world_item_reject, on_world_item_taken, on_world_object_destroy, on_world_object_offline, on_zone_state_switch, stat_sched_bubble_hit, tele_on_deactivate, vehicle_on_car_destroyed, vehicle_on_car_spawned, wounded_note_hit, wounded_on_condition_update, wounded_on_external_health |
| L (28) | apply_world_create, await_world_cut, block_host_save_load, boot_hold, broadcast_game_saved, clear_host_menu_block, host_menu_blocked, install_lua_rewrite_searcher, intercept_level_change, level_change_refused, menu_tick, on_alife_load, on_alife_save, on_host_save_load, on_level_change_holder, on_level_objects_removed, on_local_actor_net_spawned, peer_build_begin, peer_build_end, peer_build_rows, relocate_join_actor, rewrite_script_source, script_register, seed_join_health, send_peer_load_last_save_request, send_peer_quicksave_request, should_hold_load, tick |
| V (17) | avatar_weapon_in_hands, car_gun_authority, is_peer_kinematic_prop, is_remote_reveal, local_actor_mans, npc_info_write_blocked, npc_talk_allowed, peer_dialog_active, peer_release_blocked, peer_release_blocked_se, script_ammo_write_refused, server_entity_lost, talk_host_is_locked, time_advance_blocked, time_factor_blocked, trade_acquire_lock, vehicle_is_kinematic |
| Q (12) | car_gun_shooter, lease_draw, local_full_body_motion, peer_anchors, proxy_goodwill_fallback, resolve_aim_target, saved_vehicle_seat, wounded_clamp_bleed, wounded_full_body_clip, wounded_move_scale, wounded_rescue_hud_fov, wounded_scale_staged_hit |
| A (12) | mirror_forget, queue_game_news, send_grenade_throw, send_monster_jump_end, send_monster_jump_ground, send_monster_psy_hit_end, send_monster_rotation_jump_end, send_monster_threaten_end, send_npc_script_anim_clear, send_peer_heli_hit, talk_host_lock, talk_release_pending |
| R (10) | chat_toggle_input, message_box_xml_file, mod_version, render_chat, render_nameplates, render_net_health, render_tags, render_wounded, tag_keypress, tag_place_from_map |
| A* (9) | alife_teleport_routed, corpse_drag_capture, corpse_drag_release, missile_relay_actor_throw, relay_mirror_npc_use, route_container_addon_detach, route_ground_pickup, talk_peer_request, trade_request_stock_if_needed |
| B (5) | add_avatar_enemies, heli_mirror_update_cl, mirror_monster_resnap, mirror_turn_animation, on_weapon_state_switch |
| P (3), C (3), X (1) | is_host_creature_se, is_npc_mirror, is_remote_authored_or_corpse_se; goto_cmd, net_sim_cmd, wounded_debug_cmd; is_explosive_item |

### A.4 Co-sited clusters: engine functions calling two or more non-core bridge functions (counted: 47 of 362 hooked engine functions; outcome read)

| Engine function | Bridge calls in it | Outcome |
|---|---|---|
| `CInventoryOwner::TransferInfo` | `npc_info_write_blocked`, `on_actor_info_portion`, `_disabled`, `on_npc_info_portion` | M4 (the veto stays: it gates the whole function) |
| `CALifeSwitchManager::remove_online` | `on_world_item_offline`, `on_world_object_offline`, `on_alife_npc_offline` | M1 |
| `xrServer::Process_event_destroy` | `on_world_item_destroy`, `on_world_object_destroy` | M2 |
| `xrServer::Process_event_reject` | `on_world_item_reject`, `note_avatar_item_reject` | M3 |
| `CCar::net_Destroy` / `CCar::net_Spawn` | `on_car_weapon_destroy` + `vehicle_on_car_destroyed` / `on_car_weapon_spawn` + `vehicle_on_car_spawned` | M5 / not merged (different points of `net_Spawn`) |
| `CALifeSurgeManager::spawn_new_objects` | `peer_build_begin`, `_rows`, `_end` | M6 (rows + end); begin sits before `spawn_new_spawns` |
| `CLevel::xrr_net_start_world` | `seed_join_health`, `apply_world_create` | M7 |
| `CLevel::ClientReceive` | `block_host_save_load`, `on_host_save_load` | M8 |
| `CHUDManager::RenderUI` / `CLevel::OnRender` | tags, wounded, chat / nameplates, net health | M9 / M10 |
| `CALifeUpdateManager::change_level` | `level_change_refused`, `intercept_level_change`, `set_level_change_hook_active` x2, `on_level_change_holder` | not merged: around the Lua hook and the vanilla transition |
| `CScriptGameObject::TransferItem` / `move_item_from_to` | `route_transfer_item`, `suppress_if_container`, `notify_trade_transfer`, `notify_container_move` / the second and fourth | not merged: the two sites call different subsets |
| `CActor::ActorUse` | `corpse_drag_capture`, `corpse_drag_release`, `relay_mirror_npc_use` | not merged: three different branches (grab, release, use) |
| `CActor::RunTalkDialog` | `talk_peer_request`, `talk_host_is_locked`, `talk_host_lock` | not merged: peer request, host check, host lock in sequence with engine code between |
| `CActor::shedule_Update` | `npc_is_busy`, `npc_talk_allowed` (+ `is_player_dummy`) | not merged: `npc_is_busy` also gates `TryToTalk` alone |
| `CActor::IR_OnKeyboardPress` | `tag_keypress`, `chat_toggle_input`, `wounded_rescue_locks_input` | not merged: different keys / an early return |
| `CActorCondition::UpdateCondition` | `wounded_on_external_health`, `_on_condition_update` | not merged: top of the function vs around `inherited::UpdateCondition` |
| `change_game_time`, `set_time_factor` | `time_*_blocked` + `on_engine_time_*` | not merged: before / after the vanilla apply |
| `CMapMarkManager::add/change/remove` | `map_mark_forward` + `on_map_mark_applied` | not merged: before / after the local apply (xrRazom-added functions) |
| `CScriptGameObject::UnloadMagazine` / `ForceUnloadMagazine` / `AmmoSetCount` | `route_weapon_unload` + `on_weapon_magazine_unloaded` / `script_ammo_write_refused` + `on_item_ammo_set` | not merged: veto before, notification after the engine call |
| `CSE_ALifeDynamicObject::try_switch_online`, `CSE_ALifeOnlineOfflineGroup::try_switch_online` | `nearest_actor_distance`, `peer_blocks_online`, `peer_online_waits` | not merged: distance query, veto, wait in different branches |
| `CMissile::Throw` | `send_grenade_throw`, `missile_relay_actor_throw` (+ `is_remote_authored_or_corpse`) | not merged: NPC throw vs actor throw branches (T8 H2) |
| `CWeaponMagazinedWGrenade::LaunchGrenade` | `on_gl_grenade_change`, `on_weapon_shot` | not merged: round consumed vs shell emitted, different points |
| `CCarWeapon::OnShot` | `car_gun_authority`, `car_gun_shooter` | not merged: veto and query feed two different locals |
| `CCar::Hit`, `CHangingLamp::Hit` | `send_peer_destroyable_hit` + `local_actor_mans` / + `on_destroyable_destroyed` | not merged: veto, then a branch inside it / the fatal edge later |
| `CAdvancedDetector::UpdateAf`, `CSimpleDetector::UpdateAf` | `reveal_keepalive`, `on_detector_beep` | not merged: per-artefact loop vs the beep branch |
| `CALifeSimulatorBase::release` | `on_alife_actor_item_release`, `on_alife_entity_release` | not merged: adjacent and unconditional here (read), but `CALifeSimulator__release` calls the first alone, so a merge removes no function |
| `CMonsterEnemyMemory::update` | `any_player_sees`, `add_avatar_enemies` | not merged: R6 runtime, two different steps |
| `CCustomMonster::shedule_Scale` | `nearest_peer_dist_sq`, `stat_sched_bubble_hit` | not merged: the stat fires only when a peer wins |
| `CStepManager::update` | `nearest_peer_dist_sq`, `on_avatar_footstep` (+ `is_player_dummy`) | not merged: different steps |
| `CControllerPsyHit::deactivate` | `send_monster_ability_effect`, `send_monster_psy_hit_end` | not merged: an effect vs the control edge |
| `CUIGameSP::StartTrade` | `trade_acquire_lock`, `trade_request_stock_if_needed` | candidate (adjacent, both early returns), not proposed: their order is a documented contract ("call FIRST") and each is a separate decision |
| the three `xrr_gated_spawn_*` Lua thunks | `client_alife_create_blocked`, `note_client_alife_create` | not merged: veto, then a wrap of the engine call's result |
| `GamePersistent::game_loaded`, `CCC_ALifeSave::Execute`, `CCC_LoadLastSave::Execute` | session / save hooks | not merged: different branches |

**Solo reach (counted, gates read for every veto):** 476 of the 500 sites run in a solo game; only 24
are wrapped in a core predicate that is false in solo (`xrr_peer_world` x6, `xrr_is_player_dummy` x8,
`xrr_is_peer_session` x5, `xrr_session_active` x2, `xrr_is_remote_authored`, `xrr_is_host_session`,
`xrr_peer_world_live`). Every
veto and every predicate is called unconditionally: the call is the gate. **Hot sites: 168, of which 152
run in solo, in 62 functions.** What those 152 cost in solo, by the definition's first test (read): a
static flag (`xrr_peer_world`, `xrr_peer_world_live`, `xrr_peer_wants_crow_id`, `xrr_npc_is_busy`,
`xrr_peer_keeps_row_client_data`, the jump/fake-death sends; 35 sites); a role check that returns
(`xrr_is_peer_session`, `xrr_session_active`, `xrr_has_active_peers`, `xrr_nearest_peer_dist_sq`, the
detector hooks, `xrr_send_peer_destroyable_hit`; 42 sites); a manager lookup that runs in solo because
`XrrNetManager` exists there (R1) — `xrr_is_player_dummy`'s `dummies().is_dummy(id)` at 17 hot sites,
`xrr_find_nearest_proxy`, `xrr_is_peer_kinematic_prop` per collision, the ticks; 27 sites); other bodies
(48 sites, read): `xrr_pick_player_target` / `xrr_any_player_sees` / `xrr_add_avatar_enemies` (they ARE
vanilla's target choice now: R6), `xrr_vehicle_is_kinematic` (a hash lookup per car per physics step,
R4), the wounded hooks (inert unless armed: each tests `s_wounded` / `actor != g_actor` first), the
render calls (return on an empty list), `xrr_is_remote_authored*` and `xrr_is_remote_actor` (a CLSID or
pointer compare), `xrr_is_player_downed` (a `smart_cast` and a field). **So no hot solo call does work
beyond what an accepted row records** (R4: the car hash per physics step; R5: the name map; R6: the
monster targeting that is vanilla's own choice now); the dearest per-call costs are hash lookups
(`xrr_is_player_dummy` x17, `xrr_vehicle_is_kinematic`, `xrr_is_peer_kinematic_prop`) and
`smart_cast`s (`xrr_is_player_downed` x7, `xrr_avatar_weapon_in_hands`). `XrrNetManager` is created
lazily by `XrrNetManager::instance()` (first callers: the Lua `XrrNet()` binding, which 13 xrRazom
scripts call; `xrr_players_nearest_dist_sq`; the Steam join path), so an `m` body is a null check or a
registry lookup depending on whether it exists yet. xrGame and xrRazom are static libraries linked into
one `Application`; xrGame and xrRazom set `WholeProgramOptimization` in Release-AVX and xrEngine links
with LTCG, so the flag predicates CAN inline across the boundary (not checked in the generated code).

**Why three core counts:** kind P has 15 functions; `xrr_is_player_downed` is one of them but belongs to
the wounded module, so the core header carries 14; inlining `xrr_is_remote_actor` (optional) leaves 13.

| Hot function (runs in solo) | Hot | Body | Engine functions |
|---|---|---|---|
| `xrr_peer_world` | F H T | flag | CCustomMonster / CBaseMonster / CAI_Stalker `UpdateCL`, `Hit`, `shedule_Update`; CObjectHandler::weapon_bones; CExplosive::ExplodeWaveProcessObject |
| `xrr_peer_world_live` | F T | flag | CCustomMonster::UpdateCL x4, CStalkerAnimationManager x4, `shedule_Update` |
| `xrr_is_player_dummy` | F H T | manager | CHudItem::ParentIsLocalActor, CHUDRecon::Update, SBinocVisibleObj::Update, CStepManager::update, CEnemyManager x3, CMonsterEnemyManager x2, CController hits, CActor::shedule_Update, ... |
| `xrr_is_peer_session` | F H T | role | CHelicopter::UpdateCL / Hit / OnShot, CCustomZone::UpdateOnOffState, CLevelSoundManager::Update, CALifeMonsterBrain::update, CSE_ALifeMonsterAbstract::redundant |
| `xrr_session_active` | F H | role | CRenderDevice::End, CMainMenu::OnFrame, CSoundPlayer::update_playing_sounds, CCarWeapon::OnShot, CPhysicsShellHolder::PHHit |
| `xrr_is_player_downed` | T | work (smart_cast) | CEnemyManager x4, CMonsterEnemyMemory::find_best_enemy x3 |
| `xrr_nearest_peer_dist_sq` / `xrr_nearest_actor_distance` | F T | role | every `shedule_Scale` override, CStepManager::update, every `try_switch_online/offline` |
| `xrr_peer_wants_crow_id` | T | flag | the three `AlwaysTheCrow` |
| `xrr_pick_player_target`, `xrr_any_player_sees`, `xrr_add_avatar_enemies`, `xrr_find_nearest_proxy` | T F | work / manager | the monster ability and enemy-memory paths (R6) |
| `xrr_is_remote_authored`, `_or_corpse`, `xrr_is_remote_actor`, `xrr_is_npc_mirror` | F H T | compare + flag | CGameObject / CEntityAlive `shedule_Update`, CFlashlight / CWeaponSSRS `UpdateCL`, CActor::UpdateCL / cam_Update, CActorMemory::camera, CSightManager::aim_target, CWeapon::CheckForMisfire, CShootingObject::SendHitAllowed |
| `xrr_send_peer_destroyable_hit`, `xrr_on_destroyable_destroyed`, `xrr_on_phys_impulse`, `xrr_on_weapon_shot`, `xrr_on_item_condition_set`, `xrr_car_gun_*`, `xrr_local_actor_mans` | H | role / work | the destroyable `Hit`s, PHHit, OnShot, ChangeCondition, CCarWeapon::OnShot |
| `xrr_vehicle_is_kinematic`, `xrr_is_peer_kinematic_prop` | P | hash lookup | CCar::PhDataUpdate, CPHCollisionDamageReceiver::CollisionHit |
| `xrr_peer_anchors` | B | role | `xrr_add_peer_bone_spatials` (bone thread) |
| `xrr_note_translation`, `xrr_note_name_translation` | S | role / manager (R5) | CStringTable::translate, TranslateName |
| the wounded hooks (`_on_condition_update`, `_on_external_health`, `_clamp_bleed`, `_scale_staged_hit`, `_note_hit`, `_full_body_clip`, `_rescue_locks_input`, `_rescue_hud_fov`, `_move_scale`) | F T H | static test, inert unless armed | CActorCondition, CEntityCondition::UpdateHealth, CActor input / camera / animation |
| `xrr_tick`, `xrr_menu_tick`, the five render calls, detector hooks | F | manager / empty list / role | CLevel::OnFrame, CMainMenu::OnFrame, CLevel::OnRender, CHUDManager::RenderUI, the detector `UpdateAf` |

## 2. Level 1: the cut

**What a bridge edit costs today (counted, include closure by basename, then spot-read).** 154 engine
files include the bridge (146 `.cpp`, 8 headers), all 154 include lines are pure additions against
`871e24912` (154 `+`, 0 `-`). Because `CustomMonster.h` ends with `#include "custommonster_inline.h"`,
and that header includes the bridge for ONE call (`xrr_peer_world()` in `CCustomMonster::invulnerable`),
every TU that sees `CustomMonster.h` (every monster, stalker, `PhysicObject.h`, `script_engine_export.h`
...) gets the bridge: **any bridge edit recompiles about 365 engine TUs + 79 xrRazom TUs**, not 154. The
basename match can over-count slightly; `PhysicObject.h → CustomMonster.h` and
`ai_stalker.h → CustomMonster.h` were read.

**Proposed headers** (new folder `src/xrGame/xrRazom/bridge/`, declaration-only, each forward-declares its
own types). Function counts after L2; "includers" = engine files that would include it; "reach" = engine
TUs an edit of it recompiles.

| Header | Functions (today) | Types it carries | Engine includers | Engine TU reach |
|---|---|---|---|---|
| `xrr_bridge_core.h` | 14: `xrr_peer_world`, `_live`, `xrr_is_npc_mirror`, `xrr_is_host_creature_se`, `xrr_is_remote_authored` + 3 variants, `xrr_is_player_dummy`, `xrr_is_remote_actor`, `xrr_is_peer_session`, `xrr_is_host_session`, `xrr_session_active`, `xrr_has_active_peers` | - | 77 | 311 |
| `xrr_bridge_creatures.h` | 37 (monsters, stalkers, mirror bodies, abilities, targeting, telekinesis, NPC sound / anim / die) | `MonsterAbility`, `MonsterEffectType` | 34 (4 of them `*_inline.h`) | 32 |
| `xrr_bridge_world.h` | 50 (a-life seams, server events, scheduler views, create / release gates, peer build, destroyables, zones, physics) | `XrrPeerAnchor` | 36 | 36 |
| `xrr_bridge_items.h` | 40 (inventory, weapons, artefacts / detectors, containers, trade routing) | `XRR_WSE_SUB_MISSILE` | 25 | 25 |
| `xrr_bridge_social.h` | 35 (relations and their scopes, info portions, talk / trade locks, NPC use, map marks and spots, news, translations) | the two goodwill scopes, `XrrTalkResult` | 13 | 13 |
| `xrr_bridge_session.h` | 35 (tick, level change, boot hold, save / load, time authority, weather, script rewrite) | `XrrBootHold`, `<string>` | 14 | 14 |
| `xrr_bridge_player.h` | 23 (wounded, full-body motion, outfit gesture, avatar footstep, nameplates, tags, chat, message box) | - | 16 | 16 |
| `xrr_bridge_vehicles.h` | 17 (heli, car, mounted gun, seats) | - | 7 | 7 |
| `xrr_bridge_console.h` | 3 + 8 externs + `xrr_settings.h` | - | 1 (`console_commands.cpp`) | 1 |

Engine files by number of area headers they would need: 1 header: 98; 2: 43; 3: 11 (`Weapon.cpp`,
`Missile.cpp`, `Car.cpp`, `ai_stalker.cpp`, `enemy_manager.cpp`, `anti_aim_ability.cpp`,
`step_manager.cpp`, `console_commands.cpp`, `script_game_object2/3.cpp`,
`script_game_object_inventory_owner.cpp`); 6: `Actor.cpp`; 0: `stalker_animation_torso.cpp` (dead
include). Narrow includes = 223 include lines in place of 154 (+69), every one inside an include hunk that
is already ours.

**Options and verdict.**

**The cheapest lever (counted, `level_one.py`):** `CustomMonster_inline.h`
includes the whole bridge for one `xrr_peer_world()` call. Replacing that include line with the
declaration `bool xrr_peer_world();` (the precedent: `xrServer.h` and `xrEngine/device.cpp` declare their
one function themselves) cuts the reach of every bridge edit **from 365 to 163 engine TUs**, with one line
changed inside a line that is already ours. Doing the same in the three other core-only headers
(`stalker_animation_manager_impl.h`: `xrr_peer_world_live`; `monster_state_attack_inline.h`,
`bloodsucker_vampire_inline.h`: `xrr_is_player_dummy`) gives **148**. Under option C the core header's own
reach drops from 311 to 90 (one header) or 73 (four).

| Option | Engine include-line churn | Worst fan-out of an edit | Typical area edit | Merge cost |
|---|---|---|---|---|
| A0. Umbrella kept; `CustomMonster_inline.h` (and optionally the three other core-only headers) declare their one predicate instead of including the bridge | 1 (or 4) lines | 163 (148) + 79 | 163 (148) + 79 | none (own added lines); the declaration must match the bridge's (a mismatch is a link error, not a silent one) |
| A. Umbrella only (`xrr_engine_bridge.h` includes the nine) | 0 | 365 + 79 | 365 + 79 | none |
| B. Hybrid: the 8 engine headers include the narrow header they need; every `.cpp` keeps the umbrella | 8 lines | 311 (core) | about 150 (the 146 direct `.cpp` plus the creature headers' 32 for a creatures edit) | 8 one-line changes in added lines |
| C. Narrow everywhere | 154 lines changed + 69 added, all in our own include hunks | 311 (core) | 1-36 | none upstream (no upstream line touched); the next merge (772/773) touches `alife_graph_registry.cpp` and `device.cpp`, not their include lines (read the hunk heads) |

**Recommendation: A0 first (1-4 lines, most of the fan-out gain), then decide C on its own merits.**
A0 alone takes a bridge edit from 365 to 148-163 engine TUs. C on top takes a typical area edit to
1-36 TUs and makes each engine file name what it uses; it costs a 154-file commit, all inside our own
include hunks (no upstream conflict surface). B is dominated by A0 + C. A alone buys readability only.
Whatever is chosen, the core header stays the widest (73-311 TUs), the argument for keeping it small and
stable (section 3 reduces it to 13).

**The rule becomes:** "Engine files include only `xrRazom/bridge/xrr_bridge_<area>.h` headers
(declaration-only), and only the areas they call." The listed exceptions stay: `xrEngine/x_ray.cpp`'s two
boot headers, and `xrServerEntities/object_factory_register.cpp`'s `player/xrr_peer_avatar.h` (needed for
`ADD(CXrrPeerAvatar, ...)`). **Doc gap found:** `code_architecture.md` "The engine boundary" names only
`x_ray.cpp` as an exception; `object_factory_register.cpp` is a second one, today undocumented.
`xrServer.h` and `xrEngine/device.cpp` keep declaring their one function themselves (they would otherwise
pull a header into every `xrServer.h` includer; T8 decided the same). Types and enums go with their area
(A.2); the wire-code enums stay where both the engine monster files and `net/xrr_rpc_monster_ability.cpp`
see them, i.e. in `xrr_bridge_creatures.h`. The include-line trailing comments that list names
(`// xrRazom: xrr_is_player_dummy (...)`) are rewritten or dropped in the same unit: several are already
stale (`PHDestroyable.cpp`'s names `xrr_is_host`, which no longer exists).

**Divergence doc:** no row (every edit is a co-op hook's include). **Behaviour:** none; compile only.

## 3. Level 2: merge / delete

### 3.1 The core predicates, and the "compositions" premise

The core reduces to **13 predicates**: `xrr_is_peer_session`, `xrr_is_host_session`, `xrr_session_active`,
`xrr_has_active_peers`, `xrr_peer_world`, `xrr_peer_world_live`, `xrr_is_npc_mirror`,
`xrr_is_host_creature_se`, `xrr_is_remote_authored`, `xrr_is_remote_authored_or_corpse`, `_or_corpse_se`,
`_or_corpse_at`, `xrr_is_player_dummy` (plus `xrr_is_remote_actor` if it is not inlined).

**The code disagrees with the proposal here.** Every veto definition was read (36 functions): **no veto is
an exact composition of the core predicates.** Each reads xrRazom state the engine cannot name
(`s_crow_set`, `s_cars`, the NPC lock table, the peer chain window, the build flag, the reveal list), or
adds a rate-limited log line (`xrr_script_health_write_refused` = `xrr_is_remote_authored_or_corpse(
net_Find(id))` + log; `xrr_device_time_factor_blocked` = `xrr_session_active() && !fsimilar(tf, 1)` + log).
The compositions that exist are already core (`xrr_is_remote_authored` = avatar CLSID ||
(`xrr_is_npc_mirror` && `xrr_peer_world_live`); `_or_corpse_at` = the by-id dispatch of the other two).
The one composition at the SITE is `xrr_is_player_dummy(id) && xrr_arena_walkin_active()`, written twice
(M11). Inlining the shortest vetoes (`xrr_peer_world_build_active` = `return s_build_active`,
`xrr_peer_dialog_active`, `xrr_is_peer_explosion`) would need their static exported: worse, not cleaner.

### 3.2 The units

Each compiles alone; each is behaviour-neutral for solo, host and peer when the order of the merged calls
is kept.

| Unit | Change | Engine hunks touched | Bridge functions | Neutral? |
|---|---|---|---|---|
| M1 | `xrr_on_world_item_offline` + `xrr_on_world_object_offline` + `xrr_on_alife_npc_offline` → `xrr_on_alife_object_offline(id)`, which calls the three in the same order (read: three adjacent unconditional calls with the same id before `Perform_destroy`) | `CALifeSwitchManager::remove_online`: 3 lines → 1 | −2 | yes (same calls, same order; each keeps its own role gate) |
| M2 | `xrr_on_world_item_destroy(id, parent)` + `xrr_on_world_object_destroy(id)` → `xrr_on_server_object_destroy(id, parent)` (adjacent, read) | `xrServer::Process_event_destroy`: 2 → 1 | −1 | yes |
| M3 | `xrr_on_world_item_reject` + `xrr_note_avatar_item_reject` → `xrr_on_server_item_reject(item, parent)` (adjacent, read) | `xrServer::Process_event_reject`: 2 → 1 | −1 | yes |
| M4 | the three info notifications → `xrr_on_info_changed(owner_id, is_actor, info, add)`; the actor / NPC branch moves inside (read: `if actor { add ? portion : disabled } else if (had != add) npc`) | `CInventoryOwner::TransferInfo`: the actor / NPC branch shrinks to one call under `had_info != add_info` | −2 | yes, if the `had_info != add_info` test stays in the engine (it reads engine state) |
| M5 | `xrr_on_car_weapon_destroy` (under `if (m_car_weapon)`) + `xrr_vehicle_on_car_destroyed` → `xrr_on_car_destroyed(id, has_weapon)` (adjacent, read) | `CCar::net_Destroy`: 2 → 1 | −1 | yes. NOT the spawn pair: `xrr_on_car_weapon_spawn` runs inside the weapon's creation branch, `xrr_vehicle_on_car_spawned` later once the shell exists; merging moves the gun registration (not proved neutral) |
| M6 | `xrr_peer_build_rows` folds into `xrr_peer_build_end` (adjacent, read) | `CALifeSurgeManager::spawn_new_objects`: 2 → 1 | −1 | yes |
| M7 | `xrr_seed_join_health` + `xrr_apply_world_create` → `xrr_apply_join_world()` (adjacent, read) | `CLevel::xrr_net_start_world` (an xrRazom-added engine function): 2 → 1 | −1 | yes |
| M8 | `xrr_block_host_save_load()` + `xrr_on_host_save_load(name)` → `bool xrr_host_save_load_refused(load_name)`: refuses first, then notes the load when the name is non-empty (read: `if (block) break; if (name && *name) on_load(name);`) | `CLevel::ClientReceive`: 4 → 2 | −1 | yes, if the null / empty-name test moves inside unchanged |
| M9 | `xrr_render_tags` + `xrr_render_wounded` + `xrr_render_chat` → `xrr_render_hud()` in that order (adjacent, read) | `CHUDManager::RenderUI`: 3 → 1 | −2 | yes |
| M10 | `xrr_render_nameplates` + `xrr_render_net_health` → `xrr_render_world_overlays()` (adjacent, read) | `CLevel::OnRender`: 2 → 1 | −1 | yes |
| M11 | `xrr_arena_walkin_active` (engine-defined in `monster_enemy_manager.cpp`) → `xrr_arena_walkin_ignores(id)` = `xrr_is_player_dummy(id) && <walk-in infos>`, defined in xrRazom | `CEnemyManager::useful`, `CMonsterEnemyManager::is_enemy`: condition shortens; the 9-line engine definition goes | ±0, one engine-defined function fewer | yes (same expression; `&&` order kept) |
| D1 | delete `xrr_on_vampire_start/_end`, `xrr_send_polter_detection`: each body is one `xrr_send_monster_ability_effect(..., ME_*, ...)` call (read); the sites call it directly | 3 sites rewritten in place (bloodsucker execute inline, `CPoltergeist::send_proxy_detection`) | −3 | yes; trade-off: the engine then names the wire codes `ME_VAMPIRE_START`, `ME_VAMPIRE_END`, `ME_POLTER_DETECT` itself (the enum is already in the bridge, 13 of its codes already used by engine files) |
| D2 | delete `xrr_wounded_move_scale` (returns `XRR_WND_MOVE_SCALE`): a `constexpr float` in `xrr_bridge_player.h` | `CActor::g_cl_CheckControls`: 1 line in place | −1 | yes (moves a tunable into the bridge header: Q4) |
| O1 | the four goodwill-scope halves leave the bridge: the two scope structs keep their declarations, constructors / destructors are defined out of line in `sync/xrr_relation_sync.cpp` | none | −4 | yes (one call instead of an inlined call) |
| I1 | delete the dead include in `stalker_animation_torso.cpp` | 1 line | 0 | yes |
| opt. | `xrr_is_remote_actor` inline as `actor != g_actor` (its whole body; 4 sites); `xrr_arm_host_menu_block`, `xrr_set_peer_dialog_active` to module headers; drop `xrr_lease_draw`'s redundant bridge line | 4 sites in place / none | −4 | yes; T8 Q1 kept the last three, and inlining loses the avatar meaning the name carries (Q4) |

**Totals.** Firm: **254 → 233 bridge functions (−21)**, about 18 engine call lines fewer and one
engine-defined body gone; with the optional row 229. Not merged, with the reason read at the site: the
before / after pairs (`xrr_time_*_blocked` / `xrr_on_engine_time_*`, `xrr_map_mark_forward` /
`_applied`, `xrr_route_weapon_unload` / `xrr_on_weapon_magazine_unloaded`, `xrr_wounded_on_external_health`
/ `_on_condition_update`) sit on both sides of a vanilla apply; `xrr_suppress_if_container` +
`xrr_notify_trade_transfer` are adjacent in `TransferItem` but `move_item_from_to` calls the first alone;
`xrr_level_change_refused` and `xrr_intercept_level_change` are separated by the Lua hook;
`xrr_reveal_keepalive` and `xrr_on_detector_beep` sit in different branches.

## 4. Level 3: overrides

**How `CXrrPeerAvatar` works (read).** `player/xrr_peer_avatar.h`: `class CXrrPeerAvatar : public
CActorMP`, overriding `net_Spawn`, `UpdateCL`, `net_Destroy`, `OnItemTake`, `OnItemDrop`, `PH_B_CrPr`
... It is possible because (1) xrRazom owns the section `[xrr_avatar]:actor`
(`configs/mod_system_xrr_proxy.ltx`) whose class is its own CLSID `CLSID_XRR_PEER_AVATAR`
(`clsid_game.h`); (2) one `ADD(CXrrPeerAvatar, CSE_ALifeCreatureActor, CLSID_XRR_PEER_AVATAR,
"xrr_avatar")` line in `object_factory_register.cpp` (plus its non-bridge include); (3) xrRazom spawns
every avatar itself. The factory is a static CLSID → creator table built once at start-up
(`object_factory.h`: `add`, `client_object(clsid)`); there is no per-session swap.

**Obstacles, by class family (read):**

| Family | Hooks | Why an override does not remove them |
|---|---|---|
| Host creatures on a peer (`CCustomMonster`, `CBaseMonster`, `CAI_Stalker`, `CAI_Crow`, the ~20 monster leaf classes, `CHelicopter`) | 60 sites inside their virtuals (override code M) | They are spawned from the host's rows with the host's sections, so their CLSIDs are the engine's. A mirror subclass needs a peer-world swap inside `client_object` (a new engine hunk) and a templated `CXrrMirror<T>` per leaf class. Only 13 of the 60 sites are a whole-function branch near the head with a return (`CBaseMonster::Hit`, `CAI_Stalker::Hit` / `OnItemTake`, the two `AlwaysTheCrow`, `CHelicopter::UpdateCL` / `Hit` / `SetEnemy`); the other 47 are mid-function, so overriding them means copying vanilla's body into the subclass — the "hand-rolled engine substitute" the project rules ban. Many hooks are not in object classes at all (`CControlAnimationBase`, `CControlJump`, `CStateBurerAttackTele<Object>`, `CEnemyManager`, `CMonsterEnemyMemory`). |
| The local actor (`CActor`, 39 sites) | the wounded hooks, input locks, ticks | The local player is the engine's own `CActor` from the `actor` section; xrRazom does not create it. Overrides would need an xrRazom actor class for the local player (a spawn-class change of the player in every game, solo included). |
| Avatar branches in `CActor` (`xrr_is_remote_actor(this)`, `xrr_is_player_dummy(ID())`) | 8 sites | `CActor::UpdateCL` returns halfway (`if (xrr_is_remote_actor(this)) return;` before the Discord / shader / HUD block) and `cam_Update` wraps a block in the middle: a subclass cannot skip the second half of its base's function without splitting it (a new engine virtual). `SwitchNightVision`, `detach_Vehicle`, `g_cl_ValidateMState` are not virtual. Sites testing another object (`xrr_is_player_dummy(game_object->ID())`) are not avatar code at all. |
| Lua bindings (`CScriptGameObject` 24 sites, the `xrr_gated_*` thunks 14, `level_script.cpp` 10) | 48 sites | Free functions and non-virtual binding methods; the luabind registrations are engine code. |
| Singleton managers and free functions (`RELATION_REGISTRY`, `xrServer`, `CALife*`, `CLevel`, `CMapMarkManager`) | ~120 sites | One global instance, non-virtual, or a free function. |

**Existing extension points (read):** `callback(GameObject::eDeath)` precedes `xrr_on_entity_die` in
`CEntityAlive::Die`, and 18 sites share a body with a script callback, but those callbacks call into Lua:
hooking them would make each event an engine → Lua → xrRazom round-trip, which the project rules forbid
(CLAUDE.md, "no DLL → Lua → DLL round-trips; heavy sync logic in C++"). `Device.seqFrame` / `seqRender` exist, but `xrr_tick` runs at a
chosen point of `CLevel::OnFrame` (the main-thread dispatch pump, ahead of the object update) and the HUD calls need
`CHUDManager::RenderUI`'s UI phase: moving them changes frame order. **The one extension point that
fits is the console:** `Console->AddCommand` (the `CMD*` macros) can be called from xrRazom.

**Realistic count.**

| Candidate | What is built | Bridge declarations removed | Engine lines removed | Verdict |
|---|---|---|---|---|
| **CON: xrRazom registers its own console commands** | `xrr_register_console_commands()` in xrRazom holds `CCC_XrrNetSim`, `CCC_XrrGoto`, `CCC_XrrWoundedDebug`, `CCC_XrrMask`, `CCC_XrrUnsavedInteger`, `CCC_XrrPlayerName` and the 33 `CMD*` registrations of `xrr_*` settings; one call from `CCC_RegisterCommands` | 3 functions + 8 externs + the `xrr_settings.h` include → 1 function | `CCC_RegisterCommands` carries 51 added lines inside an upstream function (the largest such block left in `console_commands.cpp`); about 50 of them and ~60 class lines leave the file | **do it**; needs a read that registration still precedes the `user.ltx` load (`DllMainXrGame` → `CCC_RegisterCommands`), and the `CCC_*` base classes are `xrEngine` headers xrRazom already reaches |
| **MC: peer-side mirror classes** | factory swap on peers + `CXrrMirror<T>` for ~22 classes | about 5 (`xrr_on_mirror_hit`, `xrr_heli_mirror_update_cl`, `xrr_send_peer_heli_hit`, two crow vetoes) | about 13 head branches | **do not**: a new engine hunk in the factory, ~22 subclasses, class identity changes seen by `smart_cast` / scripts, for 13 of 60 sites |
| **AV: avatar overrides** | new `CActor` virtuals split at the `xrr_is_remote_actor` points | 0-2 | 0 net (a split adds lines) | **do not** |

So level 3 realistically removes **11 bridge declarations (net) and ~110 engine lines in one file**, all
from CON; the "turn hooks into overrides" idea does not scale in this engine. CON adds a row to nothing
(the commands stay E7) and changes no behaviour if the registration order holds.

## 5. The interface question

Verdict: **no `IXrrEngineEvents`, no function-pointer table, no null object.** Evidence:
- Notifications: 97 functions / 135 sites. A null-checked pointer helps only where the call is
  unconditional AND reaches real work in solo: 476 sites run in solo, but the hot ones return at a flag
  or role test or do a lookup (section 1), and the release build can inline those across the boundary
  (whole-program optimisation; one `Application`; `xrEngine/device.cpp` and `EngineThreading.cpp` call
  xrGame functions directly). A virtual call through a pointer cannot be inlined: the flag predicates
  (`xrr_peer_world`, 30 sites) would not get cheaper in solo.
- What a pointer would save: the manager-lookup bodies in solo (`xrr_is_player_dummy` 17 hot sites,
  `xrr_vehicle_is_kinematic`, `xrr_is_peer_kinematic_prop`). Cheaper fix if ever measured: an early
  `xrr_session_active()` inside those three bodies (an xrRazom edit, no engine hunk), or keep them.
- What it would add: an interface with ~250 virtuals (or several), an implementation class, a
  registration point, a null check at every site (an engine-line change at 500 sites), and the same
  number of declarations. It moves no hook out of an upstream function, so CONTRIBUTING's merge cost is
  unchanged.
- A function-pointer table has the same costs without the type checking; a null object removes the null
  check but keeps the indirect call.

## 6. What "clean" should mean: measurable targets

| Target | Today | After L1 (C) | After L2 | After L3 (CON) |
|---|---|---|---|---|
| T1. Bridge functions (declared for the engine) | 254 | 254 | 233 (229 with the optional row) | 231 (227) |
| T2. Engine TUs a bridge edit recompiles (worst / typical) | 365 / 365 | A0: 148 / 148; A0 + C: 73 / 1-36 | same | same |
| T3. Engine files that include an xrRazom header | 156 (154 bridge + `x_ray.cpp` + `object_factory_register.cpp`) | 156 | 155 (dead include) | 155 |
| T4. Upstream functions holding a bridge call with over 8 xrRazom-added lines | 69 (of 308 upstream functions with a bridge call; 2231 added lines in them; 54 more hooked functions are xrRazom-added) | 69 | 68-69 (`TransferInfo` shrinks) | 68-69; plus `CCC_RegisterCommands` (51 added lines, no bridge call, so outside the 69) drops to 1 |
| T5. Bridge calls that run in a solo game (hot ones) | 476 (152) | 476 (152) | ~462 (~148) | ~459 |
| T6. Engine-defined bridge functions | 9 | 9 | 8 | 8 |

T2 is the one a developer feels; T4 is the one an upstream merge feels; T1 is the one a reader of the
bridge feels. T5 is not a problem to solve: the hot solo calls are flag or role tests, and the costly
ones are accepted rows (R4, R5, R6).

## 7. Order, units, gates

**Order: A0, then L2, then CON, then the rest of L1 (C) if chosen.** A0 is four lines, independent, and
removes most of the rebuild cost every later unit pays. L2 and CON shrink the set C sorts into headers
(so the headers are written once): doing C first would create `xrr_bridge_console.h` and move 21
declarations that L2 and CON then delete.

**Commits:** a few batches (A0; the merges; the console unit; the cut), never one per unit or file.
**Docs travel with the unit that changes them** (CONTRIBUTING): the merged names still exist
as xrRazom-internal functions after M1-M10, so most doc cites stay true; the lines that say a function is
bridge-declared or name its engine call change. Files citing a merged / deleted name: 19 under `docs/`
(`grep -w` over the 24 names; e.g. `world_sync_objects.md`, `item_sync.md`, `session_lifecycle.md`,
`upstream-divergence.md`); files naming `xrr_engine_bridge.h`: `CLAUDE.md`, `CONTRIBUTING.md`, three
`.claude/commands/*.md`, `code_architecture.md`, `mirror-npcs.md`, `threads-timing.md`,
`npc_mirror_sync.md`, `vehicle_sync.md`, `world_sync_creatures.md`, `world_sync_overview.md`,
`xrr_sync_reference.md` (13; they change only under C). `tools/xrr_audit/` snapshots are left as records
(T8 Q12).

| Unit | Content | Files | Compile check | Run gate |
|---|---|---|---|---|
| U0 | A0: the four core-only engine headers declare their one predicate instead of including the bridge | `CustomMonster_inline.h`, `stalker_animation_manager_impl.h`, `monster_state_attack_inline.h`, `bloodsucker_vampire_inline.h` | counted: every engine file with a bridge call already includes the bridge directly (the only exceptions are the self-declaring `device.cpp` and `xrServer.h`), so no TU loses a declaration; still `check-cpp.ps1` on the 365-TU list (explicit, chunks of 50), since a type or enum could arrive transitively | compile + link only (behaviour cannot change) |
| U1 | M1-M3 (server / switch notifications) | bridge, 3 engine `.cpp`, 3-4 xrRazom `.cpp` | `.\check-cpp.ps1 <the engine and xrRazom files>`; then the full list (below) because the bridge changed | `base_pass` (item / world rows: `item_possession`, `level_transition`, `mirror_lifecycle` are the likely walkers †: their check lines were not read for these seams) |
| U2 | M4, M5, M6, M7, M8 | bridge, `inventory_owner_info.cpp`, `Car.cpp`, `alife_surge_manager.cpp`, `Level_start.cpp`, `Level_network_messages.cpp`, their xrRazom files | same | `base_pass` (`peer_save_load`, `save_load_cut`, `host_solo_transition`, `level_transition` walk M6-M8 per T8's test table †, not re-read here); M4 has no info-portion assertion: by eye or a two-line test (actor info given on the host appears on the peer) |
| U3 | M9, M10, M11, D1, D2, O1, I1 | bridge, `HUDManager.cpp`, `Level.cpp`, `enemy_manager.cpp`, `monster_enemy_manager.cpp`, bloodsucker / poltergeist files, `Actor_Movement.cpp`, `stalker_animation_torso.cpp`, xrRazom files | same | `base_pass`; by eye: HUD tags / chat / wounded prompt and nameplates draw; Bar-arena walk-in with a peer (no test reaches it) |
| U4 (= CON, moved ahead of the cut) | see U5 below | | | |
| U5 | L1 cut (option C, if chosen): the nine headers, the bridge becomes an umbrella that includes them (xrRazom files keep it), then the 154 engine include lines retargeted (option C) or the 8 engine headers only (option B) | 9 new headers, bridge, `.vcxproj` + `.filters` rows, 154 (or 8) engine files | **full**: every engine includer of every new header and every xrRazom `.cpp`, explicitly (`check-cpp.ps1` with no argument passes a header-only change as green), in chunks of 50 | compile + link only; one `base_pass` to prove nothing else moved |
| U4 (CON) | xrRazom registers its own console commands: new `core/xrr_console_commands.cpp` holds the six `CCC_Xrr*` classes and the 33 `CMD*` lines; one call `xrr_register_console_commands()` at the point in `CCC_RegisterCommands` where the first xrRazom `CMD` sits; the 8 externs move to the owners' headers (or one `core/xrr_console_vars.h`); `xrr_settings.h` leaves the bridge, and the 12 xrRazom files that reach a settings symbol or an extern only through the bridge include it directly | `console_commands.cpp`, new `.cpp`, bridge (−11 +1), 12 xrRazom `.cpp`, project rows | the changed files + every includer of the bridge (it changed) | `base_pass` (`tools/xrr_test` scripts and `COMMANDS.md` use `xrr_*` console commands: `corpse_gates.lua`, `creature_mirror_fixes.lua`, ...); by eye: `xrr_net_sim`, `xrr_goto`, `xrr_wounded_debug` answer, and an `xrr_*` setting saved to `user.ltx` survives a restart |

Every unit is behaviour-neutral by construction, so **a compile check plus one `base_pass` run per build**
against the baseline `_build\_test\20261120-124250-suite-base_pass` (host 41/45, peer 44/45) is enough for
U0-U5; the by-eye items are the ones no test reaches. Builds: two are enough (after U3; after U4 / U5),
both `-Force` (the bridge or the include graph changes every engine TU). No `XrrNetManager` layout change
in any unit. `check-cpp.ps1` cannot open an include for four engine files (`burer.cpp`,
`pseudo_gigant.cpp`, `ExplosiveItem.cpp`, `CustomZone.cpp`); the build proves those.

**Divergence rows:** none added or removed (every change is a gated co-op hook, a self-gated hook already
recorded, or an include line). Two rows are EDITED: R2 names `xrr_apply_world_create` ("also runs on
every load"), which M7 renames to `xrr_apply_join_world` (U2); E7 names `CCC_XrrGoto`,
`CCC_XrrWoundedDebug`, `CCC_XrrNetSim`, `CCC_XrrUnsavedInteger` in `console_commands.cpp`, which U4 moves
to an xrRazom file (still release-enabled). M11 removes an engine-defined function; its hunk was a gated
co-op hook, so no row.

**Next upstream merge (PRs 772 / 773):** they touch `src/xrEngine/device.cpp`, `xr_ioc_cmd.cpp`,
`alife_graph_registry.cpp/.h`, `script_render_device_script.cpp`. Two of those carry bridge code
(`device.cpp`'s own declaration of `xrr_session_active`; `alife_graph_registry.cpp`'s include and
`xrr_relocate_join_actor`), and their hunks (`on_load`, `on_idle`, `Run`, `End`, `setup_current_level`) do
not touch our include lines. Merging 772 / 773 before U4 keeps the include retarget a pure
own-hunk edit; after works too.

## 8. Risks: what is not perfectly neutral

- **R-1. Merge order inside a merged function.** M1-M10 are neutral only if the merged body calls the old
  functions in the old order with the old arguments; M4 and M8 move a branch from the engine into
  xrRazom, so the branch's engine-state reads (`had_info`, `load_name`) must be passed, not re-read.
- **R-2. One call instead of an inlined call.** O1 makes the scopes' bodies out-of-line; the goodwill
  path is not hot.
- **R-3. A constant moves into the bridge header** (D2): a later tuning of `XRR_WND_MOVE_SCALE` then
  recompiles the player header's includers (16).
- **R-4. L1 is a 154-file commit** (option C): no behaviour change, but every engine include line in the
  tree moves at once; a mistake shows as a compile error, never at run time. Missing project rows for the
  nine headers are invisible to `cl /Zs` (grep the `.vcxproj` / `.filters`).
- **R-5. CON's registration order** (U4): the one call sits inside `CCC_RegisterCommands`, so the
  commands still exist before `user.ltx` is read. What changes: xrRazom's commands, today interleaved
  in several hunks of that function, register together at one point, so the console's listing order and
  any same-name collision resolution could differ (read the hunks for a name registered twice before
  writing).
- **R-6. A self-declared predicate (A0) is a second copy of a declaration.** If the bridge's signature
  changes and the copy in `CustomMonster_inline.h` does not, the link fails (C++ linkage carries the
  parameter types; a return-type-only change would not be caught): acceptable for four `bool f()` /
  `bool f(const CEntity*)` / `bool f(u16)` lines that have not changed shape, as `xrServer.h`'s copy shows.

## 9. The choices, as they were put

What was chosen is in [Decisions](#decisions).

**Q1. How far up the levels.** Options: (a) L2 only (−21 functions, about 18 engine lines, no fan-out
gain); (b) L2 + L1 (adds the fan-out gain: A0 alone 365 → 148 engine TUs, A0 + C 1-36 for an area edit);
(c) L2 + L1 + CON (adds −11 declarations and the 51-line block out of `CCC_RegisterCommands`); (d) also
mirror classes / avatar overrides (section 4: ~5 functions for a new factory hunk and ~22 subclasses).
**Recommendation: (c).** (d) is not recommended.

**Q2. Umbrella vs narrow includes.** (A) umbrella only: zero churn, no gain; (A0) umbrella + the four
self-declaring headers (Q6): 4 lines, 148 TUs; (B) hybrid: 8 lines, about 150 TUs, dominated by A0;
(C) narrow everywhere on top of A0: 154 changed + 69 added include lines, all inside our own hunks,
typical edit 1-36 TUs. **Recommendation: A0 now; C only if each engine file should name the
areas it uses**, since A0 already takes most of the rebuild cost away.

**Q3. Which targets of section 6 define "clean".** Options: T1 (function count), T2 (recompile fan-out),
T4 (in-function hunks over 8 added lines), or a pair. **Recommendation: T2 + T4** — the two a developer
and the upstream merge actually pay for; T1 falls out of L2.

**Q4. The judgement rows of L2.** (a) `xrr_is_remote_actor`: inline as `actor != g_actor` (4 sites) or
keep the name for its meaning; (b) `xrr_wounded_move_scale` as a header constant or keep; (c) the three
earlier "stays" (`xrr_arm_host_menu_block`, `xrr_set_peer_dialog_active`, `xrr_lease_draw`'s redundant
line): reopen or not. **Recommendation:** keep (a); do (b); leave (c) as T8 decided.

**Q5. One track or several.** Options: one track of five units with two builds (section 7), or L2 + CON
as one track and L1 later on its own (it is the only 154-file change). **Recommendation: one track**, L1
in its own unit and commit, so it can be dropped or redone without touching the merges.

**Q6. A0, the one-line fan-out fix.** `CustomMonster_inline.h` declares `bool xrr_peer_world();` instead
of including the bridge (365 → 163 engine TUs per bridge edit), optionally also the three other
core-only engine headers (→ 148). Options: none / one header / four headers. **Recommendation: four**,
as the first unit of the track (it is independent of everything else).

**Q7. The undocumented exception.** `object_factory_register.cpp` includes `player/xrr_peer_avatar.h`;
the boundary section names only `x_ray.cpp`. Fix the doc in U4's docs commit (recommended), or replace the
include by a bridge-declared creator function (one more bridge function, one fewer exception).

## Decisions

These override the sections above where they differ.

- **Scope: A0, the merges and deletes, the console unit, then the cut by area** (Q1 (c), Q2 (C), Q6 four
  headers). The first three did not make the header navigable, which was the complaint, so the cut
  followed.
- **The cut has eight headers, not nine.** The console externs and commands had left the bridge by then,
  so `xrr_register_console_commands` sits in `xrr_bridge_session.h`. The headers are in
  `src/xrGame/xrRazom/bridge/`; `core/xrr_engine_bridge.h` includes them all and only xrRazom's files
  include it.
- **What the track buys, and what it does not.** The function count barely moves (254 to about 232):
  it is what 500 call sites in 362 engine functions need. The gains are the rebuild reach (365 to about
  148 engine translation units for four lines), the console block out of an upstream function, and one
  engine-defined bridge function fewer.
- **Target T4 is not moved by any unit** (69 upstream functions hold over 8 xrRazom-added lines, 2,231
  lines). That is what an upstream merge pays for, and its cure is the opposite of shrinking T1: lifting
  those blocks behind more bridge functions. Whether to do it is a separate, open decision.
- **Ruled out:** an event interface or function-pointer table (section 5); hooks as subclass overrides
  (section 4); vetoes inlined as compositions of the core predicates (section 3.1).
- **Not taken from section 3.2:** the optional row. `xrr_is_remote_actor` keeps its name, and
  `xrr_arm_host_menu_block`, `xrr_set_peer_dialog_active` and the bridge's `xrr_lease_draw` line stay.
- **D2 is not taken:** `xrr_wounded_move_scale` stays. A tunable in the header every engine file
  includes leaks a module internal for one function fewer, and retuning it would recompile them all.
- **O1 went one step further:** `xrr_change_goodwill_enter` / `_leave` had no caller but their scope, so
  they are gone and the scope's constructor and destructor hold their bodies. The own-goodwill pair
  stays, in `sync/xrr_relation_sync.h`, because Lua binds it.
- **A0's second copy of a declaration** (R-6) is checked, not trusted: each self-declared prototype must
  be equal to the bridge's line. The headers that do this are listed in
  [the engine boundary](../../guides/code_architecture.md#the-engine-boundary).

**Built:** A0, M1-M11, D1, O1, I1, the console unit and the cut. One `-Force` build and a `base_pass` run
showed no failure from this work. Confirmed by eye: the HUD overlays and nameplates, the Bar arena
walk-in with a peer, `xrr_*` console commands and settings surviving a restart, and an actor info
portion given on the host reaching a peer. **Open:** only the lift decision (T4 above).
