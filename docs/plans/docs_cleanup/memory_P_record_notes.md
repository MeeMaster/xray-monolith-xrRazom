# Ledger: memory notes feeding "The player's record" (package P, cluster 2)

Package P, cluster 2. Notes in `C:\Users\riabk\.claude\projects\D--Playground-prison-xray-monolith-xrRazom\memory\`.
Facts checked against the tree like the design docs'. Code anchors are file + function.

## 1. Verdicts

| Note | Verdict |
|---|---|
| `project-peer-progress-credit-design.md` | **Keep in memory, cut down.** The proposal is unbuilt and its design doc does not exist (see PR12). Two verified facts go to the guide; the credit gaps go to the guide's known gaps once re-checked. |
| `project-peer-state-freshness-after-1-4.md` | **Keep in memory, unchanged scope.** Its subject is `guides/session_lifecycle.md` (package S, done), not player_sync. One optional pointer line in player_sync. |
| `project-gamma-triage-2026-10-09-fixes.md` (the review-findings line) | **Trim the line.** The rep_rank doc nits become moot when the design is deleted; the `has_pending` stall is a real open item and moves to the guide's known gaps. |

## 2. Facts to fold

### From project-peer-progress-credit-design.md
- Every rank / reputation write funnels through the virtual `CInventoryOwner::SetRank` / `ChangeRank` /
  `SetReputation` / `ChangeReputation` (`InventoryOwner.h` / `InventoryOwner.cpp`), Lua
  `game_statistics.increment_rank` / `increment_reputation` included (luabind
  `CScriptGameObject::ChangeCharacterRank` / `ChangeCharacterReputation`,
  `script_game_object_inventory_owner.cpp`). So the drift measured on the avatar is the general
  chokepoint for engine and script credit alike; nothing per source is needed. Verified. **[missing]**
  (goes under "Rank and reputation the engine grants the avatar are forwarded as drift", or Decisions).
- PDA counters (`game_statistics.actor_statistics`) are pure Lua state; no C++ chokepoint can exist for
  them, only for event anchors and transport (`STAT_INCREMENT`). Verified (the stats blob is collected
  in Lua, `xrr_collect_stats_blob`, `xrr_net_client.script`). **[missing]** (one clause).
- Counter attribution gaps (memory, 2026-08-19, partly re-checked): `stashes_found` is credited to the
  **host** when a stash is cleaned through `xrr_on_stash_cleaned` (`xrr_net_server.script`, still there,
  the line has moved); `arena_battles` reportedly credited to the host (vanilla `dialogs_bar.script`
  increments it in a dialog; not re-checked against xrRazom's arena delegation);
  `killed_companions`, `killed_prisoners`, `enemies_surrendered`, `boxes_smashed` reportedly
  uncredited for a peer (vanilla writers in `xr_motivator`, `xrs_kill_wounded`, `bind_physic_object`;
  not re-traced here). **[missing]** → guide known gaps, marked † "not re-verified", or re-check in
  phase 2 before folding.
- Stale inside the note: `patch_game_statistics_avatar_killer` no longer exists (the avatar-killer
  handling is `patch_motivator_death_dispatch` / `patch_game_relations_avatar_killer`,
  `xrr_patch_common.script`); the "killed_monsters on the hit handler" path is gone (kill counters are
  counted by the peer's own death callbacks off `NPC_DIED`'s killer). So the proposal's "retires …,
  moves killed_monsters off the hit handler, closes the grenade/bleed-out counter gap" is already moot
  in those parts. Drop from memory.
- `entity_alive.cpp:350`, `xrr_net_server.script:361`, `InventoryOwner.cpp:465-506` — line refs; drop.

### From project-peer-state-freshness-after-1-4.md
- 2276b6762 (cross-level reload keeps the peer's own pstor, `own_pstor_kept`,
  `net/xrr_rpc_join.cpp` / `net/xrr_world_entry.h`) and 5c90a9129 (`JOIN_DIFFICULTY` in Phase B,
  `OnJoinDifficulty` fires `on_option_change`): **[in other guide: `session_lifecycle.md` "The peer's
  own pstor"]** for the first; the second not checked here (package S). Nothing for player_sync.
- Open: PeerDb pstor / m_data copies are 0–5 s (pstor) and up to ~10 s (Wearable Devices m_data)
  stale on same-level reload, rejoin and host save; the transition autosave's sidecar is written before
  the peer's flush. `session_lifecycle.md` covers "at a host save the sidecar is at most that stale"
  for m_data; the rejoin/reload half and the design idea stay in memory.
- Open bug (2026-10-30): a save-load DETACH poisons PeerDb (the peer flushes on every `LOAD_LEVEL`, the
  host stores the discarded-timeline delta after its load). Not in any guide. Memory item; belongs to
  `session_lifecycle.md` known gaps when fixed or confirmed (package S's doc — §9 below).
- Optional for player_sync: in "The model" / "The player's record", one pointer: "How fresh PeerDb's
  pstor and m_data copies are at a save or rejoin: session_lifecycle.md". **[missing]**.

### From project-gamma-triage-2026-10-09-fixes.md (review-findings line)
- Money rides `PEER_PROGRESS` (046ef3015, verified PASS 2026-10-13). Folded via
  `peer_rep_rank_persistence.md` ledger.
- "The progress poll's `has_pending` gate stalls rank/rep while the actor is dead": the gate is in
  `xrr_peer_progress_poll` (`sync/xrr_peer_report.cpp`); `XrrPendingRestore::has_pending`
  (`player/xrr_pending_restore.cpp`) stays true while deferred equip frames remain, and
  `try_deferred_equip` returns early while `!actor->g_Alive()`. So a peer that dies (or rejoins dead)
  with an equip still pending sends no `PEER_PROGRESS` until it lives again; drift deltas still apply
  locally, but the host's PeerDb totals do not get the peer's own Lua credit meanwhile. Confirmed from
  code, impact not measured. **[missing]** → guide known gaps.
- "Doc nits in peer_rep_rank_persistence.md ((0x80), wrong function names)": confirmed (see that
  ledger §1); moot once the doc is deleted. Drop.
- The take guard / raw `alife():release` finding, the shared-mute-file CLAUDE.md exception and the
  GAMMA `ui_inventory` "Use" crash are package I / G topics; not checked here.

## 3. Decisions worth keeping

- Future credit work must not re-add per-callback Lua wrappers; the death anchor (`CEntityAlive::Die`
  already has the killer at `xrr_on_entity_die`) plus a Lua query for stat keys is the candidate
  direction. Unbuilt → stays in memory, not the guide.
- The heli kill wrapper must stay: `CHelicopter` is a `CEntity`, never passes `CEntityAlive::Die`
  (same for `CPhysicObject` boxes). Worth a clause in the guide next to `patch_heli_kill_attribution`
  ("the heli lives on the host" is already there; the "never reaches `CEntityAlive::Die`" reason is
  **[missing]**).

## 4. Open items / known gaps

| Item | Code confirms open? | Home |
|---|---|---|
| Peer progress credit design (death anchor + query) unbuilt; doc missing | yes (no doc, no code) | memory |
| Counter gaps: `stashes_found` to host; `arena_battles`?; companions / prisoners / surrendered / boxes uncredited | `stashes_found` yes; rest not re-traced | guide known gaps († not re-verified) |
| `has_pending` stalls `PEER_PROGRESS` while dead with an equip pending | yes | guide known gaps |
| PeerDb pstor/m_data staleness on reload/rejoin/save; DETACH poisons PeerDb | not re-checked here | memory (session_lifecycle subject) |

## 5. Contradictions (prefix PR)

- **PR12 missing design doc.** Memory `project-peer-progress-credit-design.md`: "Design doc
  `docs/plans/xrr_peer_progress_credit.md` (written 2026-08-19, NOT yet agreed or implemented)". Tree:
  no such file, and `git log --all` has no history for that path (it was never committed). Settled: the
  pointer is dead; the proposal exists only in this memory note. **Ask the user** whether it lives on
  disk elsewhere (a worktree or uncommitted scratch) before cutting the note.
- **PR13 stale proposal parts.** Memory: the proposal "retires `patch_game_statistics_avatar_killer`,
  moves killed_monsters off the hit handler (closes the grenade/bleed-out counter gap)". Tree: no
  `patch_game_statistics_avatar_killer`, no hit-handler counter path. Settled: those parts already
  happened another way.

## 6. In-game test status

- Freshness note: 2276b6762 and 5c90a9129 "Verified in-game"; the DETACH bug is from a tester log pair
  ("Dezz"), unfixed.
- Triage note: 046ef3015 money via `PEER_PROGRESS` PASS (2026-10-13).
- Questions for the user (yes/no):
  1. Does `docs/plans/xrr_peer_progress_credit.md` exist anywhere (another checkout or worktree)?
  2. Is the peer-progress-credit proposal still wanted, or should its gaps simply become guide known
     gaps?
  3. Has a peer been seen to keep its rank/reputation after dying shortly after a rejoin (the
     `has_pending` stall)?

## 7. Proposed cut-down memory notes

### project-peer-progress-credit-design.md
```
---
name: project-peer-progress-credit-design
description: "Unbuilt proposal: anchor peer kill credit at CEntityAlive::Die + a Lua stat-key query; the design doc it names was never committed"
metadata:
  node_type: memory
  type: project
