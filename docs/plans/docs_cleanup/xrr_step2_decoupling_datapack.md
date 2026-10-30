# Ledger: docs/audits/xrr_step2_decoupling_datapack.md

Package C, target `docs/guides/code_architecture.md`. Raw census of `XrrNetManager` at `f2aec5090`
(2026-09-01). Paths relative to `src/xrGame/xrRazom/`.

## 1. Verdict

**HISTORY → delete, nothing to fold verbatim.** Every table (§A method census, §B caller counts, §C
member census with line numbers, §K clusters) describes a class that no longer exists in that shape:
`net/xrr_net_manager_send.cpp` (112 of its 198 defs) is gone, the header is 355 lines, ~86 out-of-line
defs remain. The few structural facts still true are already in the step-2 ledger §2 and are re-stated
below with today's numbers.

## 2. Facts to fold (still true, re-measured)

- Engine files outside `xrRazom/` never reach `XrrNetManager` in code (datapack §0 row 7) — still true:
  only comments in `MainMenu.cpp` and `Missile.cpp`. **[CLAUDE.md]** (bridge is the only header engine
  files include).
- `is_host` + `is_session_active` dominate external use (§D: 285 + 123 then; ~415 + ~157 today).
- Passing `XrrNetManager*` / `&` as a parameter is a first-class idiom (§0 row 9: 85 then; ~141 `mgr`
  params in headers today).
- `xrr_net_manager.h` is included only from `.cpp` files (88 today; 71 then).
- Routing primitives are reached from many TUs (§B.2) — the reason they stay public on the class.
- `ready_conns` returns a main-thread static scratch buffer (§B.1) — now stated in its declaration comment
  (`net/xrr_net_manager.h`).

## 3. Decisions worth keeping

- **State the regex when you measure** (§H, also step-2 §9): two countings of the same regrowth differed by
  10 because of pattern blind spots; every prior member count was short by exactly its regex's misses
  (`m_L`, a `STEAM_CALLBACK_MANUAL`-generated member, `static s_instance`). For the guide, at most one line
  under "how to measure the class": enumerate by reading the header, not by regex.

## 4. Open items

None. (§E's "two adapters touch manager data directly" — the guards — is closed: guards left the class.)

## 5. Contradictions

- **C3-17** §C/§E: four public data members (`m_applying_remote_info_portion`,
  `m_applying_remote_achievement`, `m_player_sync`, `m_item_condition_sent`) vs code: none public, all four
  left the class. §B.1: `send_to_host_*` "bypass `m_rpc`, raw `SteamNetworkingSockets()`" vs code:
  `XrrLink::send_to_host` delegates to the dispatcher. §B.2: `route_any_to_any` "0 external" vs 6. History
  only; doc is being deleted.

## 6. Code comments

None.

## 7. Suspected code defects

None.

## 8. Questions for the user

None.
