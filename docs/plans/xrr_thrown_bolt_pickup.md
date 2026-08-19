# Thrown-bolt pickup: peers cannot retrieve bolts under limited-bolts

Status: design v3, **implemented** — see *Implementation results* at the bottom
for what shipped, what the plan got wrong, and what is still owed.
v1 proposed a destroy-and-respawn swap at LINK time. v2 kept the originator's
predicted entity and had the host adopt its leased id (lease promotion).
v3 goes where v2 stopped: the LINK round trip is the same round trip vanilla
already pays — so drop the prediction entirely, align fully with vanilla, and
delete both the LINK message and the translation table.

## Symptom

With the limited-bolts progression option on, a peer's ground pickup of a thrown
bolt is always refused — both for bolts the peer threw itself and for bolts the
host threw. The host can pick up either. Session evidence (2026-08-19, host
`D:\Games\Anomaly xrRazom Host`, peer default root, log `xray_riabkov.log`):

```
peer  18:33:02.980  [xrRazom][route] TAKE_GROUND intent: bolt(29436)
host  18:33:02.989  ![xrRazom][possess] pickup: id 29436 (bolt) names nothing here — refused
host  18:33:16.207  bolt taken with id 5636          ← host takes the same bolt fine
peer  18:33:01.128  [xrRazom][grenade] LINK host=5636 local=29436   ← two ids, one bolt
```

## Root cause — one bolt, two ids

Vanilla represents a thrown missile as the **fake missile**: a client/server
entity spawned by `CMissile::spawn_fake_missile` (Missile.cpp:199) that is
**never registered in the alife registry** — the "optimized bolt instance",
the same non-alife class the world-item code already special-cases for NPC
corpse bolts.

The co-op grenade pipeline breaks id identity for the **originator**: a peer's
throw flies as its OWN local entity (id 29436) while the host mints a *second*
id for its authoritative twin (`handle_player_grenade_throw` → `spawn_item`,
id 5636) and echoes `PLAYER_GRENADE_LINK`. The link table's header says entries
live "for the ~3 s of one grenade flight" — bolts break that: they persist
~45 s (`destroy_time`) and are retrievable items.

Verified gaps:

| # | Direction | Gap | Evidence |
|---|-----------|-----|----------|
| P1 | peer picks up own thrown bolt | `xrr_route_ground_pickup` (xrr_container_sync.cpp:319) wires the local id; the host twin wears a different one | intent `bolt(29436)` → "names nothing" while twin 5636 is alive (host takes it 14 s later) |
| P2 | grant could not apply anyway | `xrr_handle_item_move` (xrr_world_items.cpp:2049) silently returns on an id the peer doesn't hold; the originator's copy is only reachable via the link | structural — P1 blocks reaching it today |
| H1 | peer picks up host-thrown bolt | `xrr_handle_player_item_pickup` resolves **alife-registry-only** (xrr_rpc_player_sync.cpp:686); the host's own flying bolt is the non-alife fake missile | ids 4884–4891 adopted by the peer's mirrors; pickups refused |
| H2 | ghost bolts on peers | the host's ~45 s timer destroy is never relayed; the peer's adopted mirror (alife, no timer) persists forever | `bolt(4890)` thrown 18:32:04, host entity gone by 18:32:49, peer still sees and clicks it |
| P3 | host-side litter | the host's alife twin of a *peer* throw gets no destroy timer (drain Phase 2 host path sets none) — an unclaimed bolt persists forever on host + every adopted mirror | structural |

Host-side takes already replicate correctly (the ownership seam voices them via
`xrr_server_entity` — `move bolt(host 4891/local 4891)` applied cleanly on the
peer). Only the seams above are broken.

## What vanilla MP did — and why our LINK is the same round trip

On a vanilla MP client, `spawn_fake_missile` early-outs (`if (OnClient())
return`, Missile.cpp:184). **Only the server ever mints the flying missile**;
the spawn replicates and the client binds it by the server's id via
`GE_OWNERSHIP_TAKE` (Missile.cpp:672). One minter, one id, no translation.
The projectile appears one RTT after the release — masked by the throw swing,
and shipped that way in every vanilla MP game.

Our pipeline pays the **same round trip** (throw → host spawns twin → LINK
echo) and *additionally* maintains a predicted local entity, the LINK message,
the link table, an identity self-link rule in the drain, and LINK-time
kinematic seeding — all machinery whose only purpose is to reconcile the
prediction with the authority. The prediction buys ~1 RTT of local ODE flight
that the host overwrites kinematically the moment the LINK lands anyway.
Classic "hand-rolled substitute for an engine mechanism" per the architecture
principle: drop the prediction, and the reconciliation layer has nothing left
to reconcile.

