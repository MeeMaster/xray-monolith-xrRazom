# Ledger: memory notes bearing on package A (peer world actions)

Memory dir: `C:\Users\riabk\.claude\projects\D--Playground-prison-xray-monolith-xrRazom\memory\`.
Notes grepped for use intents, hideout furniture, glowsticks, workshop, time authority, mines, RF
receiver, kick: `project-perk-based-artefacts-investigation.md`, `project-time-authority-chokepoint.md`,
`project-coop-companions.md`, `engine_capture_orig_in_apply_not_file_scope.md`,
`reference-xrrazom-patch-wiring.md`, `memory-index-project-history.md`. None cites the three A
designs by path; the history index and the time note cite `guides/peer_world_actions.md`.

## 1. project-perk-based-artefacts-investigation.md, item 2

Claim: "`WORLD_USE_INTENT` carries `obj_id` as a u32 and `level.object_by_id` truncates it: 65536
aliases the host's actor for any verb handler. The two pba handlers bound the id themselves; the seam
fix is not done."

Checked:
- Wire is `u32` (`xrr_world_send_use_intent` `w.w_u32(obj_id)`, `handle_use_intent` `rd.r_u32()`,
  `net/xrr_rpc_world.cpp`). ✓
- But the Lua sender's binding takes **`u16 obj_id`** (`lua_world_send_use_intent`,
  `net/xrr_net_script.cpp`), and luabind converts with `static_cast<unsigned short>(lua_tonumber(...))`
  (`src/3rd party/luabind/detail/policy.hpp`). So the truncation happens **on the peer, at
  `XrrWorld():SendUseIntent`**: 65536 goes on the wire as 0, and the host's handler receives obj_id 0
  = `AC_ID`, the host's actor. `level.object_by_id` (`u16` overload, `level_script.cpp`) would wrap too,
  but a same-build host never receives > 65535. Effect as the note says; site different.
- pba bound: `creature(id)` refuses `id == AC_ID` and `id >= 65535` (`xrr_patch_pba.script`). ✓
- "Seam fix not done": ✓ — `xrr_use_intent.dispatch` has no id check.
- Constraint for any fix: `xrr_patch_companions.script` sends `ALL = 65535` as a sentinel obj_id, so a
  dispatcher bound must refuse 0 (and anything that wrapped to it on the peer), not 65535.

**Result: MEM1 (partly wrong mechanism).** Rewrite the item as: "`SendUseIntent` takes a u16, so a Lua
obj_id ≥ 65536 wraps (65536 → 0 = the host's actor on the host); `dispatch` has no bound; pba bounds
its own; 65535 is companions' ALL sentinel." It moves to `code_issues_to_revalidate.md` as D-A3
(or stays as a memory open item pointing at the guide).

Other PBA-note items do not bear on this guide (items 1, 3, 4 are package G / N). The verbs
`pba:corpse` / `pba:bleed` are in the guide's table and registered in `xrr_patch_pba.script`
`on_game_start` ✓; commit b01bfdbda exists ✓.

## 2. project-time-authority-chokepoint.md

Claims and checks:
- "How it works is in `guides/peer_world_actions.md` 'The world clock'" ✓ (section exists).
- Verified in-game list (fast travel vanilla + GAMMA, Wait.script book skips on GAMMA, party fade,
  gather radius, GAMMA emission one TIME_SYNC per edge) — in-game status, collected below.
- "Not verified: host-initiated fast travel broadcast, sleep drain rate (TIME_SYNC now at fade
  start), solo smoke run, peer-side slow-mo gate" — status claims, below. Code for the peer slow-mo
  gate exists: `xrr_device_time_factor_blocked` refuses any `time_factor` ≠ 1 while
  `xrr_session_active()` (`net/xrr_time_authority.cpp`; callers in `console_commands.cpp`), on host
  and peer alike.
- "Guide travel is covered only through Fair Fast Travel's `advance_trip_time`" ✓
  (`xrr_patch_fasttravel.script` installs `advance_trip_time_wrapper` + `on_try_fast_travel` only when
  `advance_trip_time` exists). Guide known gaps already says it. ✓
- "The old 'ka_travel is unwrappable' claim has no support in the tree" ✓ (no `ka_travel` in
  `xrRazom/gamedata/scripts`).
- "`lc_extra_transitions` deliberately undesigned" — decision, not checkable in code; keep in memory.
- "`sync/xrr_join_sync.cpp` comment mentions a 'periodic TIME_SYNC'; there is none (event-driven
  only). Comment fix owed." ✓ **Still wrong**: `time_sync()` comment "The periodic TIME_SYNC omits
  it." The only other sender is `xrr_world_send_time_changed`, called from
  `xrr_on_engine_time_advanced` / `xrr_on_engine_time_factor_changed` (`net/xrr_time_authority.cpp`)
  — event-driven. → wrong-comment list (WC1 in `guide_check_A.md`).

## 3. project-coop-companions.md

- "peers forward every order over the `WORLD_USE_INTENT` verb `xrr_comp`" ✓ (`VERB = "xrr_comp"`,
  registered in `xrr_patch_companions.script`). Note: the only verb without a `namespace:` colon,
  against the namespacing rule (`xrr_use_intent.script` / modding_guide §6.2). Cosmetic; a rename is
  a wire change, not worth it. The guide's table lists it correctly.
- Rest belongs to package N.

## 4. engine_capture_orig_in_apply_not_file_scope.md

- Cites `Serious Workshop optimization`'s empty `UIWorkshopCraft:Craft()` stub as the danger for a
  captured `_orig`. `xrr_patch_workshop.script` no longer captures any original (it re-binds the
  button callback and resolves `self[method]` at click), so the workshop is no longer an instance of
  this trap. The note's "Still carrying the file-scope pattern" list does not name the workshop ✓.
  Nothing to change for package A.

## 5. reference-xrrazom-patch-wiring.md

- Only points at the guide's Glowsticks section ("Related"); the guide says the patch applies
  itself from its own `on_game_start` ✓ (`xrr_patch_glowstick.script`). Nothing to change.

## 6. memory-index-project-history.md

- Line "How these work: `docs/guides/item_sync.md`, `docs/guides/peer_world_actions.md`; open items in
  each design's open section." Once the three A designs are deleted, "each design's open section" is
  wrong for this area → repoint to the guide's known gaps (phase 3).

## 7. Contradictions

- **MEM1** — as §1: truncation site is the peer's u16 binding, not `level.object_by_id`. Settled by
  the code.
- **MEM2** — none further; the time note's open comment fix is still owed (WC1).

## 8. In-game status claims to confirm (from memory)

1. Time note "verified": fast travel (vanilla, GAMMA), Wait.script book skips (GAMMA), party
   book-skip fade, gather radius, GAMMA emission. Still true?
2. Time note "not verified": host-initiated fast travel broadcast; sleep drain rate; solo smoke run;
   peer-side slow-mo gate. Any of these run since?
3. PBA note: `pba:bleed` accepted in the 2026-10-02 run; a second peer's refused `pba:corpse` not
   shown. (Package G's question; listed so the batch is complete.)
