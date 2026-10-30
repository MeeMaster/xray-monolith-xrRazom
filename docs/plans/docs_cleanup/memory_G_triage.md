# Package G (triage): memory notes

Phase-1 check of the two triage memory notes under
`C:\Users\riabk\.claude\projects\D--Playground-prison-xray-monolith-xrRazom\memory\`. Read-only here;
phase 3 applies the proposed bodies. Anchors are file + function. Lua under `xrRazom/gamedata/scripts/`,
C++ under `src/xrGame/xrRazom/`.

## 1. `project-gamma-triage-2026-10-09-fixes.md`

### Facts checked

| Memory fact | Check | Verdict |
|---|---|---|
| Five commits 2026-10-09: eddfb1eab, 046ef3015, ca35cbae0, 44d06c8ef, 2802b817a | all in `git log` | confirmed |
| 4 PASS in the 2026-10-13 run; 44d06c8ef overflow not exercised | 10-13 triage "Commit verification" | confirmed; no later record for 44d06c8ef (a log-throttle overflow branch, log-only) |
| Review finding not applied: the take guard misses raw `alife():release` | eddfb1eab's guard is `xrr_release_in_flight(obj_id)` in `net/xrr_item_intent_send.cpp` `xrr_on_actor_item_take`. Ids are marked in flight only by `sync/xrr_entity_release.cpp` `xrr_release_entity` (`s_rel_now.insert`). Lua `alife_release` (`xrr_core.script`) routes to `xrr_release_entity` in a session, but raw `alife():release` (`alife_simulator_script.cpp` `xrr_gated_release` → `CALifeSimulator__release`) only calls `xrr_on_alife_actor_item_release` and marks nothing; `xrr_gated_release` refuses host-owned ids on a peer first, and whether a just-taken item is host-owned was not traced | **still open** (reachability unproven) → `code_issues_to_revalidate.md` |
| CLAUDE.md has no stated exception for the shared mute file | CLAUDE.md "GAMMA mod-issue triage" step 3: "One dedicated patch per mod — never fold several mods into a shared patch file." `xrr_patch_peer_world_init.script` holds rows for several mods; memory `feedback-peer-mutes-share-one-patch` allows it | **still open** — a rule contradiction (contradictions_G_2 M-1); ask the user whether CLAUDE.md gets the exception |
| Progress poll `has_pending` stall is a known gap in `player_sync.md` | `player_sync.md` known gaps: "the report's `has_pending()` gate holds `PEER_PROGRESS` while an equip restore is…" | confirmed, already homed |
| Peer crash: GAMMA ui_inventory context-menu "Use" on a consumed item → nil into `actor_on_item_before_use`; unfixed, guard decision open | no xrRazom guard on `actor_on_item_before_use` (grep of `xrRazom/gamedata/scripts`); the companion `gamedata/scripts/aaaa_script_fixes_mp.script` wraps `itms_manager.actor_on_item_before_use` only on `flags.ret_value`. The GAMMA call site was not re-located (no `actor_on_item_before_use` in the flattened peer's `ui_inventory.script`) | **open, unconfirmed site** → `code_issues_to_revalidate.md` |

### Proposed new body

Delete the note: every item now has a home. Before deleting, phase 3 adds the two code_issues rows below.
If the user wants a memory trace, the replacement body is:

```
---
name: project-gamma-triage-2026-10-09-fixes
description: "2026-10-09 GAMMA triage fixes — shipped; open review findings moved to docs/plans/code_issues_to_revalidate.md"
metadata:
  node_type: memory
  type: project
