# Issue 62 — wire-shape audit: handoff

Branch `refactor/wire-shapes`, off `develop` at `c0878e475`. Eight commits.
Written 2026-09-17 so the remaining work can be picked up cold.

Issue: <https://github.com/Riabkov/xray-monolith-xrRazom/issues/62> — give each
recurring request form one struct with `write`/`read` adjacent, the way
`core/xrr_hit_wire.h` does. Routing stays with the message; the struct is the
payload a domain speaks.

## Done (steps 1–5a)

| commit | what |
| --- | --- |
| `339e2e403` | `w_vec3`/`r_vec3`, `w_quat`/`r_quat`, `w_quat_q8`/`r_quat_q8` in `core/xrr_buf.h`; 79 component-wise sites |
| `86ed8f4b7` | `PendingMirrorSpawn::write/read`; deleted `skip_mirror_spawn_entry` |
| `063112669` | both mirror-spawn senders through `xrr_fill_creature_record`; the pose actually lands |
| `618ee9eef` | deleted `PendingMirrorSetup::visual`, dead since the commit that created it |
| `7d3f2651b` | truncated spawn bulk stops at the first bad record |
| `173e9c151` | `PeerInventoryItem::write_entry/read_entry` |
| `3d0eb1783` | `XrrTeleportWire`, `XrrJoinSync::TaskShadowMeta`, `SquadEntry` (upsert + move) |
| `3f050a4b3` | `core/xrr_section_placement.h` — one form for six messages; `w_str(const XrrStrView&)` |

**Tally so far:** ~45 hand-written field lists collapsed into ~17 write/read
pairs, plus four serializer primitives.

Every commit is byte-identical on the wire except `063112669`, which is the one
behaviour change (mirror spawn pose / initial state).

**GAMMA-verified 2026-09-17** through `3d0eb1783`: NPCs on join, online and
fresh spawn all fine; zero `![xrRazom]` lines, zero malformed-message logs, zero
deferred-queue drops on host or peer. `3f050a4b3` landed after that run.

## Remaining (step 5b) — all the same job

Each is "N hand-written copies of one field list → one struct with `write`/`read`
adjacent". None needs a proto bump; all must come out byte-identical.

1. **`MONEY_TRANSFER`** — best effort/payoff. Payload `u8 kind, u64 sender,
   u64 target, str nick, u32 amount` written out **four times** inside
   `net/xrr_rpc_player_sync.cpp` (~`:1110`, `:1123`, `:1192`, `:1204`) plus one
   reader. Entirely file-local: a file-static struct fixes it, no header churn.
2. **Emission** — 14 fields (`is_psy`, `active`, a 6-field Y/M/D/h/mi/s anchor,
   `delta`, a second 6-field anchor). Writers `net/xrr_rpc_world.cpp`
   `xrr_world_send_emission_psy` and `sync/xrr_join_sync.cpp` `emission`'s
   lambda; readers `xrr_rpc_world.cpp` `handle_emission` and
   `handle_emission_sync_with`. The **game-time anchor alone appears 8×** — it
   deserves its own small form, probably in `core/`. `EMISSION_SYNC_WITH` is
   exactly `netid` + the `EMISSION` payload, which is the issue's model verbatim.
3. **`PHYS_IMPULSE`** — 9 fields written twice in `sync/xrr_physics_sync.cpp`
   (~`:1168` relay, ~`:1190` origin); the relay is a re-encode of what was just
   decoded, so it should re-write the struct it read.
4. **Artifact paths** — the whole Lua-table→wire extraction loop duplicated for
   the *same* message: `sync/xrr_alife_send.cpp` ~`:186` and
   `sync/xrr_join_sync.cpp` ~`:750`.
5. **Twin-writer pairs** — two writers differing only in the send call: monster
   ability (`net/xrr_rpc_monster_ability.cpp` ~`:47`/`:69`), telekinesis grab
   (`sync/xrr_telekinesis_sync.cpp` ~`:48`/`:71`), corpse drag
   (`sync/xrr_corpse_sync.cpp` ~`:422`/`:441`).
6. **`xrr_pda_send_stat_increment_all`** (`net/xrr_rpc_pda.cpp` ~`:494`) is
   literally `xrr_pda_send_stat_increment(mgr, 0, …)`. Delete and forward.

