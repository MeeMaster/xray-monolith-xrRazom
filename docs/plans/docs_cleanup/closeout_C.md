# Close-out: package C (code architecture)

Status: phases 1–4 done (review: (i)). Shared edits below are proposals for the governing session. No user
decision is open.

## (a) Files changed and deleted

Created:
- `docs/guides/code_architecture.md` (new). Sections: the engine boundary (one deliberate non-bridge include);
  `XrrNetManager` (what it owns, its own state, `update()`, `end_session()`, level teardown); what moved off
  the manager (`XrrLink`, `XrrHostTransition`, `XrrWorldEntry`, `XrrPendingJoin`, peer report, net health,
  player-sync state, teleport, proxy, level-transition writers, guards, `xrr_script_register`, facades);
  routing primitives (`XrrReach`); writers beside readers; inbound dispatch (`dispatch_typed` chain); the
  message table (mechanics CLAUDE.md lacks); reflexive-broadcast guards; the item and container module map
  with its shape rules; Decisions that stand; Known gaps. No † sections: the user confirmed every gate asked
  about.
- Ledgers (deleted with the scope doc after phase 4): `docs/plans/docs_cleanup/` `xrr_architecture_direction.md`,
  `xrr_manager_state_of_the_code.md`, `memory_C_adr.md`, `xrr_manager_separation_plan.md`,
  `xrr_manager_cleanup_plan.md`, `xrr_container_sync_split.md`, `xrr_world_items_analysis_2026-09-14.md`,
  `xrr_step2_netmanager_decoupling.md`, `xrr_step2_decoupling_datapack.md`,
  `xrr_step2_decoupling_grounding_task.md`, `xrr_live_session_385427c39.md`; `contradictions_C.md` (index) +
  `contradictions_C_{1,2,3}.md`; `review_C.md`; this file.

Code comments only: see (g).

Deleted (plain `rm`):
- `docs/designs/architecture/{xrr_architecture_direction, xrr_manager_cleanup_plan, xrr_manager_separation_plan,
  xrr_step2_netmanager_decoupling, xrr_container_sync_split}.md`
- `docs/audits/{xrr_manager_state_of_the_code, xrr_step2_decoupling_datapack, xrr_world_items_analysis_2026-09-14,
  xrr_live_session_385427c39}.md`
- `docs/handoffs/xrr_step2_decoupling_grounding_task.md`

Verdicts after the check: **ADR-001 TRIM → FOLD** (user, 2026-10-30: "not sure the ADR still stands"; Step 1
retired, Step 3 a later investigation; the ADR is deleted, its decisions are in the guide's Decisions, its open
items and the standing F-findings in Known gaps). Separation plan, cleanup plan, step 2, container split: FOLD
(all landed, several in a different shape; the container split's snapshot channel was later removed by
fc4c07578). Manager audit: HISTORY (F1–F5, F9 fixed; F6–F8, F10–F13, F15 partly; F14 standing; all live ones in
Known gaps). Datapack, handoff, world-items audit: HISTORY. 385427c39 session: HISTORY (two live items routed in
(f), one code-issue row in (e)).

## (b) README edits

Remove these rows (sources deleted):
- Open work: `designs/architecture/xrr_architecture_direction.md` (≈28).
- `designs/architecture/`: `xrr_architecture_direction.md` (≈43), `xrr_container_sync_split.md` (≈44),
  `xrr_manager_cleanup_plan.md` (≈46), `xrr_manager_separation_plan.md` (≈47), `xrr_step2_netmanager_decoupling.md`
  (≈50).
- `audits/`: `xrr_live_session_385427c39.md` (≈79), `xrr_manager_state_of_the_code.md` (≈80),
  `xrr_step2_decoupling_datapack.md` (≈81), `xrr_world_items_analysis_2026-09-14.md` (≈82).
- `handoffs/`: `xrr_step2_decoupling_grounding_task.md` (≈100).

