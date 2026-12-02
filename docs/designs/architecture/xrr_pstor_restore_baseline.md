# The pstor baseline: restore and first report

Status: approved; the hardening and the F1 fix are built, not run in-game †; option 3's
`save_load_cut` extension is not built. **†** marks what was not run in-game.

Track F step 2 of [xrr_network_architecture.md](xrr_network_architecture.md#6-migration) (rule C4,
"The pstor baseline").

## Summary

The step assumed that a peer's own pstor key can arrive before the actor exists, fail to apply, and
so stay out of the reporter's baseline, which the step would fix by applying the key later. The
actor-state hold already prevents that: the whole restore is held and replayed at the actor's
first update. A scripted run shows the order. No park is needed. What is left:

- **Hardening.** A few data faults can still leave a key unapplied. Applying it later fails the
  same way. The restore skips a bad entry instead of abandoning the chunk, and logs every key it
  did not apply (built †). Peer-only, no wire change.
- **A real defect found on the way (F1).** When the join's task bulk lands after the first update,
  the first report runs while `task_info` is empty. That report deletes the peer's restored
  own-field task keys on the host, and it erases the peer's record of the host's task fields, so
  the next report sends host-owned fields to the host's PeerDb as the peer's own (confirmed by
  reading the code, §6; not reproduced in-game †: the run's counts fit it, the log names no
  keys). Fix: no report before
  the join completes, except on a boot that keeps its own world (built †). Peer-only, no wire
  change.

## 1. The problem as stated

`handle_restore` (`sync/xrr_peer_pstor.cpp`) puts only the keys it applied into the baseline. It
does this on purpose: an unapplied key in the baseline would diff as a delete on the next report,
and the delete would erase the host's copy. The step's direction was to apply such a key later,
not to record it. Its gate: a pstor key that arrived before the actor existed is present after the
peer's first update.

## 2. The mechanism today

### Channels

| Channel | Writer (host) | Apply (peer) | What it carries |
|---|---|---|---|
| `JOIN_ACTOR_PSTOR` | `XrrJoinSync::actor_pstor` (`sync/xrr_join_sync.cpp`): `is_essential && !is_local_task_key` | `handle_join_actor_pstor` (`net/xrr_rpc_join.cpp`) → `xrr_pstor_apply_host_value` | the host's essential keys; under a task-id table it records the delivery in `host_baseline` |
| `TASK_UPDATE` rider | `write_task_pstor_family` (`net/xrr_rpc_pda.cpp`), all three suffixes, an absent key as `PSTOR_NIL` | `apply_task_pstor_family` → `xrr_pstor_apply_host_value` | one task's family, merged field by field |
| `PEER_PSTOR` `RESTORE` | `xrr_peer_pstor_send_restore`, from the PeerDb bucket, chunked, then a count-0 terminator | `handle_restore`: `apply_own_overlay` for a task-id key, `pstor_apply_actor_var` otherwise | the peer's own keys |
| `PEER_PSTOR` `DELTA` | the peer's `report` (`xrr_peer_pstor_tick` every 5 s; `xrr_peer_pstor_flush` at `LOAD_LEVEL` and session end) | `handle_delta` → `xrr_pstor_store_delta_entries` | the peer's changes and deletes against its baseline |

### Send order

`xrr_level_send_world_create` (`net/xrr_net_send_level.cpp`) sends `WORLD_CREATE`, then
`xrr_send_actor_snapshot` (`sync/xrr_join_sync.cpp`) on the same reliable stream: info portions,
NPC infos, `JOIN_ACTOR_PSTOR`, the `RESTORE` chunks and their terminator, and `SNAPSHOT_END`. The
task bulk is not part of the snapshot. `sync_join_all` (`player/xrr_player_manager.cpp`) sends it on
the host's `CLIENT_READY` as Phase A, ahead of `JOIN_PRE_COMPLETE`. The peer sends `CLIENT_READY`
from `on_local_actor_net_spawned` (`net/xrr_net_send_level.cpp`), at the actor's net spawn, before
its first update.

