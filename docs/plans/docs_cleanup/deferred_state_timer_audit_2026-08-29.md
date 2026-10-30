# E — `audits/deferred_state_timer_audit_2026-08-29.md` (phase 1 check)

Source: `docs/audits/deferred_state_timer_audit_2026-08-29.md` (257 lines, status in-progress) and the
memory note `project-deferred-timer-fix-round.md`. Fix commit: `a596dcc23` (2026-08-29). All paths below
are under `src/xrGame/xrRazom/` unless stated; anchors are file + symbol.

## Verdict

**TRIM confirmed, with a changed target and a larger remainder.**

- A1–A3 are built (A1 in a different form today, see below) → fold.
- A4 changed shape since (wall-clock → frame deadline) → closed by shape; one line in the fold.
- A5, A6, A7 are open as described → the remainder.
- **Three new wall-clock LOSS-class deadlines exist that the audit predates** (creation-row park,
  mirror claim retry, squad-row park) → they join the remainder, unclassified-but-suspect.
- **Target changed from the scope table's `engine/networking.md`** to `engine/alife-objects-ids.md`
  "## Deferred and id-keyed queues" (mechanism + Decisions), with the measured stall figures in
  `engine/threads-timing.md` "## Frame time during a join" and at most a one-line pointer in
  `networking.md`. Reason: networking.md has no deferred-queue content; alife-objects-ids already
  states the id-fingerprint rule and names `XrrDeferred` / `xrr_drain_deferred`, and the deadline rule
  is its twin. One home (alife-objects-ids), pointers elsewhere — never two accounts. **This moves the
  fold to the alife-objects-ids.md writer of package E** (plus a small edit for the threads-timing.md
  writer); the coordinator should reassign accordingly.

## Facts to fold

Target: `docs/engine/alife-objects-ids.md` "## Deferred and id-keyed queues" (extend the section).

1. **Rule: a queue of one-shot wire state is bounded by its invalidation edges or by a frame
   deadline, not by a short wall-clock deadline.** A join stall frame (see threads-timing) crosses any
   wall-clock deadline of a few seconds in one step, and since the host sends each such fact once, an
   expired entry is lost for the session. Anchor: the shape `XrrDeferred` (`queued` / `deadline` in
   `Device.dwFrame`) + `xrr_drain_deferred` (`sync/xrr_item_facts.h`), which drops loudly at its
   deadline — a stall costs one frame, not the deadline.
2. **Mirror setup waits with no deadline.** `PendingMirrorSetup` (`mirror/xrr_mirror_registry.h`) has
   no deadline field; `MirrorRegistry::drain_pending_mirror_setups` (`mirror/xrr_mirror_spawn.cpp`)
   keeps an entry until `net_Find(client_id)` resolves. Bounded by:
   - `MirrorRegistry::push_mirror_setup` dedupes one entry per `client_id`, newest wins;
   - `MirrorRegistry::drop_pending_setup` on the despawn edges — `xrr_offline_mirror`
     (`net/xrr_rpc_alife.cpp`) and `MirrorRegistry::teardown_registered` (`mirror/xrr_mirror_registry.cpp`,
     reached from `xrr_teardown_mirror`);
   - `MirrorRegistry::begin_level_teardown` clears `m_pending_setups`.
   `drop_pending_setup` also clears a stranded avatar's deferred equipped state
   (`dummies().clear_deferred_equipped(netid)` for `planner_state == 254`).
3. **Mirror weapon change waits with no deadline.** `PendingWeaponChange`
   (`mirror/xrr_mirror_registry.h`) has no deadline; `MirrorRegistry::drain_pending_weapon_changes`
   (`mirror/xrr_mirror_weapon.cpp`) applies it when `resolve_obj(id)` succeeds. Bounded by
   `MirrorRegistry::cancel_pending_arm`, which runs **unconditionally** in
   `MirrorRegistry::teardown_registered` (before the registered/avatar check — a change can target an id
   whose mirror is still only queued) and in `MirrorRegistry::remove_client`, plus in
   `xrr_offline_mirror`; `begin_level_teardown` clears `m_pending_weapon_changes`. The release edge rides
   the reliable stream ahead of any re-mint of the id (comment on `xrr_teardown_mirror`), which is what
   makes deadline-less waiting safe against id recycling.