## Proposed cover — the originator becomes an ordinary receiving peer

### 1. Suppress the originator's local launch; ride the standard relay

- **Peer throw** (`CMissile::Throw`, session-active non-host actor): keep
  `setup_throw_params` and the existing `xrr_send_player_grenade_throw`
  (already sent at the release motion-mark, mid-swing — the RTT hides inside
  the remaining arm extension). Then, instead of `GE_OWNERSHIP_REJECT`-ing the
  fake missile into flight, **destroy it** and null `m_fake_missile`.
  Everything else — `CBolt::Throw`'s limited-bolts logic, `PutNextToSlot`,
  next-fake respawn, the state machine — runs untouched, so inventory
  behaviour stays vanilla.
- **Host** (`handle_player_grenade_throw`): spawn the alife twin exactly as
  today (fresh host id, force-online, drain Phase 2, `mark_interesting`), but
  relay the re-stamped packet to **all** peers, originator included. Delete
  the LINK echo.
- **Originator receives its own relay**: `resolve_dummy_object` finds no
  avatar for the sender's own netid, so add the self-branch — when
  `sender_netid` is mine, skip `drive_throw_pose` (the swing already played)
  and enqueue the `PendingPeerGrenade` directly with `initiator_id` = my own
  actor id (the ExitContactCallback thrower exemption needs it). The drain
  adopts the host id and `peer_activate_throw` launches it — the exact spawn
  path every receiving peer already runs, including its Phase-2 kinematic
  seeding.

One flying entity per machine, one id everywhere, driven by the host. P1 and
P2 vanish with **zero changes** to the routing, pickup, and move seams.
Grenades ride the same change; their lifecycle (drain spawn, local fuse FX,
host-authoritative damage) is the proven receiving-peer path.

### 2. Deletions

- `PLAYER_GRENADE_LINK`: message retired (slot kept per enum discipline),
  handler removed, `XRR_PROTOCOL_VERSION` bumped so a stale build rejects
  cleanly instead of duplicating its own throws.
- `xrr_grenade_link.{h,cpp}` and all five consumer sites: the resolve branches
  in xrr_mirror_map.cpp:167/175, the record in the LINK handler, the drain's
  adopt-failure record (xrr_mirror_spawn.cpp:664), the erase in
  `xrr_on_missile_destroy`, the clears in xrr_world_items.cpp:595/629.
- The LINK-time kin-snapshot seeding special case (drain Phase 2 already seeds
  the mirror).
- Drain adopt-failure (host id taken locally — the lease-integrity-violation
  class, same "impossible" bucket as promote's taken-id arm) degrades from
  "linked local mint" to **loud log + skip spawn**: that peer misses the
  visual for one throw and the host item stays authoritative. Acceptable for
  a diagnosed-divergence path; the log line is the detector.

### 3. Still needed regardless of id identity

- **Non-alife fallback in the pickup handler**
  (xrr_rpc_player_sync.cpp:686): on registry miss, resolve through
  `xrr_server_entity` — also the vanilla-aligned resolve (vanilla MP pickup
  ran GE_OWNERSHIP against *server entities*, not an alife-registry query).
  Keep every existing guard (parentless, `CSE_ALifeItem` class, section,
  colocation); on the fallback branch the transfer gate is "has a live client
  object" (`net_Find`) — the condition `Process_event_ownership` actually
  enforces. The transfer arm beneath is already non-alife-bolt capable
  (xrr_possession.cpp:89). Covers H1 (host-thrown bolts — the host's own
  throw stays fully vanilla-local).
- **Destroy timer on the host twin** of a peer-thrown missile (drain Phase 2
  host path): `set_destroy_time(destroy_time)` — vanilla's ~45 s window, now
  the *single* authoritative lifecycle (the originator no longer has a local
  flying entity with its own timer). Expiry releases an alife entity through
  the normal release channel to every adopter. Covers P3.
- **Relay the host's own bolt destroy** (`xrr_on_missile_destroy`,
  xrr_grenade_send.cpp:102): host-side, session-active, free-standing
  (`ID_Parent == u16(-1)`) non-explosive missile → `ITEM_REMOVE` (destroyed
  reason); `xrr_handle_item_remove` already releases free-standing adopted
  copies. In-hand fake respawn destroys are parented and skip the gate;
  grenade explosions are excluded by the non-explosive discriminator. Covers
  H2 (ghosts).

