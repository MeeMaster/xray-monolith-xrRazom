# The LuaJIT single-state blocker — solution space

Date: 2026-06-28
Scope: study only. No code changes. Companion to
[`engine_multithreading_feasibility.md`](engine_multithreading_feasibility.md),
expanding its §5.1 "the wall." That document established that the per-NPC Lua AI
brain runs through one shared LuaJIT state on the main thread and is the gate to
multicore AI. This document investigates **what can actually be done about it**,
ranks the options by feasibility/ROI for *this* engine, and says plainly which
ones are dead ends and why.

Evidence base: direct source reads of the engine↔Lua boundary in this tree
(C++), plus external precedent research (LuaJIT/Mike Pall, Skynet, Roblox
Parallel Luau, OpenResty, Lua Lanes/effil). Unverified claims flagged.

---

## 0. TL;DR

There is **no cheap way to make one `lua_State` run on many cores** — every
precedent (Skynet, Roblox, OpenResty, Lanes/effil) confirms the same law:
**parallelism comes only from multiple isolated VMs that share no mutable Lua
state and exchange copied messages.** Anomaly's AI is built on the exact opposite
foundation — a single shared `_G` world, NPCs reading and mutating each other's
live squad/coordination state mid-tick, and no clean perception→decision→apply
seam. So the "real" fix (an actor model) is a multi-month rewrite that would
break the entire addon ecosystem and, for a co-op host, threaten determinism.

The **practical** path is not to parallelize the VM at all. It is, in order:

1. **Shrink the serial Lua cost** (caching, move hot logic to C++/FFI, JIT/GC
   tuning, update jitter). Proven, deterministic, co-op-safe. This is where the
   NPC-heavy ROI actually is.
2. **Parallelize the C++ perception/scoring *around* the VM** (Roblox's
   read-parallel / write-serial shape), keeping the Lua decision tick serial but
   shorter. The upstream MT branch already harvested the biggest piece of this
   (parallel Feel/Vision).
3. Treat the isolated-VM actor model as a **documented long-term non-goal** for
   Anomaly, with the reasons recorded so it isn't re-proposed.

Recommendation detail in §7.

---

## 1. The blocker, restated precisely (from this tree)

Confirmed by direct read — the engine side of the boundary:

- **One VM, no lock.** Single `lua_State CScriptStorage::m_virtual_machine`
  ([`script_storage.h:46`](../../src/xrServerEntities/script_storage.h)), one
  `CScriptEngine` via `ai().script_engine()`. There is **no mutex / `lua_lock` /
  critical section** around `lua_pcall` anywhere in the script engine. The only
  thread sync near Lua is the device frame's `mt_csEnter`/`mt_csLeave` gating the
  whole secondary thread.
- **Per-NPC entry is the binder tick.** `CScriptBinder::shedule_Update` →
  `CScriptBinderObjectWrapper::shedule_Update` →
  `::luabind::call_member<void>(this, "update", time_delta)`
  ([`script_binder_object_wrapper.cpp:85`](../../src/xrGame/script_binder_object_wrapper.cpp)),
  dispatching to Anomaly's Lua `motivator_binder:update` → the `xr_logic` scheme
  state machine. Fires roughly every **100–250 ms per online NPC**
  (`CustomMonster` `t_min=100/t_max=250`,
  [`CustomMonster.cpp:868`](../../src/xrGame/CustomMonster.cpp); scheduler interval
  math at [`xrSheduler.cpp:359`](../../src/xrEngine/xrSheduler.cpp)), degrading with
  distance via `shedule_Scale`.
- **GOAP adds more entries.** Script-defined actions re-enter Lua every tick:
  `CScriptActionWrapper::execute` = `::luabind::call_member<void>(this,"execute")`
  ([`script_action_wrapper.cpp:37`](../../src/xrGame/script_action_wrapper.cpp)),
  plus `initialize`/`finalize` on each action transition.
- **Callbacks are many small re-entries.** `CGameObject::m_callbacks`
  (`CALLBACK_MAP` of `CScriptCallbackEx`,
  [`GameObject.h:318`](../../src/xrGame/GameObject.h)) — `eHit`, `eDeath`,
  `eActionType*`, `eSound`, `eOnWeaponFired`, … Each is an independent
  `lua_pcall`; bursty and combat-correlated, ~0 when idle.
