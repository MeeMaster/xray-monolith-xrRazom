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
Trade-off at the time: an unknown mod id-tracking via `npc_on_item_take` lost the
signal — closed in round 3 below.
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

## Follow-up defects — round 2

Six items were carried here after the implementation, and a seventh — the peer's
bolt vanishing across a save-load — was reported on top of them. Five are now
fixed and one is half-fixed by intent; one stays deferred. **All of it is in the
working tree, not build-verified and not in-game verified.**

### Fixed

- **`flCanSave pre-state 0, expected 1` on every bolt pickup.** The alarm was
  wrong, not the flag: `xrr_transfer_item`'s `expected_pre = !from_avatar` does
  not describe a free-standing thrown missile, which vanilla mints non-savable
  (`spawn_fake_missile`, Missile.cpp:209) and whose host twin now clears the flag
  for that parity. Carved out on `cur_parent_id == 0xffff && CMissile &&
  destroy_time() != 0xffffffff` — the engine's own "thrown, awaiting expiry"
  state, which a bolt that only ever sat in an NPC's inventory never has, so a
  genuinely missed toggle on an ordinary ground bolt still alarms.
  `xrr_possession.cpp`.

- **`transfer` vs a fast follow-up remove.** `avatar_held_item` answers "held by"
  from the SERVER entity — deliberately, and it fixes the reverse race — while
  the release it feeds detaches through the CLIENT object
  (`Process_event_destroy` → `Process_event_reject` → `CActor::OnEvent` reading
  `H_Parent()`, Actor_Events.cpp:117). `xrr_destroy_avatar_item` now waits for the
  two views to agree, parking the removal in a small per-frame queue drained from
  `xrr_tick_possession`. The 4-frame deadline is a **detector**, not a timeout to
  lean on: an avatar that refused the take outright (`CInventory::CanTakeItem`
  false, Actor_Events.cpp:56 — the other way to reach that engine error) never
  parents the object at all, and now says so by name instead of surfacing as a
  generic engine line. `xrr_possession.cpp`.

- **Adopt failure dropped grenades, not just bolts.** Split by what is actually
  lost. A bolt outlives its throw as a lootable world item, so an identity-less
  copy is the very defect the one-minter model removes — still skipped. A grenade
  lives out its fuse and detonates on its own, and its damage is
  host-authoritative and relayed either way, so skipping it only means being
  killed by an explosion that never rendered — it now flies at a fresh local id.
  The discriminator is the engine's own (`strstr(class, "II_BOLT")`,
  Level.cpp:671); an unreadable section is treated as a bolt, the conservative
  half. Phase 2's kinematic seeding is now gated on the entity actually wearing
  the host's id, because seeding a fresh-id grenade would `Disable()` a body no
  `PHYS_STATE_BULK` ever drives and freeze it in mid-air. `xrr_mirror_spawn.cpp`.

- **A detonating grenade must not emit `ITEM_REMOVE`.** Filed here as a
  short-fuse edge (`destroy_time` below the 2 s `SUPPRESS_TTL_MS`), but the
  window is not what protects it and the fuse length is irrelevant: a peer's copy
  is spawned one RTT after the host's and arms its fuse only then, so the host's
  remove *always* lands in the gap before the peer's own detonation and releases
  the copy instead. Reachable for the host twin of a **peer** throw, which is
  alife (`CSE_ALifeItemGrenade : CSE_ALifeItem`, so `is_ground_item_se` sees it);
  the host's own throw is the non-alife fake missile whose arm already excluded
  explosives in as many words. The alife arm now carries the same exclusion,
  discriminating a thrown missile from a lootable one by `flCanSave` — the
  engine's own test for it (`CGrenade::Useful`, Grenade.cpp:224). This predates
  fix C: the blanket 2 s gag had already expired by a 3.5 s fuse.
  `xrr_world_items.cpp`.

### Fixed with a caveat, and the one still deferred

