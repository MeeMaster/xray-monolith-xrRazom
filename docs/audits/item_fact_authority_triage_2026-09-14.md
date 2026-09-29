# Item-fact authority — tester session triage (written 2026-09-14)

Triage of a tester's GAMMA co-op session (Dark Valley bandit base assault). Reported
symptom: while looting, the peer saw one inventory item drawn with GAMMA's green-bug
placeholder icon; it "disappeared or fixed itself" when he tried to take it.

Logs: `D:\Playground\xrr-logs\Xray_logs\xray_Host.log` (72326 lines),
`xray_Peer.log` (118799). Save sidecar `nito - quicksave_1.*` included, unused here.

Build under test is **not** a repo revision: `xrCore` build 10072, "Modded Exes MT-TEST
version 2026.09.11", xrRazom mod v1.3 protocol 103 (`Peer:121`), plus an out-of-tree
`WD 0.4.0-test` patch targeting `WD_0.8.5` with `target_build=7d05de60a`
(`Host:6821`, `Peer:5052`) — a Wrist Devices support patch that is in no branch here.
Treat any `[xrRazom][WD]` line as unversioned.

## 0. Log pairing — do this before reading anything else

The logs carry no timestamps, the two machines' `Time continual` counters are
independent process clocks, and **the two logs do not start at the same world entry**.
Reading them as if they did produces confident nonsense (§5).

- Host = the Windows GAMMA CLI install, `cwd="D:\.GAMMA\Gamma Cli\gamma\anomaly\bin"`
  (`Host:119`). Peer = a Linux/Proton install,
  `cwd="Z:\home\marmalade\Games\stalker-gamma\anomaly\bin"` (`Peer:118`).
- World entries: host **10** (`* Loading spawn registry...` at 6874, 10985, 22653,
  34248, 40140, 45531, 50911, 55387, 60265, 64957), peer **9** (5105, 17018, 26441,
  37964, 50572, 68356, 81013, 94497, 107597).
- **Peer P1..P9 pair with host H2..H10. H1 has no peer counterpart in this log.**

Three independent confirmations:

1. Connection handles. The host saw `conn=2558648572` live only inside H1
   (`Host:7958` → `Host:8286`, both below the H2 boundary at 10985) and
   `conn=2817755284` spanning H2..H10 (`Host:11993` → `Host:68388`). The peer
   process has exactly one connection, `conn=534196661`, `Peer:2789` → `Peer:114973`.
   H1's peer was an earlier process run whose log the relaunch truncated.
2. Container-snapshot content. `send_container_snapshot: id=20006` is `items=6` in H1
   (`Host:8132`) and `items=7` in H2 (`Host:12185`); the peer received **7**
   (`Peer:8629`).
3. Full snapshot-sequence match (log-triage pass): 754 ordered
   `send`/`recv_container_snapshot` records, every peer entry matching exactly one
   host entry in order and item counts, 9/9 exact, H1 unpaired.

## 1. The green-bug item: `sigaret_for_nps`

`sigaret_for_nps` is the NPC smoking prop — `class = II_ATTCH`, `anim_item = true`,
`can_trade = false`, and crucially `inv_grid_x = 0` / `inv_grid_y = 0` with no
`icons_texture` (`configs/items/items/items_anim.ltx:88-112` in the unpacked
reference; no GAMMA mod overrides the section). It therefore draws cell (0,0) of the
default equipment atlas, and in `G.A.M.M.A. Icons/gamedata/textures/ui/ui_icon_equipment.dds`
(8192x4096, 50 px grid) cells (0,0) and (1,0) are a green beetle — the pack's
missing-icon placeholder.

The sequence, all inside P9/H10:

| where | line |
| --- | --- |
| host destroys it inside dying bandit 37803; peer keeps its copy | `Peer:112095` `ItemRemove: id=27706 sec=sigaret_for_nps parent=37803 reason=0 — parented copy left to its owning channel` |
| peer disassembles `helm_cloth_mask` in corpse 57629; host spawns a scrap at the recycled id | `Peer:113548` `ItemSpawn(parent): id=27706 wire=prt_o_fabrics_1 vs local sigaret_for_nps — id collision, dropped` |
| the host's move for 27706 drags the peer's stale sigaret into the open corpse | `Peer:113550` `move sigaret_for_nps(host 27706/local 27706): parent 37803 -> 57629` |
| the player hovers it | `Peer:113555` `build_desc_footer for object id 27706` |
| he clicks take; the host refuses on the section mismatch | `Host:67357` `container-take: id 27706 is prt_o_fabrics_1 here, sender says sigaret_for_nps — id collision, ignored` |
| corrective snapshot replaces it with the real item | `Peer:113562-113565` identity-less mint, `surplus release id=27706`, drain |

"Fixed itself when he looted it" is that last row.

Three channels touched 27706 within two lines. The two that carry a section on the
wire (ITEM_SPAWN, the container take) refused. **ITEM_MOVE, which carries none,
acted** — and it is the one that put a wrong item in front of the player.

