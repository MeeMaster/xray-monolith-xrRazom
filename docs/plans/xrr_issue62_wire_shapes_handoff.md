# Issue 62 — wire-shape audit: handoff

Branch `refactor/wire-shapes`, off `develop` at `c0878e475`. Twenty-one commits.
Written 2026-09-17, brought up to date 2026-09-18 when step 5b landed.

Issue: <https://github.com/Riabkov/xray-monolith-xrRazom/issues/62> — give each
recurring request form one struct with `write`/`read` adjacent, the way
`core/xrr_hit_wire.h` does. Routing stays with the message; the struct is the
payload a domain speaks.

**Status:** every item the audit listed is done. One follow-up from review is
still open (below), plus the parked hardening items, which were never in scope.

## Done

### Steps 1–5a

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

### Step 5b

| commit | what |
| --- | --- |
| `f327d55eb` | `XrrMoneyWire` — 4 writers + 1 reader; the host's relay re-writes the record it read |
| `6aa3a61a2` | `core/xrr_emission_wire.h`: `XrrEmissionWire` + `XrrGameTimeAnchor` (the anchor appeared 8×); `EMISSION_SYNC_WITH` = netid + the same payload; one `push_emission` for both handlers |
| `8e0181184` | `XrrPhysImpulseWire`; the relay forwards the kick it just read |
| `d7b18a503` | `XrrArtifactPathWire` + `xrr_write_artifact_path_entry` — the Lua pull and the write, once, for both framings |
| `b7035829f` | monster ability, telekinesis grab and corpse drag each one struct; corpse drag's two edges one sender; `xrr_pda_send_stat_increment_all` deleted (the Lua name forwards with target 0) |

### Found by review of step 5b

| commit | what |
| --- | --- |
| `b7e8927a2` | `xrr_str_view(pcstr)` in `xrr_buf.h` — five hand-rolled pcstr→view copies |
| `cb9008a75` | telekinesis grab records filled by name, not by brace position |
| `f49c31cf4` | `MONSTER_ABILITY_EFFECT` drops `intensity` — decoded and never read since the commit that added it |
| `7e670a517` | peer stomp reads the pseudogiant's own config off the mirror instead of hard-coded values |
| `6a1876f16` | `PHYS_IMPULSE` and `MONSTER_ABILITY_EFFECT` handlers drop a truncated record |
| `214453b01` | a peer takes the stomp through the player's path on its own machine (see below) |

**Tally:** roughly 70 hand-written field lists collapsed into about 25 write/read
pairs, plus the serializer primitives and `xrr_str_view`.

## What is not byte-identical

Everything on the branch is wire-identical except:

- `063112669` — mirror spawn pose / initial state now actually applies. The
  same commit's crow entry in `ALIFE_ONLINE_BULK` now carries the crow's own
  `lvid`/`gvid` instead of the host actor's, matching the runtime sender. And
  the runtime `ALIFE_ENTITY_ONLINE` record now says what the join bulk always
  said: `planner_state` 255 (was 0 — a runtime-minted stalker no longer gets a
  spawn-time planner override of 0; its first `STALKER_PLANNER_EDGE` fires on
  the first tick regardless, the sent baseline being unknown), `invulnerable`
  live (was a constant 0), movement Stand (was Walk). The crow's pose bytes are
  the neutral defaults (was zeros); the receiver reads them for stalkers only.
- `f49c31cf4` — `MONSTER_ABILITY_EFFECT` is 19 bytes instead of 20. **No
  protocol bump**, by the rule for unpublished branches: host and peer must run
  the same build, or the stale side mis-parses this one message instead of being
  refused at the handshake.
- `7e670a517` + `214453b01` — the stomp, below.
- `6a1876f16` — only differs on a malformed (truncated) message.
- `f327d55eb` — the money relay forwards the received `kind` byte, and writes the
  nick by length rather than re-`strlen`ing it. Identical for every sender we
  have; differs only for a peer sending a kind we never mint, or a NUL inside a
  nickname.