## Implementation checks (flagged, not yet verified)

- **`CMissile::Throw` seam:** confirm destroying the fake missile instead of
  REJECT-launching it leaves `CBolt::State(eThrowEnd)`'s `m_thrown` handling
  and the limited-bolts `PutNextToSlot` path intact (they key off the parent
  bolt, not the flying fake), and that nothing later dereferences the
  destroyed fake.
- **Grenade fuse on the originator's mirror:** receiving peers' mirrors
  already display explosions correctly; confirm nothing in that path assumed
  "not my own throw".
- **Force-online + `xrr_suppress_world_item` + `flCanSave FALSE`** on the
  host twin — suppression exists today; add the drain's T9 save exclusion,
  which the current host twin never got.
- **Vanilla pickup of a timer-armed bolt** cancels the pending destroy (host
  taking his own bolt works in SP) — confirm the granted transfer path clears
  it the same way.
- **Throw-feel check on the remote-peer setup** (192.168.88.210): the
  projectile now appears one RTT late; verify the swing masks it at real
  network latency, not just localhost.

## Known edges (accepted / deferred)

- **CanTake under unlimited bolts:** the host twin of a peer throw defaults
  `CanTake TRUE`; vanilla marks unlimited-mode throws non-takeable. Cosmetic
  (a takeable bolt that vanishes in 45 s); defer — a flag on
  `PLAYER_GRENADE_THROW` if it ever matters.
- **Host disconnect mid-throw:** the peer destroyed its fake and the spawn
  never arrives — one bolt lost. Same authority property vanilla MP had;
  session-death edge.

## Verification plan

Two-machine run, limited bolts ON:
1. Peer throws a bolt, waits for it to land, picks it up → bolt enters peer
   inventory; the SAME id appears in both logs; no `[grenade] LINK` lines
   exist anywhere any more; no "names nothing".
2. Host throws a bolt; peer picks it up within the window → same.
3. Nobody picks up: both machines' bolts disappear ~45 s after the throw
   (no ghosts on either side).
4. Grenade regression: NPC, host-player, and peer-player grenade throws all
   fly/explode normally on both machines; TELE_GRAB and PHYS_STATE_BULK still
   track peer-thrown grenades (now under the host id directly).
