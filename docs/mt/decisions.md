# Multithreading: standing decisions

What the multithreading track has settled, and where each decision is enforced or recorded. How the
MT engine behaves is in [../engine/threads-timing.md](../engine/threads-timing.md); the upstream merge
record is [upstream/00_plan.md](upstream/00_plan.md).

**Co-op runs the MT engine's default threading; no threading switch is clamped in a session.**
GAMMA and Modded Exes ship with the MT defaults, and a player can change them on the Modded Exes
options page. A clamp would make co-op the one configuration nobody else plays. The price is that thread affinity is the safety mechanism:
xrRazom's dispatch pump stays in `CActor::UpdateCL` on the main thread (`xrr_tick`, `Actor.cpp`). No
xrRazom code may go into worker-reachable code (`GameThread`, `seqParallel`, `seqFrameMT`) until the
rules in [threads-timing.md](../engine/threads-timing.md#xrrazom-code-on-worker-threads) have been
checked. To bisect a proven hazard, a shipped build can switch only the registered variables in
[the table](../engine/threads-timing.md#threading-console-variables), such as `mt_scheduler 0` or
`mt_calc_bones 0`. The rest of the `g_mt_config` family, including the a-life tick's `mt_alife`, has
no console command outside a `DEBUG` build. A bug report needs both machines'
values. Enforced by absence: nothing under `src/xrGame/xrRazom` reads or writes `g_mt_config`, an
`mt_*` variable or a threading bit of `psDeviceFlags` (`mtSound`, `mtPhysics`, `mtNetwork`,
`mtParticles`).

**Host and peer console variables are not synchronised, and that is accepted.** The HELLO
fingerprint covers the merged `pSettings`, not console variables. The host's AI variables govern the
session. The peer's ballistics variables shape the hit the host applies unclamped (the classes are in
[threads-timing.md](../engine/threads-timing.md#threading-console-variables)). For co-op among
friends that is acceptable. If a damage-fairness complaint ever arrives, the fix is for the host to
broadcast the authority-affecting values at HELLO.

**Upstream is merged release by release, never cherry-picked.** "Based on release X" means every
commit of X is an ancestor of our tree. Merge the same-day MT merge commit, not the release tag: the
tags sit on the single-threaded branch and miss the MT-only commits. Pin the commit by SHA, make one
merge commit per release, and fast-forward `develop-mt` to the tested tip. Target the newest release,
not the cut GAMMA shipped with. Agents never contact upstream. Defects found go into the batch doc and
[upstream/known_defects.md](upstream/known_defects.md). Recorded: [upstream/00_plan.md](upstream/00_plan.md) §1–§3.
A cherry-pick round was planned once (through 2026.8.17) and the user rejected it: several picks
needed upstream prerequisites we did not carry (`92789218e` calls an accessor we lacked,
`48fb2b417` did not apply), and a picked tree cannot say which release it is based on.

**`develop-mt` is the only maintained line; the single-threaded `develop` is frozen.** No commits
and no cherry-picks in either direction. MT-origin failures (races, tick ordering) are ordinary work
in their own commits, never mixed with mod patches or gap fixes. Recorded: `CLAUDE.md`, "GAMMA
mod-issue triage".

**An engine edit is an xrRazom addition or an attributable fix; anything else is restored to
upstream.** Every engine-side change either sits behind an `xrr_engine_bridge.h` predicate or names
the commit that explains it. A deviation with neither is restored. Never rewrite an engine file from
a non-MT reference copy; edit it in place. A three-way merge keeps a deletion silently, which is how
two `creationGuard` calls were lost. Checked per batch by [upstream/00_plan.md](upstream/00_plan.md) §5.

## Engine edits that change single-player

The rule above asks for solo to be byte-for-byte upstream. These edits are not gated and change solo
or the host. Checked against upstream MT `871e24912` (2026.10.11).

**Accepted.** Each stays ungated on purpose:
- **Relaxed stance and binocular torso slot** (`CActor::g_SetAnimation`, `ActorAnimation.cpp`;
  `9bb4c2e4c`, `f0539eac1`, `fa63c5331`): the binocular torso slot is fixed at 13, the relaxed
  `norm_*_1` overlays and the relaxed-safemode torso apply to the solo player. (A strapped active
  weapon also poses as unarmed, but only stalkers, mirrors and avatars set `strapped_mode`.) User
  decision 2026-07-09.
- **Modular scope index on the server entity** (`af1ec8f78`): `CSE_ALifeItemWeapon` carries
  `u8 m_cur_scope`; `STATE_Write` appends it after the grenade byte, `STATE_Read` reads it only for
  spawn version > 128 with bytes left (a Lua-built `utils_stpk` packet ends at the grenade byte).
  `CWeapon::net_Spawn` takes it instead of the random roll, and `sync_cur_scope_to_server` writes the
  client index back (also from `CWeapon::set_cur_scope`, `CWeaponMagazined::Attach`, `DetachScope`).
  In solo a modular optic now survives an offline switch, which used to clear the client data and
  re-roll it (save/load already kept it through `CWeapon::save` / `load`). `SPAWN_VERSION` is 129
  (upstream 128), so every save is stamped 129; pre-129 saves load with one roll. Whether an upstream
  128 exe reads a 129 save is unverified.
- **Deterministic CRC32** (`crc32`, `xrCore/crc32.cpp`; `80fccc934`): the SSE4.2 dispatch is gone
  because that path computes CRC-32C, so results differed across CPUs and the HELLO fingerprint could
  not compare. Costs a slower CRC and one shader-cache rebuild.
- **Name-translation map** (`TranslateName`, `xrServer_Objects_ALife_Monsters.cpp` →
  `xrr_note_name_translation`, `sync/xrr_news_i18n.cpp`; `bca999231`): a lock and a map insert per
  translated name (capped at 8192). Names translate at NPC load, often before a session starts, so
  the map must fill regardless.
- **Attachment tuner in release** (`UIGameSP.cpp`, `attachable_item.cpp`, `console_commands.cpp`
  `dbg_adjust_attachable_item`; `ddea217ee`): hooked on every key press and render, inert until an
  item is picked. Upstream keeps it under `#ifdef DEBUG`.
- **Branding and two key actions**: `CStringTable::Init` appends the xrRazom version to the game
  version and load-screen header; `kXRR_TAG` / `kXRR_CHAT` sit before `kLASTACTION`
  (`xr_level_controller.h`).

**Owed — gate or restore:**

| Edit | Function (file), commit | Solo / host effect | Fix |
| --- | --- | --- | --- |
| L1 | `CControlAnimationBase::update` (`control_animation_base_update.cpp`), `select_animation` (`control_animation_base.cpp`); `f91c15cdf`, `fafbefdb5` | Attack no longer early-returns while an override animation is set, and `SelectVelocities()` is skipped whenever one is: burer gravi/shield/tele, chimera, controller, bloodsucker sleep, attack-on-run | Gate the override term on `xrr_mirror_anim` |
| L2 | `CCustomZone::net_Spawn` (`CustomZone.cpp`); `fdddf4c77` via merge `450270b66` | `\|\| !xrr_zone_state_is_remote()` is always true off-peer, so a zone loaded disabled plays idle particles in solo and on the host. Written on ST, where vanilla had no test; on MT it undoes upstream's `034bcccb9` | Restore plain `if (IsEnabled())` |
| L3 | `CPolterTele::update_schedule`, `tele_raise_objects`, `tele_fire_objects` (`poltergeist_telekinesis.cpp`); `150863434` | Telekinesis needs `EnemyMan.get_enemy()`: a polter with no registered enemy stops throwing, and one with an NPC enemy throws at the NPC instead of the actor. `tele_find_objects` already falls back to `Actor()` | Fall back to `Actor()` at the other three |
| L4 | `CPoltergeist::update_detection` (`poltergeist.cpp`; `3029e05a5`); `CControllerPsyHit::check_start_conditions` (`controller_psy_hit.cpp`), `CController::net_Relcase` (`controller.cpp`; `17f7d3036`) | `m_last_actor_pos` is not refreshed during an ignore window, so the first speed sample after it spans the whole window; the detection post-process threshold changed; psy-hit needs a live actor and deactivates when its target is released | Review against upstream |
| L5 | `CActor::net_Spawn` (`Actor_Network.cpp`); `9e5571a32` | Money is set only when the balance is 0, so a balance Lua gave earlier beats the saved one | Gate on session |
| L6 | `CWeapon::shedule_Scale` (`Weapon.cpp`); `e71553f5d` | Any held weapon schedules by its owner's distance, not its own; near-zero visible effect | Owner path only when `xrr_nearest_peer_dist_sq() >= 0` |
| L7 | `CInifile::record_loaded_file` (`xrCore/Xr_ini.cpp`); `9c5fdf4fe` | Every ini load CRCs the file and inserts into a map, used only by the HELLO config diff | Gate or make lazy |

Minor, no material effect: `IGame_Level::Load` (`xrEngine/IGame_Level.cpp`) tests `bReady` twice
(the sequencer fix `059b4ab01` ported a guard MT already had); delete one.

**True multicore Lua is a non-goal.** One `lua_State` cannot run on two cores. Real parallelism
needs isolated VMs that exchange copied messages, and Anomaly is built the other way:
- one shared `_G` and `db.storage`;
- NPCs that change each other's squad and `agent_manager` state in the middle of a tick;
- no gather/decide/apply split;
- an addon ecosystem that assumes a single VM.

Message order across VMs would also be a source of peer desync on an authoritative host. Under MT
the game VM is entered from the main thread, the `GameThread` worker and the Lua GC task. They never
run at the same time, and no lock separates them: the frame's join does
([threads-timing.md](../engine/threads-timing.md#threads-and-what-runs-where)).

Reopen only if all five hold:
1. Serial cost reduction is exhausted (below), and the NPC-heavy choke is still unacceptable on
   target hardware.
2. A gather/decide/apply split exists and has been proven on the serial engine first.
3. The project accepts breaking addons that touch AI.
4. Co-op determinism across VMs has an answer.
5. Upstream has not already shipped a VM-partitioned AI.

Dead ends, not to be proposed again:
- a global `lua_lock`: it serialises anyway and taxes every API transition;
- coroutines: they give concurrency, not parallelism;
- a per-thread VM that "shares" `_G`: separate `global_State`s share nothing;
- AI Lua on a second thread at the same time as the main Lua tick;
- per-NPC or per-squad actor VMs.

The one narrow tool left is a throwaway worker-VM pool for one profiled, pure, world-independent
function. Each use needs its own spike with the profile attached.

**When NPC-heavy cost is the complaint, shrink the serial Lua cost before adding threads.** Profile
with the Optick `ProfiledDX11` configuration. Then cache slowly-changing Lua predicates and move hot
numeric leaves to C++. The template for a cache is `CEnemyManager::useful` (`enemy_manager.cpp`): a
per-entity TTL with ID jitter, and a console variable (`g_enemy_manager_useful_cache_time`) where `-1`
turns it off. The result is deterministic, so it cannot desync a peer.

Per-thread `CGraphEngine` instances for parallel A* remain an unstarted option. The search is not
reentrant (`a_star_inline.h` throws on recursive use), and `ai_space.cpp` holds one engine. The
GOAP solver shares that engine, so parallel planning would still be bounded by the Lua wall. Worth
it only if a profile shows A* spikes.

## Open, not scheduled

- A debug owner-thread assertion at `XrrRpcDispatcher::dispatch_pending` and `CScriptEngine::lua()`.
  Nothing asserts a cross-thread entry today.
- A session-start log line with both machines' threading and authority-affecting console variables.
- A thread assertion in `ai/xrr_ai_broadcast.cpp`.
- Nameplates and tags reading the avatar's head bone through `LL_GetTransform_safed`, so the read
  cannot tear against `CalculateBonesThread`.
- Raising `scheduler_batch_size` (default 256), if the scheduler log shows batches pinned at the cap.
- Clamping the a-life switch distance during a session. A Lua `alife():set_switch_distance` also
  moves the NPC view range (`CCustomMonster::update_range_fov` uses the online distance as the view
  far plane), and nothing clamps it.
- The owed single-player edits L1–L7 above.
