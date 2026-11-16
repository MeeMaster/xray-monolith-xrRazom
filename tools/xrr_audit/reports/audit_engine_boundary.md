# Engine boundary audit (xrr_engine_bridge.h), read-only

Branch `develop-mt` at `bee90da32`, upstream base = merge-base with `themrdemonized/all-in-one-vs2022-wpo-mt` = `871e24912` (the same base `docs/engine/upstream-divergence.md` uses).

## Method and the counts it produces

The analysis scripts (`an1.py`, `hunks.py`, `guards.py`, `sites.py`, `percls.py`) are kept outside the repository; their folder is referred to below as `eb\`. Of their outputs only `guards_table.txt` is kept, in `tools/xrr_audit/engine_boundary/`; `bridge.json`, `calls.json`, `hunks.json`, `sites_all.json` and `u0.diff` are not.

- **Declarations**: `an1.py` parses `src/xrGame/xrRazom/core/xrr_engine_bridge.h` (comments stripped) for `<type> xrr_*(` and finds **276** functions: 177 `void`, **77 `bool`**, 22 with other return types. The two RAII structs (`XrrCommunityGoodwillChangeScope`, `XrrOwnGoodwillScope`), the class `XrrTimeSyncApplyGuard`, `XrrPeerAnchor`, two wire enums, `xrr_settings.h` (included from the bridge: `g_xrr_flags`, `xrr_setting()` inline, 5 more functions) and 8 `extern int g_xrr_*` are also bridge surface but not in the 276.
- **Engine call sites**: every `.cpp/.h/.inl/.hpp/.c` under `src/` outside `src/xrGame/xrRazom/`, comments and block comments stripped, a call = `\bname\s*\(` for a declared name, definitions excluded: **507 call sites in 154 files**. The ~630 / ~175 figures in the brief match a raw grep (`grep -rn -E "\bxrr_\w+\s*\(" … | grep -v xrRazom/` = 633 lines, 176 files), which also counts comments, definitions and **74 engine-local `xrr_*` helpers that are not in the bridge** (`an2.py`; e.g. `CActor::xrr_full_body_motion`, `CCar::xrr_engine_to_replay`, `CPHSkeleton::xrr_split_at`, `xrr_peer_in_session` in `PHSkeleton.cpp`, `xrr_health_writable` in `script_game_object.cpp`, the ten `xrr_gated_*` luabind thunks in `alife_simulator_script.cpp`).
- **Files including the bridge**: `grep -rl xrr_engine_bridge.h` outside xrRazom = 155; all 155 include lines carry an `// xrRazom` tag (0 without, `grep … | grep -v xrRazom | wc -l`).
- **Hunks**: `git diff -U0 871e24912 HEAD -- src ':!src/xrGame/xrRazom'` (337 files, +8589 / −2789 incl. .sln/.vcxproj). `hunks.py` keeps 1529 source hunks; a hunk is "co-op" if its added lines contain `xrr_`, `xrRazom`, `Xrr[A-Z]`, `g_xrr_` or `XRR_`: **889 co-op hunks (5775 added lines), 640 non-co-op (2534 added lines)**.

---

## 1. Predicate vocabulary

### 1a. Every bool query, its body and its engine call count

Count = engine call sites (method above), files in brackets. "mgr" = `XrrNetManager::get()`, a static `s_instance` pointer read (`net/xrr_net_manager.h`, `get()` inline). `is_host()` = `m_is_host` (default `false`); `is_session_active()` = `m_is_host || m_link.is_peer_connected()` → `XrrClient::is_connected()` (`net/xrr_net_sockets.cpp`, out of line: `m_connection != invalid`); `has_active_peers()` = connected `|| !m_players.peers().empty()`.

**Role / session (all in `mirror/xrr_mirror_registry.cpp` unless noted)**

| Predicate | Body (one line) | Engine calls |
|---|---|---|
| `xrr_is_host` | `!mgr \|\| mgr->is_host()` — **true when no manager exists, false in solo once it does** | 6 (6) |
| `xrr_is_peer_session` | `mgr && is_session_active() && !is_host()` | 15 (11) |
| `xrr_session_active` | `mgr && is_session_active()` | 22 (16) |
| `xrr_has_active_peers` | `mgr && has_active_peers()` | 3 (3) |
| `xrr_zone_state_is_remote` (`sync/xrr_zone_state_sync.cpp`) | `mgr && !is_host() && is_session_active()` — **body identical to `xrr_is_peer_session`** | 2 (1) |
| `xrr_is_mirror_heli(u16)` (`sync/xrr_heli_sync.cpp`) | `return xrr_is_peer_session();` — **the id parameter is unnamed and ignored** | 13 (3) |
| `xrr_friendly_fire` | `mgr && mgr->friendly_fire()` | 0 (xrRazom-only, 3) |
| `xrr_peer_world` | returns file-static `s_peer_world` (set in `xrr_peer_world_begin` from `xrr_on_alife_load` on a peer, cleared in `xrr_peer_world_end`) | 30 (14) |
| `xrr_peer_world_live(e)` | `s_peer_world && e && e->g_Alive() && s_host_death_id != e->ID()` | 14 (8) |
| `xrr_peer_world_build_active` (`sync/xrr_alife_send.cpp`) | returns `s_build_active` | 2 (2) |

**Object identity**

| Predicate | Body | Engine calls |
|---|---|---|
| `xrr_is_npc_mirror(o)` | `s_peer_world && o && (CLS_ID == CLSID_AI_CROW \|\| cast_game_object()->cast_custom_monster())` | **1** (`WeaponSSRS.cpp` `CWeaponSSRS::UpdateCL`); 20 calls inside xrRazom |
| `xrr_is_remote_authored(o)` | `o && (CLS_ID == CLSID_XRR_PEER_AVATAR \|\| (xrr_is_npc_mirror(o) && xrr_peer_world_live(o->cast_entity())))` | 13 (9) |
| `xrr_is_remote_authored_or_corpse(o)` | `o && (CLS_ID == CLSID_XRR_PEER_AVATAR \|\| xrr_is_npc_mirror(o))` | 4 (3) |
| `xrr_is_remote_authored_or_corpse_se(se)` | `se && (m_tClassID == CLSID_XRR_PEER_AVATAR \|\| xrr_is_host_creature_se(se))` | 1 |
| `xrr_is_remote_authored_or_corpse_at(id)` | `Level().Objects.net_Find(id)` → object form, else `xrr_server_entity(id)` → `_se` form | 2 (1) |
| `xrr_is_host_creature_se(se)` | `s_peer_world && se && xrr_creature_is_mirrored(se) && !s_task_shadows.count(id)` | 1 (`alife_online_offline_group.cpp` `xrr_peer_link_members`); 8 inside xrRazom |
| `xrr_is_host_squad_se(se)` | `s_peer_world && smart_cast<CSE_ALifeOnlineOfflineGroup>` and not a shadow | 0 (xrRazom-only, 3) |
| `xrr_is_player_dummy(id)` | `mgr && mgr->dummies().is_dummy(id)` — `std::unordered_set<u16>::count` (`player/xrr_player_dummy_registry.h`) | 29 (20) |
| `xrr_is_remote_actor(a)` | `a != g_actor` — **no registry, no session** | 4 (4) |
| `xrr_is_player_downed(e)` (`sync/xrr_wounded.cpp`) | `smart_cast<CActor>`; local → `m_xrr_wounded`; else `smart_cast<CXrrPeerAvatar>` and wire mstate bit | 8 (2) |
| `xrr_avatar_weapon_in_hands` (`player/xrr_peer_avatar.cpp`) | `smart_cast<CXrrPeerAvatar>`, not strapped, active item is `CWeapon` | 1 |
| `xrr_server_entity_lost(o)` (`sync/xrr_entity_release.cpp`) | `g_pGameLevel && xrr_session_active()`; `ID_to_entity` then alife registry lookup; `se->s_name != cNameSect()` | 1 (`GameObject.cpp` `CGameObject::shedule_Update`) |
| `xrr_is_host_owned_entity(id)` (`sync/xrr_entity_release.cpp`) | `xrr_is_peer_session() && host_owns(xrr_server_entity(id))` | 0 (xrRazom-only, 6) |
| `xrr_peer_wants_crow_id(id)` | `!s_crow_set.empty() && binary_search` | 3 (3) |
| `xrr_peer_keeps_row_client_data(id)` (`sync/xrr_world_rows.cpp`) | non-empty set `count` | 2 (2) |
| `xrr_is_peer_kinematic_prop(id)` (`sync/xrr_physics_sync.cpp`) | `mgr && (phys_broadcast().is_body_disabled(id) \|\| xrr_vehicle_is_kinematic(id))` | 1 |
| `xrr_vehicle_is_kinematic(id)` (`sync/xrr_vehicle_sync.cpp`) | `s_cars.find(id)` → `.kinematic` | 1 (`Car.cpp` `CCar::PhDataUpdate`) |
| `xrr_is_remote_reveal(id)` (`sync/xrr_artifact_sync.cpp`) | linear scan of `s_remote_reveals`, erasing expired entries during the scan | 1 (`Artefact.cpp` `SArtefactDetectorsSupport::UpdateOnFrame`) |
| `xrr_npc_is_busy(id)` (`sync/xrr_npc_lock.cpp`) | `s_busy_npcs.count(id)` | 2 (2) |
| `xrr_is_peer_explosion` (`sync/xrr_destroyable_sync.cpp`) | returns `s_peer_explosion_in_progress` | 2 (1) |
| `xrr_arena_walkin_active` (defined in **engine** `ai/monsters/monster_enemy_manager.cpp`) | `Actor()->HasInfo("bar_arena_spawn_monstr") && !HasInfo("bar_arena_monstr_ready")`; no session term | 2 (2), always ANDed with `xrr_is_player_dummy` |
| `xrr_local_actor_mans(h)` (`sync/xrr_mounted_gun_sync.cpp`) | current entity is a `CActor` holding `h` in seat 0 | 1 |
| `xrr_car_gun_authority(h)` | `!xrr_session_active()` → true; `xrr_local_actor_mans`; else `xrr_is_host() && !h->Engaged()` | 1 |
| `xrr_heli_get_mirror_state` | `s_snaps.find(id)` | 1 |
| `xrr_wounded_rescue_locks_input(a)` | `a == g_actor && s_hold_was_valid` | 5 (2) |
| `xrr_any_player_sees(obj)` | `live_players()` (actor + on host the live avatars, `net_Find` each) → `memory().visual().visible_now` | 2 (2) |
| `xrr_peer_dialog_active`, `xrr_host_menu_blocked` (`net/xrr_net_manager.cpp`) | file-static bool (menu one also expires on `dwTimeGlobal`) | 1, 1 |

**Gates that also act or log (true = "skip vanilla")**

| Predicate | Preamble | Engine calls |
|---|---|---|
| `xrr_client_alife_create_blocked` | `s_client_create_gate`, `xrr_is_peer_session()`, `!peer_chain_window()`; rate-limited log | 7 (1: the `xrr_gated_*` thunks in `alife_simulator_script.cpp`) |
| `xrr_peer_release_blocked(_se)` | `xrr_is_peer_session()` (the id form calls the `_se` form, which repeats the same check) + `host_owns`, log | 1, 1 |
| `xrr_script_health_write_refused` | `xrr_is_remote_authored_or_corpse(net_Find(id))` + log | 2 (2) |
| `xrr_script_ammo_write_refused` | `xrr_is_host_owned_entity(id)` + log | 1 |
| `xrr_peer_blocks_online` | `mgr && session && !host`, not host creature, not dummy | 2 (2) |
| `xrr_peer_online_waits` | `xrr_is_peer_session()` + client-slot wait map | 2 (1) |
| `xrr_npc_info_write_blocked` | `s_applying`, `npcx_` prefix, `!is_host && session` | 1 |
| `xrr_npc_talk_allowed` | `!mgr \|\| !session \|\| host` → true; `xrr_is_npc_mirror(net_Find)` | 1 |
| `xrr_talk_host_is_locked` | `mgr && session && host` | 1 |
| `xrr_trade_acquire_lock`, `xrr_trade_request_stock_if_needed` | session (+ host/peer split) | 1, 1 |
| `xrr_route_transfer_item`, `xrr_route_ground_pickup` | `!mgr \|\| !session \|\| host` → false | 2 (1), 1 |
| `xrr_route_weapon_unload`, `xrr_route_container_addon_detach` | parent tests, then `xrr_is_host_owned_entity` | 2 (1), 1 |
| `xrr_relay_mirror_npc_use`, `xrr_corpse_drag_capture`, `xrr_corpse_drag_release`, `xrr_send_peer_destroyable_hit`, `xrr_map_mark_forward` | `!mgr \|\| host \|\| !session` → false (map mark also `!is_join_complete`) | 1, 1, 1, 5 (5), 3 (1) |
| `xrr_alife_teleport_routed` | `mgr && session && alife` | 1 |
| `xrr_block_host_save_load`, `xrr_level_change_refused` | `mgr && host && session` + peer-in-flight | 1, 1 |
| `xrr_intercept_level_change` | `!host && session && !host_directed_level_change()` | 1 |
| `xrr_relocate_join_actor` | `mgr && pending_join().has()` | 1 |
| `xrr_time_advance_blocked`, `xrr_time_factor_blocked` (`net/xrr_time_authority.cpp`) | `!s_time_sync_apply && xrr_is_peer_session()` | 1, 1 |
| `xrr_device_time_factor_blocked` | `xrr_session_active()` and `requested != 1` | 2 (1) |
| `xrr_proxy_goodwill_fallback` (`sync/xrr_relation_sync.cpp`) | `xrr_is_player_dummy(to)` | 1 |
| `xrr_should_hold_load` | `mgr && pending_world_sync()`; side effect clears it | 1 |
| `xrr_rewrite_script_source` (`core/xrr_script_rewrite.cpp`) | rewrite table lookup; no session term (R3) | 1 |
| `xrr_time_advance_host_apply` | — | 0 (xrRazom-only) |
| `xrr_is_explosive_item`, `xrr_force_destroy_object`, `xrr_force_break_object`, `xrr_force_explode_object`, `xrr_hide_explosive_object`, `xrr_force_kill_lamp` | **defined in engine files** (`ExplosiveItem.cpp`, `DestroyablePhysicsObject.cpp`, `BreakableObject.cpp`, `HangingLamp.cpp`) as type-test-and-act callbacks for xrRazom | 1 / 0 (called from `sync/xrr_destroyable_sync.cpp`) |

### 1b. Near-synonyms, precisely

| Group | Members | Exact difference |
|---|---|---|
| "this is a peer" | `xrr_is_peer_session()`, `xrr_zone_state_is_remote()`, `xrr_is_mirror_heli(id)`, `xrr_session_active() && !xrr_is_host()` (open-coded at 3 engine sites + `xrr_peer_in_session` in `PHSkeleton.cpp`) | All four are the same boolean: `mgr && (m_is_host \|\| connected) && !m_is_host` = `mgr && connected && !m_is_host`. |
| "this world is a peer's" | `xrr_peer_world()` vs `xrr_is_peer_session()` | `peer_world` is set at a-life load and cleared at `CLevel::remove_objects` end — it **outlives the session** (glossary "Peer world"); `is_peer_session` drops the instant the socket closes. Creatures use `peer_world`; helicopters (`xrr_is_mirror_heli`), zones, items, time, map marks use the session form. |
| `peer_world` vs `peer_world_live` | | `_live` adds `e->g_Alive()` and "not inside a host-driven `Die()`" (`XrrHostDeathScope`). |
| "the host" | `xrr_is_host()`; `xrr_is_host() && xrr_session_active()`; `xrr_has_active_peers()`; `!xrr_is_peer_session()` | `xrr_is_host()` alone is true with no manager (bridge header comment and divergence row R1: `XrrNetManager` exists in solo, so it "reads false there"). `xrr_is_host() && xrr_session_active()` = `mgr && m_is_host` (the session term is implied by `m_is_host` once mgr exists; it only removes the "no manager" case). `has_active_peers` additionally needs a connected peer (a peerless host session is false). |
| mirror vs remote-authored vs host creature | `xrr_is_npc_mirror(o)` | peer world + class (crow or `CCustomMonster`), **alive or dead** |
| | `xrr_is_remote_authored(o)` | avatar by CLS_ID (**any role, past session end**) **or** live mirror |
| | `xrr_is_remote_authored_or_corpse(o)` | avatar or mirror alive or dead = `avatar \|\| xrr_is_npc_mirror` |
| | `xrr_is_host_creature_se(se)` | the CSE-side counterpart of `is_npc_mirror` (`xrr_creature_is_mirrored`), minus task shadows |
| | `_or_corpse_se`, `_or_corpse_at` | CSE form / id form that picks the object or the CSE |
| avatar | `xrr_is_player_dummy(id)` vs `xrr_is_remote_actor(a)` vs `CLSID_XRR_PEER_AVATAR` (inside `is_remote_authored`) | dummy = registry membership, false once the session ends; remote_actor = `a != g_actor` for any `CActor`; the CLS_ID term holds until destroy. Three definitions of "another player's body". |

### 1c. 20 concrete sites: combined predicates where one exists, or sibling inconsistency

| # | File, function | Condition | Fact |
|---|---|---|---|
| 1 | `Missile.cpp` `CMissile::Throw` | `m_fake_missile && xrr_session_active() && !xrr_is_host()` | = `xrr_is_peer_session()` |
| 2 | `PHDestroyable.cpp` `CPHDestroyable::Destroy` | `xrr_session_active() && !xrr_is_host()` | = `xrr_is_peer_session()` |
| 3 | `PHSkeleton.cpp` `xrr_peer_in_session` (engine-local helper, 4 callers) | `return xrr_session_active() && !xrr_is_host();` | an engine-side re-implementation of `xrr_is_peer_session()` |
| 4 | `level_sounds.cpp` `CLevelSoundManager::Update` | `else if (xrr_is_host() && xrr_session_active())` | same function also uses `xrr_is_peer_session()` (the branch above it); two spellings of role in one function |
| 5 | `CustomZone.cpp` `CCustomZone::SwitchZoneState`, `UpdateOnOffState` | `xrr_zone_state_is_remote()` | identical body to `xrr_is_peer_session()` |
| 6 | `Helicopter.cpp`/`Helicopter2.cpp`/`HelicopterWeapon.cpp` (13 sites, e.g. `CHelicopter::UpdateCL`, `SetEnemy` twice) | `xrr_is_mirror_heli(ID())` | ignores ID; = `xrr_is_peer_session()`; unlike creatures, a heli un-gates at session end |
| 7 | `MainMenu.cpp` `CMainMenu::Activate` | `IsGameTypeSingle() && !xrr_has_active_peers()` next to `xrr_active = xrr_session_active()` | two session predicates on adjacent lines |
| 8 | `GamePersistent.cpp` `CanBePaused` vs `OnAppActivate`/`OnAppDeactivate` | `xrr_has_active_peers()` vs `xrr_session_active()` | sibling pause decisions, different predicates (peerless host can pause in one, not toggle in the other) |
| 9 | `CustomMonster.cpp` `CCustomMonster::UpdateCL` | `Local() && !xrr_peer_world_live(this)` and, a few lines on, `Local() && !xrr_peer_world() && g_Alive()` | `!peer_world && g_Alive()` vs `!peer_world_live`; differ only for a dying-under-`XrrHostDeathScope` creature; both kept upstream's `Local()` |
| 10 | `ai_stalker.cpp` `CAI_Stalker::UpdateCL` | `g_Alive() && !xrr_peer_world()`, `xrr_peer_world() && g_Alive()` ×2, `!xrr_peer_world()` | hand-written `peer_world && g_Alive()` while `CCustomMonster` / `CBaseMonster` / `CStalkerAnimationManager` use `xrr_peer_world_live(this)` |
| 11 | `base_monster.cpp` `CBaseMonster::UpdateCL` | `!xrr_peer_world()`, `!xrr_peer_world_live(this)`, `xrr_peer_world() && g_Alive() && !NET.empty()` | all three forms in one function |
| 12 | `InventoryOwner.cpp` `OnItemTake/Drop/Belt/Ruck/Slot` | `!xrr_is_remote_authored(object)` | 5 identical gates in 5 sibling functions |
| 13 | `Bolt.cpp` `CBolt::Throw` vs `Missile.cpp` `CMissile::Throw` / `spawn_fake_missile` | `xrr_is_remote_authored(H_Parent())` vs `xrr_is_remote_authored_or_corpse(H_Parent())` | sibling throw paths, different corpse inclusion |
| 14 | `entity_alive.cpp` `CEntityAlive::shedule_Update`, `Die`, `net_Relcase` | `xrr_is_remote_authored`, `IsGameTypeSingle() && !xrr_is_remote_authored_or_corpse`, `xrr_session_active()` | three predicate families in one class |
| 15 | `WeaponSSRS.cpp` `CWeaponSSRS::UpdateCL` vs `Weapon.cpp` `CWeapon::CheckForMisfire` | `!xrr_is_npc_mirror(H_Parent())` vs `xrr_is_remote_authored(H_Parent())` | the only engine use of `xrr_is_npc_mirror`; sibling weapon code asks remote-authored |
| 16 | `Actor.cpp` `CActor::UpdateCL` / `ActorCameras.cpp` `cam_Update` vs `Actor.cpp` `SwitchNightVision`, `detach_Vehicle` | `xrr_is_remote_actor(this)` vs `xrr_is_player_dummy(ID())` | two avatar tests in sibling `CActor` methods (pointer compare vs registry) |
| 17 | `Explosive.cpp` `CExplosive::ExplodeWaveProcessObject` | `smart_cast<CActor*>(l_pGO) ? xrr_remote_initiator() : xrr_peer_world()` | ternary between an engine-local member and a bridge predicate |
| 18 | `Explosive.cpp` `CExplosive::SetInitiator` and `xrr_remote_initiator` | `xrr_is_remote_authored_or_corpse_at(id)` evaluated in both | the second call also ORs `m_xrr_remote_initiator`, which `SetInitiator` sets from the first |
| 19 | `enemy_manager.cpp` `CEnemyManager::useful` / `monster_enemy_manager.cpp` `is_enemy` | `xrr_is_player_dummy(x) && xrr_arena_walkin_active()` | `xrr_arena_walkin_active` has no session term and is only meaningful when ANDed with the dummy test |
| 20 | `xrEngine/device.cpp` (file scope) / `CRenderDevice::End` | `bool xrr_session_active();` re-declared locally, then `!xrr_session_active()` | the only bridge declaration outside the header (xrEngine cannot include the xrGame header) |

Inside xrRazom the same open-coding is frequent: `grep -rEn` over `src/xrGame/xrRazom/**/*.cpp` finds **63** spellings of the peer idiom (`mgr->is_host() || !mgr->is_session_active()` and its 3 variants) and **44** of the host idiom (`mgr->is_host() && mgr->is_session_active()` and variants), where `is_session_active()` is implied by `is_host()`. `XrrNetManager::get()` appears 449 times; `xrr_is_peer_session()` itself is called 20 times inside xrRazom.

Two xrRazom comments contradict the bridge header: `xrr_broadcast_monster_ability_effect` (`net/xrr_rpc_monster_ability.cpp`) and `xrr_send_monster_control_edge` (`mirror/xrr_mirror_apply.cpp`) say "is_host() is true in solo", but they test `mgr->is_host()`, which is `m_is_host{false}` in solo (`net/xrr_net_manager.h`); only the bridge's `xrr_is_host()` is true, and only without a manager.

---

## 2. Double guarding across the boundary

`guards.py` takes every `void` hook that has an engine caller (153). For each engine site it looks at the call line and the 3 lines above for a bool bridge predicate, an `m_xrr_*`/`xrr_mirror_anim`-style member flag, or an actor test. For the implementation it looks at the first 8 body lines for `mgr`/role/session checks. I then read the 61 "neither" and 9 "engine-only" bodies (`neither_bodies.txt`) and re-sorted them by hand. Full table: `eb\guards_table.txt`.

### Totals (153 hooks)

| Class | Count | Meaning |
|---|---|---|
| Guard only in the implementation (direct role/session check) | 76 | engine calls unconditionally, the hook returns early off-session |
| Guard only in the implementation, through a helper or state the scan missed | 24 | `host_session()` (`sync/xrr_item_facts_host.cpp`), `hosting_peers()` (`net/xrr_rpc_world.cpp`), `rel_dbg_active()`, `armed()` / `s_wounded` / `actor == g_actor` (`sync/xrr_wounded.cpp`), `s_build_active`, empty containers in the render hooks, `s_pending_lock_npc_id`, `xrr_host_creature_at` (→ `s_peer_world`), the session check on body line 7–9 |
| Guard in both (redundant or overlapping) | 12 | listed below |
| Guard only in the engine | 4 | `xrr_mirror_stalker_update_cl`, `xrr_on_avatar_footstep`, `xrr_send_peer_load_last_save_request`, `xrr_send_peer_quicksave_request` |
| Neither: unconditional bookkeeping or dispatch | 37 | runs in solo by design (divergence rows R2, R4, R5 and E3/E7) — set inserts, `mgr->update`, console commands, Lua forwarders |

### Hooks guarded on both sides

| Hook | Engine site(s) and gate | Implementation preamble | Overlap |
|---|---|---|---|
| `xrr_on_mirror_hit` | `base_monster.cpp` `CBaseMonster::Hit`, `ai_stalker_fire.cpp` `CAI_Stalker::Hit`: `if (xrr_peer_world())` | `!mgr \|\| host \|\| !session` return; `!xrr_is_npc_mirror(victim)` return | `is_npc_mirror` re-tests the peer world the engine tested |
| `xrr_on_npc_sound_play` | `sound_player.cpp` `CSoundPlayer::play`, `update_playing_sounds`: `if (xrr_session_active())` | `!mgr`, `!is_host()`, `!has_active_peers()` | engine gate is a superset (true on a peer, where the hook returns) |
| `xrr_send_peer_heli_hit` | `Helicopter2.cpp` `CHelicopter::Hit`: `if (xrr_is_mirror_heli(ID()))` (= peer session) | `!mgr \|\| host \|\| !session` | identical test twice |
| `xrr_broadcast_monster_ability_effect` | `poltergeist_ability.cpp` `CPolterSpecialAbility::on_die`: `if (xrr_is_host())`; 2 other sites ungated | `!mgr \|\| !is_host() \|\| !session` | the engine gate is true without a manager, the hook's is not |
| `xrr_send_grenade_throw` | `Missile.cpp` `CMissile::Throw`: actor test | `!mgr \|\| !host \|\| !session` | role checked once each side |
| `xrr_send_local_weapon_state_edge` | `Missile.cpp`, `Weapon.cpp` `CWeapon::SwitchState`, `WeaponMagazinedWGrenade.cpp`: local-actor active-item tests | `!mgr \|\| !session` | complementary, not redundant |
| `xrr_suppress_if_container` | `script_game_object_inventory_owner.cpp`: after `xrr_route_transfer_item` (peer-session) | `!mgr \|\| !session` | partial |
| `xrr_send_monster_jump_end`, `_psy_hit_end`, `_rotation_jump_end`, `_threaten_end` | `control_jump.cpp`, `controller_psy_hit.cpp`, `control_rotation_jump.cpp`, `control_threaten.cpp`: member flag (`xrr_mirror_anim` etc.) | via `xrr_send_monster_control_edge`: `!mgr \|\| !is_host() \|\| !session` | 4 hooks |
| `xrr_send_monster_ability_effect` | 6 of 10 sites `xrr_is_player_dummy(...)` (`burer.cpp`, `controller.cpp`) | `!mgr`; `peer_netid(proxy)==0` return | the dummy lookup is done twice |

### Sample listing (≥60), engine gate / implementation guard

| Hook (definition file) | Engine gate | Impl guard | Class |
|---|---|---|---|
| `xrr_apply_world_create` (`net/xrr_net_level_change.cpp`) | none (`Level_start.cpp`) | mgr, is_host | impl |
| `xrr_artifact_register` / `_unregister` (`sync/xrr_artifact_sync.cpp`) | none (`Artefact.cpp`) | none: set insert/erase | neither (R4) |
| `xrr_broadcast_game_saved` (`mirror/xrr_mirror_registry.cpp`) | none (`console_commands.cpp`) | mgr, is_host | impl |
| `xrr_chat_toggle_input` (`sync/xrr_chat.cpp`) | none (`ActorInput.cpp`) | session | impl |
| `xrr_clear_host_menu_block` | none | none (`s_host_menu_block = false`) | neither |
| `xrr_debug_goodwill_write` (`sync/xrr_relation_sync.cpp`) | none (`relation_registry.cpp` ×2) | `rel_dbg_active` (setting + host + session) | impl (helper) |
| `xrr_install_lua_rewrite_searcher` | none (`script_storage.cpp`) | rewrite table empty | neither (R3) |
| `xrr_menu_tick` / `xrr_tick` | none (`MainMenu.cpp`, `Actor.cpp` `CActor::UpdateCL`) | mgr only → `mgr->tick()` / `update(L)` | neither (R2) |
| `xrr_mirror_follow_capsule` (`mirror/xrr_mirror_apply.cpp`) | `CBaseMonster::UpdateCL` block opened by `xrr_peer_world() && g_Alive() && !NET.empty()` (beyond the 3-line window) | none | engine |
| `xrr_mirror_forget` | none (`psy_dog.cpp`) | `xrr_host_creature_at` (peer world) | impl (helper) |
| `xrr_mirror_stalker_update_cl` (`mirror/xrr_mirror_stalker.cpp`) | `xrr_peer_world() && g_Alive()` (`ai_stalker.cpp`) | none | engine |
| `xrr_note_avatar_item_reject` (`sync/xrr_possession.cpp`) | none (`xrServer_process_event_reject.cpp`) | mgr, host, session, dummy | impl |
| `xrr_note_name_translation` (`sync/xrr_news_i18n.cpp`) | none | mgr only; lock + map insert | neither (R5) |
| `xrr_note_translation` | none (`string_table.cpp`) | host, session | impl |
| `xrr_notify_container_move` / `xrr_notify_trade_transfer` | none | session (+host) | impl |
| `xrr_on_actor_info_portion(_disabled)` (`net/xrr_rpc_join.cpp`) | actor test (`inventory_owner_info.cpp`) | mgr only; `send_info_portion` builds a writer and calls `route_any_to_any`; in solo `!m_is_host` → `send_to_host_reliable` | neither until the link (R4) |
| `xrr_on_npc_info_portion` | `else` of the actor test | host, has_active_peers | impl |
| `xrr_on_actor_item_drop` / `_take` / `_spent` / `_place_changed` / `_use` (`net/xrr_item_intent_send.cpp`, `player/xrr_player_sync.cpp`) | none (`Actor.cpp` `OnItemTake/OnItemDrop`, `Grenade.cpp`, `Inventory.cpp` ×4) | host+session or session | impl ×5 |
| `xrr_on_alife_actor_item_release` | none (`alife_simulator_base.cpp`, `alife_simulator_script.cpp`) | host, session | impl |
| `xrr_on_alife_entity_release` (`sync/xrr_alife_send.cpp`) | none | `xrr_peer_world` | impl |
| `xrr_on_alife_ids_restored`, `xrr_on_alife_save`, `xrr_on_alife_load` (`mirror/xrr_mirror_registry.cpp`) | none (`alife_storage_manager.cpp`, `alife_update_manager.cpp`) | mgr only, then role branches inside; save writes the PeerDb sidecar in solo by history (S3) | neither / impl |
| `xrr_on_alife_npc_offline` / `_online` | none (`alife_switch_manager.cpp`) | host, session | impl |
| `xrr_on_alife_object_added` (`sync/xrr_creation_rows.cpp`) | none (`alife_simulator_base2.cpp`) | has_active_peers | impl |
| `xrr_on_alife_squad_changed` (`sync/xrr_squad_rows.cpp`) | none (`alife_online_offline_group.cpp` ×5) | has_active_peers | impl |
| `xrr_on_artifact_revealed`, `xrr_reveal_keepalive`, `xrr_on_detector_beep` | none (`Artefact.cpp`, 4 detector files) | session | impl ×3 |
| `xrr_on_avatar_footstep` (`player/xrr_peer_avatar.cpp`) | `xrr_is_player_dummy` (`step_manager.cpp`) | none | engine |
| `xrr_on_box_item_added`, `xrr_on_npc_item_added`, `xrr_on_object_use`, `xrr_request_container_open` | none | host, session | impl ×4 |
| `xrr_on_campfire_toggle` (`net/xrr_rpc_world.cpp`) | none (`ZoneCampfire.cpp` ×2) | host, has_active_peers | impl |
| `xrr_on_car_weapon_spawn` / `_destroy`, `xrr_vehicle_on_car_destroyed` | none (`Car.cpp`) | none: vector/set ops | neither (R4) |
| `xrr_vehicle_on_car_spawned` | none (`Car.cpp`) | state reset first, session check after | partial (R4) |
| `xrr_vehicle_on_car_damage` | none (`Car.cpp`, `CarDoors.cpp`, `CarWheels.cpp`) | is_host | impl |
| `xrr_on_community_goodwill_written`, `xrr_on_community_relation_set`, `xrr_on_npc_community_change` | none | session / host+peers | impl ×3 |
| `xrr_on_crow_die`, `xrr_on_gl_grenade_change`, `xrr_on_weapon_fire_end`, `xrr_on_weapon_reload`, `xrr_on_weapon_addon_attached/_detached/_change`, `xrr_on_item_upgrade_installed`, `xrr_on_remaining_uses_changed`, `xrr_on_item_ammo_set`, `xrr_on_weapon_magazine_unloaded` | none (`ai_crow.cpp`, `Weapon*.cpp`, `inventory_upgrade_manager.cpp`, `eatable_item.cpp`, `script_game_object*.cpp`) | host, session | impl ×11 |
| `xrr_on_item_condition_set`, `xrr_on_weapon_shot`, `xrr_on_phys_impulse`, `xrr_on_vehicle_attached/_detached`, `xrr_tag_keypress`, `xrr_tag_place_from_map`, `xrr_send_player_grenade_throw`, `xrr_render_chat` | none | session | impl ×9 |
| `xrr_on_destroyable_destroyed`, `xrr_on_explosive_exploded`, `xrr_on_heli_explode`, `xrr_on_zone_state_switch`, `xrr_on_pseudogiant_stomp`, `xrr_tele_on_activate/_fire_t/_deactivate` | none | host (+peers/session) | impl ×8 |
| `xrr_on_engine_time_advanced` / `_factor_changed` (`net/xrr_time_authority.cpp`) | none (`level_script.cpp`) | `xrr_is_host() && xrr_has_active_peers()` | impl |
| `xrr_on_entity_die` (`sync/xrr_alife_send.cpp`) | none (`entity_alive.cpp` `CEntityAlive::Die`) | `xrr_wounded_notify_death` first (no-op unless `s_wounded`), actor branch, then `!mgr \|\| !session` | impl (late) |
| `xrr_on_heli_spawn` / `xrr_on_heli_destroy` | none (`Helicopter.cpp`) | `xrr_is_peer_session` / none (set erase) | impl / neither |
| `xrr_on_host_save_load` | after `xrr_block_host_save_load` (`Level_network_messages.cpp`) | mgr only | neither |
| `xrr_on_item_created_in_parent`, `xrr_on_item_shell_frozen`, `xrr_on_world_item_reject/_taken/_offline/_destroy` (`sync/xrr_item_facts_host.cpp`) | none (`alife_simulator_base.cpp`, `xrServer_process_spawn.cpp`, `physics_shell_scripted.cpp`, `xrServer_process_event_*.cpp`, `alife_switch_manager.cpp`) | `host_session()` = mgr && session && host && level | impl (helper) ×6 |
| `xrr_on_world_object_offline` / `_destroy` (`sync/xrr_world_objects.cpp`) | none | host, session | impl |
| `xrr_on_level_change_holder` (`sync/xrr_alife_teleport.cpp`) | none (`alife_update_manager.cpp`) | `s_keep_holder` latch, then `xrr_session_active()` | impl (helper) |
| `xrr_on_level_objects_removed`, `xrr_on_local_actor_net_spawned` | none | mgr only | neither |
| `xrr_on_lua_spot_added/_removed/_hint_changed` (`sync/xrr_pda_sync.cpp`) | none (`level_script.cpp`) | one-line forward to `XrrPdaSync::` | neither at the bridge |
| `xrr_on_map_mark_applied` | none (`map_marks.cpp` ×3) | host, session | impl |
| `xrr_on_missile_destroy` (`sync/xrr_grenade_send.cpp`) | none (`Missile.cpp`) | mgr only → `phys_broadcast().on_object_destroyed` | neither |
| `xrr_on_object_net_spawn` | none (`GameObject.cpp` `CGameObject::net_Spawn`) | `xrr_destroyed_prune`, local-actor wounded reset, then session | partial (R4) |
| `xrr_on_outfit_worn_changed` (`player/xrr_player_sync.cpp`) | none (`CustomOutfit.cpp` ×2) | `actor == Actor()`; plays the gesture in solo | neither (feature E3) |
| `xrr_on_talk_dialog_opened/_closed`, `xrr_talk_host_lock` | none (`UITalkWnd.cpp`, `actor_communication.cpp`) | host, session | impl |
| `xrr_on_vampire_start/_end` | none (`bloodsucker_vampire_execute_inline.h`) | forwards to `xrr_send_monster_ability_effect` (`peer_netid == 0` return) | impl (delegated) |
| `xrr_on_weather_fx_started`, `xrr_queue_game_news` (`net/xrr_rpc_world.cpp`) | none (`level_script.cpp`, `script_game_object_inventory_owner.cpp`) | `hosting_peers()` | impl (helper) |
| `xrr_peer_build_begin` / `_rows` / `_end` | none (`alife_surge_manager.cpp`) | `xrr_is_peer_session` / `build_active` / none | impl, impl, neither |
| `xrr_render_nameplates`, `xrr_render_net_health`, `xrr_render_tags`, `xrr_render_wounded` | none (`Level.cpp`, `HUDManager.cpp`) | empty dummy map / entry count / tag list / `xrr_wounded_local()` | impl (state) ×4 |
| `xrr_script_register`, `xrr_seed_join_health` | none | is_host | impl |
| `xrr_send_entity_released` | none (`psy_dog.cpp` ×2) | host, session | impl |
| `xrr_send_npc_script_anim(_clear)` | none (`script_game_object2.cpp`, `stalker_animation_script.cpp`) | host, session | impl |
| `xrr_send_polter_detection`, `xrr_send_zombie_fake_death_begin/_end`, `xrr_send_monster_jump_ground` | `CPoltergeist::send_proxy_detection` begins `if (!xrr_is_host()) return;`; zombie: `ta_is_active()`; jump_ground: none | delegated to ability / control-edge senders (role checks there) | engine+impl / impl |
| `xrr_set_level_change_hook_active` | none (`alife_update_manager.cpp` ×2) | none (latch) | neither |
| `xrr_stat_sched_bubble_hit` | none (`CustomMonster.cpp`) | none (counter) | neither |
| `xrr_talk_release_pending` | none | `s_pending_lock_npc_id != 0` | impl (state) |
| `xrr_wounded_clamp_bleed`, `_scale_staged_hit`, `_note_hit`, `_on_condition_update`, `_on_external_health` (`sync/xrr_wounded.cpp`) | none (`EntityCondition.cpp`, `ActorCondition.cpp`, `Actor.cpp`) | `s_wounded`, `actor == g_actor`, `armed()` (session + rule, or `s_debug`); `_on_condition_update` writes `s_pipeline_hp` and `_note_hit` writes `s_hit_credit` in solo | impl (state), bookkeeping in solo |
| `xrr_goto_cmd`, `xrr_net_sim_cmd`, `xrr_wounded_debug_cmd` | none (console) | argument parsing | neither (E7) |

**Summary**: the dominant pattern (≈100 of 153) is "engine calls unconditionally, the hook self-gates", which is consistent with the boundary rule. True double guards are 12, mostly peer-session tested on both sides. About 37 hooks have no session concept by design. Where the engine does gate (≈16 hooks), it uses at least five predicate spellings.

---

## 3. Hunk size

**Marker convention.** No begin/end markers. Engine edits carry a one-line `// xrRazom: <why>` comment above the change (588 lines, `grep -rhE "//\s*xrRazom:"` outside xrRazom) or a trailing `// xrRazom` (134 lines end with `// xrRazom`), plus ~12 free-form variants (`// xrRazom diag`, `// xrRazom co-op text chat`, `// xrRazom (shared ID space)`). One block uses a banner pair: `id_generator.h` `// ---- xrRazom (shared ID space) ----` … `// ---- end xrRazom ----`. 237 engine files carry a marker. **Coverage**: of the 507 bridge call sites, 359 have `xrRazom` on the call line or in the 6 lines above; 148 do not (e.g. `alife_update_manager.cpp` `change_level` ×2, `ai_stalker.cpp` `UpdateCL` ×4, `ai_stalker_fire.cpp` `OnItemTake`/`OnItemDrop`, `map_marks.cpp` ×3, `ai_crow.cpp`, `burer_state_attack_tele_inline.h` ×2). All 155 bridge `#include` lines are tagged.

**Size distribution of the 889 co-op hunks (added lines):** 1–3: 513 · 4–8: 237 · 9–20: 92 · 21–50: 37 · >50: 10. So **139 co-op hunks exceed 8 lines**, 47 exceed 20.

**30 largest co-op hunks** (from `hunks.py`; "in" = inside an existing upstream function body per brace matching, "new" = a new top-level definition/member block or a new file).

| # | Added (code) | File | Function / place | Kind |
|---|---|---|---|---|
| 1 | 735 (643) | `xrGame/map_marks.cpp` | whole new file `CMapMarkManager` (E6) | new file |
| 2 | 121 (99) | `xrGame/ui/UIMapWnd.cpp` | new helpers after `CUIMapWnd::ActivatePropertiesBox` (map ping / marks) | new |
| 3 | 87 (65) | `xrEngine/EngineThreading.cpp` | `XRay::Engine::CalculateBonesThread`: peer-anchor bone-update pass | **in** |
| 4 | 81 (61) | `xrGame/alife_simulator_script.cpp` | the `xrr_gated_*` luabind thunks | new |
| 5 | 75 (68) | `xrGame/level_sounds.cpp` | `CLevelSoundManager` ctor + new music-follow functions | new/in |
| 6 | 66 (43) | `xrGame/ai/monsters/control_manager_custom.cpp` | after `CControlManagerCustom::jump`: mirror jump path | new |
| 7 | 60 (45) | `xrGame/console_commands.cpp` | `class CCC_XrrWoundedDebug` etc. | new |
| 8 | 55 (32) | `xrGame/console_commands.cpp` | `CCC_RegisterCommands` (xrr_* command registrations) | in |
| 9 | 54 (48) | `xrGame/console_commands.cpp` | `CCC_TuneAttachableItem` (attachment tuner) | in |
| 10 | 51 (43) | `xrGame/Car.cpp` | `CCar::xrr_engine_to_replay` / `_from_replay` | new |
| 11 | 49 (36) | `xrGame/Level_start.cpp` | `CLevel::xrr_net_start_await_cut` / `_hold` / `_world` | new |
| 12 | 48 (37) | `xrCore/Xr_ini.cpp` | `CInifile::record_loaded_file` (R7) | new |
| 13 | 48 (36) | `xrGame/Helicopter.cpp` | `CHelicopter::UpdateCL`: mirror branch | **in** |
| 14 | 48 (32) | `xrGame/id_generator.h` | shared ID space block (banner-marked) | new members |
| 15 | 41 (31) | `xrGame/Missile.cpp` | new relayed-grenade launcher after `activate_physic_shell` | new |
| 16 | 40 (36) | `xrGame/alife_online_offline_group.cpp` | `xrr_peer_link_members` / `xrr_peer_unlink_members` | new |
| 17 | 39 (36) | `xrGame/ai/monsters/poltergeist/poltergeist.cpp` | `CPoltergeist::update_detection` (R6, "~130-line hunk" in the divergence doc is the whole function's change) | **in** |
| 18 | 39 (32) | `xrGame/sound_player.cpp` | `CSoundPlayer::play_replicated` (new) + gate in `play` | new |
| 19 | 36 (33) | `xrGame/ActorCondition.cpp` | `CActorCondition::ApplyItemEffects` (E9) | new |
| 20 | 35 (24) | `xrGame/CustomMonster.cpp` | `CCustomMonster::AlwaysTheCrow` + `xrr_net_push_stamp` | new |
| 21 | 35 (32) | `xrGame/attachable_item.cpp` | `attach_draw_adjust_mode` (tuner) | **in** |
| 22 | 34 (27) | `xrGame/Missile.cpp` | `CMissile::Throw`: actor-throw relay | **in** |
| 23 | 33 (25) | `xrGame/ai/monsters/poltergeist/poltergeist.cpp` | `CPoltergeist::send_proxy_detection` | new |
| 24 | 31 (26) | `xrGame/ai/monsters/control_animation_base_update.cpp` | `CControlAnimationBase::SetTurnAnimation` mirror branch | **in** |
| 25 | 30 (26) | `xrGame/ExplosiveItem.cpp` | `xrr_is_explosive_item` / `xrr_force_explode_object` / `xrr_hide_explosive_object` | new |
| 26 | 29 (22) | `xrGame/Helicopter2.cpp` | mirror `DieHelicopter` variant | new |
| 27 | 29 (18) | `xrGame/stalker_animation_manager_update.cpp` | mirror gait continuity after `play_torso` | new |
| 28 | 28 (22) | `xrGame/ActorAnimation.cpp` | `CActor::xrr_full_body_motion` | new |
| 29 | 25 (16) | `xrGame/ActorAnimation.cpp` | `CActor::g_SetAnimation`: full-body gesture branch | **in** |
| 30 | 25 (20) | `xrGame/Weapon.cpp` | `CWeapon::SwitchState`: local weapon-state edge relay | **in** |

Next by size, all **inside** upstream functions: `base_monster.cpp` `CBaseMonster::UpdateCL` 25; `ai_stalker.cpp` `CAI_Stalker::UpdateCL` 25 (−14); `monster_enemy_memory.cpp` `CMonsterEnemyMemory::update` 24; `control_rotation_jump.cpp` `activate` 21 and `on_event` 20; `actor_communication.cpp` `CActor::RunTalkDialog` 20; `Actor.cpp` `attach_Vehicle` 19, `detach_Vehicle` 19; `Level_network_messages.cpp` `CLevel::ClientReceive` 19; `string_table.cpp` `CStringTable::Init` 19; `ActorAnimation.cpp` `g_SetAnimation` 18 (a second hunk); `alife_update_manager.cpp` `change_level` 18; `UIMessageBox.cpp` `InitMessageBox` 18; `bloodsucker_vampire_execute_inline.h` `initialize` 17; `psy_dog.cpp` `CPsyDogPhantom::Hit` 16; `level_sounds.cpp` `Update` 16; `control_manager.cpp` `CControl_Manager::capture` 15; `controller_psy_hit.cpp` `deactivate` 14, `death_glide_end` 14; `ai_stalker_fire.cpp` `OnItemDrop` 14; `xrServer_process_event_destroy.cpp` `Process_event_destroy` 14. Of the 30 largest, 9 are in-function blocks; the rest are new definitions, which cost less on merge than the in-function hunks.

---

## 4. Ungated edits (sample of 25 engine files)

Files sampled, with every bridge call looked at: `Actor.cpp`, `Inventory.cpp`, `InventoryOwner.cpp`, `inventory_owner_info.cpp`, `entity_alive.cpp`, `GameObject.cpp`, `CustomOutfit.cpp`, `alife_switch_manager.cpp`, `xrServer_process_event_reject.cpp`, `xrServer_process_event_destroy.cpp`, `Car.cpp`, `CarWeapon.cpp`, `sound_player.cpp`, `Helicopter2.cpp`, `base_monster.cpp`, `ai_stalker_fire.cpp`, `CustomMonster.cpp`, `Missile.cpp`, `PHDestroyable.cpp`, `PHSkeleton.cpp`, `level_sounds.cpp`, `poltergeist.cpp`, `poltergeist_flame_thrower.cpp`, `poltergeist_telekinesis.cpp`, `bloodsucker_vampire_execute_inline.h`.

- Every call is either behind a predicate or a hook that self-gates (section 2), **except** the solo-running hooks, and each of those has a row in `docs/engine/upstream-divergence.md`: outfit gesture (E3, `xrr_on_outfit_worn_changed`); car / car-weapon maps, `xrr_on_object_net_spawn`, artifact sets, `TransferInfo` → `send_info_portion` (R4); `xrr_tick` (R2); `xrr_rewrite_script_source` (R3); `xrr_note_name_translation` (R5); PeerDb sidecar (S3).
- **Solo semantics rewritten in an upstream function, outside the divergence rows**: `poltergeist_flame_thrower.cpp` `CPolterFlame::update_schedule`, `poltergeist_telekinesis.cpp` `CPolterTele::update_schedule`, and `bloodsucker_vampire_execute_inline.h` `CStateBloodsuckerVampireExecuteAbstract::check_start_conditions` replace vanilla's direct `Actor()` targeting with `xrr_pick_player_target(...)` (`mirror/xrr_mirror_registry.cpp`). `live_players()` returns only `g_actor` when `!mgr->is_host()` (solo), so the result in solo is the actor if `qualifies(actor)`. The comment in `CPolterTele::update_schedule` says "in solo the only candidate is the actor, as vanilla". Row R6 lists poltergeist detection, the psy-hit target and monster enemy memory, but **not these three functions**. I did not prove equivalence line by line.
- `CustomMonster.cpp` `CCustomMonster::UpdateCL`: upstream's `if (Local())` became `Local() && !xrr_peer_world_live(this)` and `Local() && !xrr_peer_world() && g_Alive()`; both reduce to upstream in solo (`s_peer_world` false).
- `Actor.cpp` `attach_Vehicle` / `detach_Vehicle`: `m_xrr_wounded` early-out and the door-spot exit; recorded as E5.
- `entity_alive.cpp` `CEntityAlive::Die`: `IsGameTypeSingle() && !xrr_is_remote_authored_or_corpse(this)` is false-neutral in solo.
- No solo-changing call was found that lacks both a gate and a divergence row, apart from the three `xrr_pick_player_target` sites above.

---

## 5. Where bridge functions are defined

Histogram of the 276 definitions (`an1.py`, first definition per name; no name has 2 definitions, none has 0):

| Definitions | File |
|---|---|
| **45** | `mirror/xrr_mirror_registry.cpp` |
| 15 | `net/xrr_item_intent_send.cpp` |
| 12 | `net/xrr_time_authority.cpp`, `sync/xrr_alife_send.cpp` |
| 10 | `sync/xrr_wounded.cpp`, `mirror/xrr_mirror_apply.cpp` |
| 9 | `sync/xrr_relation_sync.cpp`, `sync/xrr_container_intent.cpp`, `sync/xrr_npc_lock.cpp` |
| 8 | `net/xrr_net_level_change.cpp` |
| 7 | `sync/xrr_heli_sync.cpp`, `sync/xrr_item_facts_host.cpp`, `sync/xrr_vehicle_sync.cpp` |
| 6 | `sync/xrr_artifact_sync.cpp`, `net/xrr_rpc_monster_ability.cpp`, `sync/xrr_entity_release.cpp` |
| 5 | `net/xrr_net_manager.cpp`, `sync/xrr_mounted_gun_sync.cpp` |
| 1–4 | 49 more xrRazom files |
| **9 in engine files** | `ExplosiveItem.cpp` (3), `BreakableObject.cpp`, `DestroyablePhysicsObject.cpp`, `HangingLamp.cpp` (`xrr_force_*` callbacks), `ai/monsters/control_animation_base_update.cpp` (`xrr_force_clear_override_animation`), `ai/monsters/monster_enemy_manager.cpp` (`xrr_arena_walkin_active`), `MainMenu.cpp` (`xrr_net_unpause_for_multiplayer`) |

**Surprising homes, verified in `mirror/xrr_mirror_registry.cpp`**: besides mirror predicates it defines the session/role predicates (`xrr_is_host`, `xrr_is_peer_session`, `xrr_session_active`, `xrr_has_active_peers`, `xrr_friendly_fire`), avatar queries (`xrr_is_player_dummy`, `xrr_is_remote_actor`, `xrr_player_dummy_ids`, `xrr_find_nearest_proxy`, `xrr_any_player_sees`, `xrr_pick_player_target`), the frame ticks (`xrr_tick`, `xrr_menu_tick`, `xrr_on_local_actor_net_spawned`), the save/load seams (`xrr_on_alife_save` → PeerDb save, `xrr_on_alife_ids_restored`, `xrr_on_alife_load`, `xrr_on_host_save_load`, `xrr_broadcast_game_saved`, `xrr_send_peer_load_last_save_request`, `xrr_send_peer_quicksave_request`), the boot hold `xrr_should_hold_load`, scheduler distances (`xrr_nearest_peer_dist_sq`, `xrr_nearest_actor_distance`, `xrr_peer_anchors`), the crow set, `xrr_stat_sched_bubble_hit`, `xrr_client_alife_create_blocked` / `xrr_set_client_alife_create_gate`, `xrr_send_entity_released` and `xrr_script_health_write_refused`. Also notable: the monster control-edge senders (`xrr_send_monster_*_end`, zombie fake death) are in `mirror/xrr_mirror_apply.cpp`, a file named for the peer apply side, and their body comments call them "host only". `xrr_is_mirror_heli` lives in `sync/xrr_heli_sync.cpp` and is a session test.

**Declared, no engine caller (34)**: 9 are `bool`. They split into (a) engine-defined callbacks that xrRazom calls (`xrr_force_*`, `xrr_hide_explosive_object`, `xrr_force_clear_override_animation`, `xrr_net_unpause_for_multiplayer`), (b) functions used only inside xrRazom through the bridge header (`xrr_apply_clock_delta_ms`, `xrr_apply_time_factor`, `xrr_arm_host_menu_block`, `xrr_crow_set_rebuild/_clear`, `xrr_friendly_fire`, `xrr_game_time_now_ms`, `xrr_is_host_owned_entity`, `xrr_is_host_squad_se`, `xrr_mark_phys_explosion`, `xrr_nameplates_reset`, `xrr_nameplates_set_show`, `xrr_relay_npc_hit_to_peer`, `xrr_rewrite_file_keys`, `xrr_send_monster_control_edge`, `xrr_send_peer_actor_hit`, `xrr_set_client_alife_create_gate`, `xrr_set_peer_dialog_active`, `xrr_time_advance_arm/_disarm`, `xrr_time_advance_host_apply`, `xrr_time_authority_reset`, `xrr_wounded_render_destroy`), (c) `xrr_change_goodwill_enter/_leave`, `xrr_own_goodwill_enter/_leave`, reached through the header's inline scope structs. **No declaration has zero callers anywhere** (each name in the list was found in at least one other file, `grep -rlw`). Example of (b): the bridge comment on `xrr_relay_npc_hit_to_peer` ("Call before the invulnerability gate") describes an engine call site that no longer exists; the callers are `net/xrr_rpc_npc_hit.cpp` and `player/xrr_peer_avatar.cpp`.

---

## 6. `Local()` / `Remote()` uses

`grep -rn -E "\b(Local|Remote)\s*\(\s*\)"`:

| Where | Site | Nature |
|---|---|---|
| xrRazom | `ai/xrr_ai_broadcast.cpp`: two host-side object loops | `if (!obj \|\| !obj->Local()) continue;` then `is_dummy` skip. **2 uses in xrRazom code**, used as a filter on host broadcast loops, not as mirror detection. Text-wise they break "never `Local()`/`Remote()`". |
| xrRazom | `core/xrr_engine_bridge.h`, `mirror/xrr_mirror_registry.cpp` | comments only |
| engine, added lines (`u0.diff`) | `CustomMonster.cpp` `CCustomMonster::UpdateCL` ×2 | upstream's `if (Local())` with `&& !xrr_peer_world_live(this)` / `&& !xrr_peer_world()` appended; mirrors are detected by the xrr predicate, `Local()` is upstream's |
| engine, added lines | `CarInput.cpp` `CCar::cam_MouseMove` | `if (Remote()) return;` copied from upstream `CCar::OnMouseMove` when the body was extracted; not mirror detection |

No co-op hunk detects a mirror or avatar with `Local()`/`Remote()`.

---

## 7. Hot-path cost

Build note: `src/xrGame/xrRazom/xrRazom.vcxproj` and `src/xrGame/xrGame.vcxproj` both set `WholeProgramOptimization=true` for `Release|x64` and `Release-AVX|x64` (false for Verified/Profiled), so cross-TU inlining of these one-liners is possible in shipping builds. Whether it happens was not checked (no disassembly).

| Predicate | Per-object / per-frame call sites | Cost (from the body) | Solo / host short-circuit |
|---|---|---|---|
| `xrr_peer_world` | `CAI_Stalker::UpdateCL` (4), `shedule_Update`; `CBaseMonster::UpdateCL` (2); `CCustomMonster::UpdateCL`; `CPoltergeist::shedule_Update`; `CObjectHandler::weapon_bones`; `xrr_net_push_stamp` (net import) | out-of-line call returning a file static | — |
| `xrr_peer_world_live` | `CCustomMonster::UpdateCL` (4), `shedule_Update`; `CBaseMonster::UpdateCL`, `shedule_Update`; `CStalkerAnimationManager::standing`/`strapped`/`mirror_planner_state`/`play_legs` (per stalker per animation update) | static bool, then `g_Alive()`, id compare | false after the first read |
| `xrr_is_remote_authored` | **`CGameObject::shedule_Update` (every game object)**, `CEntityAlive::shedule_Update`, `CFlashlight::UpdateCL` | null + `CLS_ID` compare, then `xrr_is_npc_mirror` (static bool, then `cast_game_object` / `cast_custom_monster` virtuals) and `xrr_peer_world_live` | CLS compare + one call |
| `xrr_server_entity_lost` | `CGameObject::shedule_Update` (every object, after the above) | `xrr_session_active()` (singleton + `XrrClient::is_connected` out of line in `net/xrr_net_sockets.cpp`); in session: `Level().Server->ID_to_entity` map lookup, possibly an alife registry lookup, `shared_str` compare | returns at the session test in solo |
| `xrr_is_player_dummy` | `CActor::shedule_Update`, `CHudItem::ParentIsLocalActor`, `CStepManager::update`, `CActor::g_cl_ValidateMState`, `CHUDRecon::Update`, `SBinocVisibleObj::Update`, enemy evaluation (`CEnemyManager`, `CMonsterEnemyManager`, monster states) | singleton + `unordered_set<u16>::count` (hash) | empty set in solo |
| `xrr_is_remote_actor` | `CActor::UpdateCL`, `cam_Update`, `CActorMemory::camera`, `CSightManager::aim_target` | pointer compare | — |
| `xrr_session_active` / `xrr_is_peer_session` | `CSoundPlayer::update_playing_sounds` (per started sound), `CPhysicsShellHolder::PHHit`, `CMainMenu::OnFrame`, `CLevelSoundManager::Update`, `xrr_is_mirror_heli` | singleton deref + `m_is_host` + out-of-line `is_connected()` | — |
| `xrr_is_mirror_heli` | `CHelicopter::UpdateCL` and 12 more heli methods | = `xrr_is_peer_session()` | — |
| `xrr_nearest_peer_dist_sq` | `CCustomMonster::shedule_Scale`, `CCustomZone::shedule_Scale`, `CScriptZone::shedule_Scale`, `CWeapon::shedule_Scale`, `CStepManager::update` | singleton; `!is_host` → −1; host: loop over `sched_peer_views` | −1 at once off-host |
| `xrr_nearest_actor_distance` | a-life `try_switch_online/offline` (dynamic object, group, squad) | the above + `_sqrt` | — |
| `xrr_peer_wants_crow_id` | `AlwaysTheCrow` of `CCustomMonster`, `CWeapon`, `CAI_Stalker` (scheduler) | `empty()` + `binary_search` on a sorted vector | empty in solo |
| `xrr_is_remote_reveal` | `SArtefactDetectorsSupport::UpdateOnFrame` (per artifact per frame) | **linear scan with erase-on-expiry** | empty container in solo |
| `xrr_reveal_keepalive` (hook) | detector `UpdateAf` per artifact in range | singleton + session + time throttle | session test |
| `xrr_vehicle_is_kinematic` | `CCar::PhDataUpdate` (per physics step) | `unordered_map::find` | find on a small map, solo too (R4) |
| `xrr_is_peer_kinematic_prop` | `CPHCollisionDamageReceiver::CollisionHit` | singleton + `is_body_disabled` + the above | — |
| `xrr_is_player_downed` | `CEnemyManager::process_wounded`/`need_update`/`change_from_wounded`, `CMonsterEnemyMemory::find_best_enemy` (per candidate) | `smart_cast<CActor>` + `smart_cast<CXrrPeerAvatar>` (dynamic casts) | — |
| `xrr_find_nearest_proxy` | `CPoltergeist::UpdateCL`, `check_work_condition`, `update_detection` | singleton + `dummies().ids()` empty test; host: `net_Find` per avatar | empty in solo |
| `xrr_any_player_sees` | `CMonsterEnemyMemory::update`, bloodsucker predator start | `live_players` + `visible_now` per player | 1 player in solo |
| `xrr_peer_anchors` | `XRay::Engine::CalculateBonesThread` (per frame) | singleton; host-only copy of peer views | 0 off-host |
| `xrr_wounded_rescue_locks_input` | `CActor::IR_OnMouseMove`, `IR_OnKeyboardHold`, `CanMove` | pointer compare + bool | — |
| `xrr_tick` (hook) | `CActor::UpdateCL` | `XrrNetManager::update` every frame (R2) | sub-ticks return early |

---

## 8. Per-class shape

Counts are bridge calls whose enclosing function belongs to the class (`percls.py`; "preds" = `bool` bridge calls, "other" = every other bridge call). "Distinct" = distinct bridge functions. Engine-local `xrr_*` members are listed separately.

| Class | Total | Preds | Other | Distinct | Files |
|---|---|---|---|---|---|
| `CActor` | 39 | 22 | 17 | 29 | `Actor.cpp`, `ActorAnimation.cpp`, `ActorCameras.cpp`, `ActorInput.cpp`, `Actor_Movement.cpp`, `Actor_Network.cpp`, `actor_communication.cpp` |
| `CHelicopter` | 19 | 14 | 5 | 7 | `Helicopter.cpp`, `Helicopter2.cpp`, `HelicopterWeapon.cpp` |
| `CSE_ALifeOnlineOfflineGroup` | 14 | 7 | 7 | 5 | `alife_online_offline_group.cpp` |
| `CAI_Stalker` | 14 | 10 | 4 | 5 | `ai_stalker.cpp`, `ai_stalker_events.cpp`, `ai_stalker_fire.cpp` |
| `alife_simulator_script.cpp` (free luabind thunks) | 14 | 10 | 4 | 6 | |
| `CCar` | 11 | 4 | 7 | 9 | `Car.cpp`, `CarDoors.cpp`, `CarWheels.cpp` (+ `CCarWeapon` 3) |
| `CCustomMonster` | 10 | 8 | 2 | 5 | `CustomMonster.cpp`, `CustomMonster_inline.h` (+ `CBaseMonster` 10: 7/3) |
| `CInventoryOwner` | 10 | 7 | 3 | 6 | `InventoryOwner.cpp`, `inventory_owner_info.cpp` (+ `CInventory` 4, all hooks) |
| `CWeapon` / `CWeaponMagazined` / `CWeaponMagazinedWGrenade` | 6 / 6 / 6 | 2 / 0 / 1 | 4 / 6 / 5 | 6 / 4 / 6 | `Weapon.cpp`, `WeaponFire.cpp`, `WeaponMagazined.cpp`, `WeaponMagazinedWGrenade.cpp` |
| `CALifeSimulatorBase` / `CALifeUpdateManager` / `CALifeSwitchManager` | 4 / 7 / 5 | 0 / 2 / 1 | 4 / 5 / 4 | | `alife_simulator_base*.cpp`, `alife_update_manager.cpp`, `alife_switch_manager.cpp` |

- **CActor.** One class serves three roles: the local player, the avatar (`CXrrPeerAvatar` derives from `CActorMP` → `CActor`) and the third-person body. The co-op edits: `xrr_tick` in `UpdateCL`; avatar branches through `xrr_is_remote_actor` (`UpdateCL`, `cam_Update`) and `xrr_is_player_dummy` (`shedule_Update`, `SwitchNightVision`, `detach_Vehicle`, `g_cl_ValidateMState`, `TryToTalk`); item hooks (`OnItemTake`/`OnItemDrop` → `xrr_on_actor_item_take/_drop`); vehicle seat hooks (`attach_Vehicle`/`detach_Vehicle` → `xrr_on_vehicle_attached/_detached`, `xrr_saved_vehicle_seat`); the talk lock (`RunTalkDialog` → `xrr_talk_peer_request` / `xrr_talk_host_lock` / `xrr_talk_release_pending`); the wounded/rescue state (`m_xrr_wounded`, `xrr_wounded_*` in `ActorCondition.cpp`, input locks in `ActorInput.cpp`); and animation (`ActorAnimation.cpp`: 214 added lines, 38 distinct `xrr` identifiers incl. `xrr_full_body_motion`, `xrr_relaxed_torso_motion`, `xrr_play_torso_overlay`, `xrr_torso_pitch_active`, `xrr_wounded_full_body_clip`). `Actor.h` adds 52 lines of members (`m_xrr_torso_overlay_end_ms`, `m_xrr_wounded`, `xrr_model_yaw`, …).
- **CAI_Stalker.** Mirror passivity by `xrr_peer_world()`: `UpdateCL` runs `xrr_mirror_stalker_update_cl` before and after `inherited::UpdateCL` and skips the AI path (25-line in-function hunk); `shedule_Update`, `Die`, `Hit` (→ `xrr_on_mirror_hit`), `OnItemTake`/`OnItemDrop` branch on the peer world; `AlwaysTheCrow` → `xrr_peer_wants_crow_id`. It spells "live mirror" as `xrr_peer_world() && g_Alive()` rather than `xrr_peer_world_live` (1c #10).
- **CCustomMonster / CBaseMonster.** `CCustomMonster::UpdateCL` interpolates NET for mirrors (`xrr_peer_world_live` ×4, `Local()` kept from upstream), `shedule_Update` skips the AI for live mirrors, `invulnerable` returns true in the peer world, `shedule_Scale` adds `xrr_nearest_peer_dist_sq`, `net_Import` stamps with `xrr_net_push_stamp`, `AlwaysTheCrow` is new. `CBaseMonster::UpdateCL` adds the mirror branch with `xrr_mirror_follow_capsule`, and `Hit` relays through `xrr_on_mirror_hit`. Many monster subclasses (burer, controller, poltergeist, bloodsucker, pseudogiant, zombie, psy-dog) add host-side `xrr_send_monster_*` / `xrr_broadcast_*` / `xrr_tele_*` calls and avatar targeting through `xrr_is_player_dummy` and `xrr_pick_player_target`.
- **CInventory / CInventoryOwner.** `CInventory` only reports: `xrr_on_actor_item_place_changed` at slot/belt/ruck moves (3) and `xrr_on_actor_item_use`. `CInventoryOwner` gates the five `OnItem*` callbacks on `!xrr_is_remote_authored(object)`, skips bolt supplies on a peer (`spawn_supplies`, `xrr_is_peer_session`), and `TransferInfo` (`inventory_owner_info.cpp`) feeds the info-portion hooks.
- **CALifeSimulator family and `alife_simulator_script.cpp`.** `alife_simulator_script.cpp` replaces the Lua-facing `alife():create/spawn_item*/register/release/teleport` bindings with ten engine-local `xrr_gated_*` thunks. They call `xrr_client_alife_create_blocked` (7), `xrr_peer_release_blocked(_se)`, `xrr_alife_teleport_routed` and `xrr_on_alife_actor_item_release` (the 81-line hunk). `CALifeSimulatorBase` reports releases/creations (`xrr_on_alife_entity_release`, `xrr_on_item_created_in_parent`, `xrr_on_alife_object_added`). `CALifeSwitchManager` reports online/offline edges (5 hooks). `CALifeUpdateManager::change_level` holds the level-change interception (`xrr_level_change_refused`, `xrr_intercept_level_change`, `xrr_set_level_change_hook_active`, `xrr_on_level_change_holder`, 18-line hunk). `CALifeStorageManager` holds the save seams. `CSE_ALifeDynamicObject::try_switch_online/offline` use `xrr_peer_blocks_online`, `xrr_peer_online_waits` and `xrr_nearest_actor_distance`.
- **CSE_ALifeOnlineOfflineGroup.** On a peer a squad is the host's row: `register_member`, `unregister_member`, `switch_online`, `switch_offline` and `force_change_position` branch on `xrr_peer_world()`, and membership edits report `xrr_on_alife_squad_changed` (5). The new members `xrr_peer_link_members` / `xrr_peer_unlink_members` (40-line new hunk) rebuild `m_members` from host rows, filtered by `xrr_is_host_creature_se`. `try_switch_online/offline` add `xrr_peer_blocks_online` / `xrr_nearest_actor_distance`.
- **CCar.** 310 added lines in `Car.cpp`, 61 in `Car.h`. The bulk is engine-local members (`xrr_engine_to_replay`/`_from_replay`, `xrr_weapon_state`, `xrr_damage_apply`, `xrr_set_lights`, `xrr_set_gear`, `xrr_rpm_share`, …) that xrRazom drives. Bridge calls: `xrr_on_car_weapon_spawn/_destroy`, `xrr_vehicle_on_car_spawned/_destroyed`, `xrr_vehicle_on_car_damage` (also from `CarDoors.cpp`, `CarWheels.cpp`), `xrr_vehicle_is_kinematic` per `PhDataUpdate`, `xrr_send_peer_destroyable_hit` and `xrr_local_actor_mans` in `Hit`, `!xrr_is_peer_session()` in `ApplyDamage`. `CCarWeapon::OnShot` uses `xrr_car_gun_authority` / `xrr_car_gun_shooter`. Car exit, seats and poses are features E4/E5.
- **CHelicopter.** A peer's heli shows the host's state and simulates nothing: 13 `xrr_is_mirror_heli(ID())` early-outs (patrol, look-at, set-dest, set-enemy ×2, explode, die, hit, shot, rocket), a 48-line mirror branch in `UpdateCL` reading `xrr_heli_get_mirror_state` / `xrr_heli_consume_lifecycle`, a shell-less mirror `DieHelicopter` (29-line new hunk), and the hooks `xrr_on_heli_spawn/_destroy/_explode`, `xrr_send_peer_heli_hit`. The "mirror" test is session-based (`xrr_is_peer_session`), unlike creatures.
- **CWeapon family.** `CWeapon::SwitchState` relays the local player's state edges (`xrr_send_local_weapon_state_edge`, 25-line in-function hunk). `FireEnd` → `xrr_on_weapon_fire_end`; `CheckForMisfire` skips remote-authored owners; `shedule_Scale` / `AlwaysTheCrow` serve the peer scheduler; `xrr_on_weapon_addon_change`. `CWeaponMagazined` is hooks only: reload, shot, addon attach/detach ×4, plus the engine method `RefillMagazineForMirror` (22-line new hunk) and the modular-scope feature E2. `CWeaponMagazinedWGrenade`: `LaunchGrenade` mirror test, GL grenade change, addon hooks. `CWeaponRG6` / `CWeaponSSRS`: one predicate each.

---

## What I did not check

- Whether MSVC LTCG actually inlines the bridge one-liners in Release/Release-AVX (no disassembly or build; builds are user-triggered).
- Every one of the 507 call sites individually. Section 2's engine-side gate detection looks 3 lines up, so a hook inside a larger `if (xrr_…)` block can read as ungated. I corrected this by hand only for the hooks I read (e.g. `xrr_mirror_follow_capsule`).
- The 640 non-co-op hunks (2534 added lines) against the Fixes/Features rows of `upstream-divergence.md`.
- Line-by-line solo equivalence of the three `xrr_pick_player_target` rewrites (`CPolterFlame::update_schedule`, `CPolterTele::update_schedule`, bloodsucker vampire `check_start_conditions`).
- Whether `g_Alive()` and the `cast_*` calls in the hot predicates are virtual in this engine version (cost column assumes the obvious).
- When `XrrNetManager::instance()` is first created in a solo run (first `XrrNet()` Lua call or other `instance()` caller). The window in which `xrr_is_host()` reads true in solo depends on it; R1 states it reads false.
- The Lua side and `xrr_settings.h` consumers beyond its declarations.
- Git history per hunk (which commit introduced each), or commit-message classification.
- Header-only member additions (`m_xrr_*` flags) as a separate inventory.