- **The GC already crosses threads.** The upstream parallel-GC steps
  `lua_gc(LUA_GCSTEP)` on the render thread during the GPU-busy window
  ([`device.cpp:212`](../../src/xrEngine/device.cpp), via
  [`Level.cpp:1191`](../../src/xrGame/Level.cpp)). It only works because AI Lua does
  not run during that step — it is an *existing* same-VM-from-another-thread
  hazard, managed by timing, not safety.

So per online NPC tick: **many small `lua_pcall`s** (1 binder + GOAP execute +
bursty callbacks + amortized enemy `useful`), all serialized on one VM.

---

## 2. The governing law (why "just thread it" is impossible)

Every precedent converges on one rule, primary-source confirmed:

> A single `lua_State` cannot execute on two cores at once. You get true
> parallelism **only** by running multiple isolated VMs that share **no mutable
> Lua state** and communicate by **copied/serialized messages**.

- **Coroutines are not parallelism.** `lua_newthread` states share one
  `global_State` (GC heap, string interns, `_G`); only one runs at a time
  (lua-users ThreadsTutorial). They give concurrency-of-control (yield/resume),
  never two cores in Lua simultaneously. OpenResty is the production proof:
  one VM per *worker process*, coroutine-per-request, and **no two requests run
  Lua at the same time within a worker**.
- **A global `lua_lock` serializes *and* taxes everything.** Mike Pall
  (lua-l, 2005): the `lua_lock`/`lua_unlock` overhead "may be substantial …
  it's used for almost every C API transition point," and "just starting up Lua
  will cause more than 1100 locks+unlocks." A single lock around the VM means
  one thread executes Lua at a time anyway — you pay the lock cost for **zero**
  parallelism, and you slow the single-thread path. The recommended model is
  one state per OS thread, *not* a locked shared state.
- **LuaJIT is worse than stock Lua here.** The trace compiler and its machine-
  code trace state are additional shared mutable structures; LuaJIT is not
  thread-safe per state even with `lua_lock`. GC is incremental, never
  concurrent/parallel — GC pauses are inherent to the one state and can't be
  threaded away (GC64 changes the address ceiling, not concurrency).

**Consequence:** the only parallelism worth discussing is *multiple* VMs (§5/§6)
or *parallelizing the C++ around the VM* (§4). Locking or coroutining the single
VM (§3) buys nothing.

---

## 3. Dead ends (documented so they aren't re-proposed)

| Option | Why it fails here |
|---|---|
| **Global `lua_lock` mutex around the shared VM** | Serializes all Lua anyway (no parallelism) and adds Pall's per-API-transition lock cost to the single-thread path + GC. Strictly negative. |
| **Coroutines / fibers within one VM** | Concurrency-of-control, not parallelism. One core. Can help *interleave* (e.g. spread a long tick across frames) but adds zero throughput on multicore. |
| **"Just run the binder update on the secondary thread"** | The secondary thread already runs ALife/GC against the same VM by timing, not safety. Running AI Lua there concurrently with the main tick is a direct data race on `_G`, the GC heap, and the trace state — exactly the crash class the upstream MT branch keeps patching around `feel_vision`/visual-memory. |
| **Per-thread VM that still shares Anomaly's `_G`** | Impossible: separate `global_State`s share nothing. "Per-thread VM" *means* a fresh `_G`, no loaded scripts, no `db.storage` — see §5. |

---

## 4. Tier 1 — parallelize *around* the VM (the realistic ceiling that keeps one VM)

This is the **Roblox Parallel Luau model** applied without its actor VMs: keep the
world-mutating script tick **serial**, but move the heavy **read-only** work that
*feeds* it into **parallel C++**, and shorten the serial Lua tick by handing it
precomputed inputs.

**Why it's the right shape:** Roblox solved almost exactly this problem (massive
script-driven object behavior wanting cores) by splitting each frame into a
**parallel read phase** (`task.desynchronize`: raycasts, perception, scoring —
"can't write to the data model") and a **serial write phase**
(`task.synchronize`: commit mutations). Read-parallel / write-serial is the only
safe concurrency that doesn't require isolating state.

**What maps cleanly to X-Ray:**

