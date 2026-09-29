# GAMMA/MT merge — hunk-level conflict map (M1 + M2)

Date: 2026-07-04. Measured with `git merge-tree --write-tree` (git 2.41), no
worktree touched. Companion to [`90_gamma_mt_merge_strategy.md`](90_gamma_mt_merge_strategy.md).

Inputs:

- ours: `develop` @ `8d7abee3`
- M1 target: `themrdemonized/all-in-one-vs2022-wpo` @ `78d398f0` (2026-06-28)
- M2 target: `themrdemonized/all-in-one-vs2022-wpo-mt` @ `29181062` (2026-06-28)
- fork point for "our insertions": `591b6f2b`

## ⚠ Correction to doc 90: the M2 target is NOT tag `2026.6.28`

Tag `2026.6.28` peels to `8e4be620` — a commit **on the `wpo` branch** (the
last content commit before their `readme` tip commit). The MT branch is not
tagged at all; a dry-run merge against the tag reproduces the M1 conflict set
exactly and contains zero MT code. **M2 must target the `wpo-mt` branch tip,
pinned by SHA: `29181062f2ff7ba64db20d35afd39fa38024aa47`** (dated 2026-06-28,
the merge of current `wpo` into `wpo-mt` — this *is* the 2026.6.28 MT release
cut; the version string on that commit is what GAMMA-lineage exes report).
Doc 90 §5's `git merge <latest-tag>` should read `git merge 29181062`.

## Headline numbers

File-level estimates in doc 90 §2 (39 / 92 files) massively overstate reality —
merge-tree resolves almost all of the overlap automatically:

| | conflicted files | conflict hunks | …of which build/doc files | real code hunks |
|---|---|---|---|---|
| M1 (`develop` × `wpo`) | 8 | 35 | 30 (README 2, engine.sln 4, xrEngine.vcxproj 24) | **5** |
| M2 direct (`develop` × `wpo-mt`) | 22 | 54 | 32 (+ xrGame.vcxproj 2) | **22** |

The staged M2 (run after M1 on `develop-gamma`) sees the M2-only files below
plus possible small re-conflicts in the 5 M1 files the MT delta touches again
(`engine-vs2022.sln`, `xrEngine.vcxproj`, `Actor.cpp`,
`controller_psy_hit.cpp`, `enemy_manager.cpp`). `README.md`, `engine.sln`,
`poltergeist_telekinesis.cpp` are untouched by the MT delta and will not
re-conflict.

Manual (non-mechanical) resolution totals: **M1 = 3 files**
(`controller_psy_hit.cpp`, `poltergeist_telekinesis.cpp`,
`enemy_manager.cpp`), **M2 additional = 1 hard (`device.cpp`) + 2 light
checks (`map_manager.cpp`, `ParticlesPlayer.cpp`)**. Everything else is
take-theirs, keep-both-includes, or a line-union in build files.

Legend — resolution classes:
- **theirs** — take their side; our side is whitespace/superseded.
- **both** — keep both sides (include collisions, adjacent additions).
- **theirs + re-insert xrr** — take their rewrite, re-apply our guarded block.
- **union** — merge line lists by hand (build files).
- **MANUAL** — semantic merge, needs a human-grade decision. ⚠ flagged.

---

## Section M1 — `develop` × `wpo` (78d398f0)

### 1. `README.md` — 2 hunks
Ours: full xrRazom README rewrite. Theirs: upstream changelog additions.
**Resolution: ours.** Risk: none.

### 2. `src/engine-vs2022.sln` — modify/delete
We deleted it; they keep maintaining it (their primary sln). We build with
`engine.sln` / v143 only. **Resolution: keep deleted (`git rm`).** Risk: none.
Recurs at M2 (MT delta modifies it again) — same resolution.

### 3. `src/engine.sln` — 4 hunks
Ours: xrRazom project GUID + its config rows. Theirs: new project config rows
(their added projects). Adjacent GUID blocks collide textually.
**Resolution: union of config rows; keep xrRazom project entry.** Mechanical
but fiddly — verify with a solution load. Risk: low.

