# Ledger: `docs/audits/upstream_delta_2026-08-27.md` (package T)

Checked against HEAD of `docs/cleanup` (2026-10-30). Upstream merged release by release to 2026.10.11
(`91ae14ff9`).

## Confirmed verdict

**Amended: superseded entirely, nothing to move.** The brief's verdict was MOVE (part): watch list to
`docs/mt/upstream/known_defects.md`. Against the tree every watch item is either settled in code or
already recorded in `known_defects.md` (X5, the `db_online_monsters` withdrawal, the
`on_loading_screen_dismissed` / `-keep_lua` caveat, the `CEnemyManager` init fix, U13/U14). No new
`U`/`X` row is warranted. One optional low-value row is drafted below (burer nit). The rest is history.

## Step 1: every named SHA is an ancestor of HEAD

`git merge-base --is-ancestor <sha> HEAD`, all **true**:

- Take: `676edc74e`, `f5e8df40e`, `07aeb7466`, `68f29ced8`, `fedfc5f89`, `e8b56364c`, `2180e9839`,
  `b07fff623`, `48fb2b417`.
- Optional: `92789218e`, `460c3db38`.
- Do not take: `a3d8fc1b7`, `99b800551`, `2ce03162e`, `e578ee9a6`, `e8627039f`.
- Watch / cross-ref: `08ab22f9b`, `c602437d6`, `6acffef76`, `49ef19d25`, `25c89953c`, `46937320f`,
  `6992a1bca`, `da8c1deac`, `5b705ce45`, `ddd53796f`, `f5c0303eb`, `53c875c4c`; `8f0b48544` (ours).

Take list, fix present at the named function:

1. `676edc74e`: `patrol_point.cpp` `CPatrolPoint::load_from_config` binds every key to a named
   `const xr_string … = FormatString(...)`. Present.
2. `f5e8df40e`: `alife_simulator_base2.cpp` `CALifeSimulatorBase::unregister_object` calls
   `scheduled().remove(object, true)` unconditionally. Present.
3. `07aeb7466` + `68f29ced8`: `CVisualMemoryManager::remove_links` (`if (m_objects)`),
   `CSoundMemoryManager::remove_links` (`if (m_sounds)`), `CHitMemoryManager::remove_links`
   (`if (m_hits)`), and `CVisualMemoryManager::update` (`if (!m_objects)`). Present.
4. `fedfc5f89`: `burer_state_attack_tele.h` `CStateBurerAttackTele::remove_links` clears
   `selected_object`; `burer_state_attack_tele_inline.h` `ExecuteTeleFire` returns on a null or
   destroyed `selected_object` before `xrr_tele_on_fire_t`. Present. **The upstream nit the audit asked
   to fix while taking it was not applied** (see Open items).
5. `e8b56364c`: `alife_spawn_registry_spawn.cpp` (`sid != ALife::_SPAWN_ID(-1)`) and
   `alife_surge_manager.cpp` `fill_new_spawns` loop (`if (!vertex_ptr) continue;`). Present.
6. `2180e9839` + `b07fff623`: `dxml_core.script` parent tracking present; the stale workaround comment
   in `xrRazom/gamedata/scripts/modxml_xrr_main_menu.script` is gone (the comment now there is about a
   stale deployed XML copy).
7. `48fb2b417`: `PHSimpleCharacter.cpp` `CPHSimpleCharacter::HitCallback` resolves the callback live
   (`ctObject` + `net_Find` + `ObjectGetDestroy`). Our band-aid `CollisionDamageInfo()->Reinit()` is
   gone from the tree (removed by `2ba460f3a`, 2026-07-07, "restore upstream fidelity").

Optional:

- `92789218e`: `visual_memory_manager.h` declares `objectsPtr()`; `ai_stalker_misc.cpp`
  `CAI_Stalker::process_enemies` null-checks it. Present, compiles.
- `460c3db38`: `LocatorAPI_defs.cpp` `FS_Path::_set` uses `m_Root ? m_Root : ""`; already in
  `known_defects.md` "Fixed since recorded" (`081ebf453`).

## Step 2: watch items, settled against the tree

