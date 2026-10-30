# Ledger: memory notes touching emission / world-wide state (W1, group G2)

Memory dir: `C:\Users\riabk\.claude\projects\D--Playground-prison-xray-monolith-xrRazom\memory\`.

## 1. `project-peer-emission-managers-first-update.md`

**Facts checked against the tree:**
- "peer m_data has no SurgeManager/PsiStormManager, so both singletons were nil until after the first actor
  update; an hour change in that window made `level_weathers.change_period` index nil" — consistent with
  the code comment above `peer_init_emission_managers` (`xrr_patch_weather.script`) and vanilla
  `surge_manager.script` `main_loop` (1 Hz, returns until `db.actor.afterFirstUpdate`). Confirmed.
- "Fix: `xrr_patch_weather` apply_peer creates + initializes both on `on_game_load`" —
  `RegisterScriptCallback("on_game_load", peer_init_emission_managers)` in `apply_peer`, which calls
  `ensure_initialized` on surge then psi (psi reads `surge_manager.SurgeManager.ini`). Confirmed.
- "Committed a616c65f8 with `tools/xrr_test/tests/peer_emission_managers.lua`" — commit exists
  (`fix(weather): create the emission managers at a peer's world entry`), test file exists. Confirmed.
- "FATAL without fix, 5/5 PASS with it" — test-run claim, not checkable from code.

**Goes to the guide** (`world_sync_overview.md` "World-wide state", via the emission ledger §2): the
mechanism (managers created at world entry, why, the test file name).

**Proposed shrunk note (exact text):**

```
---
name: project-peer-emission-managers-first-update
description: "Peer emission managers created at world entry (a616c65f8, scripted-test verified); open: rejoin path, join mid-emission, GAMMA untested"
metadata:
  node_type: memory
  type: project
  originSessionId: 3751ba35-2466-45d2-862d-6307dd0bc16d
---

Mechanism: `docs/guides/world_sync_overview.md` "World-wide state" (peer side). Trigger was tester
kajus (1.4) crashing on rejoin during a psi storm; `tools/xrr_test/tests/peer_emission_managers.lua`
forces the condition (FATAL without the fix, 5/5 PASS with it).

**Open (untested in-game):** the same-level rejoin path itself, a join during a live emission (same
question as the schedule mirror's gate G5), GAMMA. See [[reference-scripted-ingame-tests]].
```

## 2. `project-time-authority-chokepoint.md` (emission / world-wide parts only)

**Facts checked:** the only emission-related claim is "the GAMMA emission test (one TIME_SYNC per emission
edge)" under *Verified in-game*. Consistent with code: the surge sets the time factor at start and restores
it at end, and `level.set_time_factor` on the host goes through `xrr_on_engine_time_factor_changed`
(`peer_world_actions.md` "The world clock"). An in-game verification claim; nothing to contradict.

**Proposed change:** none to the text. Optionally add to the first paragraph: "Emission edges and the
schedule mirror: `docs/guides/world_sync_overview.md` "World-wide state"." — only once that section exists.

## 3. Contradictions

None. Both notes agree with the code.
