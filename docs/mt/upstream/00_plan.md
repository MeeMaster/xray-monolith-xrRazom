# Upstream Modded Exes MT — release-by-release merge plan

**Implemented 2026-09-30:** B1–B7 merged on `upstream/modded-exes-2026.9.12`,
`develop-mt` fast-forwarded to the tested tip `576a9cec3`. Defects still open:
[`known_defects.md`](known_defects.md). Next release:
[`08_2026.10.11.md`](08_2026.10.11.md), same procedure.

Goal: bring `develop-mt` from upstream release **2026.6.28** to **2026.9.12** by
merging, not cherry-picking, so "based on 2026.x.y" means every commit of that
release is an ancestor of our tree. One batch = one merge commit, ascending,
each documented in its own `NN_<release>.md` next to this file.

Supersedes the *policy* of [`upstream_delta_2026-08-27.md`](../../audits/upstream_delta_2026-08-27.md)
(cherry-pick). Its analysis is still current: its "Do not take" list becomes the
per-batch watch list below, not something we skip. The first MT merge (M2,
`86d2113c7`) was a one-off; its strategy doc is in git history only.

**Agents never contact upstream** — no issues, PRs, comments or reviews on
`themrdemonized/xray-monolith`. Upstream defects found during a batch are
recorded in that batch's doc; what to do with them is the user's call.

## 1. Ground truth (measured 2026-09-29)

- Upstream: `themrdemonized/xray-monolith`, branch `all-in-one-vs2022-wpo-mt`.
- Our merge base with it: `29181062f` = upstream's own ST→MT merge of 2026.6.28
  (our M2 merge, `86d2113c7`). Its second parent is `78d398f05` (tag
  `2026.6.28` + 3 commits); the tag is an ancestor of HEAD.
- **Release tags live on the ST branch** (`all-in-one-vs2022-wpo`). Each MT
  release is the same-day `Merge branch 'all-in-one-vs2022-wpo' into …-mt`
  commit whose second parent is the tag. Merging the tag would miss the MT-only
  commits (7.6 alone has six: texture eviction ×2, `clear_resources_on_unload`
  skip, `_SPAWN_ID` guard, burer crash fix `fedfc5f89`, post-merge).
  **Always merge the MT commit.**
- Nothing from the window was cherry-picked earlier (patch-id dedupe: 147 of 147
  upstream commits are new to us). The fixes the 08-27 review called "already
  present via earlier routes" (`6acffef76`, `49ef19d25`, `25c89953c`) all predate
  the merge base, so none of them re-enters.
- "No GAMMA mod uses X" in the batch docs means the local GAMMA install
  (`D:\GAMMA`), which predates these releases. A current GAMMA may already
  call the new callbacks and binds — rely on each doc's "fires on mirrors /
  host-only" note, not on the absence of users.
- Repo-root companion `gamedata/` has no local edits since the merge base —
  upstream's script/config changes flow in untouched. No active GAMMA MO2 mod
  shadows an upstream-changed companion file.
- No upstream commit in the window touches `net_Export/Import`, `STATE_*`,
  `UPDATE_*` or save/load packet code, and no `game_object_space.h` callback
  enum shifts. xrRazom's wire and save formats are unaffected, so
  `XRR_PROTOCOL_VERSION` stays. One local engine event grows: 8.9's `a3d8fc1b7`
  adds a `u8` to `GEG_PLAYER_ITEM2SLOT` (producers change in step, xrRazom sends
  none). The HELLO config fingerprint changes only in 7.22
  (`mod_system_anomaly_fixes.ltx`); 7.31's `.ltx` are unlocalizers, read outside
  `pSettings`.

| Release | Tag (ST) | Merge target (MT) | Commits | Files | Overlap w/ ours | Textual conflicts |
|---|---|---|---|---|---|---|
| 2026.7.6  | `91431f36e` | `dded87341` | 17 | 42  | 6  | README |
| 2026.7.13 | `1a6c15845` | `3cb176018` | 12 | 31  | 8  | README, `pseudo_gigant.cpp` |
| 2026.7.22 | `ddd53796f` | `a6a01c59b` | 12 | 23  | 7  | README, `LocatorAPI_defs.cpp` |
| 2026.7.31 | `59d43c381` | `f3f5a8a3b` | 6  | 29  | 4  | README |
| 2026.8.9  | `a002754d6` | `d2a163c21` | 9  | 24  | 8  | README |
| 2026.8.16 | `e3e3fd42e` | `929459943` | 26 | 58  | 10 | README |
| 2026.8.17 | `62cb33722` | `becde89ee` | 5  | 8   | 3  | README |
| 2026.9.12 | `9b491ffbf` | `ad9d84166` | 60 | 117 | 21 | README |