**`set_visible_enemy_bias` / 900-actor/300-NPC bias** (`enemy_manager.cpp` `CEnemyManager::evaluate`).
The branch is `smart_cast<const CActor*>(object)`. `CXrrPeerAvatar` derives from `CActorMP` → `CActor`,
so a host NPC puts a peer avatar on the **actor** side (900), same as the host. The comment on that
branch already says so ("a peer avatar is a CActor too", `8f0b48544`). The test is
`actor->memory().visual().visible_now(m_object)`. The avatar owns a `CActorMemory` (`Actor.cpp` ctor,
a scheduled `vision_client`). `CActorMemory::camera` reads `cam_Active()`, which
`CXrrPeerAvatar` drives from the wire torso yaw/pitch (`xrr_peer_avatar.cpp`, the apply path that
writes `cam_Active()->yaw/pitch`). `CActor::UpdateCL` reaches `cam_Update` with no early return. Read
from code, not observed in-game. No xrRazom code calls `set_visible_enemy_bias` or `set_hit_redirect`.
The only hits are the binding (`script_game_object3.cpp`) and `lua_help_ex.script`. Not live.

**`08ab22f9b` restrictor rework**: an ancestor. Repo-root `gamedata/scripts/aaaa_script_fixes_mp.script`
carries the **registry** version: `db_online_monsters` filled by `track_monsters_on_spawn` /
`track_monsters_on_destroy`, iterated in `anomaly_restrictor_update`. The slow `iterate_nearest`
path survives only as a stale comment. It keeps live `game_object` refs keyed by id. That concern is
already withdrawn in `known_defects.md` "Not a defect / withdrawn": `CGameObject::net_Destroy` fires
`_G.CGameObject_NetDestroy` unconditionally, both callbacks register together, and the VM is per load.
The host-camera gating is X5. Not live.

**`c602437d6`**: an ancestor. `GamePersistent.cpp` (the `game_loaded` branch of the load update): the
`else if` branch for `keypress_on_start 0` now calls `resetMouseState`, `OnLoadingScreenKeyPrompt`,
enables crash saving and fires `OnLoadingScreenDismissed`. Our stale-sequencer dismissal sits above it.
The `-keep_lua` caveat is already in `known_defects.md`. Not live.

**Already present**:

- `6acffef76`: `alife_online_offline_group.cpp` `CSE_ALifeOnlineOfflineGroup::update` has the
  `if (commander)` and `if (ptr)` guards.
- `49ef19d25`: `getDestroy()` guards in `danger_manager.cpp` and `item_manager.cpp`.
- `25c89953c` / `46937320f`: **both** present, not one superseding the other.
  `ai_stalker.cpp` `CAI_Stalker::net_Relcase` clears `m_best_item_to_kill`, and
  `ai_stalker_fire.cpp` `CAI_Stalker::OnItemDrop` clears it unconditionally.

**`CEnemyManager` ctor init bug**: fixed. `CEnemyManager::CEnemyManager` initialises
`m_visible_enemy_bias_actor/_npc = -1`, `m_hit_redirect_max = -1`, `m_hit_redirect_falloff = 60`.
`set_visible_enemy_bias` touches only the bias pair. Matches `known_defects.md` "Fixed since recorded"
(`8f0b48544`).

**`6992a1bca` "fix busyhands"**: not a defect; the removed compensation was the bug.

- `alife_switch_manager.cpp` `CALifeSwitchManager::remove_online` copies `object->children` into the
  member `m_saved_chidren`, then calls `Perform_destroy`. That rejects every child, so each child gets
  `ID_Parent = 0xffff` and `object->children` empties. Then it calls
  `add_offline(m_saved_chidren, …)`.
- `alife_trader_abstract.cpp` `add_offline_impl` iterates that `const&` copy.
  `CALifeSimulatorBase::release(child)` (`alife_simulator_base.cpp`) recurses only into the child's
  own `children` (an `_alloca` copy). It then runs `unregister_object`, whose `graph().detach` needs
  `item->attached()`, and the rejected child is already parentless. Neither call reaches
  `remove_online`: its only callers are `switch_offline` (`alife_dynamic_object.cpp`) and
  `CSE_ALifeGroupAbstract::switch_offline`. So nothing mutates the iterated vector.
- The old `--i; --n;` re-visited the released index (now null, "[TR] can't switch child") and
  shrank `n`, so the holder's last child was skipped. With the old `remove_non_savable_predicate`
  filter, non-savable children were never released at all, which is the busy-hands orphan.
- Upstream followed up in `cec3db858` (ancestor, "proper fix for offline bolts"):
  `remove_non_alife_controlled_predicate`.
- Ours on top: `160a8856d`, the `xrr_is_remote_authored_or_corpse_se` exemption.
- Already documented in `docs/engine/alife-objects-ids.md` ("`flCanSave` is also a lifetime verdict";
  the `create()` / `spawn_item()` bolt paragraph). No investigation record exists in the memory dir:
  the grep of the memory dir found nothing, and the "task chip" never produced one. Not a
  `known_defects.md` row.

**Mod-compat dangers**:

- `ddd53796f`: `gamedata/configs/mod_system_anomaly_fixes.ltx` is present
  (`![ammo_base]` k_dist/disp/hit/impulse = 1, `k_ap = 0.0`) and ships loose into GAMMA's `Game`.
  - GAMMA check (`D:\GAMMA\mods`, `*.ltx`): nothing declares `![ammo_base]`. GBOOBS (181) and GAMMA
    Close Quarter Combat redefine `[ammo_base]` plainly with no `k_ap`, so the root-scope `!` collision
    the audit warned of does not occur.
  - In GBOOBS's `weapon_ammo.ltx`, `ammo_base`, `ammo_dyno` (`:ammo_base`) and `ammo_gauss_cardan` lack
    `k_ap`. `WeaponAmmo.cpp` reads it with an unconditional `pSettings->r_float(section, "k_ap")`, so
    the DLTX *supplies* a missing key rather than overriding a mod value.
  - `docs/mt/upstream/03_2026.7.22.md` says "every real ammo section defines `k_ap`". That is
    slightly loose (the two inheriting sections are the exceptions), but its conclusion holds. Not live.
- `5b705ce45`: present in `aaaa_script_fixes_mp.script` (the "Allow adding scopes via upgrades"
  block, which wraps `item_weapon.attach_scope`, `on_item_drag_dropped` and `check_scope`). GAMMA's
  Toggle Scope (`ish_toggle_scope.script`), 3DSS (`scripted_canted_irons.script`) and Mags Reloaded
  (`mags_patches.script`) all capture and chain `item_weapon.attach_scope`. Not every GAMMA wrapper
  was read. Host/peer analysis is in `04_2026.7.31.md`, and the stash risk is U13/U14. Not live.
- `da8c1deac`: present (`game_object_on_net_destroy_ui_debug_launcher`, registered in
  `aaaa_script_fixes_mp.script`'s `on_game_start` block). Not live.
- `pda_dynamic_tabs.script`: present in repo-root `gamedata/scripts/`. Assessed in
  `04_2026.7.31.md`: nothing of ours touches PDA tab ids. Not live.

## Decisions worth keeping

- Full release merges beat cherry-picks. **Already recorded** in `docs/mt/decisions.md`
  ("Upstream is merged release by release, never cherry-picked", plus `00_plan.md` §1–§5). Nothing to
  add.
- "Report upstream" (the audit's `CEnemyManager` section) is overridden by the project rule that
  agents never contact upstream. Defects go in the batch docs and `known_defects.md`, and this one was
  fixed locally (`8f0b48544`). Already in `decisions.md`.

## Open items and where each goes

1. **Burer `remove_links` both-null match** (`burer_state_attack_tele.h`
   `CStateBurerAttackTele::remove_links`). `selected_object == smart_cast<CPhysicsShellHolder*>(object)`
   is true when `selected_object` is null and the relcased object is not a shell holder. It then flips
   `ACTION_TELE_FIRE` → `ACTION_TELE_CONTINUE` for an unrelated relcase. `ExecuteTeleFire` already
   nulls and returns on a null object, so no wrong visible behaviour can be named. Confidence high on
   the mechanism, low on impact. Optional `known_defects.md` row; the user decides:

   | id | where | mechanism | exposure | severity | xrR | from |
   | --- | --- | --- | --- | --- | --- | --- |
   | U30 (proposed) | `burer_state_attack_tele.h` `CStateBurerAttackTele::remove_links` | `selected_object == smart_cast<CPhysicsShellHolder*>(object)` also matches when both are null (relcase of a non-shell object with no selection), so the guard re-nulls and switches `ACTION_TELE_FIRE` to `ACTION_TELE_CONTINUE` without cause. `ExecuteTeleFire` tolerates the null either way. The upstream fix `fedfc5f89` left it; write it as `selected_object && selected_object == …`. | host (burer brain) | cosmetic / latent | `xrr_tele_on_fire_t` sits behind the `ExecuteTeleFire` null-check, so it is not reached | upstream delta 2026-08-27 |

2. Stale comment in `aaaa_script_fixes_mp.script` (`on_game_start` restrictor block: "Per anomaly
   update via level.iterate_nearest"). This is upstream companion text, so it is not ours to edit and
   needs no doc work.
3. `03_2026.7.22.md`'s `k_ap` sentence could be tightened (exceptions: `ammo_dyno`,
   `ammo_gauss_cardan` inherit without the key; the DLTX supplies it). The owner of that batch doc
   decides. Optional.
4. The source doc can be deleted or archived as history once this ledger is accepted. Nothing in it
   needs to move.

## Contradictions (doc says / code does)

See [`contradictions_T_2.md`](contradictions_T_2.md).