## 2. Root cause: the death-strip race

Peer-side `xrr_handle_item_remove` released a held copy only when the holder was a
player-avatar mirror or a box/corpse *as this peer saw it*. The host emits a parented
`ITEM_REMOVE` only for a holder **it** already sees as a container
(`xrr_world_items.cpp` destroy hook + `xrr_on_host_alife_item_release`). When a trader
dies, the two views disagree for as long as the death takes to land on the peer, and
the strip's removals are ordered ahead of it.

H10, the Dark Valley mechanic (id 21363, `val_smart_terrain_7_3_bandit_mechanic_stalker`):

```
Host:66679  send_container_snapshot: id=21363 kind=2 flags=0x14 items=165 chunks=9
Host:66680  restock_resync: npc=21363 -> 1 peer(s)
Host:66699  xrr_on_entity_die HOST: id=21363
Peer:111769 reconcile_set: kind=2 id=21363 kept=1 spawned=164 adopt_fail=1
Peer:111806+ 166 x ItemRemove parent=21363 ... — parented copy left to its owning channel
```

The peer adopted 164 fresh stock ids, then discarded all 166 removals of them. Every
id the host freed there stayed occupied on the peer, and the host handed those numbers
straight to the death loot of the bandits killed beside the mechanic:

```
Peer:113346-113352  7 x ItemSpawn(parent): id=<n> wire=<loot> vs local gun_oil_ru[_d] — id collision, dropped
Peer:113355-113366  7 x move gun_oil_ru[_d](host <n>/local <n>): parent 21363 -> 57739
Peer:113379-113384  7 x host_id=<n> taken locally — minting identity-less
Peer:113394         reconcile_set: kind=1 id=57739 kept=3 spawned=7 released=9 adopt_fail=7
```

The next snapshot of 57739 re-adopted all seven cleanly (`adopt_fail=0`), which is why
the session self-healed.

**Scale:** 1871 discarded removals across the session; top sections `device_pda` 68,
`prt_i_fasteners` 60, `sewing_thread` 40, `ball_hammer` 36, `gun_oil_ru_d` 30. Only
133 surplus releases were logged by reconciles, so most stale copies survived to the
next world reload. 10 identity-less mints session-wide, 8 spawn collisions, 9
corrective container-take snapshots.

Fixed in `fcea9c396` — the peer no longer classifies the holder; emission already
decided, and from the authoritative view.

## 3. Peer-side item-verb refusal audit

Counted over the whole peer log:

| refusal | hits |
| --- | --- |
| `move: host N -> local N is not a live inventory item` | **166** |
| `duty 7` (destination is our own actor) | 0 |
| `no local actor` | 0 |
| `would refuse the take` (CanTakeItem) | 0 |
| destination `not live locally` | 0 |
| `id diverged` / `did NOT land` / registry-owned torch | 0 |

**Actor authority is not blocking anything.** The own-actor *source* gate already
exempts host-stated moves (`&& !host_stated`, `xrr_possession.cpp:414`); the
destination gate is unreachable from ITEM_MOVE — a gift arrives as `DEST_SELF` (which
skips that branch), raw `0` is rejected upstream as retired encoding, and the peer's
own actor is id 0.

The single live refusal is the source-side liveness check
(`xrr_possession.cpp:372`, `!itm || obj->getDestroy()`), which short-circuits before the
destination is resolved — and before the `cur_parent == want_parent` no-op test at
`:447`, which reads the CSE and needs no `CObject`. A move that is already true of a
copy with no live object is therefore logged as a refusal, never as a no-op. (The no-op
line is capped at 20 per process, `:452`, so the true no-op count is unknown.)
ITEM_STATE falls back to the CSE for such a copy (`xrr_possession.cpp:1780`); ITEM_SPAWN
has an offline-box arm (`xrr_container_sync.cpp:647`).

**What the 166 are.** Each refusal traced to its id's history on both machines. A
successful `ItemSpawn(parent)` and a reconcile-spawned id are never logged, so "no
earlier mention" means "arrived silently", not "never existed".

| producer | hits | evidence |
| --- | --- | --- |
| a host re-parent (death loot → corpse, take → avatar) landing on an **online** corpse while the peer's copy has no live object: not yet spawned, or mid-destroy from the peer's own local death eject | most | all 166 sit within 30 lines of a death or take signature; the corpse's next `recv_container_snapshot` reconciles `kept=N spawned=0` (`collect_peer_item_ids` walks live `m_all`); 100 of the ids move out of that corpse cleanly later in the same entry, 75 of them into this peer's own actor (`Peer:28973-28980` refused → `:28981` kept=10 → `:28995-29012` `move …(self)`); a live sibling in the same batch reads `already parented … no-op` (`Peer:18268` beside `:18270`) |
| a stale copy the §2 refusal left in an earlier world entry, now under a host id recycled to a new item | 24 | `Peer:98791-98793` leaves `analgetic`/`antibio_chlor` 28229–28231 in dead trader 21377 (P8); `Peer:111995-111999` refuses the host's P9 moves of new items at those numbers |
| an offline box copy already at the stated parent | 11 | the stash burst `Peer:18141-18151`: host stash loot created into box 22260 (`Host:24331`), peer copy placed by the offline-box arm with no `CObject`, parented to 22260 at teardown (`Peer:18989-18999`) |

