# Ledger: memory notes for W1 group G4 (item facts and boxes)

Sources: `project-peer-item-fact-authority.md`, `project-x10-pending-item-props-expiry.md` (in
`C:\Users\riabk\.claude\projects\D--Playground-prison-xray-monolith-xrRazom\memory\`), plus the X10 row of
`docs/mt/upstream/known_defects.md`. Package I proposed edits for the I-scope parts of the first note in
`closeout_I.md` (d); this ledger owns the rest and supersedes I's X10 text where they differ.

## 1. project-peer-item-fact-authority.md

### Facts checked

- Steps 1–4 + the death-eject retirement, committed `fcea9c396` / `040505979`, shipped v1.4: in code
  (`xrr_handle_item_remove`, `xrr_move_item` NoOp-first / `InFlight` / CSE arms, `alife_add_online_child` in
  `alife_trader_abstract.cpp`, reject seam host-only). Mechanism: `docs/guides/item_sync.md` "How a peer applies
  host moves" + W1's `world_sync_objects.md` "Item facts".
- `889c89856`: `xrr_peer_blocks_online` admits corpses (`mirror/xrr_mirror_registry.cpp`: `xrr_host_creature_at`
  → not blocked), `NPC_DIED` carries the resting spot (`xrr_msg_table.h` row comment "+ killer id, resting
  spot"). In code. Home: `world_sync_creatures.md` / `npc_mirror_sync.md` (W2 / N).
- "NPC_DIED drops the queued live-inventory snapshot (`drop_npc_inventory`) — committed, untested": **moot**.
  `drop_npc_inventory` and the NPC inventory snapshot are gone (grep: zero hits); the stale-snapshot race has no
  producer. Drop the bullet.
- Host quit CTD (`CCC_Start::Execute` returns while `KERNEL:quit` is queued, bf3e15315): in code,
  `xrEngine/xr_ioc_cmd.cpp` `CCC_Start::Execute` ("A level started behind a queued quit is never torn down
  before OnAppEnd"). Not in any `docs/engine/` doc. Not an item-fact matter. Gate not recorded as run.
- "m_bOnline keys the verb's states … `XRR_CREATION_PARENT_WAIT_FRAMES`" — the reader's in-flight park is now
  `s_pending_moves` in `sync/xrr_item_facts_peer.cpp`, `MOVE_WAIT_FRAMES` = 120 (3600 for the host actor);
  `XRR_CREATION_PARENT_WAIT_FRAMES` (120) is the host's creation drain wait (`xrr_item_facts_host.cpp`). The note
  names the old file `xrr_world_items.cpp` (gone). In the guides now; drop from memory.
- "Known minor gap: CSE→world writes position/node/gvid but not `o_Angle`": **closed** —
  `apply_item_move` → `apply_placement_to_copy` writes `o_Angle` on an offline copy after every ground move.
- "Dropped by the user: a section on ITEM_MOVE; proto stays 103": the rule is in `item_sync.md` Rules; the proto
  number is history.
- "How to apply: next step is a build + the §7 gates (G1–G13), then commit": stale (shipped).

### Proposed new body (replaces the whole note; keep frontmatter name, update description)

Description: "Peer item-fact authority shipped v1.4 (fcea9c396, 040505979, 889c89856); mechanism in
item_sync + world_sync_objects; open: un-run gates and the quit-CTD gate (bf3e15315)"

> Peer item-fact authority (id-perfect peer: every host fact lands or logs a divergence) shipped in v1.4:
> `fcea9c396`, `040505979`, `889c89856` (corpses online on the peer, `NPC_DIED` resting spot). Mechanism:
> `docs/guides/item_sync.md` ("How a peer applies host moves", Rules) and `docs/guides/world_sync_objects.md`
> ("Item facts").
>
> Open, never run in-game: G12 (host loots a corpse the instant it drops: the move parks in flight and lands);
> the PR 70 review gates — host-pinned item spawns pinned on the peer, an `ITEM_SPAWN` link refusal leaves the
> copy, an ejected item lands at the host's spot. [whatever the user answers in the W1 batch]
>
> Host quit CTD (a click replayed during the quit freeze reaches `OnButton_last_save` → `start` after
> `KERNEL:quit`): fixed bf3e15315, `CCC_Start::Execute` returns while a quit is queued
> (`src/xrEngine/xr_ioc_cmd.cpp`). Gate not run: click during the quit freeze on a GAMMA host, expect a clean
> exit and no second `CLevel::CLevel()`. Evidence: `D:\Anomaly\appdata\logs\xray_riabk_2026-09-23_HOST_quit-ctd-detector-dtor.log`
> + `xray_player_09-23-26_20-07-27.mdmp`.
>
> **Why:** a dropped fact is missed state for the whole session and a ghost id the host recycles ("id-perfect
> match between peer and host").
> **How to apply:** a peer fact handler lands the fact or alarms, never drops it on its own liveness view; no
> detection payloads on facts; no peer-side sweep of ejected items.

The quit-CTD paragraph could instead become an `engine/` fact (package E: the replayed-input mechanism and the
`CCC_Start` guard) with only the gate left in memory. Governing session's call.

## 2. project-x10-pending-item-props-expiry.md and known_defects X10

### Code today

- Queue: `s_pending_props`, `xrr_defer_item_props` / `xrr_tick_pending_item_props` /
  `xrr_merge_pending_item_props` (`sync/xrr_container_sync.cpp`). Default deadline 2000 ms
  (`xrr_container_sync.h`); 120 s through `xrr_defer_child_props` (`HOLDER_ONLINE_PROPS_DEADLINE_MS`, holder
  queued to come online) and the gear restore (`player/xrr_pending_restore.cpp`, the bundle inject). On the peer
  one entry per id, the later deadline kept. Expiry line `![xrRazom] pending item props EXPIRED: id=… sec=…
  cont=… — object never came online, client-only fields lost` only while the CSE still exists and no client
  object is live; a missing CSE drops silently; a different section at the id logs `DROPPED … recycled id`.
- Paths that still queue: ground `ITEM_SPAWN` (`xrr_handle_item_spawn` → `xrr_place_ground_item` →
  `link_existing_copy`, 2 s, **also for a linked copy that is offline** — population (a), unchanged in kind),
  `retarget_parked_spawn`, parented spawns into a live holder (`spawn_item_into_parent`, 2 s), the container
  intents (`sync/xrr_container_intent.cpp`), trade (`sync/xrr_trade_sync.cpp`), send-to-peer
  (`sync/xrr_send_to_peer.cpp`), the host's drop promote (`xrr_handle_player_item_drop`, `net/xrr_rpc_player_sync.cpp`), avatar materialise/promote
  (`sync/xrr_possession.cpp`, host side), gear restore (120 s, population (b)).
- Gone since the X10 row was written: the join-bulk defer (`xrr_item_join.cpp` no longer calls it),
  `drain_deferred_online`, `reconcile_set` (the in-flight-set constraint is void). Built: the state-merge half
  (`xrr_merge_pending_item_props`, from `xrr_apply_item_state`).
- Why expiries became rare: ground items now reach a peer as rows (the cut, creation rows), so the ground
  `ITEM_SPAWN` link arm — the source of 65 of the 116 — runs only for unsaved/redundant ground items and the
  reject re-test.

### Logs (EXPIRED count; role from `peer build:` vs `cut for peer` lines, or the archive file name)

| Log | Date | Role | EXPIRED |
|---|---|---|---|
| `D:\Playground\xrr-logs\2026-10-01_gamma-long-session_peer-ctd\xray_epilepsy.log` | 10-01 | GAMMA peer (X10's source; 116 in normal play per the row, 190 lines in the file) | 190 |
| `…\2026-10-08_mirror-register-before-online_long-session\peer.log` | 10-08 | peer | 298 |
| `…\2026-10-13_epilepsy-15_gamma\xray_epilepsy_PEER_pes.log` | 10-13 | GAMMA peer (tester) | 512 |
| `…\2026-10-19-observe-E\peer_xray_riabk.log` | 10-19 | peer | 590 |
| `…\2026-10-20-stage7b1-A\peer.log`, `…stage7b1-B\peer.log` | 10-20 (the creation-rows stage, `ea90597cf`) | peer | 32, 6 |
| `…\2026-10-21-stage7b2-A`, `7b3-A/B/C`, `2026-10-22-cleanups-A`, `p2-A-snapshot`, `stage7c-A` (`peer.log` each) | 10-21 … 10-22 | peer | 0 each |
| `D:\Games\Anomaly GAMMA Peer\appdata\logs\xray_riabk.log` (cwd `D:\Games\Anomaly GAMMA Peer\bin`) | 10-30 | GAMMA peer | 0 |
| `D:\Games\Anomaly xrRazom Peer\appdata\logs\xray_riabk.log` | 10-30 | vanilla peer (`peer build:` ×3) | 0 |
| `D:\Anomaly\appdata\logs\xray_riabk - Copy (4).log`, `Copy (5).log`, `xray_riabk.log` | 10-21, 10-29, 10-30 | GAMMA **host** (cuts) — the queue is peer-side, so these say nothing | 0 |

The `Copy (N)` files under `D:\Anomaly\appdata\logs` and `D:\Games\Anomaly GAMMA Peer\appdata\logs` are copies of
the same files (equal content, different inodes); `Copy (3)` (10-09, a peer session) has 2 expiries. The archived
`xrr-logs` peer logs carry no `steam init context: cwd=` line; their role is from the folder's file name and the
`peer build:` line.

**Reading:** the guide's "has not fired since creation rows landed" holds for every peer log from stage 7b-2
(2026-10-21) on; the two runs of the creation-rows stage itself still had 38. X10's 116 are from 2026-10-01,
before rows. Not a contradiction in fact, but the code path is still there (population (a) on a rare ground
`ITEM_SPAWN`, population (b) on the gear restore), so "has not fired" is a log observation, not a property.

### Proposed known_defects X10 row (replaces the cell text; line numbers dropped)

> | X10 | `sync/xrr_container_sync.cpp` `xrr_defer_item_props` / `xrr_tick_pending_item_props` (default 2 s;
> 120 s via `xrr_defer_child_props` and `player/xrr_pending_restore.cpp`) | The queue bounds "a client object is
> coming" with a wall clock. Root-caused on the 2026-10-01 GAMMA peer log (116 expiries, none with the item's
> `add_online` inside its wait, so `spawn_antifreeze` is not the cause): (a) a ground `ITEM_SPAWN` linked to a
> copy that is offline on the peer (`link_existing_copy` does not online it); (b) gear-restore entries that never
> become live objects; (c) a holder that went offline or a host destroy first. Since creation rows (stage 7b-2,
> 2026-10-21) ground items ride rows and no peer log shows an expiry; the paths remain. An expiry loses
> `remaining_uses`, the GL round and (for a linked copy) upgrades. Proposed, not built: no clock — apply on the
> tick after the object's `net_Spawn` (`xrr_on_object_net_spawn`), drop at the release seams and teardown. | peer
> | stale uses / GL round / upgrades on a re-onlined copy | session log |

### Proposed memory body (replaces I's proposal in closeout_I (d))

> X10 (pending item props expire, "object never came online"): open, nothing implemented; the user's rule is no
> bigger timeout — key it to an engine event or don't queue. Root cause and proposed design: the X10 row in
> `docs/mt/upstream/known_defects.md`; gap line in `docs/guides/world_sync_objects.md` known gaps. Since creation
> rows (2026-10-21) no peer log shows an expiry, but the ground-link and gear-restore paths still queue.
> `reconcile_set` and the join-bulk defer are gone; the state-merge half (`xrr_merge_pending_item_props`) is built.

### Proposed guide known-gap line (world_sync_objects)

> - **The pending item props timer** (`xrr_defer_item_props`) can still expire for a ground `ITEM_SPAWN` linked to
>   an offline copy, or a gear-restore entry that never comes online. No peer log since creation rows shows one.
>   The proposed event-keyed replacement is in `mt/upstream/known_defects.md` X10.

## 3. Open question for the user

- X10: keep it as an open gap with these counts (the paths still exist), or retire it as "not seen since rows"?
  Default proposed above: keep, reworded.