4. **Deferred item props (`s_pending_props`, `sync/xrr_container_sync.cpp`) keep a wall-clock deadline,
   long where the holder is still coming.** `xrr_defer_item_props` defaults to 2000 ms
   (`sync/xrr_container_sync.h`); `xrr_defer_child_props` passes `HOLDER_ONLINE_PROPS_DEADLINE_MS`
   (120000) when `MirrorRegistry::awaiting_online(holder)`, the default for a live holder, and bakes the
   snapshot into the CSE (no deferral) for a distance-offline holder. `player/xrr_pending_restore.cpp`
   passes a literal 120000. On a peer, a re-defer of the same id replaces the entry and keeps the later
   deadline. `xrr_tick_pending_item_props` drops an entry whose CSE is gone (a release), logs
   `pending item props EXPIRED` at the deadline and `pending item props DROPPED` when another section
   now wears the id.
5. **A4 today:** a parented item fact waiting for its holder is a `PendingParentedSpawn : XrrDeferred`
   with `PARENTED_WAIT_FRAMES = 3600` (`sync/xrr_item_facts_peer.cpp`, `xrr_park_parented_spawn`),
   invalidated by `drop_parked_spawn` / `retarget_parked_spawn` / `xrr_release_bolts_of`, dropped loudly
   (`ItemSpawn(parent) ... never landed`). One clause in fact 1 suffices.

