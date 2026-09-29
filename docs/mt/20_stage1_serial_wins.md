# Stage 1 — Serial-side wins (Tier 0): shrink the Lua/AI cost

Status: not started. Blocked by: Stage 0 (needs the hotspot list).
Risk: low. Co-op safe: yes — deterministic, no ordering changes, no threads.

## Objective

Attack the serial fraction directly — the fraction Amdahl says dominates the
NPC-heavy choke (feasibility §8, luajit doc §5). Upstream proof of leverage:
the `CEnemyManager::useful` Lua-result cache was worth **up to 100 % in GAMMA
firefights** — the single biggest NPC-combat win in the whole upstream
changelog, and it involved zero threads.

Every spike here: measure (Stage-0 harness) → change → measure → keep or revert.

## Spikes, in suggested order

### Spike 1.1 — Generalize the Lua-result cache pattern

Template: `enemy_manager.cpp:101` (200 ms result cache + per-entity jitter to
spread re-evaluation across frames). Verified in this tree, including a
runtime tuning cvar `g_enemy_manager_useful_cache_time` (−1 disables, max
500, default 200 — `console_commands.cpp:2661`). New caches should follow the
same shape: per-entity map, TTL + ID-based jitter, tuning cvar with −1 = off.

Candidates (validate each against the Stage-0 top-10 list before touching):

- `xr_combat_ignore` predicate calls
- relation/goodwill checks re-evaluated per tick
- smart-terrain / gulag suitability queries
- any `xr_logic` scheme evaluator that is hot and slowly-changing

Design rules: cache keyed per entity (+ per target where applicable); TTL with
per-entity jitter (avoid thundering-herd re-evaluation on one frame);
invalidation on the obvious discrete events (death, relation change) where
cheap. Accept bounded staleness — vanilla already runs NPCs at 100–250 ms+
tick intervals, so a ≤200 ms stale predicate is within existing behaviour.

Exit criterion per candidate: measurable reduction in that call's inclusive
time in the choke scenario, no observable AI behaviour regression.

### Spike 1.2 — Promote hot Lua leaves to C++ / FFI

LuaJIT FFI/C calls are ~20× faster than pure-Lua equivalents and inline into
traces (luajit doc §5.2). Targets = Stage-0 top-10 entries that are numeric /
geometry / table-scan work with no world mutation. Two mechanisms, per case:

- **C++ side:** add an exported helper (existing luabind surface), keeping the
  Lua call shape identical so addon-visible behaviour is unchanged.
- **Lua side:** restructure a hot evaluator to be trace-friendly (no `pcall`,
  no NYI constructs in the inner loop).

Respect the project rule: heavy logic belongs in C++; and never create a
DLL→Lua→DLL round-trip while doing it.

### Spike 1.3 — Scheduler tuning & update jitter

- Quantify then tune `psShedulerCurrent` budget (3–66 ms) for the NPC-heavy
  case; document the trade (AI latency vs frame time) rather than silently
  shifting it.
- Widen `shedule_Scale`-driven intervals for distant / non-combat NPCs if
  Stage 0 shows scheduler starvation of *combat* NPCs — i.e. redistribute the
  existing budget toward the NPCs the player actually notices.
- Consider a combat-priority boost: NPCs with an active enemy get interval
  floor priority over idle ones. (Check first whether `shedule_Scale`
  already encodes this adequately — it takes distance into account.)

### Spike 1.4 — Bone-calc SSA culling (serial variant)

Upstream MT branch pairs MT bones with SSA (screen-space area) culling of bone
updates for small/distant models. The culling half is serial-safe and
adoptable without the threading half. Port it standalone, cvar-gated
(visual-quality trade).

### Spike 1.5 — Port upstream's scheduler rework (serial mode)

Discovered in the MT-branch code review
([`80_upstream_mt_architecture_review.md`](80_upstream_mt_architecture_review.md)
§4): upstream rewrote `CSheduler::ProcessStep` — batch collection (default
256, `SchedulerBatchSize` cvar), an adaptive time budget
(`psShedulerTarget` feedback loop), and a k-vs-n heap-reinsertion heuristic.
With `mt_Scheduler` off this improved path still runs serially on the main
thread — it is a pure serial-side win, portable without any threading
scaffold. Overlaps with Spike 1.3 (tuning): port this first, then tune.

### Spike 1.6 — GC / JIT hygiene pass

- Verify hot AI paths stay JIT-compiled (LuaJIT `jit.dump` on the choke
  scenario; look for trace aborts in `xr_logic` / state manager inner loops).
- Tune GC stepmul/pause if Stage 0 shows GC pauses inside the frame.
- Note: claims here are sound-but-uncited (luajit doc §5.4) — this spike is
  exploratory; timebox it.

## Exit review for the stage

Re-run the full Stage-0 scenario. Decision input for Stage 2+: if the choke is
now acceptable, **stop here** — Stages 2–5 exist for FPS headroom, not for the
original complaint. Record the post-Stage-1 Lua-vs-C++ split; it is the new
Amdahl input for deciding whether threading is worth anything.