### The baseline's lifetime

`PeerPstorWorldState` (`armed`, `baseline`, `host_baseline`) is `XrrPerWorld`. `handle_load_level`
ends the world after `xrr_dispatch_join_down` has flushed the old one. The `RESTORE` terminator arms
the reporter and sets `next_report_ms = 0` (session-scoped), so the first report runs on the first
frame `reports_open` holds: the join has completed, or the peer keeps its own world. `report` commits to the baseline the entries of each chunk that was sent, up to the first failed one.

## 3. The gate's case is closed by the actor-state hold

`is_actor_state_msg` (`net/xrr_net_rpc.cpp`) lists `JOIN_INFO_PORTIONS`, `INFO_PORTION_DISABLE`,
`JOIN_ACTOR_PSTOR`, every `PEER_PSTOR` sub-action, `JOIN_TASK_BULK` and `JOIN_PRE_COMPLETE`. While
the world is not open, `peer_holds_actor_state` holds each of them (`XrrWorldEntry::hold_actor_state`),
or puts it behind a deferred `LOAD_LEVEL` in the deferral. `XrrNetManager::on_world_pass_begin` opens the
world at the start of the scheduler pass that runs the binder's first update. It takes the
held group and dispatches it in arrival order, ahead of every `actor_on_first_update` reader. The
restore therefore always meets a live `db.actor`. Every `LOAD_LEVEL` branch that builds a world
leaves the game not loaded before the snapshot behind it is read (`handle_load_level`).
The one exception is a refused ChangeLevel, which keeps the world loaded. Its `RESTORE` dispatches
live under `keeps_own_world()`, which only seeds the baseline.

Run by script (`save_load_cut`, base_pass suite, a host save load with the peer on a fresh rejoin).
The peer log shows, in order:

```
[xrRazom] SNAPSHOT_END held — actor snapshot complete
[xrRazom] set_game_loaded(true)  was=false  queue=439  is_host=0
[xrRazom] JoinActorPstor: applied 19/19 entries
[xrRazom][PeerPstor] restore: applied 2 keys — reporter armed
[xrRazom] SNAPSHOT_END received — actor snapshot complete
[xrRazom] JOIN_PRE_COMPLETE received  game_loaded=1  level=l05_bar
[xrRazom] actor-state hold: replayed 27 before first update
[xrr_test][peer] PASS peer restored from the loaded save
```

The log is from a run before the engine took the world live itself, when the replay ran inside Lua's
raise; now it runs as the world opens, and `set_game_loaded(true)`, logged once the pass ends,
follows the `replayed` line. The `replayed` line is printed after the replay loop, so it closes the group. The test's key was
in the bucket the host sent (`restore → <nick>: 2 keys`), was held about 1.3 s before the first
update, and was present on the peer afterwards. That is the step's gate, already passing. The
comment in `handle_restore` names only the delete as the reason for baselining applied keys.

## 4. What can still leave a key unapplied

Each of these is a data fault, not a timing fault:

- **The value decodes to nil.** An unknown tag or a `PSTOR_NIL` (`pstor_read_value`,
  `sync/xrr_pstor_serialize.cpp`), so `pstor_apply_actor_var` returns false. Besides a corrupt
  sidecar, the capture itself can produce one: `collect_capturable` skips only function, userdata
  and thread values, and `pstor_write_value` writes `PSTOR_NIL` for any other type it does not
  know (a light userdata, a LuaJIT cdata). The host stores that one byte, and the key never applies.
- **An own-field overlay over a non-table.** `apply_own_overlay` returns false when the live value
  is a table and the stored one is not, for example stale data under a changed task ltx.