- **Perception / vision is already C++ and read-mostly.** `Exec_Visibility` →
  `Feel::Vision` raycasts the immutable collision DB. The upstream MT branch
  **already parallelizes Feel/Vision** (per-thread collider vs. the read-only
  `CDB::MODEL`, per the feasibility doc §5.3). That is the biggest single piece
  of this tier, and it exists.
- **Enemy/threat scoring** (`CEnemyManager::useful`) and memory aging are
  read-mostly C++ that could be computed in parallel and cached for the serial
  Lua tick to read. Note the proven win here is *caching* (200 ms result cache,
  [`enemy_manager.cpp:101`](../../src/xrGame/enemy_manager.cpp)) — see Tier 0.

**Why it does NOT give a clean automatic seam (the honest limit):** the engine
does run `memory().update()` (perception) *before* the binder/brain Lua tick —
but the Lua tick then **re-queries live engine and cross-NPC state directly**
rather than consuming a frozen snapshot
([`memory_manager.cpp:132`](../../src/xrGame/memory_manager.cpp):
`agent_manager().member().registered_in_combat(...)`;
[`enemy_manager.cpp:81`](../../src/xrGame/enemy_manager.cpp): relation/position reads
of *other* NPCs). Reads and writes interleave inside one `lua_pcall` tree, and
squad members read+mutate the shared `agent_manager` mid-tick. So to make the
read phase genuinely parallel you must **enforce** the discipline the engine
doesn't today: freeze each NPC's perception/threat inputs into a per-NPC snapshot,
forbid the parallel phase from touching `_G`/other NPCs' live state, and let only
the serial phase mutate shared structures. That enforcement is real work, but it
is **bounded** and **does not touch the VM** — and it is exactly what the upstream
Feel/Vision MT had to do piecemeal (the "wait until feel-vision routine finishes"
guards around object destruction).

**Ceiling:** Tier 1 lifts the *perception* fraction onto other cores; it does
**not** move the serial Lua decision fraction. On a 100-NPC firefight, the Lua
brain remains the serial bottleneck (Amdahl). Expect general-play FPS gains
(largely already in the upstream MT branch) and only modest relief in the
Lua-bound crowded case. Which is why Tier 0 matters more for the actual complaint.

---

## 5. Tier 0 — shrink the serial cost (highest ROI, no parallelism, co-op-safe)

The NPC-heavy choke is a *serial Lua volume* problem. The cheapest, safest, most
deterministic wins attack that volume directly — no threads, no races, no desync
risk. The upstream changelog already proves the leverage.

1. **Cache repeated script-call results.** The single biggest NPC-combat win in
   the upstream history is `CEnemyManager::useful` **caching its Lua predicate**
   (up to **100 % in GAMMA firefights**), with per-entity jitter to spread
   re-evaluation across frames
   ([`enemy_manager.cpp:101`](../../src/xrGame/enemy_manager.cpp)). The same pattern
   generalizes: any per-tick Lua call whose result changes slowly
   (`xr_combat_ignore`, relation checks, smart-terrain queries) is a caching
   candidate.