### 4. `src/xrEngine/xrEngine.vcxproj` — 24 hunks
All 24 are the *same two lines* repeated across config blocks
(Debug/Release/AVX × DX8..DX11): ours adds
`$(SolutionDir)xrGame` include + GNS/steamworks include+lib dirs +
`steam_api64.lib;GameNetworkingSockets.lib` deps; theirs adds `giflib`
include/lib. **Resolution: union both lists in every block.** Mechanical
(consider resolving once and propagating). Risk: low. Recurs at M2 (theirs
additionally gains `XRCORE_PROFILER` etc.) — same union.

### 5. `src/xrGame/Actor.cpp` — 1 hunk (renderable_Render, ~line 2226)
Our side is **whitespace-only** at the fork diff (the "Move bolt" code is
pre-existing upstream code, not ours); theirs refactored the legs/torch shadow
rendering around it. **Resolution: theirs.** Our real xrr hunks in Actor.cpp
(bridge include, shedule_Update, OnItemDrop, TimePassedAfterDeath) all
auto-merge. Risk: low.

### 6. ⚠ `src/xrGame/ai/monsters/controller/controller_psy_hit.cpp` — 1 hunk — MANUAL
Conflict at `death_glide_start` (~line 326): our side is *empty* (develop
restructured activate/death_glide flow — 7 of our 15 hunks here are xrr:
co-op psy-hit broadcasts, peer-target handling); their side is the demonized
eye-bone camera-effector rewrite (`LL_BoneID("eye_left")`, fov retune).
**Resolution: MANUAL — re-derive our xrr-instrumented control flow on top of
their new effector-start code.** Our fork diff for this file is the largest
non-build one (15 hunks, heavy restructure). Risk: **high** — the one file
where "take theirs, re-insert block" does not work. MT delta touches it again
(`LL_GetTransform` → `LL_GetTransform_safed`), so expect a small re-conflict
at M2.

### 7. ⚠ `src/xrGame/ai/monsters/poltergeist/poltergeist_telekinesis.cpp` — 2 hunks — MANUAL
`tele_fire_objects`: ours targets `EnemyMan.get_enemy()` head position and
broadcasts `xrr_tele_on_fire_t(...)`; theirs refactored to a local `hobj` and
retargeted **`Actor()` unconditionally** — wrong for co-op (the poltergeist's
enemy may be a peer proxy, not the host actor). **Resolution: MANUAL —
adopt their `hobj` shape, keep our enemy-based targeting + xrr broadcast.**
Semantic, small. Risk: medium. Not touched by MT delta (no M2 recurrence).

### 8. ⚠ `src/xrGame/enemy_manager.cpp` — 1 hunk — MANUAL
`evaluate()` hit-penalty block: ours replaced `if (actor)` with
`if (is_player)` (proxy-aware, −1500 for any player incl. peer proxies);
theirs replaced the flat penalty with distance-banded CQB logic (−5 under
30 m, etc.). **Resolution: MANUAL — apply their distance bands, but keyed on
`is_player` instead of `actor`.** Our other hunks (`useful()` xrr gate,
`is_player` plumbing, visible-now for proxies) auto-merge. Risk: medium.
MT delta touches the file again — possible small re-conflict at M2.

---

## Section M2 — `develop-gamma`(post-M1) × `wpo-mt` (29181062)

Measured as `develop` × `wpo-mt` directly; files already listed in M1 recur
with identical hunks (README, engine.sln, telekinesis, psy_hit,
enemy_manager) and are resolved at M1 — only genuinely new conflicts listed
here, plus M2-specific extras in Actor.cpp.

### ⟳ Refresh — post-M1 (2026-07-04, Stage 2)

Re-measured `git merge-tree --write-tree develop@fe8c12ed × wpo-mt@29181062`
now that M1 has landed on `develop`. **Actual conflicted set = 18 files**
(the pre-M1 §M2 estimate of 22 dropped 4 that M1 already resolved and now
auto-merge): `enemy_manager.cpp`, `poltergeist_telekinesis.cpp`, `README.md`,
and `src/engine.sln` no longer conflict. The 18:

| File | Class | §M2 entry |
|---|---|---|
| `src/engine-vs2022.sln` | **rm** (keep deleted) | #2 |
| `src/xrEngine/xrEngine.vcxproj` | **union** | #4 |
| `src/xrEngine/device.cpp` | ⚠ **MANUAL** (placement) | #9 |
| `src/xrEngine/xr_object_list.cpp` | theirs | #10 |
| `src/xrGame/Actor.cpp` | both/theirs (multi-hunk) | #5/#11 |
| `src/xrGame/GamePersistent.cpp` | theirs | #12 |
| `src/xrGame/Inventory.cpp` | theirs | #13 |
| `src/xrGame/InventoryOwner.cpp` | both (include) | #14 |
| `src/xrGame/Missile.cpp` | theirs | #15 |
| `src/xrGame/ParticlesPlayer.cpp` | theirs + null-check | #16 |
| `src/xrGame/Weapon.h` | both | #17 |
| `controller_psy_hit.cpp` | ⚠ **MANUAL** | #6 |
| `poltergeist_ability.cpp` | both | #18 |
| `poltergeist_flame_thrower.cpp` | theirs | #19 |
| `alife_graph_registry.cpp` | both (include) | #20 |
| `map_manager.cpp` | both (light check) | #21 |
| `stalker_animation_manager_update.cpp` | both (include) | #22 |
| `src/xrGame/xrGame.vcxproj` | union | #23 |

**Flagged-by-Stage-2 files that AUTO-MERGED (textual) → need *semantic*
verification, not conflict resolution:**
- `Level.cpp` — 3 xrr hooks (bridge include, `xrr_render_nameplates()`,
  `xrr_render_net_health()`, all render-side). Auto-merged; verify their MT
  restructure didn't move our render hooks off the main render path.
- `CustomMonster.cpp` — 10 xrr edits incl. the `xrr_is_mirror_npc(ID())`
  brain-suppression guards + crow/peer-bubble. Auto-merged; verify guards stay
  on the **serial** `shedule_Update` path, not inside their `feel_vision`
  worker fan-out.
- `xrSheduler.cpp` — **0 xrr insertions** (we never hooked it). Not in the
  conflict/auto-merge list; takes theirs wholesale. Stage-2's "relocate call
  sites" note is a **no-op here** — nothing of ours to relocate.
