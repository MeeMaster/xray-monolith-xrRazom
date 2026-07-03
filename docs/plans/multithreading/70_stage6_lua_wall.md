# Stage 6 — The Lua VM wall: standing record + reopen criteria

Status: NON-GOAL. This file exists so the question is answered once, in
writing, and not re-litigated. Full analysis:
[`../../luajit_blocker_solutions.md`](../../luajit_blocker_solutions.md).

## The standing verdict

True multicore Lua AI requires multiple isolated VMs exchanging copied
messages (the Skynet/Roblox law — luajit doc §2). Anomaly is built on the
exact opposite: one shared `_G` world, cross-NPC mutation mid-tick
(`agent_manager`), no gather/decide/apply seam, and an addon ecosystem
assuming the single VM. For xrRazom, actor-VM message-ordering
nondeterminism is additionally a peer-desync source on an authoritative host.
Dead ends (global `lua_lock`, coroutines, "run the binder on the secondary
thread") are catalogued in luajit doc §3 — do not re-propose them.

## The one narrow tool that stays available (Tier 2 scalpel)

If — and only if — Stage 0/1 profiling surfaces a **pure, heavy,
world-independent** Lua computation (no `db.storage`, no `_G` reads, compute ≫
marshal cost), it may be offloaded to a throwaway worker `lua_State` pool
(Lanes/effil deep-copy model, luajit doc §6 Tier 2). Expectation: such
functions are rare to nonexistent in Anomaly's AI. Any use of this requires
its own spike file with the profiled hotspot attached.

## Reopen criteria — ALL must hold before this becomes a roadmap item

1. Stages 1–4 are exhausted: the serial Lua tick is cache-optimized,
   hot leaves are in C++, perception is parallel — and the choke *still*
   makes the game unacceptable on target hardware.
2. A gather/decide/apply phase split has been built and proven for the serial
   engine first (prerequisite seam — luajit doc §6.3), independent of any VM
   work.
3. The project accepts breaking addon compatibility for AI-touching scripts
   (ecosystem blast radius, luajit doc §6.4) — a product decision, not an
   engineering one.
4. A determinism story exists for co-op: either deterministic message
   scheduling across actor VMs, or a demonstration that VM-partitioned AI
   outputs never reach the wire in an order-sensitive way.
5. Someone has re-checked the ecosystem: if upstream Anomaly/monolith ever
   ships a VM-partitioned AI (nothing indicates this as of 2026-07), adopting
   beats building.

Absent all five, effort spent here is better spent on Stage-1-style serial
reduction — that lesson is bought and paid for by four independent forks
(feasibility §2.3).