### Follow-up the last review asked for

Thread `const XrrSectionPlacement&` through `recv_join_stash_spot` /
`recv_delta_stash_add` / `apply_add`. Today the stash sites build the struct and
splay it straight back into eight loose arguments, so the wire shape is stated
once but the data flow still is not.

## How to verify (do not skip — this is what caught the real bugs)

Two checks, and you need **both**:

1. **Per form, per direction** — the proof. Extract the ordered serializer-call
   token list from every HEAD copy and from each new definition; require all
   equal. A residue check cannot see a *compensating* change (one side losing a
   write while gaining another), which is exactly the failure a
   one-writer/many-readers collapse invites.
2. **Per file, by residue** — the second opinion. Strip the record from HEAD and
   from the tree, compare remainders, and **watch the leftover count reach
   zero**. That count is what finds users nobody knew about: it is how
   `PEER_STASH_DEPLOY` turned up as a sixth speaker of a form that review and I
   both thought had four.

Working scripts from this session are in the session scratchpad
(`step4_perform.py`, `step5.py`, `step5_residue.py`, `findform.py`); they are
~60 lines each and quicker to re-derive than to hunt down.

Gotchas that cost time:

- `git show HEAD:<path>` returns the **LF-normalized blob** — HEAD anchors must
  never contain `\r\n`.
- A record's token list can be byte-identical to an unrelated message's tail
  (the task shadow meta vs `MAP_SPOT_STASH_ADD`), so match counts are not
  instance counts.
- **`check-cpp.ps1` with no arguments only compiles MODIFIED `.cpp` files.** For
  a header edit that covers almost nothing — pass the fanout explicitly.
- `check-cpp` runs at `/W1`, so it cannot report unused locals (C4101 is level
  3, C4189 level 4). Add `/w14101 /w14189` when that matters.
- Edit source with the file tools, not scripts. Scripted `str.replace` without a
  uniqueness assert is how a stray fragment lands mid-file unnoticed.

## Parked — do not fold into a refactor commit

Both are truncated-payload hardening. Neither is reachable without a modified
peer client (GNS delivers whole messages or none), so both are hardening, not
live bugs. The user parked them 2026-09-17 as not-understood-enough to
authorise: **re-explain before touching.**

1. Wire-controlled `reserve` + a missing `rd.good()`:
   `net/xrr_rpc_player_sync.cpp` `handle_player_inventory` reserves from an
   unvalidated `u16` (136 B/element, measured → 8.5 MiB from a 7-byte message)
   and then calls `store_inventory` with **no** `rd.good()` check, replacing the
   host's whole stored inventory for that peer with one blank entry. Its twin at
   `net/xrr_rpc_join.cpp` already guards with `if (rd.ok && rd.p < rd.end)`.
   Fix shape: `reserve(_min<size_t>(count, rd.remaining() / 22))` — 22 bytes is
   the minimum encoded entry — plus the missing guard.
2. `net/xrr_rpc_join.cpp` `handle_join_task_bulk` loops the wire count with no
   `rd.good()` guard, so a truncated `JOIN_TASKS` fires `OnJoinTask` `count`
   times with an empty section. One line now that `read()` returns `bool`.

Related, also unclaimed: `[[nodiscard]]` on the wire structs' `read()` would turn
the six discarded bools into diagnostics — but acting on them *is* the parked
class, so it waits. And `sync/xrr_pda_stash.cpp` (~`:337`, `:519`) assigns
`se->s_name.c_str()` straight into a `std::string`, which is UB for an unset
`shared_str` — the hazard `xrr_wire_str` exists to absorb.

## Still untested in-game

From the 2026-09-17 GAMMA run, unexercised and worth a deliberate pass: an actual
**teleport** (confirm you *move* — the apply path logs nothing, so a silent
failure looks identical in the log), an assault-task `TASK_ENEMY_SPOT`,
`ENTITY_RELEASED` teardown, and everything in `3f050a4b3` (stash spots and
`PEER_STASH_DEPLOY`). `SyncJoinStashSpots` ran twice in that session, so the
stash paths are live in that save.
