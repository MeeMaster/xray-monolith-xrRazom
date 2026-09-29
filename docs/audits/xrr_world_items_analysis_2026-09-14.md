# xrr_world_items.cpp — structural analysis

**Target:** `src/xrGame/xrRazom/sync/xrr_world_items.cpp` (2055 lines) + `.h` (181).
**Method:** three read-only passes (host emit side, peer apply side, cross-cutting
state/flags), each instructed to establish behaviour from the code and callers and to
treat comment/code disagreement as a finding. Every claim below was then re-checked
against the source by hand (19 spot checks, 19 held). Line numbers are as of commit
`397bcae52`, the last revision of the file they cite.

**Status (2026-09-14): implemented, uncommitted, not yet run in-game.** The file is split into
`sync/xrr_item_facts.{h,cpp}` (holder table, placement, queue shape, log budget, one clear),
`sync/xrr_item_facts_host.{h,cpp}`, `sync/xrr_item_facts_peer.{h,cpp}` and
`sync/xrr_item_join.{h,cpp}`, per §7. All eleven §1 findings are fixed inside the new structure
(3: a verb refusal now keeps the copy and logs; 5: the verb's own fixup is gone, the fact handler
poses once with the wire angle; 1: the auth set is every free-standing explosive the host has).
Every §5 row is resolved. Two §1-adjacent corrections found in review are also in: the ledger's
conn-0 blanket mode had no writer, so its five inert reads are gone; the offline-copy pin is not
declared (nothing bounds when the peer's a-life onlines it). No wire change, no proto bump.
Type-checked with `check-cpp.ps1` on all 21 touched TUs; the in-game gates are listed in the
session hand-off, not here.

## Verdict

The file is not one module. It holds eighteen distinct concerns (§6) across both sides
of the wire, ticked by one unsided function and cleared by two functions that are the
same function. The size is a symptom; the structural problems are (a) one question
— "what class of thing is this parent" — answered nine different ways on two different
id registries, (b) four wire messages whose payload is hand-written in three places
with two different meanings for the same field, (c) a flag vocabulary that has drifted
from what the receivers read, and (d) a header that describes a module that no longer
exists. Along the way the passes surfaced eleven behaviours that are bugs on their own
terms (§1), independent of any split.

## 1. Behaviour findings (fix regardless of the split)

Ranked by consequence.

1. **A runtime-planted mine is released on every join.** `is_ground_item_se` admits a
   planted explosive to the world-item bulk (`:440-441`), while
   `xrr_send_join_explosives_auth` excludes it from the authoritative id set
   (`:2003-2005`). `sync_join_all` sends world items first, then the auth list; the
   peer's auth handler releases every free-standing explosive CSE not in the set
   (`:2037-2047`) with no planted-mine carve-out. The two comments beside each
   exclusion are each locally true and jointly wrong.
2. **`s_spawn_fixed` is never cleared** (`:556`; absent from both `clear` and
   `reset_maps`). Added before `add_online` in `spawn_ground_item`, so a level change or
   session end in the deferred-online gap strands the id. The next entity born at that
   recycled id has every physics element `Fix()`-ed inside its own `net_Spawn`
   (`:562-574`). Id-keyed, unfingerprinted, unbounded.
3. **Any verb refusal releases a free-standing local copy** (`apply_item_move`
   `:1720-1733`). `xrr_move_item` refuses for a dozen unrelated causes, including
   "destination not live here" and "destination would refuse the take"; in those the
   host still has the item and the peer deletes its copy. The log names a history
   ("pre-split pickup semantics"), not a condition.
4. **A parented spawn fact is dropped whenever the peer already holds the entity**
   (`spawn_item_into_parent` `:1575-1586`). The duplicate guard matches on section only
   and never compares parentage, so "this item is now inside that box" is consumed as a
   props refresh even when the local copy sits on the ground. The world direction has a
   re-parent arm (`try_link_existing_world_item` `:1452-1462`); this direction has none.
5. **Two physics fixups per world move, correct only by push order.** The verb queues a
   zero-angle fixup (`xrr_possession.cpp:669-672`), then `apply_item_move` queues the
   wire angle (`:1737`). Same frame stamp; the drain applies in vector order.
6. **The identity-link arm discards the fixed byte and the angle** (`:1683-1684`). An
   item that links instead of spawning is never pinned and never oriented, though the
   fact carried both. Separately, every parented ITEM_SPAWN carries a 21-byte placement
   tail the receiver never reads (`:1670-1676`), plus a per-item physics-shell walk on
   the host to compute a `fixed` bit that is thrown away (`:1277`).
7. **The creation path never consumes its suppression entry.** `drain_pending_creations`
   passes `avatar_owner_conn` as the exclude (`:983`) and never calls
   `pop_world_item_exclude`; its `spawn_seam` probe passes `conn=0`, which cannot match a
   non-zero sender entry (`:68`). The entry lives its full 2 s and can swallow a later
   MOVE or REMOVE for the id.
8. **`broadcast_item_spawn_to` guards `se` for null at `:586` and dereferences it
   unconditionally at `:592`.** Either the guard is dead or the line crashes.
9. **The ITEM_STATE applied-log budget is consumed by refusals** (`:1908-1910`): the
   counter increments on both branches, so a refusal storm silences the stream the cap
   exists for while refusals stay unbounded.
10. **`s_planted_explosives` only grows** (`:246`; cleared at session/level only). A
    detonated or picked-up mine's id stays "planted" and passes the explosive exclusion
    when the engine recycles it. It is consulted on the reject, online, offline, destroy
    and join hot paths.
11. **The suppression map does not prevent what its banner says** (`:40-43`). No spawn
    emitter writes an entry and the reject drain never reads one; the one-frame defer
    plus the `is_ground_item_se` re-test is what prevents the common double spawn.

## 2. Mixed concerns

- **`xrr_world_items_update` (`:248-387`)** runs unsided from `xrr_net_manager.cpp:823`
  and drains four peer queues and two host queues, increments a peer-only settle
  counter on the host, and ticks two foreign modules (`xrr_world_objects_tick`,
  `xrr::worldseed::tick`, `:290-292`) on the stated grounds of saving a wiring line in a
  function that already has twenty-five.
- **`xrr_on_world_item_reject` (`:768-800`)** first performs possession death settlement
  (`xrr_note_avatar_item_reject`, `:783`), a different subsystem the header never
  mentions; the callee re-runs the same gate chain.
- **`xrr_on_world_item_offline` / `_destroy`** chain to the world-objects channel on two
  of their three exits each and not on the `!g_pGameLevel` exit (`:1085`, `:1127`); the
  parented-destroy branch never chains, so a non-item visual destroyed inside a holder
  reaches neither channel. The online hook does not chain at all; `xrr_alife_send.cpp:435`
  calls both channels side by side. Three hooks, two dispatch protocols.
- **Join bulk lives with runtime emit** and reaches the runtime apply through defaulted
  parameters: `move_to == nullptr` selects a second algorithm in
  `try_link_existing_world_item`, `defer_online = true` selects a second lifecycle in
  `spawn_ground_item`, a 120 s props deadline replaces the 2 s one (`:1966`).
- **Emit and apply for one message in one block:** `xrr_send_join_explosives_auth` reads
  a host set, `xrr_handle_join_explosives_auth` releases entities, 70 lines apart.
- **`spawn_item_into_parent` (`:1549-1644`)** is parent resolution, an offline-holder
  classifier, a collision guard, two spawn paths, save policy, props scheduling, weapon
  re-arm, and UI refresh; its `bool` return means both "spawned" and "refused for good".
- **`xrr_handle_item_state` (`:1871-1919`)** decodes, applies, then reaches into another
  queue's payload (`s_pending_parented[i].snap`) and mutates it, then resolves the same
  id three more times for a refresh and a log line.
- **Diag state is declared where it is not used:** the ITEM_STATE peer census sits in the
  host creation-seam block (`:850-862`); `reset_state_diag` is forward-declared at `:143`
  so a clear function can reach it.

## 3. Duplication

- **ITEM_SPAWN payload written three times** (`:591-603`, `:1268-1279`, `:1213-1224`),
  read twice (`:1648-1657`, `:1935-1942`), with two meanings for the position field: the
  runtime writer sends the item's own `o_Position` (stale or zero for a parented CSE),
  the join writer sends the parent's position with the child's angle.
- **Session/host gate chain: twelve copies, eight variants.** Nine use
  `mgr && is_session_active && is_host`, five of those add `g_pGameLevel`, two chain a
  fallback, one checks session then host separately, two check host without session
  (`:105`, `:1291`), one checks only `mgr` (`:1189`), one checks nothing (`:1989`) — and
  that last one is the path that makes the peer release entities.
- **"Which class is this parent": nine decisions** — `parent_is_player`,
  `xrr_parent_is_container`, `parent_is_box_cse`, `avatar_owner_conn`,
  `removal_cause_for`, `resolve_fact_parent`, `refresh_if_container`, the offline-holder
  arm, and the parent-dying expression duplicated verbatim at `:995-996` and
  `:1168-1169`. Two of them ask different registries (`is_dummy_local` vs `is_dummy`) on
  the same id in the same loop iteration (`:956`, `:983`); they agree today only because
  ids are shared. The host's "will I emit for this parent" and the peer's "will I accept
  this parent" are one question asked from both ends, and the peer's accept set is wider
  than the host's emit set.
- **`state_held_item_removal` (`:990-1010`) and the parented destroy arm
  (`:1167-1176`)** are the same nine lines; only the queued-creation drop differs.
- **Queue shape seven times, five deadline conventions:** `dwFrame+1`, `dwFrame+120`,
  `dwTimeGlobal+60000`, `dwTimeGlobal+2000`, a frame counter; five hand-written
  erase-remove walks; expiry logged in two, silent in three; every queue listed in both
  clear functions, which differ by one line (`:428`).
- **Capped-log idiom six times, four caps, two shapes**, while `xrr_possession.cpp:326`
  already has `log_budget`.
- **`reset_*_diag` three times**, same shape, both called with the only difference being
  a string literal.
- **`s_pending_creations` scanned linearly at four sites**, three asking the same question.
- **`broadcast_item_move`'s per-recipient loop reimplements `send_rpc_all_except`'s
  ready-filter** (`:665-671` vs `xrr_net_manager.cpp:1223-1231`); it also fetches the
  entity twice for fields of one object (`:631-643`).
- **"Spawn with snapshot, then flCanSave, then props" three times here** and at five
  more call sites in other files; every caller of `xrr_spawn_item_with_snapshot`
  re-decides the flag and the props itself.

## 4. Flags and sentinels

- **`XrrItemRemoveReason`: four values, two behaviours, one dead rationale.** The receiver
  branches on OFFLINE only (`:1820`); DESTROY, RETIRE and CONSUME share one path and the
  byte survives as `%u` in a log. RETIRE has a second hand-rolled writer
  (`xrr_possession.cpp:873-880`) that bypasses `broadcast_item_remove` and the exclude
  pop. CONSUME's stated reason in `xrr_world_items.h:150-152` and
  `xrr_patch_quests.script:990-992` ("the owner refuses a plain DESTROY in its own hands")
  is contradicted by the receiver at `:1840-1844`; its surviving effect is a host-side
  ledger forget.
- **`u16(-1)` carries six meanings** (world, spawn failed, unresolved, unset argument, no
  tracked weapon, snapshot id unset) and is spelled two ways in adjacent lines (`:1452`,
  `:1458`). `resolve_fact_parent` returns `u16(-1)` for "not resolvable", the wire's
  "world"; `host_actor_parent_id` returns `0` for the same, the peer's own actor id. Two
  adjacent functions, two colliding sentinels.
- **`host_stated` is constant `true` from this file** (`:1459`, `:1712`, `:1714`); only
  the console spike passes the default.
- **`spawn_only` / `spawn_seam`** are a two-bit protocol on one map whose only coupling
  rule lives in one expression (`:69`); `pop_world_item_exclude` ignores `spawn_only`
  and is safe only because the one `spawn_only` caller passes `conn=0`. Unstated.
- **`exclude_conn` on `broadcast_item_spawn_to`** means "popped suppression sender" from
  one caller and "avatar owner" from the other.
- **`fixed`:** written by four sites, the actual pin happens in one; on a world move it
  only suppresses the fixup, the shell is never `Fix()`-ed. Join-bulk writers compute it
  on offline entities, so it is always 0 there and can disagree with a later runtime fact.
- **`XRR_CREATION_PARENT_WAIT_FRAMES` does double duty** as the creation grace window and
  the move in-flight deadline; the move expiry line prints it as its own.
  `POSTLOAD_SETTLE_FRAMES` is the same magic number for a third purpose.
- **`with_se_data`** selects whether a Lua pcall runs inside a "snapshot" function; the
  join bulk pays one per ground item.
- **`item_state_target`** mutates its mask argument as a side effect and returns the
  entity as a bool; one caller uses only the side effect.
- **`build_player_item_facts` returns a count no caller reads.** `netid` is diagnostic-only
  in two of the three join senders. The three senders take the connection three ways,
  and the third is why the header includes the Steam networking types.
- **Three encodings of "this fact is about your own avatar":** ITEM_MOVE rewrites per
  recipient to `DEST_SELF`, runtime ITEM_SPAWN excludes the owner, join ITEM_SPAWN skips
  the player in the caller.

## 5. Comment/code mismatches

| where | comment claims | code does |
| --- | --- | --- |
| `h:36-40` | boxes and corpses emit NOTHING on destroy | `xrr_parent_is_container` is "box or dead entity"; both emit (`:1158-1160`); `h:91-93` gives the correct list |
| `h:176-181` | `clear` releases entities, `reset_maps` does not | neither releases; bodies identical but for `:428`; "tracking map" is gone (`:121-123` says so) |
| `:40-43` | map prevents reject+net_Spawn double ITEM_SPAWN | no spawn emitter writes it; the reject drain never reads it |
| `:586` | `se` may be null | `:592` dereferences it |
| `:1547-1548` | false = parent not ready, park it | also false on no-alife (`:1552`) and on a non-CGameObject parent (`:1614`); parked 60 s then logged as "mirror never spawned" |
| `:1486-1487` | returns 0 = not resolvable, caller parks | `xrr_handle_item_move` drops the fact instead (`:1768-1774`) |
| `:1417-1418` | false = no entity or mismatch, caller spawns instead | two more false exits where an entity exists at the id; "spawn instead" then mints an identity-less duplicate |
| `h:150-152`, `xrr_patch_quests.script:990` | CONSUME exists because the owner refuses DESTROY | receiver releases regardless of holder (`:1840-1844`) |
| `h:91-93`, `h:36-37` | emits ITEM_REMOVE(DESTROY) | emits CONSUME inside the window (`removal_cause_for`) |
| `h:153-155`, `:99-100` | arm once, before on_complete; two sites | re-armed per candidate inside a loop (`xrr_possession.cpp:1698`) |
| `:199-200` | link returns false silently on two exits | four exits, one loud |
| `:1660-1662` | describes the sentinel decode | sits above the raw-zero rejection, a different value |
| `:121-123` | section banner "Peer-side identity" | no code under it |
| `xrr_world_objects.h:48, :52` | cleared by this file's clear/reset_maps | called from `xrr_net_manager.cpp:1604` and `xrr_net_level_change.cpp:158`, independently |
| `h:68-72` | declares `xrr_item_condition_cap_clear` | defined and called entirely in `net/`; nothing here touches it |
| `h:142-143` | `spawn_seam` set by the two ITEM_SPAWN emitters | four emit paths; the two join paths bypass suppression |
| `h:22-26` | taken hook: item momentarily free-standing | silent parented drop at `:1066`, no diagnostic |
| `:437-439` | level-static explosives are the hazard | the all.spawn-duplicate hazard applies to every static item; the load-bearing "explosives are the only loose all.spawn item" claim is 1500 lines away (`:1984-1987`) |

## 6. Concerns this file holds

1. Suppression ledger (`s_suppress`, `spawn_only`/`spawn_seam`, the pop)
2. Quest-consume window and the removal-cause byte
3. Channel membership (`is_ground_item_se`, thrown bolt/grenade, planted mines)
4. Parent classification (nine predicates)
5. Wire encoders (spawn, move with per-recipient fan-out, remove, state)
6. Host engine seams (reject, taken, offline, destroy, online, created, released, arrived)
7. Creation-seam deferral (`s_pending_creations` and its four scanners)
8. Join bulk, ground items
9. Join bulk, player inventories (the file's only hardcoded section, `device_torch`)
10. Explosive-prop authoritative reconcile (the file's only destructive reconcile)
11. Peer spawn arms (ground, parented, link, release)
12. Peer physics placement (`s_pending_fixups`, `s_spawn_fixed`, `item_is_fixed`)
13. Peer precache deferral (`s_deferred_online`, `s_postload_frames`)
14. Peer retry queues (parented spawn, in-flight move) and the STATE-into-parked merge
15. Peer fact handlers
16. Snapshot capture (`xrr_item_snapshot_of_se`, the one genuinely two-sided utility)
17. Diagnostics (three census families, six capped counters)
18. Lifecycle plumbing (the unsided tick, the twin clears)

## 7. Shape of a split (proposal only)

- **`xrr_item_facts_host`** — 2, 3, 5, 6, 7, and the host half of 18. One gate preamble.
  One writer per message; the join senders call it rather than re-encoding. The reject
  hook stops routing possession settlement; that call moves to the possession module's
  own reject seam. Offline/destroy/online chain to world-objects at the single dispatch
  point that already does it for online.
- **`xrr_item_facts_peer`** — 11, 15, 14, 12, 13, and the peer half of 18. One
  entity-resolution preamble shared by the four handlers, one parent resolver, one
  spawn-with-snapshot call that owns flCanSave and props. The parented spawn gets the
  re-parent arm the world direction already has, via the verb.
- **`xrr_item_join`** — 8, 9, 10. Bulk shapes that call the host writer and the peer
  applier through an API shaped for bulk, not through defaulted parameters.
- **Parent classification as one table**, consulted by the host's emit gate and the
  peer's accept gate, with one registry question, not two.
- **Queues as one shape**: struct, deadline unit, drain, expiry log, fingerprint, and one
  clear site. `s_spawn_fixed` joins them or gets a TTL.
- **Diag on `log_budget`**, counters declared beside their writers.
- **The removal-reason byte** either regains a receiver branch per value or shrinks to
  what is read: OFFLINE or not. Same test for `fixed` on parented facts.

The behaviour findings in §1 do not depend on the split and can land first, each as its
own commit against its own gate.