"Overlap" = files both sides changed since the merge base (README included).
The conflict column comes from `git merge-tree` of today's HEAD against each
target, not from applying the batches in sequence — treat it as a floor and
expect unlisted conflicts. Out of scope: the two post-9.12 MT PRs
(`e26bb3741`, `ad31f200b`) — they become the next batch when upstream tags them.

## 2. Batches

One release per batch, with one forced pairing.

| Batch | Releases | Why this cut |
|---|---|---|
| B1 | 7.6 | AI callback/lever wave starts; no real conflict |
| B2 | 7.13 | carries the `pseudo_gigant.cpp` conflict alone |
| B3 | 7.22 | carries the `LocatorAPI_defs.cpp` conflict + restrictor/loading-screen script changes |
| B4 | 7.31 | small; *optional: fold into B5* (15 commits together, no conflicts) |
| B5 | 8.9 | inventory `move_to_slot` event, UI exposes |
| B6 | 8.16 + 8.17 | **forced pair** — 8.17's `b07fff623` reverts 8.16's slaxml closing-tag change; 8.16 alone is a known-bad state |
| B7 | 9.12 | biggest (60 commits) but only a README conflict; kept whole, reviewed and documented per topic slice (§6) |

`git bisect --first-parent` walks batch merges if a regression needs locating.

## 3. Mechanics per batch

All batches land on one branch, `upstream/modded-exes-2026.9.12`, cut from
`develop-mt`: one merge commit per batch, in order, each built and tested by
the user before the next batch starts. After the last batch `develop-mt` is
fast-forwarded to **exactly the tested tip**. `develop-mt` is frozen while the
branch is open. If it moved anyway, `--ff-only` fails — stop and ask the user;
never redo the merges on `develop-mt` and land an untested commit.

```
git fetch themrdemonized --tags
git switch upstream/modded-exes-2026.9.12
git merge --no-ff <MT target> -m "merge(upstream): all-in-one-vs2022-wpo-mt <sha> = release <release>"
# resolve (§4), check (§5), commit; user builds + tests
git merge-base --is-ancestor <tag> HEAD && git merge-base --is-ancestor <MT target> HEAD
# after B7 only:
git switch develop-mt && git merge --ff-only upstream/modded-exes-2026.9.12
```

Both ancestry checks must pass: that is the literal meaning of "based on".

## 4. Conflicts — prescribed resolutions

**README.md (every batch).** Our README is xrRazom's; upstream's lives in
`README-modded-exes.md` (currently a pre-6.28 snapshot — overwrite it). Resolve
with `git checkout --ours README.md`, then, **in Git Bash** (PowerShell 5.1
re-encodes redirected output with a BOM):
`git show <MT target>:README.md > README-modded-exes.md`. That file then
carries upstream's changelog for the batch doc.

**`src/xrGame/ai/monsters/pseudogigant/pseudo_gigant.cpp` (B2, 7.13).**
Keep our `if (pA != Actor()) return;` in the caller and drop upstream's two
caller-side lines: we deliberately moved the base `mcJump` check out of the
caller, because a peer reaches the stomp through `stomp_player` (host:
`on_threaten_execute` → `stomp_player(Actor())`; peer: `ME_STOMP_HIT` →
`gigant->stomp_player`). A second jump test lives in the no-mirror fallback at
`src/xrGame/xrRazom/net/xrr_rpc_monster_ability.cpp:465`. Add one predicate
on `CPseudoGigant`, e.g. `static bool actor_dodges_stomp(const CActor*)`
(jump, or `pseudogiantDodgeWhileFalling` && fall), and call it from both
`stomp_player` and that fallback — this also keeps an `extern BOOL` out of
xrRazom code. The cvar is read per machine (the HELLO fingerprint covers
`pSettings`, not cvars), so host and peer may legitimately differ.