- **An empty key or a zero-length value.** `handle_restore` skips such an entry and logs
  `malformed entry`, rather than dropping the rest of the chunk. The terminator is
  a separate message, so the reporter arms either way. The host's store never admits either (`xrr_pstor_admit`, `xrr_pstor_store_delta_entries`),
  but the PeerDb loader (`XrrPeerDb::load`, `player/xrr_peer_db.cpp`) accepts both from the
  `.xrr_peers` sidecar.
- **`save_var` fails.** `pstor_apply_actor_var` returns the pcall's result, so a Lua error counts as
  not applied. The opposite also happens: `_g.save_var` returns without storing anything when
  `db.storage[id]` is missing, or, without marshal (`USE_MARSHAL = marshal ~= nil`), for a table,
  and that still counts as applied. Under the hold, `db.storage[0]` exists, so the first case does
  not occur. The second is a build without marshal, where tables do not persist anyway.

What becomes of an unapplied key: it is not in the baseline, so no report names it, and the host
keeps its copy and sends it again at every restore, where it fails again and is logged
(`restore: '<key>' not applied — the host keeps its copy`). On a ChangeLevel boot,
every restored key is baselined without being applied (`keeps_own_world()`). The first report then
deletes any key the peer's own save lacks. This is intended: the peer's reloaded pstor is newer
than the `RESTORE`.

## 5. Options

1. **Hold the whole restore until the actor exists.** This is what the actor-state hold already
   does (§3). Nothing to build.
2. **Park unapplied keys and retry later.** Rejected. Every remaining cause is in the bytes, so a
   retry fails the same way and the park never drains. It would add a per-world queue, a drain
   point and a deadline question, and fix nothing.
3. **Harden the restore.** Chosen, built as cut below †:
   - keep "applied keys only";
   - correct the comment;
   - skip a bad entry instead of abandoning the chunk;
   - log each key that did not apply.

### The cut (option 3)

In `handle_restore`, read the value bytes before testing the entry, so an empty key can be
skipped without losing the stream position, and replace the `return` with `continue`:

```cpp
XrrStrView key = rd.r_str();
const u16 len = rd.r_u16();
if (!rd.good()) return;
xr_vector<u8> value(len);
if (len) rd.r_raw(value.data(), len);
if (!rd.good()) return;
if (key.len == 0 || len == 0)
{
    Msg("![xrRazom][PeerPstor] restore: malformed entry (key %u B, value %u B) — skipped", key.len, len);
    continue;
}
```

After the apply, add an `else` branch that logs `restore: '<key>' not applied — the host keeps
its copy`. The comment above the apply becomes: "Applied keys only: an unapplied one would diff as
a delete and erase the host's copy." A truncated chunk (`!rd.good()`) still returns, because
nothing after it can be parsed.

### Gate (option 3)

Not built. The arrival proof and an own plain key present after the first update are checked by
`pstor_first_report.lua` (§6), on a rejoin rather than a save load †; the table-valued `KEY3` is
not covered anywhere.

Extend `tools/xrr_test/tests/save_load_cut.lua`. An unchanged report logs nothing, so the checks
read the host's sidecar and look for the absence of a delete line:

- **Arrival proof.** The peer reads its own log after the last `LOAD_LEVEL |`. It checks that
  `SNAPSHOT_END held` and `restore: applied` come in that order before `actor-state hold: replayed`,
  which closes the group, and that `set_game_loaded(true)` follows it.
- **A table-valued own key.** `KEY3`, a non-essential key holding a table (`{ a = 1, b = "x" }`),
  is set with `KEY1` before the save. It must be restored equal field by field. A task-id table is
  not suitable, because its own fields are deleted legitimately once the host's delivery covers
  them.
- **No delete in the first report.** No `[PeerPstor] report(` line with a non-zero `deleted` may
  appear between the replay and the peer's check. The test's own deletion of `KEY1` comes later.
  On the host, `SAVE_AFTER`'s sidecar still holds `KEY3`.

## 6. F1: the first report runs before the task bulk