---

What exists is in docs/guides/player_sync.md#the-players-record (drift as the rank/rep chokepoint,
counters as Lua state, the known counter gaps).

Open, memory only:
- Proposal (2026-08-19, not agreed): anchor kill credit in C++ at CEntityAlive::Die (the killer is in
  scope at xrr_on_entity_die); classify through a Lua query returning stat keys, read at call time.
  The heli wrapper stays (CHelicopter never reaches CEntityAlive::Die; same for CPhysicObject boxes).
- The design doc docs/plans/xrr_peer_progress_credit.md was never committed; ask before assuming it.
- Open questions it listed: bridge widening vs a sibling function, the Lua-error fallback, deferring
  boxes_smashed / enemies_surrendered.

**Why:** future credit work must not re-add per-callback Lua wrappers.
**How to apply:** if the user approves, write the design first (docs/designs/), then implement.
```

### project-peer-state-freshness-after-1-4.md
Unchanged, apart from adding `docs/guides/player_sync.md#the-players-record` to its Related line only
if phase 2 adds the PeerDb freshness pointer there. Its open items (option 2 design; DETACH poisons
PeerDb) stay in memory; when the DETACH bug is fixed or confirmed, its known-gap line goes to
`session_lifecycle.md`.

### project-gamma-triage-2026-10-09-fixes.md (the "Review findings deliberately NOT applied" sentence)
```
Review findings deliberately NOT applied: the take guard misses raw `alife():release` (mark s_rel_now
inside xrr_on_alife_actor_item_release); CLAUDE.md has no stated exception for the shared mute file.
The progress poll's has_pending stall is a known gap in docs/guides/player_sync.md. The peer crash
itself (GAMMA ui_inventory context-menu "Use" on a consumed item → nil into actor_on_item_before_use)
was left unfixed, guard decision still open.
```
(The rep_rank doc-nits clause is dropped: the doc is deleted.)

## 8. Code findings

(a) Wrong code comments: none new (see `peer_rep_rank_persistence.md` §8a for `xrr_peer_report.cpp`).

(b) Suspected defects:
- `stashes_found` credited to the host in `xrr_on_stash_cleaned` (`xrr_net_server.script`) when the
  stash was cleaned for a peer. Medium (memory claim, function still present; caller context not traced).
- `has_pending` stall (above). Confirmed shape, impact unmeasured; low-medium.

## 9. Stale claims in other docs

- `docs/guides/session_lifecycle.md` (package S, done): no known-gap line for "a save-load DETACH
  poisons PeerDb" (memory, 2026-10-30). Add when confirmed.
- Memory `project-peer-progress-credit-design.md` points at a nonexistent doc (PR12) and at
  `docs/perf/84_pr27_review_findings.md` (exists; not checked).