- **The peer reports its machine-local bolt as an inventory item.** Half-fixed,
  and the other half is deliberately NOT done. The collision itself is gone: the
  ITEM_INTENT ADD no longer tries to promote a bolt into the avatar
  (`xrr_section_is_bolt`), which was the only arm that could act on an id naming
  an unrelated host entity — the avatar wears the local copy `xrr_mirror_weapon`
  mints instead. The **PeerDb entry is deliberately kept**, against this item's
  original wording ("bolts should be excluded from the peer's inventory
  reporting"), because it is the only thing that persists a peer's bolts at all:
  `CSE_ALifeItemBolt::can_save()` returns **false** unconditionally
  (xrServer_Objects_ALife_Items.cpp:1241), so no engine save on any machine ever
  contains a bolt, and vanilla's substitute — `m_data.bolts` / `m_data.bolt_slot`,
  written by `itms_manager.save_state` and respawned in `actor_on_first_update`
  — does not work on a peer (see the next item, which is what actually broke).
  Excluding bolts from the ledger today would delete the peer's bolts outright.

- **Peer's bolt disappeared from its inventory after a save-load.** Reported
  2026-08-20; **root cause found, fixed, unverified.** Vanilla's `[bolt]` section
  declares `anim_item = true` (`configs/items/weapons/m_bolt.ltx:15`, inherited by
  `bolt_bullet`), and `xrr_section_is_anim_prop` keys on exactly that flag — so
  every bolt the peer owned was classified as an FDDA use-animation prop and
  dropped at four seams: the peer's take report (`xrr_on_actor_item_take`), the
  mutation gate (`xrr_own_item_to_voice`), the PeerDb delta (`on_item_add`) and
  the full snapshot (`store_inventory`). PeerDb therefore never held a bolt, the
  save sidecar never carried one, and the save-load restore — which rebuilds a
  peer's whole inventory from that bundle — handed the peer back everything
  except its bolts.

  The two readings of the flag are not the same thing. Vanilla's own definition
  is *"indicator that a section is an animation item, to prevent it from spawning
  on some occassions like corpses. Those are used by NPCs, player don't need such
  thing"* (`configs/defines.ltx:121`). For every other section carrying it —
  `guitar_a`, `harmonica_a`, `pda_for_nps`, `sigaret_for_nps`, `anomaly_scaner`,
  `stick_bred`, `stick_kolbasa`, `medkit_script`, `wpn_binoc` (whose
  player-facing twin `wpn_binoc_inv` sets it false) — "NPC prop" and "transient,
  never persist" happen to coincide. A bolt carries it because it is held during
  the throw animation, but it is a real, persistent, tradeable player item. Fixed
  by carving bolt sections out of the predicate.

  Evidence chain, session 14:54–14:58 (host `Anomaly xrRazom Host`, peer default
  root):

  | | |
  |---|---|
  | `store_inventory nick=AinsOoalGon items=15 stored=14` | the drop, host 14:55:22.909 |
  | peer picks up bolts 2204 (14:57:17) and 2206 (14:57:27) | both transferred host-side |
  | `gear mint: 14 shared ids` at the next save-load | neither bolt reached PeerDb |
  | `player - quicksave_2.xrr_peers` | 14 inventory sections, no `bolt`; the `bolt` string in the file is `capture_equipped`'s weapon field, not an item |
  | `LOAD_LEVEL carries inventory: 14 items … weapon=bolt slot=6` | the host names a bolt it is not sending |

  This is also why the host's avatar arm started failing on bolts
  (`weapon arm for avatar 29354 (bolt) found no inventory item`, 14:57:17.125):
  with the entry restored, `xrr_materialize_avatar_inventory` gives the avatar a
  real bolt again and the peer-side local mint (follow-on A) stays the fallback
  it was meant to be.

  **Adjacent, not touched:** `device_torch` carries the same flag and is
  likewise excluded from PeerDb — the 15→14 drop above is very likely the torch,
  not a bolt (the peer had no bolt at 14:55). It survives today because
  `capture_equipped` ships `torch=` as its own field, and the mirror-torch
  registry owns that entity as peer-local furniture (`is_torch_item` refuses the
  move verb for it), so pulling it into the ledger risks two owners for one
  concept. Left alone deliberately; worth a look if a peer ever loses a torch.

- **CanTake under unlimited bolts** — deferral confirmed, but the doc's stated
  cost of fixing it is obsolete. *Known edges* proposed "a flag on
  `PLAYER_GRENADE_THROW` if it ever matters"; no flag is needed, because
  difficulty (`diff_eco`, which is where `limited_bolts` lives) is host-owned
  session state pushed to every peer on change and locked read-only there
  (`xrr_patch_difficulty.script`) — so the host can evaluate `_G.CBolt__State`
  itself and get the peer's answer. It is still not worth doing: the gain is
  suppressing a pickup prompt on a bolt that is free and infinite in that very
  mode, and the cost is a failure mode pointing the wrong way — a functor that is
  missing, or a `JOIN_DIFFICULTY` that has not landed when the throw happens,
  reads as "unlimited" and marks the bolt **non-takeable**, silently undoing this
  whole feature under limited bolts.

## Deferred review findings — round 3

Four items a review of 39d4e7bde / a0b219c48 / 2233aa8dc left open. All four are
now closed; none is build- or in-game-verified.

- **The peer pickup is announced on a callback of our own.**
  `xrr_host_on_peer_item_take` no longer calls `release_item_manager.unmark_item`
  directly — it fires `SendScriptCallback("xrr_on_peer_item_take", avatar_id,
  item_id)`, declared with `AddScriptCallback` at module load (so a mod's
  `on_game_start`, which runs before ours, can already register on it), and
  `xrr_patch_release_item_manager.script` listens for the base-game tracker. That
  closes B's trade-off for every id-tracking consumer at once instead of one
  mod at a time. The callback carries **ids, not objects**, deliberately: the
  taker is a `CXrrPeerAvatar` whose class would mislead anyone who read it, and
  every vanilla take contract describes either an NPC or the local player.
  `avatar_id` is kept — it is the taker half of a take event, and an id lets a
  consumer that wants the avatar resolve it knowing what it is.

- **`xrr_wire_id_from_local` deleted, `xrr_resolve_host_id` kept.** The former was
  `return local_id;` — indirection with nothing behind it; its three call sites
  (destroyable, heli, physics-impulse) now write the id, and the physics one's
  `is_host() ? id : translate(id)` ternary collapsed with it. The latter keeps its
  name: it carries the `g_pGameLevel` guard and gives the wire-id == local-id
  equality one place to be stated if anything ever breaks it. Every comment that
  described a translation — five of them, plus the two include lines — now
  describes adoption.

- **The drain's Phase-1 `xrr_suppress_world_item` deleted.** Verified inert
  before removal, on both halves of the claim. Phase 1 (`entity_id == 0`) is
  peer-only: of the four enqueue sites, `handle_player_grenade_throw`'s host arm
  pre-fills `entity_id`, its self-relay arm and `apply_grenade_throw` sit under
  `!is_host()`, and `GRENADE_THROW` needs a `CAI_Stalker` mirror the host has
  none of (its avatars are `CActor`-derived and fail the cast). And every reader
  of the list is host-gated: all eight `xrr_is_world_item_suppressed` call sites
  are behind `is_host()` — including `drain_pending_creations`, whose queue only
  `xrr_on_item_created_in_parent` (host-gated) fills — while
  `pop_world_item_exclude` skips `sender_conn == 0` entries, which is what the
  deleted call wrote. `xrr_world_items.h` left the file with it.

- **The mid-throw id free is safe** — confirmed by reading, not by running.
  `psNET_direct_connect` does make `Server->OnMessage` run inline, so
  `entity_Destroy` → `vfFreeID` frees the fake missile's id before
  `CBolt::Throw` reaches `spawn_fake_missile()`. Three independent reasons it
  does not matter: (1) a peer's fresh mint goes through `xrr_lease_draw()` in
  `PerformIDgen` and never reaches the generator; (2) `vfFreeID` stamps the freed
  id's 256-id block with the current time and `tfGetID` picks the block with the
  *oldest* stamp, so a just-freed block is the last candidate, not the first —
  reuse needs the other 255 blocks exhausted; (3) even on a collision,
  `Process_event_destroy` has already pushed REJECT+DESTROY into
  `IPureClient::net_Queue` before `Process_spawn` pushes the SPAWN, and that
  queue is FIFO. The reasoning is recorded at the destroy site in `Missile.cpp`.

### Round-3 verification — session 17:25–17:28, 2026-08-20

Two-machine vanilla run (host `Anomaly xrRazom Host`, peer default root), both
installs on the same exe (17:24:51), both logs one clean session each.

| Checked | Result |
|---|---|
| `xrr_patch_release_item_manager` install line | present, host 17:25:32 + peer 17:25:56 |
| `![axr_main …]` callback complaints | 0 on both — the intercept existed before the register |
| `xrr_host_on_peer_item_take missing` | 0, against 4 host-side transfers |
| peer bolt pickups | 3/3 transferred; 0 `names nothing`, 0 CONTENDED, 0 adopt failures |
| `[grenade] LINK` | 0 |
| duplicate ground copy on the peer | none — exactly one `[LSS] Spawning object [boltN]` per id |

All three bolts were **peer** throws (peer destroys its own fake — 29942 / 29941 /
29940, parented to bolt 21512 — then both machines spawn the host's twin at the
same id: 1116, 1384, 1650). Every pickup landed inside the 2 s suppression window
(~110–400 ms in) and applied its `ITEM_MOVE`, which re-exercises the bolt-8077
class from fix C.

Unproven and unprovable from a log: that `unmark_item` actually dropped the id.
It is silent, and its effect is 4–12 game-hours out. What the run shows is that
the callback chain reaches the handler.

**Grenades — four throws, both directions, all through drain Phase 1.** The
throw path logs nothing on success, so it reads only through entity lifecycles:

| | held | flying | host mint | peer spawn |
|---|---|---|---|---|
| host throw | 1970 | 3174 | 17:27:07.576 | 17:27:08.033 |
| host throw | 1994 | 3175 | 17:27:12.066 | 17:27:12.620 |
| peer throw | 1971 | 4143 | 17:27:31.151 | 17:27:31.366 |
| peer throw | 1995 | 4405 | 17:27:35.961 | 17:27:36.198 |

A host throw stays vanilla-local but relays `PLAYER_GRENADE_THROW` to peers, so
the receiving side runs `apply_grenade_throw` → Phase 1 exactly like a peer
throw does; the two peer throws additionally show the originator destroying its
own fake first (29932 under 1971, 29931 under 1995). So the deleted suppression
call sat in a path all four crossed. Each flying entity spawned **once per
machine at the same id** — the lootable duplicate never appeared — and **none of
the four drew an `ItemRemove`**, which is round 2's "a detonating grenade must
not emit `ITEM_REMOVE`" holding; the contrast case is visible in the same log,
where inventory grenades 1970 and 1994 do get `releasing the mirror copy`.

**Still owed:** zero adopt failures this run, so Phase 1's fresh-id grenade
fallback and the kinematic-seeding gate that guards it are still untaken. No
host-thrown *bolt* was picked up by the peer (the H1 non-alife class), no
`bolt_bullet`, and no remote-peer throw-feel check at real RTT.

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
remote-peer (192.168.88.210) throw-feel check at real RTT. The grenade one is now
load-bearing: the four fixes above change the grenade path in three places (adopt
fallback, kinematic seeding gate, `ITEM_REMOVE` exclusion) and none of it has run.

The reject race (`tries to reject item … that has no parent`) fired once more at
22:36 — addressed above, unverified.
