# Final Lua→C++ promotion audit — scope & fan-out design (v2, 2026-07-12)

## Goal

For every Lua-implemented piece of xrRazom sync (26 `xrr_patch_*` domains + net
handlers + helpers), answer: **does a working engine (C++) seam exist that would
carry this more robustly, and is promotion justified?** Features whose vanilla
mechanism lives entirely in Lua (disguise-style — no engine representation) are
classified as such and stay put. Secondary finding type, same sweep: coverage
holes in existing Lua hooks (vanilla call paths our monkey-patch doesn't wrap).

Earlier v1 draft (vanilla-wide sync-gap hunt over 414 scripts) is superseded —
motivation clarified: move what's possible from Lua to C++ where a working
engine seam exists.

## Promotion rubric (from feedback_lua_first_lifecycle + this audit)

Promote when one or more holds; otherwise STAY-LUA (Lua-first is the default):
1. **Closed-source surface** — logic worth keeping out of plaintext scripts.
2. **Performance** — per-frame work near ~1 ms or Lua tick budget pressure.
3. **Stability** — logic touched repeatedly across features; build gate wanted.
4. **Reuse** — a C++ subsystem needs the same logic.
5. **Patch fragility** *(this audit's axis)* — the Lua monkey-patch wraps only
   some call paths of a mechanism that funnels through one engine choke point;
   or it races load-order / can be clobbered by mod overrides; or it is a
   DLL→Lua→DLL round-trip (forbidden by project rules).

## Surface (measured)

- `xrRazom/gamedata/scripts` — 42 files: 26 `xrr_patch_*` + infrastructure
  (`xrr_net_client/server`, `xrr_callbacks`, `xrr_binder_player`,
  `xrr_peer_anchors`, `xrr_silent_restore_tasks`, chat/MCM/UI).
- Engine reference for choke-point hunting: `src/xrGame/**` (+ existing seam
  inventory in `docs/plans/xrr_audit_coverage_inventory.md` §6 — ~90 engine
  files already instrumented, `xrr_engine_bridge.h` 1010 lines).
- Vanilla scripts each patch targets: effective version per layer order
  (repo-root `gamedata/scripts` override > `C:\tmp\anomaly_unpacked\scripts\scripts`).

## Waves

- **Wave 0 (done):** coverage inventory — `docs/plans/xrr_audit_coverage_inventory.md`.
- **Wave 1:** 5 Sonnet auditors, read-only, staged 2 sittings.
- **Wave 2:** Fable (inline) verifies PROMOTE verdicts against engine source —
  does the choke point really catch every path, can it be guarded per
  `xrr_engine_bridge` conventions — then ranks the promotion backlog.

| # | Slice | Modules |
|---|-------|---------|
| 1 | World/env | anomalies, weather, effects, teleport, radio, mines, routes, activatables |
| 2 | Quests | quests, quest_drx, quest_spawns, quest_story_dialogs, quest_story_effects, task_guards, xrr_silent_restore_tasks |
| 3 | NPC/social | meet, wounded, companions, disguise, warfare, pda, encyclopedia |
| 4 | Player/economy | inventory, workshop, currency, client, common |
| 5 | Infrastructure | xrr_net_client, xrr_net_server, xrr_callbacks, xrr_binder_player, xrr_peer_anchors (incl. DLL→Lua→DLL round-trip check) |

Batch 1 = slices 1, 2, 5 · Batch 2 = slices 3, 4. Findings accumulate in
`docs/plans/xrr_final_audit_findings.md`; Wave-2 verification after each batch.

## Wave-1 auditor prompt template

```
You are auditing xrRazom, a P2P co-op layer for STALKER Anomaly, for Lua→C++
promotion candidates. xrRazom syncs game state between host and peers; some
sync logic lives in C++ (engine seams via src/xrGame/xrRazom/core/
xrr_engine_bridge.h), some in Lua monkey-patches (xrRazom/gamedata/scripts/
xrr_patch_*.script). The project rule is Lua-first prototyping, promoted to
C++ when justified. Your job: for YOUR MODULES, determine whether a working
engine seam could replace the Lua implementation, and whether it should.

MANDATORY FIRST STEP: read docs/plans/xrr_audit_coverage_inventory.md
end-to-end (architecture facts, existing seams, existing message channels).

YOUR MODULES: {MODULE_LIST} in xrRazom/gamedata/scripts/.

FOR EACH module, work hook-by-hook:
1. Enumerate what it does: every vanilla function it wraps/overrides
   (module.ClassName monkey-patches), every callback it registers, every
   XrrNet()/XrrPlayers()/XrrWorld()... call it makes, every RPC handler.
2. For each hook, identify the underlying mechanism: which vanilla script
   (effective version: repo-root gamedata/scripts override wins over
   C:\tmp\anomaly_unpacked\scripts\scripts) and/or which engine C++ class
   carries the state. Grep src/xrGame for the relevant class/method to find
   whether ONE C++ choke point funnels all call paths of this mechanism.
3. Classify the mechanism:
   - ENGINE-BACKED: a C++ choke point exists (cite file:line). All Lua call
     paths eventually pass through it.
   - LUA-ONLY: the vanilla feature exists purely in scripts (e.g. disguise
     community swap) — no engine representation to hook. Must stay Lua.
   - HYBRID: part of the flow has an engine choke point, part is Lua-only.
4. For ENGINE-BACKED/HYBRID, score promotion criteria: (1) closed-source
   surface (2) performance (3) stability/churn (4) reuse by C++ (5) patch
   fragility — current Lua hook misses call paths, races load order, or
   round-trips DLL→Lua→DLL (C++ fires a Lua callback whose only work is
   calling back into C++ — always report these).
5. While reading, also note COVERAGE HOLES: vanilla call paths that mutate
   the same state but bypass our hook entirely (cite the unwrapped path).

VERDICT per module (or per hook where they differ):
PROMOTE (name the proposed engine seam: class/method to instrument, guarded
by xrr_is_host()/session predicates) | STAY-LUA (name the reason: Lua-only
mechanism, or no criterion fires) | PARTIAL (move X, keep Y).

Do NOT report: performance micro-optimizations, style, vanilla bugs,
already-instrumented seams doing their job, or anything in the inventory's
deliberate-gaps list.

Return structured JSON:
{ modules: [ { module, hooks: [ { hook, mechanism, class: "ENGINE-BACKED|
LUA-ONLY|HYBRID", choke_point: "file:line|none", criteria_fired: [..],
coverage_holes: [..], verdict: "PROMOTE|STAY-LUA|PARTIAL",
proposed_seam: "...", confidence: "high|medium|low", evidence: [file:line] } ] } ] }
When uncertain, report with confidence: low rather than dropping — Wave 2
verifies everything.
```

## Cost model (Max x5)

Wave 1 = 5 Sonnet agents (medium effort), each reading ~6 of our scripts, their
vanilla targets, and grepping engine source. Roughly half the v1 estimate.
Wave 2 inline. Batches let each sitting stay small.
