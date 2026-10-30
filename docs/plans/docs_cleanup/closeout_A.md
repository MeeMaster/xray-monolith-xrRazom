# Close-out: package A (peer world actions)

Status: phases 1–4 done. Phase-3 shared edits proposed below for the
governing session.

## (a) Files changed and deleted

Changed:
- `docs/guides/peer_world_actions.md` (320 → 477 lines): new sections Using a live monster
  (`PEER_NPC_USE`) and Decisions that stand; Use-intent verbs gains the sender-from-connection rule,
  the `u16` binding, register overwrite, presence, the take/verb ordering trap and the two messages
  that stay as they are; Picking up corrected (workbench-only empty-first, offline-box refusal,
  condition order); Linked stashes gains the stove/harvester offline refusal, `peer_warm_stash` /
  `peer_use_cook`, the unwrapped `UICookStove:Pickup`; Showcases gains `display_pump`; Placed stashes
  gains the backpack, Quick Release and `use_place` deploys; the clock section points at the
  immersive-sleep note; Known gaps rebuilt; the link to the deleted use-intent design removed.
- Code comment: `src/xrGame/xrRazom/sync/xrr_join_sync.cpp` — see (g).

Created (ledger, deleted with the scope doc after phase 4): `docs/plans/docs_cleanup/`
`xrr_peer_use_intent_seam.md`, `xrr_peer_monster_use_seam.md`,
`xrr_peer_workshop_release_forwarding.md`, `memory_A_notes.md`, `guide_check_A.md`,
`contradictions_A.md`, `review_A.md`, this file.

Deleted (plain `rm`): `docs/designs/peer-authority/{xrr_peer_use_intent_seam,
xrr_peer_monster_use_seam, xrr_peer_workshop_release_forwarding}.md`. No TRIM remainder.

**Verdict change:** `xrr_peer_workshop_release_forwarding.md` is SUPERSEDED/ABSORBED → `item_sync.md`
"Container-held writes: the chain window" (package I), not FOLD → this guide: the rev-3 Lua flags were
replaced by the C++ `m_peer_chain_window` (8e6caea53) and the method overrides by button gates
(d90208ada). This guide carries only a pointer. The facts `item_sync.md` lacks are proposed to
package I in (c2).

`xrr_peer_monster_use_seam.md`: status said "design only", but it is built (afa9e3fbd); folded as
built (MU1–MU4).

## (b) README edits

Remove these rows from `designs/peer-authority/` (≈115, 117, 118):
`xrr_peer_monster_use_seam.md`, `xrr_peer_use_intent_seam.md`, `xrr_peer_workshop_release_forwarding.md`.

Change the `peer_world_actions.md` row (≈209) to:

`| [peer_world_actions.md](guides/peer_world_actions.md) | reference | How a peer changes the shared world: use-intent verbs and the verb list, Hideout Furniture (place, pick up, lamps, linked stashes, showcases), placed stashes and backpack deploys, glowsticks, beds, mines, using a live monster (PEER_NPC_USE), the host-owned world clock, the RF receiver, decisions and known gaps |`

## (c) Inbound links to deleted sources (files package A may not edit)

| File | Link to | Replace with |
|---|---|---|
| `docs/gamma/mods/perk_based_artefacts.md` §1, last paragraph ("`docs/designs/peer-authority/xrr_peer_monster_use_seam.md` describes mod 52's copy as the active one — that is inverted.") | monster-use design | "`../../guides/peer_world_actions.md#using-a-live-monster` relays only vanilla's kick in GAMMA for that reason." (package G) |
| `docs/designs/architecture/xrr_script_event_channel.md` ≈183 | use-intent design, "The response path" | `docs/guides/peer_world_actions.md#decisions-that-stand` ("One authority per half") (package M; the doc is being folded) |
| `docs/designs/peer-authority/xrr_container_item_mutate_forward.md` ≈12 | workshop design | `../../guides/item_sync.md#container-held-writes-the-chain-window` (package I; being folded) |
| `docs/designs/peer-authority/xrr_corpse_open_signal.md` ≈137 | use-intent design | `../../guides/peer_world_actions.md#decisions-that-stand` (package I; being folded) |
| `docs/designs/peer-authority/xrr_peer_nearby_stash_reads.md` ≈13–14, ≈120 | workshop + use-intent designs | `item_sync.md#container-held-writes-the-chain-window`, `peer_world_actions.md#linked-stashes` (package I; being folded) |
| `docs/plans/docs_cleanup_scope.md` §2 rows | all three A sources | inventory, governing session's call |