None of the examined refusals is a distance-offline shared item whose parent differs from
the wire. The log cannot split "not yet spawned" from `getDestroy()` — the refusal line
prints neither — so the first row is one bucket.

**They did leave lasting divergence.** The 24 stale-copy refusals crossed a level change:
copies the old ITEM_REMOVE code kept in P8 still occupied their ids in P9 when the host
reused the numbers. That is the §2 class on the move channel; `fcea9c396` removes the
producer. `adopt_fail` is counted and logged but never acted on
(`xrr_container_sync.cpp:1097`); the corpse-snapshot recovery seen throughout is
incidental, not designed.

## 4. Not the cause

**The 12 `! ERROR on rejecting: entity not found` lines are vanilla.** All on the host,
zero on the peer, all four trader NPCs and their all.spawn weapons: 21363/21367
`wpn_ak74u`, 21370/21374 `wpn_ak74u`, 21377/21380 `wpn_fort`, 21403/21406
`wpn_desert_eagle`. Vanilla `alife_release` ends in `alife():release(se_obj, true)`
(`_g.script:2196-2244`), which destroys the server entity under a live client object;
the later drop then fails in `Process_event_reject`
(`src/xrGame/xrServer_process_event_reject.cpp:19`). Reproducible in single-player.

**"NPC inventory generation is not synchronized" is wrong.** NPC inventories are
host-authored and the peer adopts host ids verbatim — the mechanic's restock reconciled
164 of 165 entries with `adopt_fail=1`. Nothing generated divergently; stale retention
did the damage.

**Peers do not roll NPC loadouts.** `CSE_ALifeHumanAbstract::spawn_supplies` returns
early on `xrr_is_peer_session()` (`src/xrGame/alife_human_abstract.cpp:87`).
`CSE_ALifeObject::spawn_supplies` (level-object `[spawn]` content) is deliberately not
guarded — suppressing it would shift world-build id allocation
(`src/xrGame/alife_object.cpp:14-20`).

## 5. Withdrawn: the "id 5714 bootstrap divergence"

An earlier reading of this session claimed host and peer independently allocated id
5714 to different items (`energy_drink` vs `bread`), and inferred a third failure mode
where both a-life allocators drift at world build. **That was a pairing artifact.**
`Host:8287` is H1; `Peer:10099` is P1 = H2. Different world entries (§0).

The peer's `bread(5714)` was adopted from the host's H2 snapshot of NPC 20006
(`Host:12185` → `Peer:8629` `items=7` → `Peer:8935` `reconcile_set: kind=2 id=20006
kept=0 spawned=7 adopt_fail=0`), with an independent cross-machine confirmation on the
same channel: `Host:11902` `item-creation DROP id=3697 sec=bolt parent=20006` against
`Peer:10100` `id=3697 sec=bolt parent=20006`. Its later `sewing_thread(5714)` is
host-authored stash loot (`Host:24331-24332`, parent 22260).

Within correctly paired entries the log-triage pass found **118 shared runtime ids,
118 agreeing, 0 disagreeing**; the deliberately mis-paired control over the same data
gives 91 shared, 53 disagreeing (58 %). A `worlditem-link` census comparing the host's
wire section against the peer's local CSE section at the same id reports
`sec_mismatch=0` over 1236 calls across all 9 entries. The low-id band is healthy; the
real collisions are the lease-band ones in §2.

The pairing above was verified by hand (connection handles, the 20006 snapshot); the
118/118 and 1236-call censuses are from the log-triage pass and were not re-derived.

## 6. Open

- `live_npc_parent` in the host's creation census is 4..74 per world entry (522
  session-wide), disjoint from `restock_excluded`: creations inside a live NPC that no
  peer is ever told about. Harmless while the peer's id is free, which §5 says it
  generally is. See the plan for why narrowing this was rejected.
- The 11 stash refusals are resolved (§3, third row): the offline-box arm of ITEM_SPAWN
  placed the copies at the right parent with no `CObject`, and the verb's liveness check
  runs before its no-op test. No `ITEM_SPAWN` trace exists because a successful parented
  spawn is not logged.
- The first §3 row cannot be split between "not yet spawned" and `getDestroy()` from
  this log; the verb's refusal line has to say which, and print the CSE parent, before
  the next session can.
- Host entry H1's peer log was overwritten at relaunch. A `.bkp` on the tester's
  machine may hold it.
- Teardown `ENQUEUE` logging is capped at 64 lines per counter reset
  (`xrr_world_items.cpp:206`), so every teardown-derived census above is a sample.
