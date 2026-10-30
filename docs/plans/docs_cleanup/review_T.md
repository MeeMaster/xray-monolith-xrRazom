# Review: package T (`docs/mt/`, two code comments, two deleted audits)

Independent review against the tree on `docs/cleanup` (HEAD `27ab18a62` plus the working diff).
Anchors were read in code. Commit SHAs were checked with `git cat-file -e` and
`git merge-base --is-ancestor`, and all of them resolve.

Severity: **high** = the doc would mislead a merge or a fix; **medium** = a wrong or unsupported claim,
or a dropped open item; **low** = wording, or a minor fact dropped.

## Findings

### R1. `00_plan.md` §4: the `SPAWN_VERSION` tripwire does not fire on the likely collision. Medium.
- **Location:** `docs/mt/upstream/00_plan.md` §4, "`SPAWN_VERSION` … upstream's bump collides with it
  and is merged by renumbering. The `static_assert` in `spawn_packs.cpp` is the tripwire."
- **Problem:**
  - "Upstream's bump" reads as if upstream has already bumped. Upstream is still at 128
    (`git grep 871e24912 -- src/xrServerEntities/xrServer_Objects.h`: `u16(128)`). The ledger's
    wording was "any *future* upstream bump".
  - The tripwire claim is wrong for the most likely case. Suppose upstream bumps 128 → 129 for its own
    layout. Both sides then make the same edit to the `#define`, so git merges it silently.
    `static_assert(SPAWN_VERSION == 129, …)` in `spawn_packs.cpp` (anonymous namespace) still passes.
    The two different 129 layouts in `CSE_ALifeItemWeapon::STATE_Read` and upstream's reader then
    meet with no error at all.
- **Evidence:** `src/xrGame/spawn_packs.cpp` `static_assert(SPAWN_VERSION == 129, …)` and
  `PEEKED_SPAWN_VERSION = 128`. `src/xrServerEntities/xrServer_Objects.h`: `SPAWN_VERSION u16(129)`.
- **Fix:** "A future upstream bump collides with ours. On any upstream change to `SPAWN_VERSION` or
  to a `STATE_Read` / `STATE_Write` version branch, renumber ours above upstream's. The
  `spawn_packs.cpp` `static_assert` catches only a bump to a value other than 129; a bump to 129
  merges silently, so check this file in §5 step 4 every merge."

### R2. `known_defects.md` U31: the prefetch thread as a swapper during render is overstated. Medium.
- **Location:** U31, "Swappers during a render: … and the prefetch thread's `Delete` →
  `CModelPool::DeleteInternal` → `ResetShaderTexture`."