Target: `docs/engine/threads-timing.md` "## Frame time during a join" (sharpen the existing "about
4 s" fact; one sentence + pointer to alife-objects-ids).

6. **Measured peer stall frames in the join window**: single frames of 30410 ms and 11335 ms (others
   2.4–3.9 s), and 15.7 s from `JOIN_PRE_COMPLETE` to the first `MirrorSpawn` (GAMMA peer install,
   `751e36739` verification run, attributed by its `cwd=` line). The doc's "about 4 s" is the drain
   frame; the source's figures are the whole window. Writer: keep it as measured data, no history.

Target: `docs/engine/networking.md` — optional one-line pointer only, from "The inbound queue and the
dispatch pumps": the join-flow whitelist (`is_join_flow_candidate`, `net/xrr_net_rpc.cpp`) means most
world state lands after the world is live, inside the stall frames → link to the alife-objects-ids
section. Nothing else from the source belongs in networking.md.

## Decisions (go into the alife-objects-ids section's Decisions, short)

- **Why item props kept a deadline instead of losing it (A1):** `s_pending_props` has no session or
  level clear (still true: no `clear()` exists in `sync/xrr_container_sync.cpp`), so a never-resolving
  entry would persist; the fingerprint drop only fires when the id resolves. The audit's third reason
  (a pending entry counts as "already present" in a later container reconcile) **no longer applies** —
  the reconcile was deleted in `fc4c07578`. Per-entry release detection (`!xrr_server_entity`) now exists.
- **Mirror setup holds the join load screen by design.** `m_pending_setups` feeds
  `MirrorRegistry::has_pending_spawns()` (`mirror/xrr_mirror_registry.h`), the load-hold predicate in
  `net/xrr_net_manager.cpp`, which has no timeout. The removed 3 s deadline was incidentally its release
  valve; accepted because only the in-process spawn pipeline pushes setups
  (`MirrorRegistry::reonline_mirror` and the spawn drain, never the wire), the hold already trusts
  `JOIN_BULK_COMPLETE` with no watchdog, and holding beats handing over a half-spawned world.
- **A grenade's deadline is raised, never removed (A7):** a deadline-less entry could outlive a
  released grenade and fire `peer_activate_throw` at a re-minted id. (Remainder doc, not the fold.)

## Status of A4–A7 (today's tree)

| Item | Status | Anchor |
|---|---|---|
| A4 parented `ITEM_SPAWN`, 60 s | **Changed — closed by shape.** `PARENTED_SPAWN_TTL_MS` and `sync/xrr_world_items.cpp` are gone (`cb8305485`, `a8748304b`); now 3600 frames via `XrrDeferred`. Residual: 3600 frames is shorter at high fps (~25 s at 144 fps) but a stall costs one frame. | `PendingParentedSpawn`, `PARENTED_WAIT_FRAMES`, `xrr_drain_deferred` in `sync/xrr_item_facts_peer.cpp` |
| A5 `s_pending_materialize`, 15 s | **Open as described.** Host side; on expiry logs "peer keeps a cosmetic avatar this session". No retry. `PeerDb` source still survives (looked up in the same lambda). | `PendingMaterialize`, `MATERIALIZE_TIMEOUT_MS`, `xrr_queue_avatar_materialize`, `xrr_tick_possession` in `sync/xrr_possession.cpp` |
| A6 PDA role spot, 30 s | **Open as described.** No resend after the drop: `append_role_to_join_bulk` is join-only, `role_host_added` edge-only. Also: `drain_pending` tests the deadline *before* resolution, so an entry whose mirror resolved during a stall still drops. Fired for real per memory (8 "gave up on role"). | `PendingRole`, `PENDING_ROLE_TTL_MS`, `drain_pending`, `role_tick` in `sync/xrr_pda_role.cpp` |
| A7 `PendingPeerGrenade` phase 2, 500 ms | **Open.** Two stamp sites now: `MirrorRegistry::drain_pending_grenades` after the spawn (peer, host-id claim via `xrr_claim_host_id`) and the host's pre-filled relay entry in `net/xrr_rpc_player_sync.cpp`. The `deadline_ms = 0` at the other enqueue sites (`net/xrr_rpc_alife.cpp`, `net/xrr_rpc_player_sync.cpp`, `player/xrr_peer_avatar.cpp`) is overwritten by the drain. | `PendingPeerGrenade` (`mirror/xrr_mirror_registry.h`), `drain_pending_grenades` (`mirror/xrr_mirror_spawn.cpp`) |

## Completeness of the audit's deadline inventory (today)

Grep of `dwTimeGlobal +`, `now - … > …_MS`, `Device.dwFrame +` under `src/xrGame/xrRazom/`.

**New LOSS-class wall-clock deadlines not in the audit** (entry dropped, no resend known):
- **Creation-row park, 10 s** — `PARK_MS` in `xrr::creationrows::peer_tick` (`sync/xrr_creation_rows.cpp`);
  its own comment: "an entry still waiting after this is lost for good". `since_ms` is stamped on the
  first non-`Settle` apply after `world_ready()`, so a stall frame between two ticks can cross it.
- **Mirror claim retry, 5 s** — `MIRROR_CLAIM_RETRY_MS`, the `keep_retrying` lambda in
  `MirrorRegistry::drain_pending_mirror_spawns` (`mirror/xrr_mirror_spawn.cpp`), "mirror claim gave up …
  entry dropped". Stamped past the precache gate — the window the audit measured. (Its twin
  `slots_ready` onlines anyway past the same 5 s: degrade, not loss.)
- **Squad-row park, 5 s** — `PARK_ESCAPE_MS` in `xrr::squadrows::peer_tick` (`sync/xrr_squad_rows.cpp`),
  "squad row … dropped".

**Settle / send-anyway caps, class (c):** `TRADER_READY_DEADLINE_MS` and `BOX_SEND_DEADLINE_MS`
(`sync/xrr_container_sync.cpp`), `MDATA_HOLD_MAX_MS` (`sync/xrr_item_se_data.cpp`, serves the join
without riders), vehicle `PENDING_MS` (`sync/xrr_vehicle_sync.cpp`, pose re-sent continuously), the
corpse-scan 60 s backfill window (`XrrCorpseBroadcast`, `sync/xrr_corpse_sync.cpp`, log only),
`LOCK_TIMEOUT_MS` (`sync/xrr_npc_lock.cpp`), `XRR_VETOED_USE_TTL_MS` / `XRR_GESTURED_USE_TTL_MS`
(`player/xrr_player_sync.cpp`), `VERB_MOVED_OWN_TTL_MS` (`sync/xrr_possession.cpp`).