**`xrr_step1_lifecycle_contract.md`** (Open work ≈31, `designs/architecture/` ≈49): the user retired ADR Step 1
("probably highly outdated, retire"). Recommended: delete the design and both rows (it is not package C's file,
so this is the governing session's call). If kept, its `**Parent:** ADR-001 (…xrr_architecture_direction.md)`
header line must go.

Add to `guides/` (alphabetical, before `coop_ui.md`):

`| [code_architecture.md](guides/code_architecture.md) | reference | How xrRazom's own C++ is cut: the engine boundary, what XrrNetManager still is (composition root, session sequencer, routing primitives) and what moved off it (XrrLink, XrrHostTransition, XrrWorldEntry, domain modules), writers beside readers, the inbound dispatch chain, message-table mechanics, the broadcast guards, the item and container module map, decisions and known gaps |`

## (c) Inbound links to deleted sources (outside files C may edit)

| File | Link to | Replace with |
|---|---|---|
| `docs/README.md` | all ten | (b) |
| `docs/designs/architecture/xrr_step1_lifecycle_contract.md` (≈4, ≈148) | ADR-001 parent line; code comment in its sketch | delete with the doc (b), or drop the parent line |
| `docs/designs/architecture/xrr_gns_lane_separation.md` (≈98) | "the god-interface ADR-001's Option B rejects" | "the god-interface [code_architecture.md](../../guides/code_architecture.md#decisions-that-stand) rejects" |
| `docs/archive/xrr_step2_netmanager_shrink.md` (≈6, ≈8), `docs/archive/xrr_step4_msg_table.md` (≈15) | ADR-001; the grounding handoff | archive: the governing session's call (scope open question 1). Both are superseded by the guide |
| `docs/plans/docs_cleanup_scope.md` §2 / §3 / §6 rows | all C sources | the governing session |
| memory | see (d) | — |

`git grep` found no hits in `.claude/`, `tools/` or code (the C++ hits are the comment-only `ADR-001 Step 1`
inside the step-1 doc's code block, not source).

## (d) Memory edits

**`project-architecture-adr.md`** — the ADR is deleted; recommended: **delete the note** and its MEMORY.md line
(`Architecture ADR-001`). Everything it held now lives elsewhere: the decisions and open items are in
`docs/guides/code_architecture.md`, Step 1 is retired, Step 3 is a known-gap line. If the governing session
wants to keep the history pointer, new body; description `"ADR-001 folded into docs/guides/code_architecture.md (2026-10-30); msg table shipped b4a39007f (PR #52)"`:

> ADR-001 (architecture direction) was folded and deleted in the docs cleanup (2026-10-30): its decisions (no
> layering / DI, flat bridge, keep the switches, filing rule, msg table with no value column, hard-cut-over
> migrations) are in `docs/guides/code_architecture.md` "Decisions that stand"; its open items (wire-symmetry
> audit, unsequenced streams, seven stateless senders, reset seams, C++ test seam as a later investigation) are
> in its "Known gaps". Step 1 (lifecycle table) retired by the user. The msg table shipped as b4a39007f (PR #52).
> The wire audit's earlier attempt returned a stub, see [[gotcha-subagent-returned-stub-output]].

MEMORY.md line: `- [Architecture ADR-001](project-architecture-adr.md) — folded into guides/code_architecture.md; Step 1 retired; open items in its Known gaps.` (move it out of "Open work" into the project-history index).

**`project-step1-lifecycle-design.md`** — the user retired Step 1: **delete the note** and its line in
`memory-index-project-history.md` (≈37). (Its one live sentence, the intent-clear drift, is stale: fixed via
`xrr_item_facts_clear` on both paths.)

**`memory-index-project-history.md` (≈35)** — replace "Weak points and the ADR's other open items:
`docs/designs/architecture/xrr_architecture_direction.md#open-items`" with "Weak points and open architecture
items: `docs/guides/code_architecture.md#known-gaps`".

No other memory note cites a C source. `project-wire-shape-refactor-steps-1-2.md` is mirror material, not C's.

## (e) Suspected code defects (rows for `code_issues_to_revalidate.md`)

| Issue | Where | Status | Found by |
|---|---|---|---|
| The peer avatar's death sounds are missing: `CActor::Load` builds `sndDie[0..3]` from `<section>\die0..3`, so `[xrr_avatar]` asks for `sounds\xrr_avatar\die0..3`, which xrRazom does not ship; four `! Can't find sound` per load and a silent death. **User: it should play the actor's** (alias or point the avatar's die sounds at `actor\die*`) | `Actor.cpp` `CActor::Load`; `xrRazom/gamedata/sounds/`, `configs/mod_system_xrr_proxy.ltx` | confirmed in the 2026-10-30 log (4 lines) | C |
| Unreliable streams with no sequence check accept a reordered packet: `PLAYER_STATE`, `VEHICLE_STATE` (queue-age drop only), `HELI_STATE` (receive-time stamps), `ARTIFACT_POS`, `MOUNTED_GUN_STATE`; a late packet can overwrite newer state or land on a recycled id's successor | their cases in `net/xrr_net_rpc.cpp`, `net/xrr_rpc_alife.cpp`, `net/xrr_rpc_player_sync.cpp` and the apply code in `player/xrr_player_sync.cpp`, `sync/xrr_vehicle_sync.cpp`, `sync/xrr_heli_sync.cpp`, `sync/xrr_artifact_sync.cpp`, `sync/xrr_mounted_gun_sync.cpp` (handlers not re-read one by one) | stamp guards found only on the NPC bulk, phys and corpse streams; **user has seen stale state of this kind in play** (which stream not pinned) | C |
| The message-table fingerprint hashes row names in order only, not `jf`: two builds differing only in a row's join-flow flag pass HELLO and drain that message on different sides of the first-update gate | `net/xrr_net_rpc.cpp` `xrr_msg_table_hash` | read in code; needs a `jf`-only change between builds. Low | C |
| The deferred item-props queue `s_pending_props` is cleared by neither `xrr_clear_synced_containers` nor `xrr_item_facts_clear`; an entry outlives `end_session` / a level change up to its 120 s deadline, so a same-section id re-minted in that window takes the previous session's client-only fields | `sync/xrr_container_sync.cpp` `xrr_tick_pending_item_props`; `net/xrr_net_manager.cpp` `reset_session_modules` | read in code; mitigated by the section check. Low | C |
| `xrr_player_sync_send_full` hand-rolls the host → peer reliable send (peer loop + raw `SendMessageToConnection`) instead of `send_rpc_to`: no RPC-out stats, no failure log | `player/xrr_player_sync.cpp` `xrr_player_sync_send_full` | read in code; low | C |
| `XrrHostTransition::save_load_notify_pending` has no caller (its consumer was removed) | `net/xrr_host_transition.h`, `net/xrr_net_level_change.cpp` | grep-confirmed; trivial | C |
| `xrr_world_objects_clear` and `xrr_world_objects_reset_maps` are one body under two names | `sync/xrr_world_objects.cpp` | read; untidy | C |

Refactors owed (not defects, recorded as guide Known gaps only): the seven stateless senders on
`XrrNetManager` (`send_peer_goodwill` → `sync/xrr_relation_sync.cpp`); the save/load bridge entry points out of
`mirror/xrr_mirror_registry.cpp`; `XrrRpcDispatcher::m_mutex` possibly vestigial (settle with a worker-thread
audit of `queue_size` callers before touching it or its comment).

## (f) Stale claims in docs other packages own

| Id | Doc | Stale claim / missing | What the code does | Owner |
|---|---|---|---|---|
| F1 | `CLAUDE.md` "Message protocol → Adding a message" step 3 | "`xrr_net_rpc.cpp` — reader (`dispatch_one` switch case)" | Proposed: "`net/xrr_net_rpc.cpp` or the domain's `net/xrr_rpc_*.cpp` — reader (a case in the `dispatch_typed` chain: pre-gates, six `xrr_dispatch_*_msg`, the residual switch; [code_architecture.md](docs/guides/code_architecture.md#inbound-dispatch))" | user |
| F2 | `CLAUDE.md` "xrRazom C++ layout" core/ anchor | "`xrr_engine_bridge.h` (the *only* header engine files include)" | `xrEngine/x_ray.cpp` also includes `net/xrr_net_init.h` (decl-only `xrr_net_global_init` / `_shutdown`, commented). Proposed: "(the only xrRazom header engine files include, bar `net/xrr_net_init.h` in `x_ray.cpp`)" — or leave as is; one line | user |
| F3 | `CLAUDE.md` "xrRazom C++ layout" | could link the new guide | Proposed one line under the section: "Why the code is cut this way, and what `XrrNetManager` still owns: `docs/guides/code_architecture.md`." Also add a bullet to "Engine reference docs"? No: it is a guide, not an engine doc | user |
| F4 | `docs/engine/alife-objects-ids.md` (release and destroy) | Missing: `CObjectList::net_Unregister` clears `map_NETID[id]` only if the slot still holds the object, so an id re-issued while the old object's destroy is still queued is not hidden from `net_Find`; a no-op in vanilla | `xrEngine/xr_object_list.cpp` `CObjectList::net_Unregister` | E (closed): structure step |
| F5 | `docs/guides/npc_mirror_sync.md` (mirror weapons) | Missing: an NPC mirror's weapon is never minted locally; only an avatar's machine-local bolt is. The mirror logs "mirror weapon NOT minted … empty-handed until the host's item lands" | `mirror/xrr_mirror_weapon.cpp` `MirrorRegistry::spawn_weapon_entity` | N (closed): structure step |
| F6 | `docs/guides/player_sync.md` known gaps | Missing: the avatar dies silently (no `xrr_avatar\die*` sounds); code-issue row (e) | `Actor.cpp` `CActor::Load` | P (closed): structure step |
| F7 | `docs/guides/session_lifecycle.md` | The save/load bridge entry points living in `mirror/xrr_mirror_registry.cpp` (S noted it too); now also a Known gap in `code_architecture.md`; S may link | — | S (closed) |
| F8 | `docs/designs/architecture/xrr_gns_lane_separation.md` (≈98) | "ADR-001's Option B" | link (c) | governing session |
| F9 | `docs/archive/xrr_step4_msg_table.md` | describes the value-column table design | built without a value column (`net/xrr_msg_table.h`) | archive question |

## (g) Code comments fixed

Comment-only (`git diff` checked; `Weapon.cpp` / `map_manager.cpp` diffs in the tree are package T's).

| File | Site | Was | Now |
|---|---|---|---|
| `net/xrr_net_manager.h` | above `send_peer_goodwill` | "On the manager: reads m_live_sent." | line deleted: it reads only public state (`peer_live_sent()` is public); the move is a Known gap |
| `net/xrr_net_manager.h` | above `send_peer_live_if_settled` | "On the manager: reads m_pending_restore and owns m_live_sent." | "On the manager: it writes m_live_sent, which has no public setter." |
| `net/xrr_rpc_join.cpp` | `XrrWorldEntry::reset`, the closing comment | "Deliberately kept: m_coop_boot_latch …" (the function clears it a few lines up when a rejoin was queued) | "Kept once booted: m_coop_boot_latch …" (matches the header) |
| `Missile.cpp` | above `CMissile::peer_activate_throw` | "Called from XrrNetManager::drain_pending_grenades" | "Called from MirrorRegistry::drain_pending_grenades" |
| `xrEngine/xr_object_list.cpp` | `CObjectList::net_Unregister` | 6 lines naming the gone "adopt-over-released" detector | 3 lines: the re-issued-id reason, a no-op in the baseline engine |
| `net/xrr_net_rpc.cpp` | above `XrrJoinFlowTable` / `xrr_make_join_flow_table` | "Touches no world state, so enqueue() may call it off the main thread. Built at compile time to avoid a thread-safe-init guard on that path." | "Built at compile time, so the per-message lookup needs no static-init guard." (`enqueue` has two callers, both in `pull_inbound_messages`, main thread; review N7) |

Left alone: `sync/xrr_container_sync.h` "kind: 0 = box, 1 = corpse" above `xrr_request_container_contents`
(true for every caller); `XrrRpcDispatcher::m_mutex` / "Guarded by m_mutex" in `net/xrr_net_rpc.h`. The
reviewer found every `enqueue` and `queue_size` caller on the main thread, so the lock looks vestigial, but
removing it is a code change; its comment is not wrong about what it guards. Known gap in the guide.

## (h) User's answers (2026-10-30, two rounds of the asking tool)

- **D4 "no dual-model session flag":** fold → guide decision "Migrations are hard cut-overs".
- **ADR Step 1:** "It's probably highly outdated, retire."
- **ADR Step 3 (C++ test exe):** "Testing seam to potentially investigate later, harness is main at the moment"
  → one "Later investigation" known gap.
- **The seven stateless senders:** "Not sure ADR still stands" → follow-up question → **delete the ADR**
  (recommended option chosen); the senders are a Known gap.
- **Peer world-entry explicit phases:** "The motivation was fixed by holds redesign, can be considered as a way
  for future improvements if can be proved beneficial" → Known gap worded that way.
- **In-game status:** all four ticked — the refusal arms (transition blocked / redirect ×3 / news-scope error),
  dead-peer-avatar loot after the split and the snapshot removal, the split-era loot set, and stale state on the
  unsequenced streams. The first three are tested (no † in the guide). The fourth was phrased as a symptom, so it
  is recorded as "seen in play" (known gap + code-issue row); which stream was not asked.
- **Avatar die sounds:** "Should play actor's" → code-issue row wording.
- Not asked (out of scope for a docs pass): running the wire-symmetry audit; it stays a Known gap.

## (i) Review (phase 4)

`review_C.md`: an independent Opus pass that read the code. It found 8 errors, 4 losses and 12 nits, and
**all 24 are applied** (N12 needed no change: the faction-lifetime rationale is guide text with no code
comment to anchor it). As in earlier packages, most errors came from ledger wording, not from the sources.

**Errors**
- E1: `update()` is not only named steps. The vehicle, mounted-gun replay, pending-restore, PDA and squad
  ticks are called inline. The step list was rewritten, with the steps that take `game_live` separated out.
- E2: the singleton is created lazily by `instance()`; `net/xrr_net_init.cpp` only destroys it.
- E3: only `send_peer_live_if_settled` states its private-state reason in a comment.
- E4: `dispatch_one` sets the receive time and sequence, and logs only a malformed message.
- E5: `WORLD_CREATE` / `WORLD_ROWS` are held only behind an already-held `LOAD_LEVEL`.
- E6: no code converts `XrrSnapKind` to `XrrIntentContKind`. The deferred box send re-types a raw 0 / 1.
- E7: "writer and reader in one file" became "in one domain module". The sibling send TUs and the container
  readers in `net/xrr_rpc_npc_trade.cpp` are named.
- E8: `send_up_or_fanout` excludes no originator. It and `route_any_to_any` are now separate rows.

**Losses restored**
- L1: the decision "Lua facades split by domain owner, never renamed".
- L2: the reasons the three fields stay unreset.
- L3: the named private forwards.
- L4: `is_join_complete` is true solo and on the host.

**Nits**
- N1: `s_pending_props` moved from "Dead code" to the lifecycle gaps, with both of its drops.
- N2: the `ITEM_INTENT` op switch is now its own stage.
- N3: the two relays are separate rows.
- N4: only the `lua_error` rule is commented in `lua_news_scope`. The fatal happens without `XRAY_EXCEPTIONS`.
- N5: the writers example no longer leads with goodwill.
- N6: `xrr_on_alife_save` was added to the save/load bridge list.
- N7: the `m_mutex` gap was sharpened, plus the stale `enqueue` comment fix in (g).
- N8: teardown now says "among other things".
- N9: chronology wording was cut.
- N10: counts were cut where the list follows.
- N11: the msg-table decision was cut to "slot numbers are not kept stable", since CLAUDE.md has the rest.

The reviewer confirmed the four first comment edits as comment-only and true, and every link and anchor, the
item/container file map and the Known-gaps claims against the code.