- `GamePersistent.cpp` **does** conflict (#12) but only on the param-system
  line; its 5 xrr hunks auto-merge — the RT-scheduler half (doc 80 §1) is not
  where we hooked.

### 9. ⚠ `src/xrEngine/device.cpp` — 1 hunk — MANUAL (placement)
Ours: `thread_spawn(mt_SteamCallbackThread, ...)` in `CRenderDevice::Run()`
(the thread body itself is our xrr addition earlier in the file and
auto-merges). Theirs: MT rework removed/moved the adjacent thread spawns.
**Resolution: take their `Run()` shape, re-insert our Steam-callback
thread_spawn at the equivalent point.** The file is the MT frame-orchestration
core (doc 80 appendix) — verify placement against the new on_idle/thread
model, and while there do the doc 90 §6 check that `dispatch_pending()`
stays on the main sequence. Risk: **medium-high**, not because of the hunk
but because of the surrounding rewrite.

### 10. `src/xrEngine/xr_object_list.cpp` — 1 hunk
`Unload()`: our defensive `destroy_queue.clear()` (with comment) vs their
`force_destroy_queue.clear(); destroy_queue.clear();`. Theirs supersedes ours
(same effect + the new force queue). **Resolution: theirs.** Risk: low.

### 11. `src/xrGame/Actor.cpp` — 5 hunks (M2 extras)
- `UpdateCL` ~1130: our `xrr_tick(...)` pump vs their `PROF_EVENT` — **both**
  (keep xrr_tick first; it is the main-thread dispatch pump).
- ~2190 / ~2209 / ~2271: `renderable_Render` → `renderable_Render(IDSGraphManager* DM)`
  signature migration + legs refactor; our side whitespace/comment-only —
  **theirs**.
- ~2839: comment re-encoding (CP1251 → UTF-8) — **theirs**.
Risk: low. (Grep confirms **no** `renderable_Render` overrides inside
`src/xrGame/xrRazom/` — no silent-override break from the DM signature.)

### 12. `src/xrGame/GamePersistent.cpp` — 1 hunk
Trailing-whitespace on our side vs their `Core.ParamsData.test(ECoreParams::demomode)`
param-system migration. **Resolution: theirs.** Our five xrr hunks in this
file auto-merge. Risk: low.

### 13. `src/xrGame/Inventory.cpp` — 1 hunk
Both sides fixed the same `cast_hud_item()` null-deref in `Update()`; ours
multi-line, theirs single-line — equivalent. **Resolution: theirs.** Our xrr
hunks (Slot/Belt/Ruck/Eat/UpdateDropItem) auto-merge. Risk: none.

### 14. `src/xrGame/InventoryOwner.cpp` — 1 hunk
Include collision: our `xrRazom/core/xrr_engine_bridge.h` vs their
`map_manager.h`. **Resolution: both.** Risk: none.

### 15. `src/xrGame/Missile.cpp` — 1 hunk
`smart_cast<IKinematics*>` vs their `PKinematics(Visual())`. **Resolution:
theirs.** Our seven xrr hunks (net_Spawn, Throw broadcast, fake-missile,
activate_physic_shell) auto-merge. Risk: low.

### 16. `src/xrGame/ParticlesPlayer.cpp` — 1 hunk — light check
Our null-guard `if (p_info.ps) CParticlesObject::Destroy(...)` (mirror
teardown defensive fix) vs their `Particles::Details::Destroy(p_info.ps)`
(async particles manager). **Resolution: theirs, after checking
`Particles::Details::Destroy` is null-safe; if not, keep our guard around it.**
Also keep our `if (!m_self_object) return;` (auto-merges). Risk: low-medium.

### 17. `src/xrGame/Weapon.h` — 1 hunk
Our xrr block (`AlwaysTheCrow`/`shedule_Scale` overrides, sim-bubble comment)
sits directly above `renderable_Render`, whose signature theirs changed to
`(IDSGraphManager* DM)`. **Resolution: both — our block + their signature.**
Risk: none.

### 18. `src/xrGame/ai/monsters/poltergeist/poltergeist_ability.cpp` — 1 hunk
Our `xrr_is_host()`-guarded `xrr_broadcast_monster_ability_effect(...)` vs
their `Particles::Details::Destroy` migration on the adjacent lines.
**Resolution: both — keep xrr block, take their Destroy calls.** Risk: none.

### 19. `src/xrGame/ai/monsters/poltergeist/poltergeist_flame_thrower.cpp` — 1 hunk
Our null-check on `elem->particles_object` (kept by their side too) vs their
Destroy migration + finish-particles addition. **Resolution: theirs.** Our
xrr hunks (create_flame broadcast, update_schedule) auto-merge. Risk: low.

### 20. `src/xrGame/alife_graph_registry.cpp` — 1 hunk
Include collision: our `alife_object_registry.h` vs their `level.h`.
**Resolution: both.** Our `reinitialize_level()` additions (xrRazom
level-reinit support) auto-merge — recompile-verify against their changes.
Risk: low.

### 21. `src/xrGame/map_manager.cpp` — 1 hunk — light check
Our per-frame double-update guard (`m_updatedFrame == Device.dwFrame`, added
for the save-dialog double `Level::OnFrame`) vs their `PROF_EVENT("Map: Update")`.
**Resolution: both (guard first, then PROF_EVENT).** Note: MT rework changes
who schedules this delegate — re-evaluate post-merge whether the guard is
still reachable/needed; it is harmless either way. Risk: low.

### 22. `src/xrGame/stalker_animation_manager_update.cpp` — 1 hunk
Include collision: our `xrr_engine_bridge.h` vs their `Inventory.h`.
**Resolution: both.** Risk: none.

### 23. `src/xrGame/xrGame.vcxproj` — 2 hunks
Ours: GNS include dir. Theirs: `XRCORE_PROFILER` define. **Resolution: union
in both config blocks.** After resolving, verify their new
`map_manager_script.cpp` entry survived the merge (it is in a non-conflicted
region and should auto-merge). Risk: low.

---

## MT delta — 32 new `src/` files and project membership

`git diff --name-only --diff-filter=A wpo..wpo-mt -- src/`. Membership read
from the vcxprojs **on `wpo-mt`** — their own project-file edits carry these
entries, and only `xrEngine.vcxproj` / `xrGame.vcxproj` are conflicted (on
include/define lines, not file-item lists), so the entries should all arrive
via auto-merge. Post-merge verify the two starred ones survived.

| New file(s) | vcxproj |
|---|---|
| `3rd party/magic_enum/` (9 headers) | none — header-only, no project entry |
| `Layers/xrRender/CHudInitializer.{cpp,h}` | xrRender_R1, R2, R3, R4 |
| `Layers/xrRender/r__dsgraph_manager.{cpp,h}` | xrRender_R1, R2, R3, R4 |
| `Layers/xrRender/r__sector_detect.cpp` | xrRender_R1, R2, R3, R4 |
| `Layers/xrRender/R_sun.cpp`, `R_sun_support.cpp` | xrRender_R2, R3, R4 |
| `Layers/xrRender/light_vis.cpp`, `lights_render.cpp` | xrRender_R2, R3, R4 |
| `xrCDB/sse_intersect.h` | xrCDB |
| `xrCore/DateTime.{cpp,hpp}`, `RingBuffer.h`, `TimeUtils.h`, `_global_functions.h`, `xrParams.{cpp,h}`, `xr_delegate.h` | xrCore |
| `xrEngine/EngineThreading.{cpp,h}` | **xrEngine** ★ (conflicted vcxproj) |
| `xrGame/map_manager_script.cpp` | **xrGame** ★ (conflicted vcxproj) |
| `xrParticles/ParticlesAsyncManager.{cpp,h}` | xrParticles |

## Files where our edit is NOT a clean guarded xrr block

(and how each lands)

| File | Our non-xrr edit | Fate |
|---|---|---|
| `controller_psy_hit.cpp` | full flow restructure (mixed with xrr) | ⚠ MANUAL (M1 #6) |
| `poltergeist_telekinesis.cpp` | enemy-based targeting (mixed with xrr) | ⚠ MANUAL (M1 #7) |
| `enemy_manager.cpp` | `is_player` aggro model | ⚠ MANUAL (M1 #8) |
| `xr_object_list.cpp` | destroy_queue defensive clear | superseded by theirs (#10) |
| `map_manager.cpp` | double-update frame guard | keep-both, re-evaluate under MT (#21) |
| `ParticlesPlayer.cpp` | null guards in net_DestroyParticles | theirs + null-safety check (#16) |
| `Inventory.cpp` | cast_hud_item null-deref fix | same fix collision — theirs (#13) |
| `alife_graph_registry.cpp` | `reinitialize_level()` additions | auto-merges; compile-verify (#20) |
| `Actor.cpp` | whitespace in renderable_Render | theirs (#5, #11) |
| `README.md`, `engine.sln`, `*.vcxproj`, `engine-vs2022.sln` | build/doc | ours / union / rm |

## Residual risks the hunk map cannot see

- **Virtual-signature drift outside conflicts:** MT changes
  `renderable_Render` to take `IDSGraphManager*` repo-wide. No overrides in
  `src/xrGame/xrRazom/` (grepped), but the full build after M2 is the real
  check for any other silently-broken override.
- **Semantic MT hazards** are unchanged from doc 80/90 §6: session ⇒ all
  `mt_*` off, owner-thread Lua assertion, `dispatch_pending()` main-sequence
  audit. The merge map above is textual only.