- **Problem:** `CModelPool::Delete` reaches `DeleteInternal` only when it reads `g_bRendering` as
  false; while rendering it pushes to `ModelsToDelete`. The ledger qualifies this ("its
  `g_bRendering` test and the render start are not ordered"), but the doc drops the qualifier.
  Also, the visual `Prefetch_One` deletes was just made by `Create`, so it is in no draw list. Its
  `dbg_shader` came from `Copy` of the base, or it was already reset when it was pooled, so
  `ResetShaderTexture` (`!dbg_shader.equal(dbg_shader_def) || …`) is normally a no-op. Read as
  written, the row presents this as a concrete second swapper.
- **Evidence:** `ModelPool.cpp` `CModelPool::Prefetch_One`, `Delete` (the `g_bRendering` branch), and
  `DeleteInternal` (`ResetShaderTexture` on pooling). `FBasicVisual.cpp` `dxRender_Visual::Copy`
  (`PCOPY(dbg_shader)`) and `ResetShaderTexture`.
- **Fix:** keep only the Lua `set_shader` / `reset_shader` path as the concrete swapper. Either drop the
  prefetch clause, or write: "and, only through the unordered `g_bRendering` test in
  `CModelPool::Delete`, the prefetch thread's `DeleteInternal` → `ResetShaderTexture`, which is a
  no-op unless the visual's shader was changed."

### R3. `X10` filed under "Fixed since recorded". Low to medium.
- **Location:** `known_defects.md`, "Fixed since recorded", X10 bullet.
- **Problem:** nothing fixed X10. The evidence is that the warning no longer shows in any log, plus
  the user retiring it, and the bullet itself says the queue and its wall-clock deadline remain.
  Putting it under "Fixed" claims more than that evidence. "Creation rows (2026-10-21)" is a
  dev-process label that a reader cannot resolve (the ledger maps it to `976f8fa55`).
- **Fix:** move the bullet to "Not a defect / withdrawn", or reword it: "X10 retired by the user
  2026-10-30, not fixed: no `pending item props EXPIRED` in any peer log since `976f8fa55`
  (2026-10-21). The queue and its wall-clock deadline remain
  ([alife-objects-ids.md](../../engine/alife-objects-ids.md))."

### R4. Dropped with X10: `CLevel::PostponedSpawn` cannot answer "is this spawn pending". Medium.
- **Location:** old X10 row (`git show HEAD:docs/mt/upstream/known_defects.md`).
- **Problem:** retiring X10 legitimately removes its mechanism, whose anchors are gone. One sentence
  in it, however, was an engine fact that is still true and is used elsewhere: `PostponedSpawn`
  misses the batch the prefetch thread has swapped out, and M_SPAWNs still in `game_events`.
  `docs/guides/world_sync_objects.md` (claim step 4, `xrr_client_slots_clear`) relies on
  `Level().PostponedSpawn(id)` as a pending-spawn test. That fact now exists nowhere in `docs/`.
- **Evidence:** `Level.cpp` `CLevel::PostponedSpawn` searches only `prefetch_events` and
  `spawn_events->queue`. `CLevel::ProcessPrefetchEvents` runs
  `saved_prefetch_events.swap(*prefetch_events)`.
- **Fix:** add one fact to `docs/engine/alife-objects-ids.md` (ids, spawning) or to `networking.md`,
  and ask whether step 4 of the claim in `world_sync_objects.md` has a hole. That doc is outside T,
  so record it as a code-issue row if T may not edit it.

### R5. Dropped from the deleted `upstream_delta_2026-08-27.md`: the burer `remove_links` nit. Medium.
- **Location:** old audit, item 4 (`fedfc5f89`), "nit worth fixing while taking it:
  `selected_object == smart_cast<...>(object)` matches when both are null". The ledger
  `upstream_delta_2026-08-27.md`, "Open items" 1, drafts it as an optional row that the user decides.
- **Problem:** it is neither in `known_defects.md` nor among the questions in `T_user_answers.md`. The
  closeout says "every watch item is settled in code or already a `known_defects.md` row", and this
  one is neither. It still holds in code.
- **Evidence:** `ai/monsters/burer/burer_state_attack_tele.h` `CStateBurerAttackTele::remove_links`:
  `if (selected_object == smart_cast<CPhysicsShellHolder*>(object))`, with no null test.
- **Fix:** add the drafted row (with a new id, since U30 is taken), cosmetic/latent, or ask the user.

### R6. `00_plan.md` §5 fixes table has no † on the untested rows. Medium.
- **Location:** `00_plan.md` §5, "Vanilla fixes we carry that upstream MT lacks".
- **Problem:** the deleted audit carried a "Tested" column. The new table drops it, and two rows it
  marked as unverified now read as plain fixes:
  - `059b4ab01`: "ST only — MT still owed". The ledger (`contradictions_T_1.md` #9) found no MT test
    record and left the question to the user.
  - `bf3e15315`: "memory says untested — confirm". The MEMORY.md index still says "the quit-CTD gate
    bf3e15315 not run".
- **Fix:** mark both `†` (MT untested / gate not run), or add a one-word status column. Merge
  aid or not, a reader may otherwise defend an untested change as a fix.

### R7. Dropped from the deleted contribution audit: the gated vanilla-class bug `d776bdf93`. Low.
- **Location:** old audit §A, "Gated today but the bug class is vanilla:
  `CCharacterPhysicsSupport::ForgetActiveWeaponCollision` from `CEntityAlive::net_Relcase`
  (`d776bdf93`) — a ragdoll keeps weapon geoms of a destroyed weapon (physics-thread UAF)".
- **Problem:** this records an upstream latent defect, not a contribution ranking. It now exists
  nowhere in `docs/mt/`.
- **Fix:** add a U row (solo exposure: a vanilla trigger is "plausible, not demonstrated").
  Alternatively, mention it under the §5 table as "gated, vanilla class".

### R8. U28: dropped the solo-behaviour delta of `2455735d6`. Low.
- **Location:** old U28, "One single-thread delta: `Create` now restores `bAllowChildrenDuplicate`
  before its failed-load return". The deleted audit also said "Side fix: a failed `Create` no longer
  leaves `bAllowChildrenDuplicate` false."
- **Problem:** this is an ungated change to single-player behaviour, a benign fix. It is now neither in U28
  nor in `decisions.md` "Engine edits that change single-player". It survives only in the commit
  body of `2455735d6`.
- **Evidence:** `ModelPool.cpp` `CModelPool::Create`: `bAllowChildrenDuplicate = TRUE;` comes before
  `if (!Base) return nullptr;`.
- **Fix:** one clause in U28 ("also restores `bAllowChildrenDuplicate` on a failed load, which upstream
  leaves false"), or an "Accepted" bullet in `decisions.md`.

### R9. U28: dropped diagnostic and upstream-history detail. Low.
- **Problem:** the condensed U28 loses three facts that matter for the next upstream ModelPool
  change, not as batch history:
  - Upstream's reverted `ae249aca5` guard was function-scoped, so it was held across `Instance_Load`.
    This is a plausible reason for the revert and a trap to avoid if upstream re-adds a lock.
  - `Pool.erase` runs only in `Create` and `ClearPool`, so the fatal interleaving is antifreeze's
    own steady state.
  - The session trigger: barman 20255, 74 contiguous items, `multi_fuel_stove`.
  The last is session history and can go; the first two are mechanism.
- **Fix:** keep the first two as one sentence.

### R10. `08_2026.10.11.md`: the smoke list still says a GAMMA session is open. Low.
- **Location:** `08_2026.10.11.md` test gate. The new bullet says "GAMMA: the 10.11 build (protocol
  145) has run in many host + peer sessions", but the paragraph "Smoke still open beyond the plan's
  standard gate" still ends with "a GAMMA session (axr_main reorder at load, 577 mods)".
- **Fix:** drop "a GAMMA session" from the open smoke list, or narrow it to the axr_main reorder check
  if that was not looked at specifically.

### R11. `CMapManager::Update` comment: stale thread name, no xrRazom tag. Low.
- **Location:** `src/xrGame/map_manager.cpp` `CMapManager::Update`.
- **Problem:**
  - The rewritten comment keeps "before `mt_Thread` drains `seqParallel`". No `mt_Thread` exists:
    `seqParallel` is drained in `XRay::Engine::GameThread` (`xrEngine/EngineThreading.cpp`, the
    "seqParallel" block), and `CLevel` pushes the delegate in `Level.cpp`.
  - The guard is ours (`5592e77ac`), and CLAUDE.md asks for inline engine edits to be commented as
    xrRazom.
  - The new claim, that the location pass now runs once per frame, is true: `CMapLocation::Update`
    has no assert, only its own `m_cached.m_updatedFrame` early-out.
- **Fix:** "xrRazom: the save dialog can run `CLevel::OnFrame` twice before `GameThread` drains
  `seqParallel`, queueing this twice; run the location pass once per frame."

### R12. `decisions.md` Accepted: two items read as having a solo effect they lack. Low.
- **Location:** the "Relaxed stance and binocular torso slot" bullet: "and a strapped active weapon
  poses as unarmed".
  - **Problem:** the code says "Only stalkers, mirrors and avatars set strapped_mode()", so this
    clause has no effect on the solo player. The bullet sits in a list of edits that change
    single-player.
  - **Evidence:** `ActorAnimation.cpp` `CActor::g_SetAnimation`, the `xrr_strapped` comment.
  - **Fix:** append "(the solo actor never sets `strapped_mode`, so no solo effect)", or drop the
    clause.
- **Location:** the "Modular scope index" bullet: "In solo a modular optic now survives offline
  switches and save/load."
  - **Problem:** upstream already persists `m_cur_scope` in the client save (`CWeapon::save` / `load`,
    also in `871e24912`). What changed is the offline switch, where the client data is cleared and
    `net_Spawn` re-rolled.
  - **Fix:** "survives offline switches (save/load already kept it through the client blob)". This is
    †-level unless someone confirms the old save/load behaviour.

### R13. `docs/README.md` still links the two deleted audits. Low (pending, outside T's files).
- `docs/README.md` rows 77–78. Closeout_T (b) lists the edit, but it is not applied yet. After the
  deletion the links are dead until it is.

### R14. "Unverifiable statically" U30–U32 wording. Low.
- "whether any of them freed the lens shader" does not fit U32, which frees nothing; it only puts
  world elements in the reticle pass.
- **Fix:** "whether U30 or U31 freed the reticle pass's shader element (U32 brings world elements into
  that pass) in the 2026-10-05 CTD needs a repro."

## Checked and fine

- **Code comments:**
  - `CWeapon::shedule_Scale` is true. With a parent it returns `dist(camera, owner)/200`. Vanilla
    `CObject::shedule_Scale` (`xr_object.h`) uses the object's own `Position()`. Only the peer term is
    gated (`xrr_nearest_peer_dist_sq` returns -1 off-host or with no peers). It is 3 lines.
  - `CMapManager::Update`: the old false assert claim is gone (but see R11).
- **U28 anchors:**
  - `PoolLock` sits around every `Pool` / `Registry` / `ModelsToDelete` use and is never nested with
    `ModelsLock`.
  - The `thread_local` flags; the deletes in `Discard` / `Instance_Register` / `Destroy` happen
    outside `ModelsLock`; `Instance_Duplicate`'s `refs++` is under the exclusive lock, after `Copy` /
    `Spawn`.
  - Residuals: the unprotected `Base` window; `CLevel::~CLevel` `xr_delete`s the four queues before
    `closeSignal`, with no lock and no join; the double count in `Instance_Register` +
    `Instance_Duplicate`.
  - The bloodsucker `predator_start` / `predator_stop` → `cNameVisual_set` writer.
  - Commits `2455735d6`, `6e9b4041c`, `ae249aca5`, `c4e70f846` (the revert is 12 days later).
- **U30:**
  - `_CreateElement` / `_CreateShader` return an `equal()` match under `creationGuard` with no
    refcount check.
  - `resptr_base::_dec` deletes outside any lock.
  - The `Shader` / `ShaderElement` / `SPass` destructors unregister under the guard.
  - `_CreatePass` / `_DeletePass` are in `dx10ResourceManager_Resources.cpp`.
- **U31:** `SetShaderTexture` → `shader.create` with no `g_bRendering` test; `DSGraphItem::pSE` is a
  raw pointer; the Lua `set_shader` bind and `script_attachment::SetShaderTexture`; the 3DSS
  `z_3dss_shader_switcher` text in `3dss.md`.
- **U32:** cases 1–3 of `r_dsgraph_insert_dynamic` all `return` without testing `fl_hud`;
  `r_dsgraph_render_ScopeSorted`; `render_Reticle` and the `r__3Dfakescope` /
  `scope_3D_fake_enabled` gate.
- **U2:** the additions hold. `_CreateTexture` returns a registered entry with no refcount check;
  `_FindTexture` returns a raw pointer.
- **X12:**
  - `_G.alife_release` prints the error; `_G.alife_release_id` is a one-line wrapper.
  - Both vanilla callers exist: `state_mgr_animation` `process_special_action` → `alife_release_id`,
    and `item_weapon.ammo_aggregation`.
  - The `Process_event_reject` message, and the `alife-objects-ids.md` link and its paragraph.
- **X1:** "4–8 args" matches the `add_cam_effector` overloads in `level_script.cpp`.
- **X6:** all named cvars exist in `console_commands.cpp`; the step-sound peer bubble is in
  `CStepManager::update`.
- **X8:** the mod wraps `utils_ui.UIInfoItem.Update` at file load and uses `ini_craft` set later
  (`D:\GAMMA\mods\279- Crafting Info in Tooltips - Utjan\…\zzz_craft_use_in_tooltip_mcm.script`).
- **X11:** the log string is in `sync/xrr_possession.cpp`.
- **"Not a defect":**
  - Car gun: `CRenderDevice::on_idle` calls `FrameMove()` before it posts `CalculateBonesThread`, and
    `secondary_tasks.wait()` follows. `CCarWeapon::UpdateCL` calls `CalculateBones(TRUE)`, and
    `UCalc_Mutex` is in `SkeletonRigid.cpp`.
  - Busyhands `6992a1bca`: it deletes exactly `--i; --n;`. `add_offline_impl` iterates the
    `m_saved_chidren` copy taken in `CALifeSwitchManager::remove_online`, and `release` does not
    touch it.
- **`decisions.md` L1–L7, every row matches code and upstream `871e24912`:**
  - L1: upstream `if (m_state_attack) return;` with an unconditional `SelectVelocities()`; ours has
    the override terms in `CControlAnimationBase::update` / `select_animation`. `xrr_mirror_anim`
    exists (`base_monster.h`).
  - L2: `|| !xrr_zone_state_is_remote()` against upstream `if (IsEnabled())`.
  - L3: `get_enemy()` in `update_schedule` / `tele_raise_objects` / `tele_fire_objects`; only
    `tele_find_objects` falls back to `Actor()`.
  - L4: `m_last_actor_pos`, the `check_start_conditions` alive test, `net_Relcase` →
    `on_target_relcase`.
  - L5: `if (get_money() == 0)`.
  - L6.
  - L7: `record_loaded_file` CRC per load.
  - The duplicate `bReady` in `IGame_Level::Load`.
  - All 22 SHAs exist and are ancestors.
- **Accepted list:**
  - `m_cur_scope` written after the grenade byte; read for `> 128 && r_elapsed() > 0`.
  - `sync_cur_scope_to_server` called from `set_cur_scope`, `Attach`, `DetachScope` and `net_Spawn`.
  - `SPAWN_VERSION 129` against upstream 128.
  - The CRC32 SSE4.2 path left unreferenced.
  - `TranslateName` → `xrr_note_name_translation` with the 8192 cap.
  - Tuner hooks kept in release (`UIGameSP.cpp`, `console_commands.cpp`).
  - `CStringTable::Init` brands `ui_st_game_version` + `ls_header`.
  - `kXRR_TAG` / `kXRR_CHAT` before `kLASTACTION`.
- **`psDeviceFlags` sentence:** xrRazom touches only `rsAlwaysActive` (`psDeviceFlags2`) and
  `rsStatistic`, with no `mt*` bit, no `g_mt_config` and no `mt_*` variable.
  `CCustomMonster::update_range_fov` uses `online_distance()` as the far plane.
- **Cherry-pick rationale:** `92789218e` and `48fb2b417` exist (upstream).
- **`00_plan.md`:**
  - §4: the `FS_Path::_set` publish-then-leak; `stomp_player` / `actor_dodges_stomp` / the
    `xrr_apply_monster_ability_effect` call.
  - §5 table: every SHA exists, is an ancestor and touches the named file. The functions named exist:
    `append_packed`, `NET_Event::import`, `~CUIDialogWnd`, `CUIWindow::DetachChild` /
    `GetKeyboardFocus`, `CInput::ReceiverBelow`, `CCC_Start` in `xr_ioc_cmd.cpp`, `FS_file_list::Size`,
    `CActor::lock_accel_from_monster_hit`, `CWeapon::UpdateXForm` (`9a008ec94`).
  - Dropping the R1 LOD row is right (`c6fc54347`).
- **What was removed from `00_plan.md`:** §1 measurements, the batch tables, the §6 attention list and
  the §8 batch-specific text are history. The B6 `is_player` cleanup and the B7 stagger helper were
  checked as done (no `is_player` branch in `CEnemyManager::evaluate`; one
  `lock_accel_from_monster_hit` used by both sites).
- **`07` / `08` edits:**
  - `74771081c`, `892ce8213`, `42d25822f` exist.
  - "+4 edges" comes from 08's own test gate.
  - Protocol 145 is `f6713460f`, a must-land follow-up.
- **Links:** every relative link and anchor in the changed text resolves. That includes
  `decisions.md#engine-edits-that-change-single-player`,
  `threads-timing.md#xrrazom-code-on-worker-threads`, `#threading-console-variables` and
  `vehicle_sync.md#car-guns-and-mounted-guns`.

## Summary

- Three medium issues in the new text:
  - R1: the `SPAWN_VERSION` "tripwire" in 00_plan §4 misses an upstream bump to 129, which would
    merge silently, and "upstream's bump" reads as if it already happened.
  - R2: U31 overstates the prefetch thread as a swapper during render.
  - R6: the §5 fixes table lost the "untested" marks for `059b4ab01` and `bf3e15315`.
- Two open items dropped silently:
  - R4: the `CLevel::PostponedSpawn` blind spot that went with X10, still relevant to
    `world_sync_objects.md`.
  - R5: the burer `remove_links` both-null nit from the deleted delta audit.
- Low:
  - R3: X10 is filed as "fixed" though it is only retired.
  - R7: the gated vanilla-class `d776bdf93` bug dropped.
  - R8 / R9: U28 lost the solo `bAllowChildrenDuplicate` delta and two mechanism facts.
  - R10: 08 still lists a GAMMA session as open smoke.
  - R11: the map_manager comment keeps a nonexistent `mt_Thread` and lacks the xrRazom tag.
  - R12: two Accepted bullets overstate their solo effect.
  - R13: README links to the deleted audits are still pending.
  - R14: the U30–U32 repro wording.
- Every SHA, function anchor, L1–L7 row and link checked resolves and says what the text claims,
  except where listed above.