**`src/xrCore/LocatorAPI_defs.cpp` (B3, 7.22) — special attention.**
Upstream `460c3db38` ("possible crash fix on level change") targets the same
`$level$` rebind race our `8c21404f6` fixed, but does not fix it:
`xr_free(T*& P)` NULLs `P` (`src/xrCore/xrMemory.h:114-121`), so
`xr_free(m_Path); m_Path = duplicated_path;` still opens the exact NULL window
we crashed on, and frees memory a concurrent reader may hold (UAF).
Resolution: take upstream's shape (null-safe `root`/`add`, `xr_strdup_lwr`,
`append_path_separator`, ctor zero-init, deleted copy ops, the
`LocatorAPI.cpp:825` double-dup leak fix — all but `_set` auto-merge) but keep
**publish-then-leak** in `_set`: assign the new `m_Add`/`m_Path`, never
`xr_free` the old ones. `_set_root` has only startup callers
(`LocatorAPI.cpp:861`, `:864`) — take upstream's version there. Rewrite our
kept comment above `_set` (it carries a doc ref, a crash timestamp and a byte
count) to 1–3 lines: the new string is published before the old one is
dropped, and the old one is leaked because a concurrent reader may still hold it.

## 5. Checks every batch runs

1. **Our lines survived** in every auto-merged overlap file. With `M` the merge
   commit and `<prev>` the previous MT target (`29181062f` for B1):
   ```
   git diff <prev> M^1 -- <f> | grep '^[+-]' | grep -v '^+++\|^---'
   git diff <MT target> M -- <f> | grep '^[+-]' | grep -v '^+++\|^---'
   ```
   The two outputs must match. This proves our lines survived — **not** that
   behaviour is unchanged (B6's `enemy_manager` passes it and still interacts),
   so step 4 is not optional.
2. **New source files are in the projects.** `check-cpp` (`cl /Zs`) cannot see
   a `.cpp` missing from a vcxproj — that only shows as unresolved externals at
   the user's build:
   `git diff --diff-filter=A --name-only <prev> <MT target> -- 'src/*.cpp' 'src/*.c'`,
   each checked against the merged `.vcxproj`.
3. `.\check-cpp.ps1` on touched engine TUs (standing permission); luajit
   parse-check every changed companion script.
4. **Semantic merge** — for every function both sides touched, and every place
   our code hand-copies upstream logic, read the merged result. The per-batch
   list in §6 is the minimum, not the whole set.
5. **New Lua callbacks and binds** (`callbacks_gameobject.script`,
   `script_game_object*.cpp`): for each, does it fire for a mirror NPC or a peer
   avatar, and on which machine? A GAMMA mod reacting to a new callback on the
   peer is new hook surface — record it in `docs/gamma/HOOK_SURFACE.md`.
6. **Conflict resolutions.** `git show --cc M -- src/` lists the hunks that
   differ from both parents. Only this shows a resolution that kept the wrong
   side.
7. **Single-viewer assumptions** in adopted upstream code: code that is right
   for one camera or one `Actor()`, and degrades co-op silently with no crash.
   Grep the batch's `+` lines for
   `vCameraPosition|CalcSSA|GetPerceivedDist|ViewBase|listener_position|Actor()|CurrentEntity`.
   Classify each hit as camera-anchored, actor-singleton or type test
   ([actor-avatar-npc.md](../../engine/actor-avatar-npc.md)). The bones thread
   centred on the host camera was this kind.
8. **Frame-core placement**, when the batch touches `device.cpp`,
   `EngineThreading.cpp`, `xr_object_list.cpp` or `CustomMonster.cpp`. Check
   that `xrr_tick` is still called only from `CActor::UpdateCL`, and that
   `dispatch_pending` is still unreachable from `Sheduler.UpdateDeferred`.
   Check that nothing of ours runs on a worker beyond the table in
   [threads-timing.md](../../engine/threads-timing.md#xrrazom-code-on-worker-threads).
9. **Changed virtual signatures:** grep `src/xrGame/xrRazom/` for overrides.
   A stale override silently stops overriding.
10. **New projects:** upstream maintains only `engine-vs2022.sln`, which we
    delete. Add a new project's entry, its xrEngine dependency and its config
    rows to `src/engine.sln` by hand, or the link fails (LNK1181).
11. Before calling anything a regression, check that the code is compiled in
    (`#ifdef`, project defines) and enabled (cvar default).
12. User builds (`build.ps1`, then `build_gamma.ps1`) — never unprompted.
13. In-game gate: solo (vanilla behaviour unchanged), host + 1 peer vanilla,
    host + 1 peer GAMMA. Smoke items per batch in §6. One run puts the peer
    400 m or more from the host and watches an NPC fight it: a single-viewer
    regression never crashes, and a peer standing near the host never shows it.
14. Write `NN_<release>.md` (§7) before the next batch starts.

## 6. Per-batch attention list

**B1 — 7.6.** Overlap: `ai_stalker.cpp/.h` (25 of our commits),
`script_game_object3.cpp`, `script_game_object_inventory_owner.cpp`,
`burer_state_attack_tele_inline.h` — upstream's guard
`if (!selected_object || (selected_object && selected_object->getDestroy()))`
arrives verbatim; no edit, just confirm it sits above our `xrr_tele_on_fire_t`
call. New: combat action-switch veto callback, fire gates, per-NPC aim/vision
setters — check which run on mirrors. MT renderer texture eviction +
`clear_resources_on_unload` skip: test a level transition with a peer
(eviction during our load-hold). `_SPAWN_ID(-1)` spawn-graph guard and
`CPatrolPoint::load_from_config` UAF fix — both wanted.
Smoke: combat vs mirrors, burer telekinesis, level change with peer.

**B2 — 7.13.** `pseudo_gigant.cpp` conflict (§4); new cvar lands in
`console_commands.cpp` (24 of ours) and `xrGame.vcxproj`. `ActorInput.cpp`
overlap — our input edits must survive. Smoke: pseudogiant stomp on host and on
a peer (with and without a mirror of the gigant), falling/jumping.

**B3 — 7.22.** `LocatorAPI_defs.cpp` (§4). `GamePersistent.cpp`
(`c602437d6`: `on_loading_screen_dismissed` fix + `resetMouseState` moved into
the load path) against our load-hold / press-any-key / unfocus-pause fixes
(`5ed4072b9`, `6b30f374a`, `9bd968234`). `aaaa_script_fixes_mp.script`
`anomaly_restrictor_update` rework (`08ab22f9b`) against the PR 83
host-authoritative restrictor wrappers — confirm our patch still wraps what it
thinks it wraps. `bullet_check_visual` against our hit relay; `Weapon.cpp`
(14 of ours) reload-start/stop callbacks on mirrors. Smoke: quickload hammering
(the original LocatorAPI race), level change with peer, anomalies/restrictors
on peer, `keypress_on_start 0`.

**B4 — 7.31.** Dynamic PDA tabs (`pda_dynamic_tabs.script`) vs our PDA sync;
"scopes via upgrades" (`inventory_item`/upgrades) — does a peer apply the same
upgrade-derived scopes on its mirror copy? `UIWindow.cpp/.h`. Texture-eviction
race fix. Smoke: PDA with peer, upgraded weapon on both machines.

**B5 — 8.9.** `move_to_slot` activation control changes
`GEG_PLAYER_ITEM2SLOT` producers + a luabind signature (2-arg Lua calls still
read the new bool as false) — audit every sender, ours included, against our
inventory sync. `EntityCondition.cpp/.h` (health-restore boost bind) vs our
condition edits; `Bolt.cpp` (bolts are never saved — our fix must survive);
`UIWindow_script.cpp` `AttachChild` no-adopt export.
Smoke: slot moves on peer, bolts, trade.

**B6 — 8.16 + 8.17.** Highest xrRazom risk.
- NLTP "visibility source of truth" moves state into `CActor` — runs on every
  peer avatar (`CXrrPeerAvatar` is a `CActor`). Our `Actor.cpp` has 18 commits.
  Check the new per-actor state is inert or correct for avatars; the
  `get_actor_ui_luminosity` alias still resolves and nothing of ours calls the
  removed `GetUILuminosity`.
- Crash fixes in `alife_update_manager.cpp` (we hook it), `memory_manager.cpp`
  `remove_links`, `PHMovementControl` — wanted; confirm our hooks untouched.
- `enemy_manager.cpp` — **upstream defect**, present at 9.12 and upstream tip:
  the ctor never initializes `m_hit_redirect_max` / `m_hit_redirect_falloff`
  (a merge moved them into `set_visible_enemy_bias`), yet `evaluate()` reads
  them for every NPC; and `set_visible_enemy_bias` resets them, so a script
  calling `set_hit_redirect` then `set_visible_enemy_bias` loses the redirect.
  Own follow-up commit right after this batch:
  1. move the two inits into the ctor and remove them from
     `set_visible_enemy_bias`;
  2. after the merge, upstream's actor branch in `evaluate()` uses
     `m_visible_enemy_bias_actor` while our `else if (is_player)` branch stays
     hard-coded at 900 — confirm `smart_cast<const CActor*>` resolves for peer
     avatars (it should: `CXrrPeerAvatar` is a `CActor`), and if so delete that
     dead branch and the `is_player` local instead of adding the bias to it.
- `dxml_core.script` fixes (+ 8.17 partial revert) vs `modxml_xrr_options`
  (we work around `insertElementBefore`) and every `xrr_*` dxml injection.
- Font atlas ladder / crisp framelines / main-menu textures vs our
  `ui_main_menu` patch, brand stamp, party HUD fonts. 6 new
  `ui_mm_modded_exes` strings have no UA text (fall back to English) — locale
  follow-up, not a merge blocker.
- Motion-mark scaling, `allow_accel_during_lookout` cvars (`Actor_Movement.cpp`,
  `console_commands.cpp`) vs avatar animation drive.
Smoke: NPC target selection host+peer, main menu + options page, HUD text,
avatar movement/anim, dxml-driven UI across all three locales.

**B7 — 9.12.** One merge; review and batch doc split by topic:
- *MT concurrency* (the MT-side PRs up to `8e0137480`): bullet manager +
  particle system synchronization, CFORM publish-before-async-build, UI caption
  statics race, particle callback cancel — cross-check against
  [`threads-timing.md`](../../engine/threads-timing.md). `on_idle` now holds `seqParallelBeforRenderCS` while
  running `CObjectList::ProcessDestroyQueue`: object destroys, and any xrRazom
  destroy hook, run under that lock.
- *Engine core:* `xr_object_list.cpp`, `IGame_Level.cpp`, `device.cpp`,
  `x_ray.cpp` (splash-window command; ours has 9 commits), `xrParams.h`,
  `GamePersistent.cpp`, `level_script.cpp`.
- *Sound hooks:* script/weather/thunderbolt/rain/ambient/music veto hooks —
  new hook surface; which machine plays what.
- *AI:* `set_movement_hold`; `ai_stalker.cpp/.h` again.
- *Gameplay:* `563b6c6e4` multiplies the mutant-hit `time_to_lock` by
  `Actor()->DamageStaggerTimeFactor` (`base_monster_feel.cpp:137`), but our peer
  relay hand-copies the old formula (`xrr_rpc_npc_hit.cpp:206-208`), so peers
  never get the factor. Own follow-up: one helper (on `CActor` or
  `CBaseMonster`) used by both sites, reading the local actor's factor — mods
  set it per machine. Also `shell_particles` HUD override, new upgrade fields,
  `ShootingObject.cpp`, `inventory_item.cpp`.
- *Tooling/render:* shader bus, renderdoc, frame markers, `jit.profile` backport
  (`302158742` edits `src/3rd party/luajit-2` — `lj_state.c`, `lj_trace.c`:
  the runtime every script runs on, so the GAMMA gate covers it). New TUs this
  release: `shader_bus*.cpp`, `renderdoc_integration.cpp`, `lj_profile.c`,
  `lj_allocprof.c` (§5.2).
- *UI:* find-child export, `CUIPropertiesBox::ShowAt`, combobox render slot,
  `m_pMouseCapturer` removal — our keyboard-capture hunk in `DetachChild` must
  still sit beside `erase_capture_subtree`.
Smoke: full session host+peer vanilla and GAMMA, level changes, combat with
mirrors, mutant hits on a peer, weather/emission sound on peer, save/load.

## 7. Batch document template — `NN_<release>.md`

```
# <release> — merged <date> as <merge sha>
Upstream range: <prev MT target>..<MT target>  (<N> commits)
## Worth using or noting        — new binds/callbacks/cvars/fixes we can or should adopt
                                  (e.g. a lever that replaces one of our workarounds), and
                                  anything that changes an assumption we rely on; one line
                                  each, sha + what it gives us + use now / note for later
## What upstream changed        — by theme, one line per commit group, commit shas
## Overlap files                — each file: result of §5.1
## Conflicts                    — file, resolution, why
## Behaviour touching xrRazom   — callbacks/binds on mirrors/avatars, cvars, script changes
## Upstream defects found       — what, where, how we handled it (never reported by an agent)
## Our follow-up commits        — sha + one line (fixes of upstream defects, adaptations)
## Test gate                    — builds, solo/vanilla/GAMMA results, open issues
```

## 8. After the last batch

- `docs/README.md`: flip this plan's row to `implemented`.
- Say "based on upstream release 2026.9.12" where a reader looks for the base
  (README "Repo layout", `README-modded-exes.md` header).
- Upstream defects collected across batches (known so far: `FS_Path::_set`
  NULL window, `CEnemyManager` uninitialized hit-redirect fields) — the user
  decides whether and how they go upstream.
