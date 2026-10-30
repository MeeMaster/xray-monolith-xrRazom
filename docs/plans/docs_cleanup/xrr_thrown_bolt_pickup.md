# Ledger: docs/designs/features/xrr_thrown_bolt_pickup.md

Package I, target `docs/guides/item_sync.md` (new section "Bolts"). `PS` =
`src/xrGame/xrRazom/net/xrr_rpc_player_sync.cpp`; `PO` = `src/xrGame/xrRazom/sync/xrr_possession.cpp`;
`FH` = `src/xrGame/xrRazom/sync/xrr_item_facts_host.cpp`; `MS` = `src/xrGame/xrRazom/mirror/xrr_mirror_spawn.cpp`.
Also folds the bolt half of memory `project-gamma-session-2026-10-14-triage.md` (see
`memory_I_verbs_loot.md`).

## 1. Verdict

**FOLD → `guides/item_sync.md`**, new section "Bolts" (under "Peer actions on items" or its own `##`
after "The peer's own inventory"). Built: the one-minter throw, pickup of host-thrown non-a-life bolts,
expiry relay, the `spawn_only` suppress, the transfer-alarm carve-out, the machine-local held bolt, the
PeerDb bolt record and the bolt-lease fix. The throw itself is already in `player_sync.md` ("A thrown
grenade is minted once…", "A thrown bolt flies like a grenade"), and the save facts are in
`engine/alife-objects-ids.md` ("bolts are never saved", `anim_item`); the item_sync section points at
both and holds the item-identity half. One round-2 claim (grenade fresh-id fallback) is contradicted
by the code (VB16).

## 2. Facts to fold

### The throw: one minter (pointer to player_sync)
- On a peer, `CMissile::Throw` (`Missile.cpp`, xrRazom block after `xrr_send_player_grenade_throw`)
  destroys the fake missile instead of launching it; `CBolt::Throw`'s limited-bolts logic and the
  next-fake respawn run unchanged. The host (`handle_player_grenade_throw`, `PS`) `spawn_item`s the
  twin, forces it online, relays the re-stamped packet to every peer *including the thrower*
  (`relay_raw_reliable_except(k_HSteamNetConnection_Invalid, …)`); the thrower's self-branch enqueues
  the pending grenade with its own actor as initiator. `PLAYER_GRENADE_LINK` and the link table are
  gone (grep: no hits). **[in: player_sync]**; item_sync: one sentence "a thrown bolt has one id, the
  host's, on every machine".
- The host twin is `flCanSave = FALSE` (as vanilla's `spawn_fake_missile`), and its destroy timer is
  vanilla's own (`peer_activate_throw` ends in `set_destroy_time`). The peer's drain copy is
  `flCanSave = FALSE` too (`drain_pending_grenades`, `MS`). **[missing]**.
- `xrr_suppress_world_item(id, 0, spawn_only = true)` (`FH`): the throw relay is the announcement, so
  only the duplicate `ITEM_SPAWN` is swallowed; every other seam (the take's `ITEM_MOVE`) still emits
  within the 2 s window. **[missing]** — the defect it fixed (a pickup inside 2 s never reached the
  picker) is the reason.

### Picking up a thrown bolt
- The host's own thrown bolt is vanilla's non-a-life fake missile: the ground-pickup handler (`PS`)
  falls back from the a-life registry to `xrr_server_entity`, and the transfer gate is
  `m_bOnline || live` (a live client object is what `Process_event_ownership` checks). Also covers an
  NPC's `spawn_supplies` bolt on the ground. **[missing]**.
- `xrr_transfer_item` (`PO`) does not alarm on `flCanSave` pre-state for a free-standing `CMissile`
  whose `destroy_time() != 0xffffffff` (thrown, awaiting expiry). **[missing]** (one clause; explains a
  quiet log).

### Expiry
- `xrr_on_world_object_destroy` path in `FH`: a free-standing destroy goes out as
  `ITEM_REMOVE DESTROY` for a world-channel item unless it is a thrown grenade detonating
  (`is_thrown_grenade_detonating`: missile + explosive + `flCanSave` clear — every machine runs its own
  fuse); for the host's non-a-life thrown bolt (`is_thrown_bolt_expiring`) the remove is the only thing
  that ends the peers' copy. **[missing]**.

### The bolt in an inventory
- A player's bolt is machine-local in the hand: the peer's copy of an avatar mints its own
  (`CXrrPeerAvatar::mint_local_bolt`, `player/xrr_peer_avatar.cpp`, via
  `MirrorRegistry::spawn_weapon_entity`), `bolt` and `bolt_bullet` only (`xrr_section_is_bolt`, `PO`),
  deduplicated by the server child list; any other missing weapon is refused. **[in: player_sync,
  engine/alife-objects-ids]**; item_sync pointer only.
- PeerDb keeps a peer's bolts: `CSE_ALifeItemBolt::can_save()` is always false and the peer's
  `m_data.bolts` channel is dead, so the PeerDb record is the peer's only bolt carrier across joins and
  loads. **[in: engine/alife-objects-ids "bolts are never saved"]**; item_sync must say so in the bolt
  section (it is the rule that forbids "just drop bolts from reporting").
- `ITEM_INTENT ADD` of a bolt records it in PeerDb but never promotes it into the avatar
  (`!xrr_section_is_bolt` in the ADD case, `PS`): a mid-play bolt ADD stays a lease id with a record
  and no entity. **[missing]**.
- **Bolt lease fix (memory, verified in code).** On a cross-level host transition
  `PeerPlayerData::bolts_await_report` is set (`net/xrr_net_level_change.cpp`; the peer re-mints its
  bolts from its own save under new ids); while set, the after-load gear reservation and
  `xrr_materialize_avatar_inventory` skip bolt records (`PO`), so neither squats an id the new lease may
  hold. `store_inventory` (`player/xrr_peer_db.cpp`) and the gear serve clear it. On an inventory report
  (`handle_player_inventory`, `PS`), `xrr_promote_reported_lease_bolts` (`PO`) promotes reported bolts
  whose id is the sender's own lease id (`host_lease_owner_of`) into the avatar. **[missing]**.
- `xrr_section_is_anim_item` is no longer the "untracked" test; `xrr_section_is_untracked` is
  `release_on_first_update || !cform` (`PO`), so bolts (and torches) are tracked. **[in:
  engine/alife-objects-ids]** (`anim_item` is not a transient test); item_sync needs nothing.

### Destroying an avatar item
- `xrr_destroy_avatar_item` (`PO`) parks a removal until the server and client views of "held by" agree
  (per-frame queue drained from `xrr_tick_possession`, 4-frame detector deadline that names a refused
  take). Not bolt-specific. **[missing]**; belongs in item_sync's "peer's own inventory" (REMOVE) as one
  line, or nowhere.

## 3. Decisions worth keeping

- **One minter, as vanilla MP had it**: the thrower's prediction bought one RTT of local flight the host
  overwrote anyway, and cost a LINK message, a translation table and kinematic seeding. The swing masks
  the RTT. **[in: player_sync]** as fact; the why is **[missing]** there — W/P's call; item_sync can
  carry it in one sentence.
- **Bolts stay in PeerDb** (the only persistence a peer's bolts have); dropping them from reporting was
  rejected, so was a lease→gear id handoff in favour of `bolts_await_report` (memory). **[missing]**.
- **A thrown bolt's copy flies at the host id or not at all** (an identity-less lootable copy is the
  defect the model removes). **[missing]**.
- **CanTake under unlimited bolts left as vanilla's default (takeable)**: computing it on the host via
  `CBolt__State` would, on a missing functor or a not-yet-landed `JOIN_DIFFICULTY`, read "unlimited" and
  mark bolts non-takeable under limited bolts. **[missing]**; known-gaps line.

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| A mid-play bolt `ADD` never promotes; only an inventory report does (`xrr_promote_reported_lease_bolts`) | yes (`PS` ADD case) | — | known gaps |
| `on_item_add` before CLIENT_READY records without promote (residual seam, memory) | yes by shape (ADD path has no ready check that promotes later) | — | known gaps or memory |
| CanTake under unlimited bolts: a peer-thrown bolt is takeable in unlimited mode (vanilla: not) | yes | accepted | known gaps (cosmetic) |
| Host disconnect mid-throw: the peer destroyed its fake and the spawn never arrives — one bolt lost | yes (by design) | accepted | known gaps (session-death edge), or drop |
| `device_torch` excluded from PeerDb (doc's "adjacent, not touched") | likely moot: untracked = transient or no cform; not verified for `device_torch` | — | ask / drop |
| Not exercised in-game: host-thrown bolt picked up by a peer after the review fixes? (H1 verified once at 22:36: NPC bolt 4690), `bolt_bullet`, a grenade explosion after fix C, remote-RTT throw feel; promote half of the lease fix untested (memory) | — | partly | ask user |

## 5. Contradictions (prefix VB)

- **VB16 grenade adopt-failure fallback.** Doc round 2: a grenade whose host id is taken locally "now
  flies at a fresh local id". Code (`drain_pending_grenades`, `MS`): "The copy flies at the host's id or
  not at all" — a failed `xrr_claim_host_id` logs `host id … not claimed here — no visual` and drops the
  entry, grenade or bolt. No `II_BOLT` discriminator in xrRazom (only vanilla's in `Level.cpp`). Settled
  by code (id-perfect model replaced the fallback).
- **VB17 P3 destroy timer.** Doc plan: arm `set_destroy_time` on the host twin. Doc results: not needed,
  `peer_activate_throw` already does. Code agrees with the results. Settled.
- **VB18 retired slot.** Doc: `XRR_RETIRED_0x31` / `RETIRED_31` kept in the enum. Code: no retired rows
  (`net/xrr_msg_table.h`). Settled.
- **VB19 anim-prop carve-out.** Doc round 2: bolts carved out of `xrr_section_is_anim_prop`. Code: no
  such predicate; tracking uses `xrr_section_is_untracked` (transient or no cform). Settled.
- **VB20 the peer-take callback.** Doc follow-on B: the take broadcast
  was replaced by a direct `release_item_manager` call; round 3 restored a callback. Code: the round-3
  shape (`xrr_on_peer_item_take`, see the take-seam ledger). Settled.

## 6. In-game test status

- README row: `implemented †`.
- Doc: proto-79 run 2026-08-19 verified (0 "names nothing", peer pickups of peer- and host-thrown bolts,
  grenades unaffected); session 22:36 verified fix C (bolt 4405) and the H1 NPC-bolt class (4690);
  round-3 run 17:25 verified 3/3 peer bolt pickups, 4 grenade throws with no `ItemRemove`. Not
  exercised: fresh-id grenade fallback (now gone, VB16), `bolt_bullet`, a grenade explosion after fix C,
  remote throw feel, the 2 s `flCanSave` late addition "not build-verified".
- Memory `project-gamma-session-2026-10-14-triage.md`: lease collision fix tested 2026-10-14 GAMMA
  (jupiter→l01_escape: "1 bolt(s) awaiting", no lease lost, peer kept its bolt); committed c97bd10a6;
  the promote half (`xrr_promote_reported_lease_bolts`) untested in-game.
- **Questions for the user:** (1) Given several runs, can the bolt section go without `†` except for the
  reported-bolt promotion? (2) Has a peer thrown a grenade that exploded normally on all machines since
  these changes (doc calls it load-bearing)? (3) Ever seen a peer's bolt go missing after a host
  save-load since c97bd10a6?

## 7. Drop list

- Status header, v1/v2 history, symptom logs and ids, the P1/P2/H1/H2/P3 table, "what vanilla MP did"
  (keep one sentence), §2 deletions, implementation checks, all measurement tables and session
  narratives, the `xr_vector` iterator-constructor note (generic; maybe `engine/` but not item_sync),
  the include list, `xrr_wire_id_from_local` deletion, the Phase-1 suppress deletion reasoning, the
  mid-throw id-free reasoning (recorded at the `Missile.cpp` destroy site).

## 8. Code findings

(a) Wrong code comments:
- `CMissile::net_Destroy` (`src/xrGame/Missile.cpp`): "scrub any mirror-map entry for this flying
  missile so a stale host_id → local_id mapping doesn't outlive the entity (a future grenade could
  inherit the same local id and get misrouted)". `xrr_on_missile_destroy` (`sync/xrr_grenade_send.cpp`)
  now only calls `phys_broadcast().on_object_destroyed(local_id)`; there is no host→local map (ids are
  shared). Should say it drops the physics-broadcast entry.
- `drain_pending_grenades` (`MS`), the seeding comment: "Never for a fresh-id fallback: nothing would
  drive it." No fresh-id fallback exists any more (the claim failure drops the entry), so the
  `e.entity_id == u16(e.host_grenade_id)` half of the condition is always true on a peer. Comment (and
  the redundant test) describe a removed path. Low.
- `xrr_section_is_bolt` declaration (`sync/xrr_possession.h`): "a peer's bolt id names an unrelated
  entity on the host" — true of the pre-lease world; today a peer's bolt is minted from its lease and
  names nothing on the host (and `xrr_promote_reported_lease_bolts` can make it the avatar's real
  entity). Medium confidence it is stale; reword to "a peer's bolt is re-minted from its own save, so
  its id is the peer's, not the host's".

(b) Suspected defects: none new (the mid-play no-promote is a known limit, not a defect).

## 9. Stale claims in other docs

- `docs/guides/item_sync.md` "Identity": "what happens to bolts, is in alife-objects-ids.md#ids" — the
  bolt facts are under `#saving` and `#items` there; the new Bolts section should be the pointer target.
- `docs/guides/player_sync.md` (P): agrees with the code; could link the new item_sync bolt section.