### Mechanism

The terminator arms the reporter during the replay, and the first report runs on the next live
frame. `collect_capturable` classifies task-id keys against `task_info` (`live_task_ids`), which
only `JOIN_TASK_BULK` fills on a fresh boot. The bulk normally arrives inside the held group,
because `CLIENT_READY` leaves at net spawn. It arrives late when the host holds that
`CLIENT_READY`: `host_holds_client_ready` (`net/xrr_net_rpc.cpp`) defers it until
`xrr_item_mdata_ready`, which is the state right after a host save load. A report that runs in this
window, with `task_info` empty:

1. **Erases every task-id entry of `host_baseline`** (the loop at the top of `collect_capturable`),
   because no task is live.
2. **Deletes every restored own-field task-id key on the host**, because it is in the baseline but
   not captured.

Once the bulk lands, `push_own_fields` finds no host fields for those keys. The next report
therefore sends the host's whole task tables as the peer's own fields. The host stores them in the
peer's PeerDb bucket. A later `TASK_UPDATE` rider, or the next join's `JOIN_ACTOR_PSTOR`, restores
`host_baseline`. The capture then finds no own field, and the report deletes the key on the host.
This is the correct end state, but by then the peer's real own fields are gone. In the meantime, a
restore of the polluted bucket runs `apply_own_overlay`, which puts back on the peer every field
the host's live table lacks, including a field the host has since dropped †.

`report`'s rule of committing to the baseline only the entries of the chunks that were sent does not
change any of this. That rule only matters when a send fails, and these deletes and adds are sent
successfully.

The path, read in the code: the terminator in `handle_restore` sets `armed` and
`next_report_ms = 0`; `XrrNetManager::tick_peer` runs `run_peer_frame_polls` on every live frame,
the load-screen hold included, so `xrr_peer_pstor_tick` calls `report` on the first frame after the
replay. In `report`, a baselined key that `collect_capturable` did not name goes out with a zero
length, and the host's `handle_delta` erases it (`xrr_pstor_store_delta_entries`). The bulk fills
`task_info` synchronously (`OnJoinTask` → `apply_remote_task` → vanilla `give_task`), and
`JOIN_PRE_COMPLETE` follows it on the same reliable stream (`sync_join_all`).

### Evidence

Run by script (base_pass suite, the cross-level save load between `peer_leaves` and
`corpse_gates`). The host log shows `CLIENT_READY deferred (m_data prime pending)`. The peer log
shows `actor-state hold: replayed 24 before first update`, and only 1.2 s later
`JOIN_PRE_COMPLETE received  game_loaded=1  level=zaton`. One report period after the replay, the
peer reports `report(tick): 7 keys, 0 deleted (949 B, 8 held)` (host: `stored 5 keys` and
`stored 2 keys`). No fresh boot of the run whose bulk replayed inside the hold shows such an add: their
first reports add at most one 9-byte key. The one exception is the delete of five keys described
below.

Later, two riders log `task 'esc_m_trader_task_2' merged: 5 host fields, 0 own kept` and the
matching line for `jup_b220_trapper_task_2`. These are followed by
`report(tick): 0 keys, 2 deleted (0 B, 6 held)`.

At the peer's next rejoin, the host sends `restore → <nick>: 6 keys`, the peer logs
`restore: applied 6 keys`, and the first report deletes five of them:
`report(tick): 0 keys, 5 deleted (0 B, 1 held)` (host: `stored 0 keys, 5 deleted (1 held)`). No
report adds them back.

The log names no keys, so reading this chain as F1's pollution is an inference. It fits every
count. The other half, a restored own-field task key deleted and then sent again after the bulk,
does not appear in this run: the one boot that had the window restored a single key, which was not
a task key.

### Fix options