No inbound `#anchor` links into `peer_world_actions.md` existed; every old heading is kept. `git grep`
found no hits in `.claude/` or `tools/`.

### (c2) Proposed additions to `guides/item_sync.md` "Container-held writes: the chain window" (package I)

From `xrr_peer_workshop_release_forwarding.md` §2, all anchored there:
- The forwarded release skips creatures and squads (`alife_release`, `xrr_core.script`: host-owned,
  window open, not a creature and not a squad → `RequestEntityDespawn`; otherwise refused).
- `run_peer_chain` (`xrr_patch_workshop.script`) closes the window in a `pcall`, so an error in the
  chain cannot leave it open; `reset_session_flags` (`net/xrr_net_manager.cpp`) also clears it.
- The re-registration works because `CUIDialogWndEx::AddCallback` replaces the existing callback for
  the same control and event (`ui/UIScriptWnd.cpp`) — or as an engine fact in `engine/ui-dxml-fonts.md`
  (package E).
- On the host and in solo the click runs the plain method (`XrrIsHost()` is true with no session).
- The C++ release gate (`xrr_peer_release_blocked`, `sync/xrr_entity_release.cpp`) sits behind the
  Lua wrapper and is never reached by a forwarded release.
- Host end: `OnEntityDespawnRequest` (`xrr_net_server.script`) refuses 0/65535, a missing entity, a
  creature and a player avatar.
- Decisions: scoped, never global (the default refusal of a host-owned release is load-bearing for
  corpse loot, furniture and mod sweeps); run the mod chain, don't re-implement it (the old peer
  branches lost Keep Crafting Window Opened and hand-copied `local` constants); gate the click, not
  the method (a `zzzzzz_*` mod wrapping the method after us would run outside the window).
- Known gaps: the window is one bool, so a nested chain would close it early; a forwarded release is
  not gone synchronously, so a mod re-reading the item right after sees it.

## (d) Memory edits

**`project-perk-based-artefacts-investigation.md` item 2** (MEM1: wrong truncation site). New text:

