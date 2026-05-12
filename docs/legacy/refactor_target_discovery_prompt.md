# xrRazom Refactor Target Discovery Prompt

A reusable prompt to give a side LLM (e.g. Gemini, GPT-4, Claude) when you want it to scan the
xrRazom codebase for cleanup or migration candidates. Paste the relevant source files after the
prompt, then let it produce a structured report.

---

## How to use

1. Copy the **Prompt** section below verbatim.
2. Append the file(s) you want analysed as code blocks — typically the bloated script plus the
   C++ manager it talks to.
3. Submit. The LLM should return a report organised by the six categories listed in the output
   format.

Useful file combinations to paste:
- `xrr_net_client.script` + `xrr_net_manager.h` + `xrr_net_manager_send.cpp`
- Any `xrr_*.script` that has grown past ~300 lines

---

## Prompt

> You are reviewing source code from **xrRazom**, a co-op multiplayer mod for S.T.A.L.K.E.R. Anomaly 1.5.3.
>
> ### Architecture in one paragraph
>
> xrRazom has two layers:
>
> - **C++ DLL layer** — `xrGame.dll`, built from `src/xrGame/xrRazom/`.  The central class is
>   `XrrNetManager` (singleton).  It owns the GNS (GameNetworkingSockets) transport, the RPC
>   dispatcher (`XrrRpcDispatcher`), the mirror registry (`m_mirror_map: unordered_map<u32,u16>`
>   mapping host entity IDs to local client IDs), and the AI broadcast loop (`XrrAiBroadcast`).
>   All outbound network writes go through `XrrWriter`; all inbound reads through `XrrReader`.
>
> - **Lua script layer** — `xrRazom/gamedata/scripts/xrr_*.script`.  Scripts run under
>   `setfenv` (module-local environment), so any function that C++ needs to call by name must be
>   explicitly exported to `_G`.  The main entry points are callbacks registered via `_G.OnXxx =
>   function(...)` that the C++ dispatcher calls through `xrr_lua_call_safe`.
>
> The two layers communicate in one direction only: **C++ → Lua → C++ is an anti-pattern**.
> If a Lua callback's only real work is to call back into a C++ binding
> (e.g. `obj:set_body_state()`), the round-trip should be eliminated by moving the logic into C++.
>
> ### Six anti-patterns to look for
>
> **1. DLL → Lua → DLL loops**
> C++ calls `xrr_lua_call_safe(L, "SomeLuaFn", …)`, the Lua function receives the arguments and
> its sole work is to call a C++ binding method (`obj:set_body_state()`,
> `SteamGameManager():RegisterMirror(…)`, etc.).  The round-trip adds overhead and violates the
> architecture principle above.  Any Lua function whose body is *only* C++ method calls with no
> Lua-only logic is a candidate to be inlined into C++.
>
> **2. Redundant data structures mirrored in both layers**
> Any Lua table that tracks the same data as a C++ container.  Common example: a `entity_map`
> table in Lua that duplicates `m_mirror_map` in C++.  The Lua copy is updated manually and
> can drift.  Fix: expose a C++ accessor to Lua and delete the Lua copy.
>
> **3. Dead code — functions exported to `_G` but never called**
> Look for `_G.SomeName = function(…)` entries where `SomeName` does not appear in any C++ string
> literal (i.e. never passed to `xrr_lua_call_safe` or `lua_getglobal`).  These are dead exports.
>
> **4. Lua doing work that belongs in C++**
> Any non-trivial bit-twiddling, enum decoding, or state-machine logic in Lua that operates
> exclusively on engine objects (CCustomMonster, CAI_Stalker, etc.) and has no Lua-only dependencies
> (no `game_object`, `level`, or script-only APIs).  These are strong candidates to move to C++.
>
> **5. Overgrown files**
> Scripts beyond ~400 lines or C++ source files beyond ~600 lines that contain clearly separable
> concerns (e.g. one file handling both wire-read dispatch *and* state application logic).
> Propose a split with a suggested file name and a one-line description of each part.
>
> **6. Unsafe sentinel or type conventions**
> - `u64` values crossing the Lua boundary without a `double` wrapper (luabind has no u64
>   converter; values above 2^53 lose precision silently).
> - Use of `Local()` or `Remote()` engine calls inside xrRazom scripts
>   (`xrr_is_mirror_npc(id)` from `xrr_engine_bridge.h` must be used instead).
> - `IsGameTypeSingle()` checks in else-branches (always true in Anomaly; else branches are dead).
>
> ### What must stay in Lua
>
> Do NOT flag the following as refactor candidates — they legitimately belong in Lua:
> - UI wiring (`xrr_ui_*.script`, faction selection, HUD updates)
> - Game-logic orchestration that calls `alife()`, `level`, or Anomaly script APIs
>   (`xr_effects`, `dialogs`, `death_manager`, etc.) — these have no C++ equivalent
> - Callbacks that fan out to multiple Anomaly subsystems in ways that would require pulling the
>   entire Anomaly script API into C++
>
> ### Output format
>
> Return a structured report with these six sections.  For each finding include: function/variable
> name, file and approximate line number, the anti-pattern category, and a one-sentence plain-English
> description of what should change.  If a section has no findings, write "None found."
>
> ```
> ## 1. DLL→Lua→DLL loops
> ## 2. Redundant Lua/C++ data structures
> ## 3. Dead _G exports
> ## 4. Lua logic that belongs in C++
> ## 5. Overgrown file splits
> ## 6. Unsafe sentinel / type conventions
> ```
>
> After the six sections add a short **Priority order** list: rank each finding by estimated
> impact (correctness/performance gain) vs. implementation risk.  Use format:
> `HIGH / MED / LOW — [finding name] — [one-line rationale]`
>
> ---
>
> ### Files to analyse
>
> *(paste file contents here as fenced code blocks)*
