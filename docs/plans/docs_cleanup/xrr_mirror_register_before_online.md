# Ledger: docs/designs/ids/xrr_mirror_register_before_online.md

Package W2, target `docs/guides/world_sync_creatures.md` (§Peer: "At dispatch, in stream order", "The
online drain"). Also checked: memory note `project-mirror-register-before-online.md`.
Abbreviations: `MS` = `src/xrGame/xrRazom/mirror/xrr_mirror_spawn.cpp`; `RA` =
`src/xrGame/xrRazom/net/xrr_rpc_alife.cpp`; `CS` = `src/xrGame/xrRazom/sync/xrr_container_sync.cpp`;
`ER` = `src/xrGame/xrRazom/sync/xrr_entity_release.cpp`; `MM` = `src/xrGame/xrRazom/sync/xrr_mirror_map.cpp`.

## 1. Verdict

**SUPERSEDED in large part; FOLD the surviving remainder** (changed from FOLD). The design's goal (the
peer's record exists at dispatch, the online happens later in the drain, so facts behind the entry on
the stream find a CSE) is built, but the world-connect-spawn work rebuilt it on creature rows:
`apply_creature_rows` creates the record *and its whole inventory* at dispatch, and the host no longer
sends join inventory sets at all. Everything the design built around those sets is gone from the code:

| Design mechanism | Code now |
|---|---|
| kind=Npc `CONTAINER_SNAPSHOT` join sets, `xrr_npc_snapshot_arrived`, `XrrNpcInventoryQueue` | gone; no `CONTAINER_SNAPSHOT` slot in `xrr_msg_table.h`, `CONTAINER_READY` "never items". The inventory rides the rows |
| `xrr_reconcile_offline_npc` / `reconcile_cse_items`, "offline set id-matches children", `OFFLINE CSE apply` log | gone; the id-matched child reconcile is now `refresh_from_rows` (MS), already in the guide |
| First-online hold on `JOIN_BULK_COMPLETE`, `m_never_onlined` | gone; the drain has no such hold (no set can race the online any more) |
| Drain waits on `xrr_release_in_flight` before onlining | replaced by `slots_ready` → `xrr_client_slots_clear` with a 5 s escape (in guide) |
| Corpse: only `can_switch_online(true)`, a-life onlines it | replaced: corpses go through `reonline_mirror` (direct `switch_online`), with the slot check and the budget (in guide) |
| `register_mirror` as the create step for every non-dummy entry | survives only for **record** entries (crows, psy-dog phantoms) and the rows' fallback; row entries create through `register_row` / `adopt_row` |
| Mirror-specific §5.1a occupant table in `claim_host_id` | generalised into `xrr_claim_host_id` (MM), shared by every materialising site; documented in `world_sync_objects.md#the-claim` |
| Log anchors `mirror claims last world entry`, `ADOPT-OVER-RELEASED`, `WORLD-BUILD DIVERGENT`, `MirrorSpawn: host → client` for NPC first online | first three gone from `src/`; `MirrorSpawn: host=…` now logs only for avatars, NPC/creature onlines log `MirrorOnline` |
| `xrr_live_object` = net_Find minus destroy-flagged, in-flight, or section mismatch | now net_Find minus `getDestroy()` minus `xrr_server_entity_lost` (no server entity, or a different section); the in-flight test is subsumed (a peer release frees the server entity synchronously). Already in `engine/alife-objects-ids.md` |

No TRIM remainder: nothing unbuilt in the design is still wanted. Open items go to Known gaps / memory (§4).

## 2. Facts to fold

- **Newest entry wins, then register.** `MirrorRegistry::enqueue_spawn` (MS) erases every queued entry
  with the same host id (avatar or not) before anything else; a non-avatar entry then calls
  `register_mirror`, and a `Drop` is not enqueued. Without the erase two entries for one id tear each
  other down every drain frame and the join load screen never releases. **[in-guide: At dispatch, step
  5]** names "newest wins" only; the why **[missing]**.
- **Record entries register at dispatch too.** For a kind-0 record (crow, psy-dog phantom) and for a row
  whose root could not be registered, `enqueue_spawn` → `register_mirror` (MS) = `claim_host_id` →
  `create_mirror_cse` → `set_script_anim` → `can_switch_online(false)` →
  `squadrows::peer_member_registered`. `spawn_item(…, registration=true)` registers without onlining, so
  the flag set in the same call is in time. **[missing]** (guide says records exist, not that they register
  at dispatch).
