# Multithreading: standing decisions

What the multithreading track has settled, and where each decision is enforced or recorded. How the
MT engine behaves is in [../engine/threads-timing.md](../engine/threads-timing.md); the upstream merge
record is [upstream/00_plan.md](upstream/00_plan.md).

**Co-op runs the MT engine's default threading; no threading switch is clamped in a session.**
GAMMA and Modded Exes ship with the MT defaults, and a player can change them on the Modded Exes
options page. A clamp would make co-op the one configuration nobody else plays. The price is that thread affinity is the safety mechanism:
xrRazom's dispatch pump stays in `CLevel::OnFrame` on the main thread (`xrr_tick`), with
`CMainMenu::OnFrame` (`xrr_menu_tick`) pumping on the main thread in frames no level is framed in. No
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
in their own commits, never mixed with mod patches or gap fixes. Recorded: [CONTRIBUTING.md, Mod
compatibility](../../CONTRIBUTING.md#mod-compatibility) and [Commits](../../CONTRIBUTING.md#commits).

**An engine edit is a co-op hook, a recorded fix or feature, or it is restored to upstream.** Every
engine-side change either sits behind a `bridge/xrr_bridge_core.h` predicate or has a row in
[../engine/upstream-divergence.md](../engine/upstream-divergence.md). A deviation with neither is
restored. Never rewrite an engine file from
a non-MT reference copy; edit it in place. A three-way merge keeps a deletion silently, which is how
two `creationGuard` calls were lost. Checked per batch by [upstream/00_plan.md](upstream/00_plan.md) §5.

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
- The owed engine edits in [../engine/upstream-divergence.md](../engine/upstream-divergence.md#owed).