---
Five fixes (eddfb1eab, 046ef3015, ca35cbae0, 44d06c8ef, 2802b817a) passed in the 2026-10-13 GAMMA run
except 44d06c8ef's overflow branch, which never ran. Open leftovers live in
`docs/plans/code_issues_to_revalidate.md` (take guard vs raw `alife():release`; GAMMA inventory "Use" on
a consumed item). The shared-mute-file exception to CLAUDE.md is a user decision, see
[[feedback-peer-mutes-share-one-patch]].
```

## 2. `project-gamma-session-2026-10-14-triage.md`

### Facts checked

| Memory fact | Check | Verdict |
|---|---|---|
| Stale stage-255 task rebroadcast fixed by `if not self.t then return end` in the host `check_task` wrap | present in `xrr_patch_quests.script` `CGeneralTask.check_task` wrap, after `xrr_with_news_broadcast(_orig_check_task, …)`; commit 6164fd803 | confirmed. Not described in `quest_task_sync.md` "While it runs" → one line for the Q guide (handoff) |
| Bolt lease collision fixed c97bd10a6, verified; mechanism in `item_sync.md` "Bolts" | `item_sync.md` `## Bolts` exists | confirmed |
| Peer `device_pda` at an id the host holds as a jar; `REMOVE` carries no section; in the guide's known gaps | `item_sync.md` known gaps: "`ADD` and `REMOVE` on the avatar do not check the section" | confirmed, homed |
| Mod-spawner mutes 4e40508cb: death_manager's four `try_spawn_*` NOPed in `xrr_patch_client`; rows for ZCP `game_setup.freedom_medic_fix` and TB Safe Zones `add/remove_tiny_cubes` | `xrr_patch_peer_world_init.script` `NOPS` holds `game_setup.freedom_medic_fix`, `tb_coordinate_based_safe_zones.add_tiny_cubes_to_world` / `remove_tiny_cubes_from_world` | confirmed (the death_manager half not re-read) |
| Open: ZCP `bar_medic_remove_stuff` / `darkscape_remove_physics_objects`, same m_data-keyed pattern, not muted | live `game_setup.script` is `G.A.M.M.A. ZCP 1.4 Balanced Spawns` (enabled; 257 and 1.5d disabled): both functions gate on `alife_storage_manager.get_state().duty_medic_fix` / `.darkscape_phys_fix` and `alife():release(se)`; neither is in `NOPS` | **still open** → `gamma/mods/zcp.md` "Open" (or the ZCP row in `SUPPORT_STATUS.md`) |
| "Zaton info oscillation": no wire-level oscillation; user's symptom not clarified | nothing in code to check | **open, user-only** → ask the user; stays in memory until answered or dropped |
| `debug_mode_flag_on` (peer `-dbg`) replicates to the host; harmless when the host also runs `-dbg` | `net/xrr_info_filter.cpp` `kLocalInfoPortions` lacks it | **still open** → `code_issues_to_revalidate.md` (10-13 ledger row). Note: it is *not* harmless for a non-debug host (hardcore achievement, host save) |

### Proposed new body

```
---
name: project-gamma-session-2026-10-14-triage
description: "GAMMA session 2026-10-14 triage — fixes shipped (6164fd803, c97bd10a6, 4e40508cb); one user question left"
metadata:
  node_type: memory
  type: project
---
Fixed: stale stage-255 task rebroadcast (6164fd803), bolt lease collision (c97bd10a6, `docs/guides/item_sync.md`
"Bolts"), mod-spawner mutes (4e40508cb, [[feedback-peer-mutes-share-one-patch]]).
Open items moved: ZCP `bar_medic_remove_stuff` / `darkscape_remove_physics_objects` mutes →
`docs/gamma/mods/zcp.md` "Open"; peer `-dbg` `debug_mode_flag_on` leak →
`docs/plans/code_issues_to_revalidate.md`.
Still only here: the user's "Zaton info oscillation" symptom — no wire-level oscillation in that session's
logs (only vanilla zat_b39 dog-patrol cycle); ask what was seen before investigating.
```

If the user answers the Zaton question as "drop", delete the note instead.

## 3. Rows for `code_issues_to_revalidate.md` (Found by = G)

| Issue | Where | Status | Found by |
|---|---|---|---|
| The take hook's "release in flight" guard sees only xrRazom's own releases: a Lua take callback that calls raw `alife():release` (not `alife_release`) leaves the id unmarked, so the peer still sends ADD after REMOVE | `net/xrr_item_intent_send.cpp` `xrr_on_actor_item_take`; `sync/xrr_entity_release.cpp` `xrr_release_in_flight`; `alife_simulator_script.cpp` `CALifeSimulator__release` | unmarked path confirmed in code; reachability not traced: `xrr_gated_release` first refuses ids `xrr_peer_release_blocked_se` (`sync/xrr_entity_release.cpp`, `host_owns`) calls host-owned, and whether a just-taken item counts was not checked. Review finding from eddfb1eab, never applied. GAMMA's aggregation goes through `alife_release` and passed in-game | G |
| A peer crashed when GAMMA's inventory context-menu "Use" ran on an already consumed item (nil into `actor_on_item_before_use`); guard decision open | GAMMA inventory UI → `itms_manager.actor_on_item_before_use`; companion `gamedata/scripts/aaaa_script_fixes_mp.script` | from a 2026-10-09 log; call site not re-located | G |

## 4. Ask the user

1. CLAUDE.md says one patch per mod, never a shared file; `xrr_patch_peer_world_init.script` is a shared
   mute file by the memory rule. Add the exception to CLAUDE.md?
2. "Zaton info oscillation" — what did you see, or drop it?