1. **No report before the join completes, unless the boot keeps its own world.** Chosen, built †.
   `xrr_peer_pstor_tick` and `xrr_peer_pstor_flush` also require `reports_open`:
   `xrr_world_entry().keeps_own_world() || peer.net.is_join_complete()`. The tick tests it before
   the timer, so a held report moves neither the baseline nor `host_baseline`, and the first report
   after the join runs at once, as a delta against the restored baseline, which is what the host
   holds.
   `is_join_complete()` reads `XrrWorldEntry::joined()`, raised by `JOIN_PRE_COMPLETE`, which
   follows the task bulk in Phase A. This covers both halves of the mechanism at their one cause.
   The exemption is needed: a refused ChangeLevel stays `LiveUnjoined` for the rest of that world
   (`handle_load_level`; in the run, the next phase edge is `LiveUnjoined -> Idle (session end)`),
   so `joined()` alone would silence its reporter. On a ChangeLevel, `task_info` is the peer's own,
   from its reload or its unchanged world, so the capture's classification is valid there before
   the bulk. Cost: a fresh boot's flush at a `LOAD_LEVEL`, or at session end, that comes before the
   join completes is skipped. A change the peer made in that second is lost, and its restored keys
   stay on the host. The session-end flush after a `SESSION_RESET` is skipped too: it leaves a
   joined world `LiveUnjoined`, and the host it would reach has ended its session or loaded a save
   without this peer.
2. **Never delete a baselined task-id key before the bulk.** Rejected. It does not stop the erase
   of `host_baseline`, so the pollution remains.
3. **Keep `host_baseline` while `task_info` is empty.** Rejected. It does not stop the deletes, and
   it adds a second "is the bulk in" test inside the capture.

### Test

`tools/xrr_test/tests/pstor_first_report.lua`, host + peer, save `test_place`; written, not run †.
The host gives `simulation_task_1` and puts a field of its own in `pstor[simulation_task_1]`; the
peer adds an own field to that table and an own plain key. The host checks its sidecar holds both
own entries and not its field, arms `xrr_test_hold_client_ready`, and the peer rejoins; the host
releases the hold 15 s after the held `CLIENT_READY`. Checks:

- peer: `SNAPSHOT_END held`, `set_game_loaded(true)`, `restore: applied` and `actor-state hold:
  replayed` in that order; `JOIN_PRE_COMPLETE received` after the replay (else the window never
  opened); no `[PeerPstor] report(` line between the two; the plain key, the own field and the
  host's field present on the peer;
- host: no `[PeerPstor] <nick>: stored` line between the rejoin's `restore →` and the hold's
  release; the sidecar after the rejoin keeps both own entries and lacks the host's field.

The own field alone would not tell the builds apart: without the fix it is deleted and then sent
again with the host's field. The window checks and the host's field in the sidecar fail on such a
build. Not in a suite: the peer leaves and rejoins inside the world, and it saves twice.

## 7. Open questions

1. **An undecodable value.** Delete it on the host at restore, or keep it forever? Today it is kept
   and sent again at every restore. With the cut, it is also logged each time.
2. **PeerDb load.** Reject empty keys and zero-length values when the sidecar loads, as the wire
   path already does?
3. **The world-swap edge, not traced.** Can a dying world's late first update take a held group that
   belongs to the next world? That would arm the reporter on a baseline the new Lua VM lacks and
   delete in bulk. Guards seen so far:
   - `peer_holds_actor_state` sends a message to the deferral when a `LOAD_LEVEL` is deferred;
   - `peer_defers_boot_msg` defers a `LOAD_LEVEL` while a boot is in progress;
   - the hold is dropped at every dispatched `LOAD_LEVEL` (`handle_load_level`) and when a boot is
     superseded (`boot_abort_superseded`).

   The queued-rejoin and `Superseded` edges of `XrrWorldEntry::enter` are not read.
4. **Key names in a report's delete line?** The five-key delete above could not be attributed. One
   more `Msg` per deleted key at the first report after arming would make the next one readable.
