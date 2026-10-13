# Upstream contribution candidates (2026-10-12)

Which of our engine edits fix vanilla behaviour and could go to
`themrdemonized/xray-monolith` (`all-in-one-vs2022-wpo-mt`), and which ungated
edits break the "vanilla byte-for-byte" rule in our own tree.

**Method.** Every hunk of `git diff ad9d84166 HEAD -- src ':!src/xrGame/xrRazom'`
(merge-base with upstream MT → `1867cd57f`; 276 files, build files excluded) was
classified as guarded / vanilla-fix / perf / leak / trivial, traced to its commit
for the motivation, and re-checked against upstream head `871e24912`
(fetched 2026-10-12). Merge-conflict resolutions were checked with `--cc`; only
`081ebf453` (FS_Path) and `450270b66` (CustomZone, a regression) carry anything.
About 95% of the delta is guarded co-op code. Rows marked † were re-read
first-hand; the others come from one subagent read of code + commit body.

Submitting anything is the user's decision; nothing here has been sent.

## A. Vanilla fixes upstream still lacks

"Tested": *presumed* = committed, and the commit rule says commits follow an
in-game run — not verified per commit, and that rule has had exceptions.
*no* / *confirm* only where the commit or memory says so.

| # | Fix | Commit | Mechanism | MT race | Self-contained | Tested | Value |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | `ModelPool` `PoolLock` (`Layers/xrRender/ModelPool.cpp`) | `2455735d6` | Spawn-antifreeze prefetch thread (and the scheduler via bloodsucker `predator_start/stop`) runs `Create`/`Delete` while main thread does too; `Pool` / `Registry` / `ModelsToDelete` unguarded → AV in `Pool.find`. Upstream added a Pool lock (`ae249aca5`) and reverted it (`c4e70f846`). Side fix: a failed `Create` no longer leaves `bAllowChildrenDuplicate` false. Known holes U28/U29 remain (`known_defects.md`). | yes | yes | **no — never built/run** | high once tested |
| 2 | `FS_Path::_set` publish-then-leak (`xrCore/LocatorAPI_defs.cpp`) † | `8c21404f6` | `xr_free` nulls `m_Path` before the new string is published; `$level$` rebind on the load worker races texture workers → NULL strconcat crash on save load. | yes | yes | presumed | high |
| 3 | Event-pack overflow on parent destroy (`xrServer_process_event_destroy.cpp` `append_packed`) | `17577c849` | Destroying a parent with hundreds of children overflows the 16 KB `M_EVENT_PACK`; `NET_Packet::w` bound check is `VERIFY`, so Release corrupts the heap. Fix flushes before full. Reachable in SP (large stash). | no | needs extracting from a large co-op commit | presumed | high |
| 4 | `NET_Event::import` rejects mis-framed packs (`NET_Queue.h`, `Level_network_messages.cpp`) | `17577c849` | `r_elapsed()` underflow on a bad pack → copy past buffer. Pairs with #3. | no | same | presumed | medium |
| 5 | Dialog UAF in main-menu holder (`ui/UIDialogWnd.cpp`, `UIDialogHolder.cpp`) | `bae7a52a3` | `~CUIWindow` unregisters only from `CurrentGameUI()`; main menu's `m_dialogsToRender` (and `_new`, not cleared by `CleanInternals`) keep freed Lua windows → `wnd->Update()` UAF in `CDialogHolder::OnFrame`. Upstream fixed the game-UI half (`0220b8515`) only. | no | yes | presumed | high |
| 6 | `DetachChild` releases keyboard capture (`ui/UIWindow.cpp`) | `1b081e0fe` | Only mouse capture was released; keyboard capture propagates up the ancestor chain → next input CTD. Repro in vanilla options: type in an edit box, switch tab. 3 lines. | no | yes | presumed | high |
| 7 | Hardware gamma on another adapter's monitor (`Layers/xrRender/xr_effgamma.cpp`) † | `f4f1c5d87` | `GetContainingOutput` fails on hybrid-GPU laptops; `CHK_DX` is Release no-op → null deref at device create. 3 lines. | no | yes | presumed | high |
| 8 | `FS_file_list::Size()` on a missing folder (`fs_registrator_script.cpp`) † | `0c1fcdb4f` | `file_list_open` returns null `m_p` but the Lua wrapper is non-nil, so `list and list:Size()` can't guard. One line. | no | yes | presumed | medium |
| 9 | Sequencer forward target resolved live (`UIGameTutorial.cpp`, `Xr_input.cpp` `ReceiverBelow`, `Level.cpp`, `level_script.cpp`) | `059b4ab01` | `CUISequencer` caches `CurrentIR()` and forwards through it; a dead receiver (level change, sequencer dismissed under it) → dead vptr call. Removes three upstream band-aids. | no | yes (6 files) | ST only — "MT still owed" | medium |
| 10 | Edit box commits on outside click (`UIDialogHolder.cpp`, `UIWindow.cpp/.h`) | `dcacad3ac` | The commit-on-outside-click branch is in `OnKeyboardAction`, but the mouse action dispatches first and a button consumes it → typed value lost on "Apply". Touches every click; needs upstream review. | no | yes | presumed | medium |
| 11 | Load-end pause with `rsAlwaysActive` (`xrEngine/device.cpp`) | `9bd968234` | The pause is released only by `OnAppActivate`, which never fires with always-active (GAMMA default) → silent rain/radio loops until Esc. Drop the `!xrr_session_active()` half for upstream. | no | after removing the co-op term | presumed | medium |
| 12 | `CCC_Start` refuses while quit is queued (`xrEngine/xr_ioc_cmd.cpp`) † | `bf3e15315` | A click buffered during `net_Stop` hits "Last save" and starts a level behind the quit → CTD in `~CCustomDetector` at `OnAppEnd`. Ungated, reachable without a session. 4 lines. | no | yes | memory says untested — confirm | medium |
| 13 | Enemy-manager hit-redirect init (`enemy_manager.cpp`) † | `8f0b48544` | Upstream's ctor never inits `m_hit_redirect_*`; only the setters write them, and no upstream or vanilla script calls either. Zero-filled `max = 0` passes `m_hit_redirect_max >= 0`, the bonus is 0 (`falloff = 0`), and the vanilla CQB −5 / long-range attacker advantage in the `else` branch is skipped — every NPC loses its retaliation preference. The bias setter also wipes a set redirect. | no | yes | presumed | high |
| 14 | Modular scope index persisted (`Weapon.cpp`, `WeaponMagazined.cpp`, `xrServer_Objects_ALife_Items.*`) | `af1ec8f78` | With `m_modular_attachments`, `m_cur_scope` lived only in the client blob, dropped on offline switch → optic re-rolled at random each online. Bumps `SPAWN_VERSION` to 129 — upstream must accept a save-format change. Co-op wire half is separate. | no | yes (server-entity half) | presumed | medium |
| 15 | Script no-file cache as a set (`script_engine.cpp/.h`) — perf | `b99d05f98` | One-slot cache re-probed the file registry on every alternating nil-global read. Trade-off: a `.script` created mid-session stays unseen until VM unload. | no | separable from that commit | presumed | medium |
| 16 | `UIMotionIcon.cpp` includes `../actor.cpp` | `8f0b48544` | Compiles Actor.cpp's definitions twice; replaced by a forward declaration. | no | yes | presumed | low |
| 17 | Negative stagger factor wraps through `u32` (`base_monster_feel.cpp`, `Actor.h`) | `0fbaa748c` | Script-settable negative `DamageStaggerTimeFactor` → huge `lock_accel_for`. | no | yes | presumed | low |
| 18 | Best-item cache cleared on drop (`ai_stalker_fire.cpp`) | `46937320f` | Upstream `net_Relcase` clears `m_best_item_to_kill` only; `m_best_ammo` / `m_best_found_*` still dangle after a carried item is released. | no | yes | presumed | low-medium |
| 19 | Small null guards | `9a008ec94` `Weapon.cpp:211`; `26d061aac` `Torch.cpp:271`; `97f29d5c8` `ai_trader.cpp:202`; `8385f8992` `xr_time.cpp`; `fefa0a6e8` `map_location.cpp`; `53c875c4c` `poltergeist.cpp`; `5857c05f8` `client_spawn_manager.cpp` (`no_warning` honoured) | Release-mode `VERIFY` replaced by real checks, or a null `net_Find` / `g_pGameLevel`. No known vanilla trigger for most. | no | mostly | presumed | low |
| 20 | R1 LOD lists not cleared on `level_Unload` (`FStaticRender_Loader.cpp`) | `c57a6324c` | DX8 CTD on quit-to-desktop from in-game. | no | yes | presumed | low (legacy R1) |