### The stomp

Vanilla's stomp hurts things two ways: an object blast over a hard-coded 15 m
that skips the actor, and a separate player block that a jump dodges. A peer's
avatar is an actor that isn't id 0, so it used to take the blast and never the
player block. Now the blast skips avatars like the actor, and
`xrr_on_pseudogiant_stomp` sends `ME_STOMP_HIT` to every avatar within the
stomp's own range plus the avatar it targets wherever that stands (vanilla
stomps its target unconditionally; past range the value clamps to zero but the
slowdown lands). The peer plays the sound off its mirror and runs
`CPseudoGigant::stomp_player` on it — vanilla's player block, lifted into one
method so the peer path is that code and not a copy: its own jump test,
effectors, slowdown, the hit through `u_EventSend` like the host's. When the
mirror cannot be resolved (still in the spawn drain, or offline on the peer) the
bare hit still lands with the actor as its own attacker, since the host applied
none. Effect: jumping dodges, a peer at 15–20 m is no longer skipped,
`pseudogiant_can_damage_objects_on_stomp 0` no longer makes peers immune, and
the stomp stops drawing claw marks. Bystanders are hit on purpose, and with
peers in the session that includes the host's own player: it takes the block by
range too, not only as the target, so every player in range gets the same stomp
on every machine. **Tested in-game 2026-09-18** with the effector copy the
handler carried at the time; the `stomp_player` lift, the always-send for the
target, the unresolved-mirror fallback and the host-player rule came after that
run and are untested.

## Remaining

### Follow-up the step-5a review asked for

Thread `const XrrSectionPlacement&` through `recv_join_stash_spot` /
`recv_delta_stash_add` / `apply_add` (`sync/xrr_pda_stash.cpp`). Today the stash
sites build the struct and splay it straight back into eight loose arguments, so
the wire shape is stated once but the data flow still is not.

### Found along the way — not issue 62

- **Claw marks on every relayed melee-shaped hit.** `xrr_handle_npc_hit_peer`
  (`net/xrr_rpc_npc_hit.cpp`) draws monster claws + `effBigMonsterHit` + a
  movement lock on any relayed `Wound` or `Strike` hit, so a stalker's knife and
  a thrown prop show claw marks. Vanilla draws them only in
  `CBaseMonster::HitEntity`. Agreed fix, **deferred by the user**: decide on the
  peer, with no new message — claws when the attacker resolves to a
  `CBaseMonster` mirror, the hit is `Wound`, and the weapon is the attacker
  itself, with the effector section from the mirror's `actor_hit_effect`. That
  matches vanilla exactly today: `HitEntity` defaults to `Wound` + marks, its
  only marks-off call (burer gravi) is also its only `Strike`, the overrides pass
  both through, `CBaseMonster::Hit_Wound` has no callers, and rats are not
  `CBaseMonster`s.
- **Stomp parity still open:** dust and grass play only on the host, and the
  sound reaches only peers inside the stomp's range, so a peer watching from
  farther away sees a silent stomp.
- `controller_psy_hit.cpp` (`:172`, `:206`) still says
  `MONSTER_ABILITY_EFFECT (0x32)`; table rows carry no fixed wire value any more.
- The Lua binding `SendStatIncrementAll` has no script caller. Kept for now on
  purpose — it may be surface a mod patch uses.

## How to verify (do not skip — this is what caught the real bugs)

Two checks, and you need **both**:

1. **Per form, per direction** — the proof. Extract the ordered serializer-call
   token list from every HEAD copy and from each new definition; require all
   equal, with `w_vec3`/`r_vec3` and any nested struct's `write`/`read` expanded
   to their components. A residue check cannot see a *compensating* change (one
   side losing a write while gaining another), which is exactly the failure a
   one-writer/many-readers collapse invites.