> 2. `XrrWorld():SendUseIntent` takes a `u16` obj_id, so a Lua id ≥ 65536 wraps on the peer (65536 →
> 0, the host's actor on the host); `xrr_use_intent.dispatch` has no bound. The two pba handlers bound
> the id themselves; a dispatcher bound must let 65535 through (companions' "all" sentinel). Known gap
> in `docs/guides/peer_world_actions.md`; row in `code_issues_to_revalidate.md`.

**`project-time-authority-chokepoint.md`.** The user confirmed in-game (2026-10-30): host-initiated
fast travel reaching the peer, the sleep drain rate, and slow-mo refused in a session. Drop those from
"Not verified" (only the solo smoke run is left there, unasked); drop "`xrr_join_sync.cpp` comment fix
owed" (fixed, see (g)).

**`memory-index-project-history.md` line 13.** "How these work: `docs/guides/item_sync.md`,
`docs/guides/peer_world_actions.md`; open items in each design's open section." → "…; open items in
each guide's Known gaps." (the A designs are gone; package I's call for item_sync).

## (e) Suspected code defects (rows for `code_issues_to_revalidate.md`)

| Issue | Where | Status | Found by |
|---|---|---|---|
| A peer's `hf:pickup` of a stocked artefact harvester hands the box contents to the host player: `host_pickup` checks only `workshop_stashes`, and the harvester binder's `net_destroy` cleanup moves the box's items to `db.actor`. The stove's box is orphaned with a dangling `stove_stashes` entry instead. Fix direction: empty-first for every linked-box fixture | `xrr_patch_hideout_furniture.script` `host_pickup`; GAMMA `bind_artifact_harvester.script` `cleanup_harvester_stash` | read in code, not run; medium-high | A |
| `xrr_use_intent.dispatch` applies no `obj_id` bound: the peer's `u16` binding wraps a Lua id ≥ 65536 to 0, the host's actor on the host. Any bound must keep 65535 (companions' sentinel) | `xrr_use_intent.script` `dispatch`, `net/xrr_net_script.cpp` `lua_world_send_use_intent` | confirmed in code; handlers bound themselves today; low | A |
| `xrr_handle_peer_npc_use` trusts the payload's sender netid (the dispatch passes no connection), so a peer can name another player's avatar as `who_use`; same shape as `xrr_handle_peer_npc_hit` | `sync/xrr_npc_use.cpp` `xrr_handle_peer_npc_use` | confirmed in code; trust only, low | A |
| The host runs a monster use for a downed or dead avatar: no alive/downed check on the proxy | `sync/xrr_npc_use.cpp` `xrr_handle_peer_npc_use` | read only, not observed; low | A |
| `OnEntityDespawnRequest` releases any non-creature, non-avatar id any peer names, at any time; the chain window is peer-local, so the host cannot tell a windowed forward from another request. `handle_despawn_request` also skips `rd.good()` / an `is_host` check (the Lua side gates) | `xrr_net_server.script` `OnEntityDespawnRequest`, `net/xrr_rpc_world.cpp` `handle_despawn_request` | trust surface, no bug today; low | A |
| Hard-coded English refusals: "Empty the stash before packing it up.", "Empty the workbench stash before packing it up.", "The stove's storage is still syncing — try again." | `xrr_patch_client.script` `actor_on_stash_remove`, `xrr_patch_hideout_furniture.script` `peer_pickup`, `xrr_patch_hf_expansion.script` `peer_use_cook` | confirmed in code; locale | A |

## (f) Stale claims in docs other packages own

| Doc | Stale claim | What the code does | Owner |
|---|---|---|---|
| `gamma/SUPPORT_STATUS.md` "Class-level open items" #3 and the `143- Keep Crafting Window Opened` row | `xrr_patch_workshop` captures its originals at file scope; load order could drop a patch | It captures no original: `gate_button` wraps `InitCallBacks` and resolves `self[method]` at click time (d90208ada); the user confirmed the window stays open on a peer | G |
| `gamma/INVESTIGATION_RESULTS.md` row 143 (REVIEW, who-wraps-whom) | open | moot for the same reason | G |
| `gamma/mods/perk_based_artefacts.md` §1 | cites the deleted monster-use design | see (c) | G |

## (g) Code comments fixed

Checked with `git diff -- <file>` first (no other session's edits). Comment-only.

| File | Function / site | Was | Now | Ledger |
|---|---|---|---|---|
| `src/xrGame/xrRazom/sync/xrr_join_sync.cpp` | `time_sync`, join flag | "The periodic TIME_SYNC omits it." | "The event-driven TIME_SYNC omits it." (there is no periodic sender) | `guide_check_A.md` WC1 |

## (h) User's answers about in-game status

Asked 2026-10-30, one batch. **User: all run in-game.** No † in the guide.
- Hideout Furniture: lamp refuel, piano/radio dialog pickups, stove and harvester stashes (incl. stove
  cook), glowstick drop (`gs:throw` state 0).
- Rat/tushkano kick by a peer; dead-mutant loot and live-stalker talk unchanged; showcase unmount,
  `anomstash:*`, `campfire:place`; `hf:radio_*`.
- Workshop since the click gate: craft from a container, window stays open (Keep Crafting Window
  Opened), upgrade / field repair / melter, F9 after a peer craft.
- Clock: host fast travel reaching the peer, sleep drain rate, slow-mo refused.

Not asked (no conflicting record): the design-§10 "user-verified" list (lamp toggle, lamp pickup,
crate pack-up, `hf:place`, workbench pickup, showcase mount). D-A1 (harvester contents to the host)
was not asked as a test question; it is a code-read finding.

## (i) Dropped, deliberately

- Showcase `+0.15` lift on pinned items (design §10): no site in the xrRazom tree, never observed.
- The harvester's production-tick `alife_create` hazard (design §2): the current Gadgets copy guards it
  with `pcall`.
- "Does any GAMMA workshop mod release an entity it does not own, relying on the refusal?" — unknown,
  untestable from the tree, and the user's workshop runs passed.

## (j) Review

`review_A.md`: 17 findings (1 error, 1 loss, 11 precision, 3 style), all applied. R1 (gso/wpo register
at file scope) and R2 (Quick Release sends before it releases) re-checked in code before applying. R11:
the "sets then clears the tip text" mechanism is dropped; the guide keeps only that vanilla shows no
prompt. Coverage: no decision from the three designs dropped beyond R14 (restored), every open item in
Known gaps or routed here; all links and anchors resolve.

Added from the review to (e):

| Issue | Where | Status | Found by |
|---|---|---|---|
| `gso:corpse_stash`, `wpo:fieldstrip` and `wpo:replace_part` are registered at file scope with no mod check, so a host missing the mod never logs "unknown verb": gso's handler no-ops silently, wpo's runs against vanilla `item_parts` | `xrr_patch_gso.script`, `xrr_patch_wpo.script` (top-level `xrr_use_intent.register`) | confirmed in code; diagnostics only, low | A (review R1) |

The harvester row in (e) also covers the offline-box case: when the box is offline on the host,
`cleanup_harvester_stash` releases it with its contents (lost, not handed over) — review R10.