2. **Move hot leaf logic to C++ / FFI.** LuaJIT's own docs: FFI/C access is "on
   par with the code a C compiler would generate" and inlinable into traces,
   ~**20×** faster than pure Lua (~110× vs. interpreter) on hot loops. The
   classic Lua/C API per-call overhead (Pall's transition cost) is precisely what
   moving a hot evaluator into C++ removes. Targets: hot `xr_logic` evaluators
   and any per-tick numeric/geometry work currently in Lua.
3. **Reduce call frequency / jitter updates.** Spread NPC re-evaluation across
   frames (the engine already does this via `shedule_Scale` and the enemy-cache
   jitter); widen it for distant/low-priority NPCs. Tune the scheduler budget
   (`psShedulerCurrent`, 3–66 ms) for the target hardware.
4. **JIT/GC hygiene.** Keep hot AI paths JIT-compiled (avoid `pcall`/NYI
   constructs that abort traces in inner loops); tune GC step/pause; the
   render-window parallel GC already offloads collection timing. (Caching/GC
   numbers here are sound-but-uncited — validate with Optick, which is already
   integrated.)

**Why Tier 0 first:** it is deterministic (no ordering changes → no peer desync),
needs no engine-threading rebase, and targets the exact fraction Amdahl says
dominates the crowded-map case. This is the work with the best value-per-risk.

---

## 6. Tier 2/3 — isolated VMs (the "real" parallel fix), and why it's largely
infeasible for Anomaly

For completeness, the actual multicore-AI answer the precedents point to — and an
honest account of why Anomaly resists it.

### Tier 2 — offload *pure, stateless* Lua to a throwaway VM pool

Run a small pool of independent `lua_State`s (Lanes/effil model: deep-copy inputs
in, copy result out) for **specific pure computations** lifted out of the main VM
— e.g. a heavy scoring function with no world side effects. Narrow but real.

**Limits:** (a) separate states share nothing — the worker must be handed a
**copy** of every input (Lanes does two state-to-state copies per hand-off;
closures/upvalues copied recursively), so it only pays off when compute ≫ marshal;
(b) almost all of Anomaly's per-NPC logic **reads global world state**
(`db.storage`, smart terrains, squads via `_G`), which is not pure and can't be
cheaply copied. So the set of genuinely-pure, heavy, world-independent Lua
functions is small. Treat as a scalpel for a profiled hotspot, not a strategy.

### Tier 3 — partition AI into isolated actor VMs (Skynet / Roblox model)

The canonical design: one VM per actor (per-NPC or per-squad), no shared mutable
state, a C scheduler dispatching messages across a thread pool (Skynet); or
per-actor VMs with read-parallel/write-serial phases (Roblox). This is the only
thing that puts *Lua AI logic itself* on multiple cores.

**Why it does not fit Anomaly without a rewrite — the concrete blockers from this
tree:**

1. **Shared `_G` world.** Anomaly AI is built on one global namespace —
   `db.storage`, `_G` registries, smart-terrain/`gulag` tables, the project's own
   `_G.*` cross-script convention (`_G.GameLoaded`, `_G.xrr_open_chat`, …).
   Isolated VMs share none of it. Every
   actor would need its own copy or a message protocol for what is today a direct
   global read.
2. **NPCs are not independent during a tick.** Updating NPC A reads **and mutates
   NPC B's live coordination state**: `agent_manager().member()` combat
   registration ([`memory_manager.cpp:132`](../../src/xrGame/memory_manager.cpp)),
   enemy distribution across squad members, corpse registration
   ([`agent_manager.cpp:38`](../../src/xrGame/agent_manager.cpp)). Squad/smart-terrain
   logic on top lives in shared-VM Lua. Actorizing per-NPC would require turning
   all of that cross-NPC coupling into messages with reconciliation.
3. **No gather/decide/apply seam exists yet.** As in §4, the Lua tick interleaves
   reads and writes; an actor model needs a strict phase split first.
4. **Ecosystem blast radius.** Hundreds of addons assume the single shared VM and
   global namespace. Sharding it breaks them wholesale. This violates the
   project's "align with vanilla, don't reinvent" and "don't break the baseline"
   constraints at the largest possible scale.
5. **Determinism / co-op.** For an xrRazom host (authoritative for peer state),
   message-ordering nondeterminism across actor VMs is a desync source on top of
   the engine risk (feasibility doc §9). Roblox can tolerate "deterministic
   enough"; an authoritative co-op host cannot as easily.

**Verdict:** Tier 3 is the textbook answer and the wrong tool for *this* codebase.
Record it as a known long-term non-goal, not a roadmap item — consistent with the
project's "fix critical, defer non-critical to a planned stage" rule.

---

## 7. Recommendation

In priority order, lowest-risk-highest-ROI first:

1. **Do Tier 0.** Profile the NPC-heavy firefight with the integrated Optick,
   find the top serial Lua costs, and attack them with caching + move-to-C++/FFI +
   update jitter. This is deterministic, co-op-safe, needs no threading rebase,
   and targets the fraction that actually causes the choke. The upstream
   `CEnemyManager::useful` cache (≤100 % in GAMMA) is the template and the proof.
2. **Adopt Tier 1 selectively, cvar-gated.** If chasing FPS headroom, take the
   upstream MT branch's **render-side + Feel/Vision** parallelism, each behind a
   cvar so it can be disabled in co-op sessions. Do **not** parallelize the Lua
   decision tick or cross-NPC `agent_manager` state. If pushing Tier 1 further
   in-house, the work is "enforce a frozen per-NPC perception snapshot + a strict
   parallel-read / serial-write phase split" — bounded, and it never touches the
   VM.
3. **Do not pursue Tier 2 except as a scalpel** for a specific profiled, pure,
   world-independent Lua hotspot (rare).
4. **Do not pursue Tier 3.** Document it (this section) as infeasible-for-Anomaly
   with the §6 reasons so it isn't re-litigated.

**One-line answer to "can we fix the LuaJIT blocker?":** You can't make the one VM
parallel — nobody can, cheaply. You *can* make the serial tick much cheaper
(Tier 0) and move the work *around* it onto other cores (Tier 1). The crowded-map
choke is best fought with Tier 0; true multicore Lua AI would require an actor
rewrite that Anomaly's shared-`_G`, cross-NPC-coupled, addon-driven design makes
prohibitive — especially for a deterministic co-op host.

---

## Appendix A — key file anchors

| Area | Anchor |
|---|---|
| Single VM, no lock | [`script_storage.h:46`](../../src/xrServerEntities/script_storage.h); pcall path [`script_engine.cpp:174`](../../src/xrServerEntities/script_engine.cpp) |
| Binder → Lua per NPC | [`script_binder_object_wrapper.cpp:85`](../../src/xrGame/script_binder_object_wrapper.cpp) (`call_member "update"`); fired from [`script_binder.cpp:201`](../../src/xrGame/script_binder.cpp) |
| NPC tick interval | [`CustomMonster.cpp:868`](../../src/xrGame/CustomMonster.cpp) (`t_min=100/t_max=250`); [`xrSheduler.cpp:359`](../../src/xrEngine/xrSheduler.cpp) |
| GOAP action → Lua | [`script_action_wrapper.cpp:37`](../../src/xrGame/script_action_wrapper.cpp) (`call_member "execute"`) |
| Callback surface | [`GameObject.h:318`](../../src/xrGame/GameObject.h) (`m_callbacks`); fire e.g. [`GameObject.cpp:1314`](../../src/xrGame/GameObject.cpp) |
| Enemy `useful` Lua + cache | [`enemy_manager.cpp:98`](../../src/xrGame/enemy_manager.cpp) (Lua call), [`:101`](../../src/xrGame/enemy_manager.cpp) (200 ms cache) |
| Cross-NPC shared state | [`memory_manager.cpp:132`](../../src/xrGame/memory_manager.cpp) (`registered_in_combat`); [`agent_manager.cpp:38`](../../src/xrGame/agent_manager.cpp) |
| Parallel GC (existing cross-thread VM touch) | [`device.cpp:212`](../../src/xrEngine/device.cpp); [`Level.cpp:1191`](../../src/xrGame/Level.cpp) |

## Appendix B — external sources

- Mike Pall, "Thread Safety in Lua" (lua-l, 2005) — `lua_lock` cost, 1100+ locks
  to start, one-state-per-thread: lua-users.org/lists/lua-l/2005-08/msg00564.html
- Lua threads/states model: lua-users.org/wiki/ThreadsTutorial ·
  sol2.readthedocs.io/en/latest/threading.html
- LuaJIT GC (incremental, not concurrent): wiki.luajit.org/New-Garbage-Collector;
  GC64: blog.openresty.com/en/luajit-gc64-mode/
- LuaJIT FFI/JIT performance (~20× / inlinable C calls): luajit.org/ext_ffi.html
- Skynet (actor model, per-service VM, C scheduler thread pool):
  github.com/cloudwu/skynet · /wiki/LuaAPI
- Roblox Parallel Luau (per-actor VM, read-parallel/write-serial phases):
  create.roblox.com/docs/scripting/multithreading
- OpenResty (per-worker VM, coroutine-per-request = concurrency not parallelism):
  github.com/openresty/lua-nginx-module/wiki/Introduction
- Lua Lanes / effil (multiple states + deep-copy transfer): lualanes.github.io/lanes/
  · github.com/effil/effil

> Note on precision: line numbers captured against this tree on 2026-06-28; a few
> were paraphrased by research agents. Structural claims are verified; re-confirm
> an exact `file:line` before quoting it in a commit.