- **`claim_host_id` (MS) before `xrr_claim_host_id`:** an id already held (`holds_id`: host creature or
  local avatar) is either this entity (`holds_entity` → `Present`) or a release this peer missed, torn
  down by `teardown_registered` (log `mirror stale teardown`). `holds_entity` = same section, and for an
  avatar entry also `dummies().peer_netid(id) == owner_netid` (every avatar shares `xrr_avatar`).
  Liveness is not part of this test (rows use their own same-creature test). **[missing]**.
- **Claim retry bound:** a `Retry` (id reserved, nothing frees it) is re-tried each drain frame for
  `MIRROR_CLAIM_RETRY_MS` = 5 s, the clock (`claim_retry_since_ms`, queue-only) stamped past the precache
  gate because precache alone can hold the drain longer; then `mirror claim gave up … entry dropped`.
  A refused claim (own actor/item, host creature, avatar at the id) drops the entry with `mirror claim
  refused`. **[missing]** (guide's Known gap "A root whose claim must wait is treated as final" covers
  only the row path).
- **`teardown_registered` (`mirror/xrr_mirror_registry.cpp`)** never touches `m_pending_spawns`, so it
  is safe inside the drain's `remove_if`; only the RPC handlers drop queued entries. **[missing]** (one
  line in MirrorRegistry or drain).
- **Despawn edges drop the queued entry unconditionally.** `xrr_teardown_mirror` (RA) calls
  `queued_spawn_released(id, true)` (avatars too); `xrr_offline_mirror` calls
  `queued_spawn_released(id, false)` (the host keeps an avatar) — after the corpse early return, because
  a dead creature never offlines by distance and forcing it offline lets `redundant()` release a body
  the host holds. Registration at dispatch means a left-behind entry would re-online a released or
  host-offlined mirror. **[missing]** (Edges table says only "the engine's own switch_offline").
- **Death before the online.** `NPC_DIED` (RA) on an id that is not yet a host creature forces the queued
  entry to a corpse (`queued_spawn_died`); on a registered offline record it teleports it to where it fell
  and sets health 0, and `queued_spawn_moved` rewrites the queued pose so the online does not teleport it
  back. The online then goes through `reonline_mirror`, which skips the setup for a corpse.
  **[missing]**.
- **Budget:** `MIRROR_ONLINES_PER_DRAIN` = 4 (MS); a `reonline_mirror` on an already-online record does
  not spend it; avatars skip it. Registration is never budget-gated. **[in-guide: The online drain,
  Budget; Records, not rows]**.
- **Child props of a holder awaiting its online.** `xrr_defer_child_props` (CS): holder with a queued
  entry (`MirrorRegistry::awaiting_online`, non-avatar) → defer with `HOLDER_ONLINE_PROPS_DEADLINE_MS` =
  120 s; live holder → default defer; otherwise bake into the item's offline CSE and drop any older pending
  entry for the item (it would replay pre-fact state when the holder comes back). Callers: the parented
  `ITEM_SPAWN` same-parent, after-move and offline-holder branches (`spawn_item_into_parent`,
  `sync/xrr_item_facts_peer.cpp`). **[missing]** in this guide; the defer itself is in `item_sync.md`
  §apply — the writer should put it there or link, not both.
- **Pending props: one entry per item on a peer** (`xrr_defer_item_props`, CS): a new defer replaces the
  entry in place and keeps the later deadline, so a short defer cannot cut the 120 s one and an update
  cannot land on an older duplicate. `xrr_tick_pending_item_props` drops an entry whose server entity is
  gone (released: nothing will come online) silently, and one whose id now wears another section
  (`DROPPED … recycled id`). **[missing]** (item_sync.md is the natural home; see §3).
- **Lease-pool withdraw** (`xrr::idspace::peer_pool_withdraw`, `core/xrr_id_space.cpp`, from
  `xrr_claim_host_id`): erases the id from the pool and `FreeID`s it only when the pool belongs to this
  world (`s_pool_world_gen == s_world_gen`); otherwise forgets it. Required because the unload frees
  every pool id. **[missing here; `world_sync_objects.md#the-claim` says "withdrawn from the pool" only]**
  — belongs to that guide's claim section, not this one.

## 3. Decisions worth keeping