5. Host picks up a peer-thrown bolt → originator's ground copy disappears
   (it IS the host's copy now — one entity per machine, one id).
6. Remote-peer throw feel: projectile appearance latency acceptable at real
   RTT.

---

# Implementation results

Status: **implemented and in-game verified**, protocol 79. Two-machine vanilla
setup (host `D:\Games\Anomaly xrRazom Host`, peer default root), 2026-08-19,
sessions 21:33 and 21:59. Uncommitted at time of writing.

## Measured effect

Same two machines, same activity, pre- vs post-change logs:

| | pre (proto 78, 18:33) | post (proto 79, 21:33) |
|---|---|---|
| `pickup: id N (bolt) names nothing here — refused` | 3 | **0** |
| peer bolt pickups that reached a transfer | 0 | **2** |
| `[grenade] LINK` lines | 2 | **0** |

Peer-thrown bolts now spawn at the host's id on both machines and are
retrievable from either side; grenades (NPC, host, peer) unaffected.

## Deviations from the plan

1. **P3 was wrong — no timer change was made.** The plan had the drain's
   Phase-2 host path arm `set_destroy_time` on the twin of a peer-thrown
   missile, on the premise that nothing else does. `CMissile::peer_activate_throw`
   (Missile.cpp:916) already ends with `set_destroy_time(m_dwDestroyTimeMax)`,
   unconditionally, for host and peer drain entries alike — the same
   `destroy_time` key `CMissile::Load` reads. The block was written, found to be
   exact duplication, and removed. P3 as diagnosed does not exist.

2. **The destroy relay keeps the world-object chain.** The plan put the
   non-alife fallback inside the free-standing arm, replacing it. Implemented
   instead as a `is_thrown_bolt_expiring()` helper called *within* the existing
   `!is_ground_item_se(se)` branch, with `xrr_on_world_object_destroy(item_id)`
   still running afterwards — otherwise the id would skip
   `xrr_world_seed_forget` and the phys-broadcast cleanup it has always had.

3. **Pickup colocation resolves the live object once.** The plan changed the
   colocation block to call `net_Find` unconditionally. The result is hoisted to
   a `live` local and reused by the transfer gate (`best->m_bOnline || live`) and
   the refusal diagnostic (which gained a `live=%d` field), rather than resolving
   the same object three times.

4. **`xr_vector` has no iterator-range constructor.** The originator relay slices
   `raw` into a payload; `xr_vector<u8>(begin, end)` does not compile
   (`_stl_extensions.h:152` declares only default / `(count, value)` /
   `explicit (count)`). Uses `assign()` from the `std::vector` base.

5. **Retired slot named `XRR_RETIRED_0x31`**, matching the `XRR_RETIRED_0x5D`
   precedent; log name `RETIRED_31`.

6. **Four includes dropped** from `xrr_rpc_player_sync.cpp` (`Missile.h`,
   `PhysicsShellHolder.h`, `PhysicsShell.h`, `PHSynchronize.h`) — the deleted
   LINK handler was their only consumer.

## Late addition

- **`flCanSave FALSE` on the host twin.** Listed under *Implementation checks*
  ("add the drain's T9 save exclusion, which the current host twin never got"),
  missed by the implementation brief's file list, added afterwards in
  `handle_player_grenade_throw`'s host path beside the suppression. Vanilla's
  thrown missile is `flCanSave FALSE` (`spawn_fake_missile`), so without it a
  host autosave inside the ~45 s window persists a bolt vanilla would not, and it
  resurrects on load holding an id nothing owns. **Not build-verified** — added
  after the last build, deliberately without a rebuild, and not exercised in game.

## Follow-on work this uncovered

Three separate changes, none in this doc's scope, all in the same working tree.

**A. Avatar shows no bolt in hand — PRE-EXISTING, not caused by this work.**
Reported as a regression during testing; the identical line
(`weapon arm for avatar 29441 (bolt) found no inventory item`) is in the
protocol-78 log from before any of it. Root cause is two facts: actor bolts are
machine-local and carry no shared identity (host log:
`avatar 29442 does not hold it (entity bolt, parent 26833)` — the peer's bolt id
`1008` names an unrelated NPC's bolt on the host), and `spawn_weapon_entity`
deliberately refuses to mint into an avatar. Fixed by carving bolts out of that
rule and minting the engine's own non-alife child (`Level().spawn_item`), the
same object class every stalker carries. Both `bolt` and `bolt_bullet` — a new
game hands the player either, and vanilla's own scripts test the pair together
(`itms_manager`, `ui_mm_faction_select`, the azazel / warfare loadouts). Any
other bolt-like section keeps the empty-handed refusal. `xrr_mirror_weapon.cpp`.

**B. `npc_on_item_take` fallout — newly reachable.** Peer pickups succeeding for
the first time made `xrr_host_on_peer_item_take` fire, handing a `CXrrPeerAvatar`
(`CActorMP`, i.e. CActor-derived) to five base-game handlers. Four read the taker
as a stalker — `best_weapon` errors from `axr_trade_manager`, `xr_gather_items`,
plus stalker trade state written onto a player. Only `release_item_manager` needs
it, and it reads `item:id()` alone. `actor_on_item_take` does not fit either: it
means the LOCAL player and would credit the host for the peer's pickup. The
broadcast was replaced by a direct statement to the tracker that depends on it.
Trade-off: an unknown mod id-tracking via `npc_on_item_take` loses the signal.
`xrr_net_server.script`.

**C. World-item suppression scope — newly reachable, and the one real defect in
this feature.** Of four peer-thrown bolts in the 21:59 session, one pickup
failed: bolt 8077, retrieved **1.9 s** after its own throw (the others ~2.7 s).
The host transferred it, but the peer never received the `ITEM_MOVE`, kept
re-intenting, and lost three contention rounds. Cause:
`handle_player_grenade_throw` arms a 2 s conn=0 `xrr_suppress_world_item` entry
so the missile's automatic `ITEM_SPAWN` does not duplicate `PLAYER_GRENADE_THROW`
— and that same entry gags the take seam (`xrr_on_world_item_taken`,
xrr_world_items.cpp:1314), whose comment already named the throw spawn as its
only universal-scope writer. The pickup landed **51 ms** inside the window.

The map conflated *never announced* with *announced by another channel*. Split
via a `spawn_only` flag: honoured by the two `ITEM_SPAWN` emitters
(`spawn_seam=true`), invisible to every other seam. Side effect: a grenade
destroyed within 2 s of its throw now emits `ITEM_REMOVE`, which the blanket gag
used to mask — grenades already do this after 2 s, and a ~3.5 s fuse does not
reach the window.

## Still open

- **Adopt-failure drops grenades, not just bolts.** §2's degrade ("misses the
  visual for one throw") understates the explosive case: Phase 1 now returns
  without spawning for *any* missile, so on the peer whose id was taken a grenade
  has no model, no fuse FX and no sound, while the host still applies
  authoritative blast damage and relays the hits — killed by an explosion that
  never rendered. The degrade is still the right call for a lease-integrity
  violation (the alternative mints an identity-less entity the resolvers cannot
  name), but the accepted cost is larger than §2 states.

- The host twin's `flCanSave` (above).
- **The peer reports its machine-local bolt as an inventory item**, which is what
  produced the `id=1008` collision on the host. Same root cause as A seen from
  the other direction; untouched.
- **`transfer` vs a fast follow-up remove.** `xrr_transfer_item` reparents the
  server entity first and the client object's `H_Parent()` catches up a frame
  later, so a remove arriving inside that gap yields
  `ERROR: Actor [N] tries to reject item [N][bolt] that has no parent`. Observed
  once in the 21:33 session, absent in 21:59. Harmless there (the reject was
  refused, the peer kept the bolt) but a real race.
- **`flCanSave pre-state 0, expected 1 — missed toggle upstream`** on some bolt
  transfers (4143, 4144) and not others. First filed here as "pre-existing,
  unrelated" — **wrong**, and the code review caught it. `spawn_fake_missile`
  creates the fake `flCanSave FALSE` (Missile.cpp:209), while `xrr_transfer_item`
  expects TRUE for anything not coming out of an avatar
  (xrr_possession.cpp:123). The non-alife pickup fallback is what routes those
  entities through the transfer for the first time. Two mechanisms, both landing
  on this feature's happy path:
  - the non-alife bolt (ids 4143/4144 at 21:59) — the review's mechanism;
  - **the host twin of a peer throw** (id 4405 at 22:36) — self-inflicted by the
    *Late addition* above. Before that line the twin was alife with the flag
    still TRUE and did not alarm (id 8499 at 21:59 is the counterexample);
    clearing it for vanilla parity is correct, and it is the expectation that
    does not account for a thrown missile being a legitimately non-savable world
    item.

  Measured at 22:36: **2 of 2** bolt pickups alarmed. A divergence alarm that
  cries wolf on the happy path trains people to ignore it. The alarm is the thing
  that is wrong, not the flag; unfixed — the correction belongs in
  `xrr_transfer_item`'s `expected_pre`, which is possession-layer, not this
  feature.
- **CanTake under unlimited bolts** — unchanged, still deferred per *Known edges*.

## Verification status

**Session 21:33 / 21:59** (before the code-review fixes) — peer and host grenade
throws; peer bolt throw; peer pickup of both peer- and host-thrown bolts. This is
the only run so far that exercised a **peer-player throw** at all.

**Session 22:36** (after the review fixes) — covers both classes:

| Checked | Result |
|---|---|
| avatar bolt mint, peer side | 1 mint, no repeat across re-equips (children latch holds) |
| avatar bolt mint, host side | 0 — the peer-only gate holds |
| bolt arm failures on the peer | 0 |
| bolt pickups | 2/2 transferred; 0 `names nothing`, 0 `CONTENDED` |
| `best_weapon` / take-callback fallout | 0 |
| adopt failures | 0 |

**Fix C is verified by bolt 4405.** It was a peer-player throw, not an NPC one
(NPCs never throw bolts — they carry one from `spawn_supplies`). The peer's own
machine-local bolt is id `21505`, present on the peer and on no other machine;
`29438` was its fake missile, destroyed by the `CMissile::Throw` suppression at
22:36:48.259. The host spawned twin `4405` at .265, arming the 2 s window to
22:36:50.265. The pickup transferred at **22:36:50.049 — 216 ms inside the
window** — and the peer applied `move bolt(host 4405/local 4405)` at .057. Under
the old blanket gag that `ITEM_MOVE` would have been swallowed: this is the
bolt-8077 case, reproduced and fixed.

The second bolt, `4690`, is the other class — NPC 1015's `spawn_supplies` bolt
looted off the ground (H1, non-alife). That path is confirmed too and had never
worked before.

Still not exercised: a grenade explosion after fix C; `bolt_bullet`; the
remote-peer (192.168.88.210) throw-feel check at real RTT.

The reject race (`tries to reject item … that has no parent`) fired once more at
22:36 — still open, still harmless, still unfixed.