2. **Per file, by residue** — the second opinion. Count every contiguous
   occurrence of the flat form in HEAD and in the tree, locate each survivor, and
   **watch the leftover count outside the new definition reach zero**. That count
   is what finds users nobody knew about: it is how `PEER_STASH_DEPLOY` turned up
   as a sixth speaker of a form that review and I both thought had four.

For step 5b a third pass closed it out: the per-file multiset of serializer
tokens, HEAD vs tree, with every `+`/`-` accounted for by an intended collapse —
which proves nothing *else* moved.

The tooling is a ~100-line Python token scanner over `git show HEAD:<path>` and
the tree (every `.w_*(`/`.r_*(` call, plus struct `.write(`/`.read(` as opaque
tokens); quicker to re-derive than to keep.

Gotchas that cost time:

- `git show HEAD:<path>` returns the **LF-normalized blob** — HEAD anchors must
  never contain `\r\n`.
- A record's token list can be byte-identical to an unrelated message's tail
  (the task shadow meta vs `MAP_SPOT_STASH_ADD`; item snapshots vs the game-time
  anchor), so match counts are not instance counts — locate every hit.
- **`check-cpp.ps1` with no arguments only compiles MODIFIED `.cpp` files.** For
  a header edit that covers almost nothing — pass the fanout explicitly.
- **`check-cpp.ps1` cannot compile `src/xrGame/ai/monsters/*` files that include
  `../../script_game_object.h`** (`burer.cpp`, `pseudo_gigant.cpp`): its include
  list lacks `src\xrGame\ai\monsters`. The C1083 reproduces at HEAD. Run `cl /Zs`
  with check-cpp's flags plus that one `/I` to cover them.
- `check-cpp` runs at `/W1`, so it cannot report unused locals (C4101 is level
  3, C4189 level 4). Add `/w14101 /w14189` when that matters.
- Edit source with the file tools, not scripts. Scripted `str.replace` without a
  uniqueness assert is how a stray fragment lands mid-file unnoticed.
- One file, several commits: `git diff` the file, keep the wanted hunks whole,
  and `git apply --cached` them — the tree stays exactly as reviewed. Verify with
  `git diff --cached` before each commit.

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
the discarded results into diagnostics — `grep -rnE '^\s+[a-z_]+\.read(_entry)?\(rd\);'`
lists 14 bare calls today, seven of which (`XrrEmissionWire`, `XrrGameTimeAnchor`,
`XrrItemPlacement`) return nothing by design. Acting on them *is* the parked class, so it waits.
And `sync/xrr_pda_stash.cpp` (`:337`, `:519`) assigns `se->s_name.c_str()`
straight into a `std::string`, which is UB for an unset `shared_str` — the
hazard `xrr_wire_str` exists to absorb.

## Still untested in-game

Wire-identical does not mean exercised. Worth a deliberate pass:

- From the 2026-09-17 run: an actual **teleport** (confirm you *move* — the
  apply path logs nothing, so a silent failure looks identical in the log), an
  assault-task `TASK_ENEMY_SPOT`, `ENTITY_RELEASED` teardown, and everything in
  `3f050a4b3` (stash spots and `PEER_STASH_DEPLOY`).
- A crow online at join: its bulk entry now carries the crow's own vertices.
- The stomp with the host player as a bystander, in range but not the target;
  the stomp on a peer after the `stomp_player` lift; a targeted peer that ends
  up past `dist_max` when the foot lands; and the fallback with the gigant's
  mirror unresolved (hard to stage — a stomp in the gigant's first seconds).
- Step 5b: an emission (live, and joining mid-surge), a join with artifacts on
  paths plus an anomaly reshuffle, a kicked prop the host relays, a telekinesis
  grab in progress at join, dragging a corpse as the peer.
- The money **relay** — peer to peer through the host — is the one step-5b
  branch where what gets written changed. It needs host + 2 peers, so it waits
  for a natural three-machine session.
- `MONSTER_ABILITY_EFFECT` at 19 bytes: only the stomp has been exercised. The
  controller hits, burer gravi, poltergeist flame/death/detect and the
  bloodsucker drain ride the same struct.