**(b) DIAGNOSTIC:** arm timeout `ACTIVATE_TIMEOUT_MS` 6000 (`mirror/xrr_mirror_weapon.cpp`) still exists.
The torch-switch 6 s timer is **gone** (NPC torch is the host's item since `0604a19b0` / `28bd07036`).

**The audit's (c) list is stale** in places (e.g. `SETTLE_MS` npc inventory, `NPC_SNAPSHOT_*`,
`CORPSE_SEND_DELAY_MS` belong to deleted join paths); not chased one by one — the (c) list is not
folded, it has no durable value.

**Lua:** spot-checked — `PENDING_TTL_MS` 120 s (`xrr_patch_anomalies.script`), `create_block_until`,
`ENEMY_SPOT_TTL`, `TASK_RESTORE_SILENCE_MS` (`xrr_net_client.script`), `dis_suppress_until`
(`xrr_net_server.script`), `FLUSH_DELAY_MS` (`xrr_mcm_authority.script`) exist as described. New since:
`RECORD_TTL_MS` 30 s in `xrr_patch_pba.script` (a record cache; not classified). The "no Lua equivalent"
claim was not re-derived across all 36 `time_global()` files.

## DRAFT — remainder as a short proposed doc (rewrite of the source in place)

> # Wall-clock deadlines that still drop wire state
>
> Status: proposed.
>
> A join stall frame on the peer can last 10–30 s ([frame time during a join](../engine/threads-timing.md#frame-time-during-a-join)),
> so a wall-clock deadline of a few seconds on a queue of one-shot state can expire in one step. The
> rule and the queues already fixed are in [deferred and id-keyed queues](../engine/alife-objects-ids.md#deferred-and-id-keyed-queues).
> These still use a short wall-clock deadline and drop their entry on expiry:
>
> | Queue | Deadline | Lost on expiry | Proposed fix |
> |---|---|---|---|
> | `s_pending_materialize` (`sync/xrr_possession.cpp`, host) | `MATERIALIZE_TIMEOUT_MS` 15 s | the peer avatar's real inventory for the session | retry: the `PeerDb` source survives, so re-queue instead of giving up |
> | `PendingPeerGrenade` phase 2 (`MirrorRegistry::drain_pending_grenades`, and the host relay in `net/xrr_rpc_player_sync.cpp`) | 500 ms | the throw (missile sits at its origin; damage stays host-side) | raise to a few seconds, or count frames; never remove — a deadline-less entry could fire `peer_activate_throw` at a re-minted id |
> | `PendingRole` (`sync/xrr_pda_role.cpp`) | `PENDING_ROLE_TTL_MS` 30 s | a PDA role icon | check resolution before the deadline in `drain_pending`; consider dropping the deadline in favour of the mirror's release edge |
> | creation-row park (`xrr::creationrows::peer_tick`, `sync/xrr_creation_rows.cpp`) | `PARK_MS` 10 s | the created object(s) | to classify: stall exposure of `since_ms`, and whether a frame deadline or a release edge bounds it |
> | mirror claim retry (`MirrorRegistry::drain_pending_mirror_spawns`) | `MIRROR_CLAIM_RETRY_MS` 5 s | the mirror | to classify, as above |
> | squad-row park (`xrr::squadrows::peer_tick`, `sync/xrr_squad_rows.cpp`) | `PARK_ESCAPE_MS` 5 s | the squad row | to classify, as above |
>
> Order: classify the three new parks first (they are stamped inside the join window), then A5, A7, A6.

(Writer: drop the A-numbers in the final text if they would dangle; they are kept here only to map
back to this ledger.)

## Memory note — proposed new text (`project-deferred-timer-fix-round.md`)

> description: Deferred-state timer fixes (a596dcc23, verified 2026-08-29); mechanism in engine/alife-objects-ids.md; open queues in the proposed deadline doc
>
> **Where it lives:** the rule and the fixed queues are in `docs/engine/alife-objects-ids.md` "Deferred and
> id-keyed queues"; the still-open wall-clock deadlines are the proposed doc at
> `docs/audits/deferred_state_timer_audit_2026-08-29.md` → (its new path after close-out).
>
> **Only here:** the 2026-08-29 in-game run (GAMMA host + peer, two joins incl. a Bar transition) saw
> zero `pending item props EXPIRED`, load-hold released on both joins, 8 PDA "gave up on role" (A6 firing
> for real) and 35 deterministic "pending item props DROPPED". The A1 path that run verified
> (`xrr_reconcile_set`) was deleted in fc4c07578; today's `xrr_defer_child_props` path has not been
> checked against a join stall specifically.

## Contradictions (doc-says / code-does)

1. **A1 site.** Audit/memory: the join snapshot funnels through `xrr_reconcile_set` →
   `xrr_spawn_item_with_snapshot` → `xrr_defer_item_props`, fixed with
   `RECONCILE_ITEM_PROPS_DEADLINE_MS`. Code: `xrr_reconcile_set` and the constant were deleted in
   `fc4c07578`; the constant survives renamed `HOLDER_ONLINE_PROPS_DEADLINE_MS`, used only by
   `xrr_defer_child_props` when the holder is `awaiting_online`. Memory note is stale on the name.
2. **A1 exemplar.** Audit: `JOIN_ITEM_PROPS_DEADLINE_MS = 120000` in `sync/xrr_world_items.cpp`.
   Code: file gone (`cb8305485`, later `49c6562cd`); `player/xrr_pending_restore.cpp` passes a literal
   120000.
3. **A1 reason 3** (pending entry counts as present in later reconciles). Code: no reconcile exists;
   reason moot. **A1 reason 1** ("no teardown/session reset"): still no clear, but
   `xrr_tick_pending_item_props` now drops an entry whose CSE is gone.
4. **A3 anchor.** Audit/memory: unconditional `cancel_pending_arm` added in `xrr_teardown_mirror`.
   Code: it is in `MirrorRegistry::teardown_registered` (called by `xrr_teardown_mirror` and the spawn
   drain) — same effect, moved.
5. **A2 premise.** Audit: "push_mirror_setup does not dedupe" (comment in `xrr_rpc_alife.cpp`). Code:
   `MirrorRegistry::push_mirror_setup` dedupes newest-wins; the comment is gone. Fixed, as intended.
6. **A4.** Audit: 60 s wall-clock `PARENTED_SPAWN_TTL_MS`. Code: 3600-frame `PARENTED_WAIT_FRAMES`.
7. **(b) torch switch.** Audit: 6 s timer in `mirror/xrr_mirror_torch.cpp`. Code: none.
8. **Completeness.** Audit: "six sites are (a)". Code: three further (a)-shaped wall-clock deadlines
   exist (creation-row park, mirror claim retry, squad-row park). Not settleable here whether they are
   real losses (resend paths not traced) — recorded, not guessed.
9. **Audit line 257** "1-3 implemented 2026-08-29; 4 not started" and the header's "unbuilt, awaiting
   in-game test" contradict memory's "verified in-game the same night" — memory is later; the audit text
   was never updated.

## Tested / untested

- A1–A3 as of `a596dcc23`: **verified in-game** per memory (one GAMMA run, two joins). Not
  re-verifiable from here.
- A1 as it exists now (`xrr_defer_child_props`): exercised by `fc4c07578`'s GAMMA sessions per its
  commit message, but the join-stall expiry case was not specifically checked → `†` on that clause.
- A2/A3 mechanism: present today by read; touched since by `160a05f93`, `6ce9b46b7`, `0eb3281ed`,
  `9f89bbf30` (queue/registry refactors) without changing the no-deadline shape. No re-test claim.
- A4 frame shape: untested against stall specifically.
- A5–A7 and the three new parks: no fix, nothing to test.

## Inbound links (outside docs/plans/docs_cleanup and docs/audits)

- `docs/README.md` — two rows (the audits table and the ⚠ in-progress list), both
  `audits/deferred_state_timer_audit_2026-08-29.md`.
- `docs/plans/docs_cleanup_scope.md` — inventory row (scope doc itself).
- Memory: `MEMORY.md` index line and `project-deferred-timer-fix-round.md`.
- Commit message of `a596dcc23` cites `docs/deferred_state_timer_audit_2026-08-29.md` (history, no repoint).
- No code, script, tool or `.claude/commands` reference. (`.claude/worktrees/*/docs/README.md` copies
  ignored — other worktrees.)