- **Create at dispatch, online in the drain** (vanilla separates "server entity exists" from "client
  object online"; facts on a missing entity are lost). **[in-guide]** as "runs when the message is
  dispatched, not later. Item facts behind the entry on the stream then find the record."
- **Rejected: shipping each child's spawn blob inside the online message while still creating in the
  drain** (issue #89's proposal): a remove between dispatch and drain would still find nothing. The
  rows design ships the children *and* creates at dispatch, so the point now reads: the rows are applied
  at dispatch, never parked. **[in-guide, implicitly]** — one sentence in Decisions is enough.
- **A mirror never takes a peer-minted id**: the host's use of the id wins; claim or create nothing.
  **[in world_sync_objects.md / alife-objects-ids.md]**.
- **Registration is never budget-gated; only the online is** (registration creates no client object and
  is what keeps stream order). **[missing]**.
- **Avatars are exempt from the online cap** (one per peer, queued behind every NPC of the bulk; every
  `PLAYER_STATE` before it exists is dropped). **[in-guide: Records, not rows]**.
- **A distance-offline holder bakes, it does not defer** (a 2 s defer for an offline holder only
  expired; a 120 s one for every such child would expire en masse). **[missing]**, item_sync home.

## 4. Open items

| Item (source) | Still open in code? | Home |
|---|---|---|
| Item adopts still mint on refusal (design §6, memory) | **Gone.** `spawn_copy` (`sync/xrr_item_facts_peer.cpp`) is "at the host's id or not at all" via `xrr_claim_host_id`; no mint fallback. The only remaining `minting identity-less` is the avatar gear restore (`XrrPendingRestore`, `player/xrr_pending_restore.cpp`), a different path | drop |
| A set for an NPC dead before first online still parks (design §6, memory) | **Gone.** No join sets exist; a dead row registers as a corpse with its inventory in `apply_creature_rows`; a death before registration forces the queued entry dead (`queued_spawn_died`) | drop |
| Duplicate join sets, issue #92 (memory) | **Gone.** No join set exists any more; the inventory rides the creature rows once per entry | drop; issue #92 can be closed (user decision) |
| `xrr_move_item` treats a lingering evicted CObject as live (memory) | **Still open, unverified in practice.** `xrr_move_item` (`sync/xrr_possession.cpp`) tests the destination with `net_Find` + `!getDestroy()`, not `xrr_live_object`; an evicted occupant whose GE_DESTROY echo is not yet processed reads as a live destination. The item side is safe (online-ness from `m_bOnline`) | `code_issues_to_revalidate.md` (low confidence) |
| Host-named occupants (world-seed statics, items parented to a mirror/avatar) are evicted silently, not as an id-space break (design §6) | **Still open.** `xrr_release_squatter` (ER) refuses own actor/items, host creatures, avatars only | guide Known gaps of `world_sync_objects.md` (the claim's home), one line |
| Avatar drop leaves `m_deferred_equipped[netid]` until `clear()` (design §6) | **Unverified / likely still open** for an avatar entry dropped by `claim_host_id` (no `clear_deferred_equipped` on that path; `drop_pending_setup` clears only a pushed setup). Minor | memory open item or drop (user) |
| A reconnecting peer given its old avatar id matches `holds_entity` on both checks (design §5.1b) | **Still open** (test is section + `peer_netid`) | Known gaps, one line, or drop |
| Mid-spawn window: an item fact reaching a record online but whose CObject is still in the net queue (design §6) | Handled differently: `xrr_move_item` returns `InFlight` and callers park; no longer a set problem | drop |
| One heavy dispatch frame on a dense join (design §6) | Still true in shape: `apply_creature_rows` registers every row of the bulk at dispatch, unthrottled. Not measured | guide Known gaps, one line |
| `EXPIRED` noise for a mirror the host offlines mid-join (design §6) | Changed: `xrr_offline_mirror` drops the queued entry, so `awaiting_online` turns false; already-deferred entries keep their 120 s deadline and still expire. Accepted | drop (or memory X10 note) |
| Design §8 gates 1, 2, 4, 5 never exercised (memory) | Gates 1/2 (eating prop, item created in join window) were about join sets that no longer exist; they now test the rows path. Gate 4 (host kill during peer load) and 5 (host offline during peer load) still meaningful | memory open item, reworded against rows (user) |
| "If GL grenades vanish on peer rejoin or props misapply around squatter evictions, suspect 160a05f93" (memory) | 160a05f93's surviving pieces: newest-wins enqueue, later-deadline props, `xrr_live_object`'s section test (now `xrr_server_entity_lost`) | keep in memory as a triage hint, or drop (user) |

## 5. Contradictions

| # | Doc says | Code does |
|---|---|---|
| RBO1 | First onlines wait for `JOIN_BULK_COMPLETE` via `m_never_onlined` | No such set or hold; `drain_pending_mirror_spawns` (MS) gates only on precache, claim, slots, budget. SUPERSEDED by rows. Settled |
| RBO2 | The drain skips onlining an id that is `xrr_release_in_flight` | `slots_ready` → `xrr_client_slots_clear` (ER) + 5 s escape. Settled |
| RBO3 | Registered corpse → `can_switch_online(true)` only; a-life onlines it | `online_mirror` → `reonline_mirror` (MS) for corpses too, with slot wait and budget. Settled |
| RBO4 | Join kind=Npc sets land on the offline CSE (`reconcile_cse_items`, id-matched) | No join sets; `refresh_from_rows` does the id-matched reconcile on re-online. Settled |
| RBO5 | `xrr_live_object` = net_Find minus destroyed, in-flight, section mismatch | net_Find minus `getDestroy()` minus `xrr_server_entity_lost` (ER); in-flight not tested (subsumed). Users now only `xrr_classify_holder` and `xrr_tick_pending_item_props`. Settled |
| RBO6 | `MirrorSpawn: host → client` logs a first online; `MirrorReOnline` a re-online | `MirrorSpawn: host=…` is avatar-only; every creature online logs `MirrorOnline` (as the guide says). Settled |
| RBO7 | Log `mirror claims last world entry: …`; every eviction logs `ADOPT-OVER-RELEASED` | Neither string exists in `src/`. Settled |
| RBO8 | §5.6: join sets keep the `attached` state via the 120 s defer | `attached` before the client object exists rides a row flag (`xrr_queue_client_flags(…, XRR_ROW_ATTACHED, …)`, `sync/xrr_item_facts_peer.cpp`); the 120 s defer survives only for `ITEM_SPAWN` into an awaiting holder. Guide's Known gap "creature rows carry no attach tail" stands. Settled |

The current guide is not wrong on anything this source covers; it is only missing the facts in §2.

## 6. Test status

- Design header: "rev 5 tested in-game in two GAMMA runs; rev 6 not yet tested" (2026-10-08).
- README rows: `implemented †`.
- Memory: "rev 5 clean over three GAMMA runs; rev 6 in the 2026-10-13 run (17 joins, 1472 offline
  applies): 0 `OFFLINE spawn FAILED`, no regression"; gates 1, 2, 4, 5 never exercised.
- Disagreement: design says two rev-5 runs, memory says three; README `†` predates the 2026-10-13 run.
- Moot for most of it: the tested code (join sets, offline set apply) was replaced by PR 97 rows, whose
  test status belongs to the world-connect-spawn ledger. The surviving pieces (newest-wins enqueue, claim
  retry, despawn drops, child-props defer) ran in the 2026-10-13 session, before PR 97; whether they ran
  since is not recorded here. Question for the user: did a post-PR-97 GAMMA run exercise a host kill or a
  host offline during a peer's load (old gates 4/5)?

## 7. Suspected code defects

- `xrr_move_item` (`sync/xrr_possession.cpp`): destination liveness via `net_Find` + `getDestroy()`
  instead of `xrr_live_object`, so a destination id freshly re-claimed over an evicted occupant (echo
  unprocessed) is treated as a live holder and `CanTakeItem` / the live take runs against the dying
  object. Low confidence it occurs (needs an ITEM_MOVE into a holder in the eviction frame).
- Avatar entry dropped by `claim_host_id` in the drain leaves `m_deferred_equipped[netid]` until the
  registry's `clear()` — minor leak, low impact.

## 8. Wrong code comments

- `MirrorRegistry::reonline_mirror` (MS): `can_switch_online(true); // cleared on the host's offline
  edge and by register_mirror` — also cleared by `adopt_row` and `refresh_from_rows` (the row paths,
  which are the common case now). Incomplete rather than wrong; low priority.
- `enqueue_spawn` (MS): "The entity's inventory set and item facts follow on the same stream" — there is
  no inventory set any more; for a record entry only item facts follow. Stale wording.

## 9. Links

- The design's link to `xrr_anim_prop_items.md` (deleted) → `guides/item_sync.md#the-attached-flag`.
- Inbound: `docs/README.md` (two rows), `docs/plans/docs_cleanup_scope.md`,
  `docs/designs/architecture/xrr_world_connect_spawn_plan.md` (cites a line of this doc),
  `docs/designs/ids/xrr_mirror_spawn_cse_blob.md` (its §7 relation), `docs/plans/docs_cleanup/closeout_I.md`,
  `xrr_anim_prop_items.md`, `xrr_wave6_reparent_verb.md` ledgers. Memory note
  `project-mirror-register-before-online.md` should be rewritten to the surviving open items (§4) or deleted.