Gated today but the bug class is vanilla: `CCharacterPhysicsSupport::ForgetActiveWeaponCollision`
from `CEntityAlive::net_Relcase` (`d776bdf93`) — a ragdoll keeps weapon geoms of a
destroyed weapon (physics-thread UAF). Behind `xrr_session_active()`; a vanilla
trigger (script releasing a corpse's weapon) is plausible, not demonstrated.

Not candidates: `crc32` deterministic-across-CPUs (`80fccc934`) — real upstream
behaviour, but vanilla never compares CRCs across machines; the AI defensive
`m_man->data()` guards (`c3cd478b5`, `b5f375471`, `fe7178a2f`, `670d56f59`) —
only a wire-driven mirror reaches the null.

Separately, the U-rows of `docs/mt/upstream/known_defects.md` are upstream
defects we found but did not fix (U28 aside, which is #1); those are reportable
as issues, not patches.

## B. Ungated edits that change single-player — fix in our tree

These violate the CLAUDE.md rule and are independent of the upstream question.

| # | Where | Commit | Effect in solo / host | Fix |
| --- | --- | --- | --- | --- |
| L1 † | `ai/monsters/control_animation_base_update.cpp:117, 131`; `control_animation_base.cpp:209` | `f91c15cdf`, `fafbefdb5`, `9c52e88cc` | Upstream: `if (m_state_attack) return;` and an unconditional `SelectVelocities()`. Ours: attack no longer early-returns when an override animation is set, and `SelectVelocities()` is skipped whenever one is — burer gravi/shield/tele, chimera, controller, bloodsucker sleep, attack-on-run. | Gate the override term on `xrr_mirror_anim`. |
| L2 † | `CustomZone.cpp:429` | `fdddf4c77` via merge `450270b66` | Upstream already has `if (IsEnabled()) PlayIdleParticles();`. Ours adds `\|\| !xrr_zone_state_is_remote()`, always true off-peer, so zones loaded disabled leak idle particles in solo and on the host — the bug the commit set out to fix. | Restore plain `if (IsEnabled())`. |
| L3 | `ai/monsters/poltergeist/poltergeist_telekinesis.cpp:58, 230, 244, 347` | `150863434` | Telekinesis now needs `EnemyMan.get_enemy()`; vanilla targets `Actor()`, so a detection-triggered polter with no registered enemy stops throwing. `:231` already falls back. | Fall back to `Actor()` at the other three sites. |
| L4 | `poltergeist.cpp:171-483`, `controller_psy_hit.cpp:55-100`, `controller.cpp:537` | `3029e05a5` and follow-ups | Small drift: stale `m_last_actor_pos` after `get_actor_ignore()`, post-process threshold changed, alive-actor requirements, psy-hit deactivated from `net_Relcase`. | Review against upstream. |
| L5 | `Actor_Network.cpp:561` | `9e5571a32` | `set_money` only when balance is 0: a Lua-given balance now beats the saved one in solo. | Gate on session. |
| L6 | `Weapon.cpp:1281` `shedule_Scale` † | `e71553f5d` | Any held weapon schedules by owner position, not the weapon's; the comment claims solo is unchanged. Near-zero visible effect. | Owner path only when `xrr_nearest_peer_dist_sq() >= 0`. |
| L7 | `Xr_ini.cpp:335-396, 1356` | `9c5fdf4fe` | Every ini load CRCs the file and inserts into a map, solely for the HELLO config diff. | Gate or make lazy. |
| L8 | `crc32.cpp:79-100` | `80fccc934` | SSE4.2 path dropped on all CPUs; slower CRC, shader cache invalidated once. | Separate deterministic CRC for co-op. |
| L9 | `xrServer_Objects_ALife_Monsters.cpp:132, 150` | `bca999231` | Mutex + map write on every `TranslateName`, no session gate. | Gate on session. |
| L10 | `UIGameSP.cpp`, `attachable_item.cpp/.h`, `console_commands.cpp` | `ddea217ee` | Attachment tuner compiled into Release, hooked on every key press and Render; inert until armed. Upstream keeps it under `#ifdef DEBUG`. | Accept or re-hide. |
| L11 | `ActorAnimation.cpp:43, 570` + relaxed-stance overlays | `9bb4c2e4c`, `f0539eac1` | Deliberately ungated (user decision 2026-07-09): binocular torso slot hardcoded to 13 and the `norm_*_1` overlays apply to the solo player. | Already decided; not upstreamable. |

Minor, no material effect: `IGame_Level.cpp:98-102` duplicate `bReady` guard
(merge artifact, delete); `map_manager.cpp:285-290` guard whose comment claims an
assert that does not exist; the version suffix in `string_table.cpp:91-111`;
`xrr_tag` / `xrr_chat` actions shifting `kLASTACTION`; trailing-whitespace churn in
`CustomMonster.cpp`, `GamePersistent.cpp`, `ShootingObject.cpp`,
`script_game_object2.cpp`.

## Before anything goes upstream

- Every fix carries `xrRazom:` comments and sometimes an `xrr_*` term; each needs a
  clean re-extraction against upstream head, not a cherry-pick.
- #1 must be built and run (with `spawn_antifreeze 1`, burst spawns) first; #9 needs
  an MT run; #12's test status should be confirmed.
- #3/#4 and #14 are buried in large co-op commits and need splitting.
