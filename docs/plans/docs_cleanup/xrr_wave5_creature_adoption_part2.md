# Ledger: docs/designs/ids/xrr_wave5_creature_adoption.md, part 2 (§5.6 to the end)

Package W2, target `docs/guides/world_sync_creatures.md` (avatar facts: `engine/actor-avatar-npc.md`).
Part 1 (§0 to §5.3) is a separate ledger. `MR` = `src/xrGame/xrRazom/mirror/xrr_mirror_registry.cpp`,
`MS` = `mirror/xrr_mirror_spawn.cpp`, `RA` = `net/xrr_rpc_alife.cpp` (all under `src/xrGame/xrRazom/`).

## 1. Verdict

**HISTORY** (confirmed). Everything this part describes was built on the pre-rows world: the mirror set,
`m_corpse_ids`, the adopt detectors, peer-side dormancy, the occupancy probe. That world has been rebuilt
(host rows at the online edge, no mirror set, `xrr_claim_host_id` with squatter eviction). What survives is
a handful of mechanisms the rebuild kept (the queued-spawn mutation, `resolve_obj`, the id-0 refusals) and
one decision whose why still matters (§5.4, the recycling exposure). The §5.3a leader star is built and
already documented. Nothing from this part needs a remainder doc.

## 2. Facts to fold

- **A release or offline acts on the queued online directly; no note survives.** `queued_spawn_released`
  (`MS`) erases every queued entry for the id and logs `[xrRazom][rel] DROP queued mirror spawn host=… sec=…
  (release beat the drain)`. `ENTITY_RELEASED` (`xrr_teardown_mirror`, `RA`) passes `drop_avatars=true`;
  `ENTITY_OFFLINE` (`xrr_offline_mirror`, `RA`) passes `false`, because the host keeps an avatar entity.
  `queued_spawn_died` sets `alive = 0` on queued non-avatar entries (`[rel] … forced to corpse (NPC_DIED beat
  the drain)`), called from `NPC_DIED` only when the id holds no host creature record here. Every non-avatar
  entry is registered at `enqueue_spawn` (`register_mirror` → `claim_host_id` → `create_mirror_cse`, `MS`),
  so that branch is an entry whose claim returned `Retry` (queued, no record yet); avatars are exempt. Why:
  spawn and death/release ride one ordered reliable stream, so anything a note could affect is already
  queued; acting on the queue leaves no state to mis-flag a later entity at the same id. **[missing]** (Peer →
  online drain; both `[rel]` lines go to §Log lines as expected-but-rare, not warning signs).
- **`NPC_DIED` for a held record with no live CObject** (`RA`): `mark_pending_setup_dead`, health 0, and for
  an offline record on this level `teleport_object` to where it fell plus `queued_spawn_moved` so a queued
  online does not put it back where it was alive. **[missing]** (Edges table, Death row says only
  `on_mirror_died` + local `Die()`). Code-found, not from this source; flag for part 1's checker.
- **`xrr_teardown_mirror` is the invalidation edge for every deferred structure keyed on the id** (its own
  comment, `RA`): it rides the reliable stream ahead of any re-mint. It forgets npc-info, squad links and
  bolts, drops the queued spawn (avatars too), drops an avatar's registration, and `teardown_registered`
  (`MR`: `cancel_pending_arm`, `remove`, `drop_pending_setup`, `xrr_release_entity`). **[missing]** (Edges,
  Release row).
- **Per-id state is erased with the mirror** (`MirrorRegistry::remove_client`, `MR`): weapons, goodwill
  (`m_actor_goodwill`), script anims, torches, last flags, monster-ability state; children are released.
  Keyed on the id, a stale entry would apply to the next creature at that id. **[in-guide: MirrorRegistry]**
  lists the state, not that `remove_client` erases it — one clause.
- **`MirrorRegistry::resolve_obj(u16)`** = `net_Find(id)` accepted only if `xrr_is_remote_authored_or_corpse`
  (`MR`). Used by every handler that *drives* a mirror (state bulk, corpse pose, weapon, monster ability,
  NPC hit, trade, physics). Why: a wire id this peer does not mirror must never reach an unrelated local
  object wearing it. Read-only resolvers stay bare `net_Find` (`xrr_resolve_aim_target`, `mirror_apply`;
  `resolve_tag_entity`, `ui/xrr_tag_render.cpp`; `xrr_resolve_host_id`, `sync/xrr_mirror_map.cpp`).
  **[missing]** (MirrorRegistry; or npc_mirror_sync, package N — writer decides, write once).
- **A wire id 0 is refused at the peer→host creature handlers**: `PEER_NPC_KILLED` (`RA`) and
  `xrr_handle_peer_npc_hit` (`net/xrr_rpc_npc_hit.cpp`), "id 0 is the host's own actor". `NPC_DIED` refuses
  a killer id 0 for the same reason on the peer. **[missing]**; the general rule is already in
  `engine/alife-objects-ids.md` (a bare 0 has three meanings) — link, don't repeat.
- **Creature-id unreliable channels are exactly two**: `ALIFE_NPC_STATE_BULK` (`send_rpc_to_conn_unreliable`,
  `ai/xrr_ai_broadcast.cpp`) and `CORPSE_POSE` (`sync/xrr_corpse_sync.cpp`). Every discrete creature edge
  (death, weapon, shots, ability, planner, release, offline) is reliable. The bulk reader drops a whole
  reordered or duplicate bulk by its `server_tick` (`xrr_apply_npc_state_bulk`, `mirror/xrr_mirror_apply.cpp`;
  a backward jump ≥ 10000 is a host level change and is accepted). **[missing]** (needed by the §3 decision).
- **Wire widths**: `ENTITY_RELEASED`, `ENTITY_OFFLINE` and `NPC_DIED` carry the creature id as `u32` and the
  handlers refuse `> 0xFFFF`; the bulk and the uid-free per-creature messages carry `u16`.
  `XRR_MAX_ENTRY_BYTES` = 48 (`ai/xrr_ai_broadcast.h`). **[missing]**, optional detail.
- **Host avatar on a peer**: `xrr_proxy_host_avatar_host_id` (`player/xrr_peer_proxy.cpp`) =
  `dummies().host_id(online_bulk().inbound_source_netid())` — the bulk header's sender is always the host.
  Consumers: `IsPeerHostAt` (party HUD leader star), the `XRR_PARENT_HOST_ACTOR` decode in
  `xrr_mirror_apply.cpp` and `xrr_item_facts_peer.cpp`, and `NPC_DIED`'s killer decode. 0 until the bulk
  arrives and after `OnlineBulkAccumulator::reset` (`clear_level_sync_state`, `reset_owned_subsystems`).
  **[in engine/alife-objects-ids.md §bare 0]** and **[in coop_ui.md]** — nothing to add.

## 3. Decisions worth keeping

- **Recycling exposure on the unreliable creature channels: accepted, no generation byte, no reliability
  change** (§5.4, user decision). A stale `ALIFE_NPC_STATE_BULK` / `CORPSE_POSE` entry arriving after the
  host freed id N and re-minted it for another creature drives the successor for one tick, then the next
  packet supersedes it. Why it stands: the payload is continuous state only; the release reaches the peer on
  the reliable stream first; `resolve_obj` refuses anything not a mirror/avatar/corpse; whole stale bulks are
  already dropped by tick. Rejected: (a) making the bulk reliable + chunked — one reliable FIFO per
  connection (`ConfigureConnectionLanes` is called nowhere), so per-tick state would queue behind the join
  drain and every reliable stream, retransmit already-superseded state, and a single loss would stall every
  mirror; (b) a per-id generation byte — a correlation key (`uid mod 256`) back on the wire. Held in reserve:
  a host-tick spawn stamp per mirror, with the peer dropping bulk entries older than the mirror's spawn (the
  per-bulk tick half now exists). **[missing]** → world_sync_creatures Decisions (or npc_mirror_sync, N).
  The source's "rely on the detectors" half is gone with the detectors (§7 drop list); today's signals are
  `mirror stale teardown`, `mirror claim refused` (`MirrorRegistry::claim_host_id`, `MS`) and
  `xrr_release_squatter`'s `id collision` lines (`sync/xrr_entity_release.cpp`).
- **The host is the sole minter of ids that appear on the wire as creature identities** — not of all
  creature ids: task shadows are peer-local mints (`xrr_create_task_shadow`, `MR`, `spawn_item(…, u16(-1))`).
  **[in-guide: MirrorRegistry]** implicitly ("shadows are the one set kept"); one sentence would make the
  invariant explicit.
- **Never tear down an innocent occupant to make room for a mirror.** Now encoded in `xrr_release_squatter`:
  it refuses for the peer's own actor/items, a host creature or an avatar, and releases only a peer-local
  squatter. **[in world_sync_objects.md §the claim]**.
- **§6 "what does not change"**: still true — netid keying is transport identity; vanilla SP untouched (all
  gated); the lease stays because the dry-pool fallback (`lease pool DRY — falling back to local fresh mint`,
  `core/xrr_id_space.cpp`) is what keeps a dry pool from an `R_ASSERT`. Dead: "the mirror set", "host never
  reads `MirrorRegistry`" (see §5), the 2048 pool size (`LEASE_INITIAL` = 512 today).

## 4. Open items

| Item | Code confirms open? | Home |
|---|---|---|
| §5.3a party-HUD leader star | **closed**: `lua_players_is_peer_host_at` (`net/xrr_net_script.cpp`) compares against `xrr_proxy_host_avatar_host_id`; `xrr_peer_hud.script` consumes `IsPeerHostAt` | none (coop_ui.md already documents it) |
| `XrrPlayerDummyRegistry` keeps pairwise-identical sets (`m_host_ids`/`m_client_ids`, `m_netid_to_host`/`m_netid_to_client`, `player/xrr_player_dummy_registry.*`); host registers `(proxy_id, proxy_id)` (`player/xrr_peer_proxy.cpp`), peer `create_mirror_cse` spawns at the host id (differs only if the claim was refused, which drops the entry) | yes, both pairs still exist | memory open item (simplification candidate, not a defect) |
| §7.8 shadow adoption (shadow takes its host id; must release the shadow when the mirror arrives) | not built; `_G.xrr_shadow_dedup` still maps host id → peer-local shadow id | drop (an optimisation idea, not open work) |
| §5.6b "split the ADOPT-OVER-RELEASED census by `was_online`" | moot: the detector is gone | drop |
| §5.5.2 `evaluate_parts` host/peer per-part divergence | changed: peer patch now mints only its own inventory's table (`xrr_patch_client.script`); item domain | item_sync.md (package I, done) — not W2 |
| §7.2 "does the peer carry creature CSEs it should not?" | answered by the rebuild: `xrr_peer_blocks_online` blocks the peer's own creatures; every creature is a host row | drop |

## 5. Contradictions

- **C1 gns lane doc cite.** `designs/architecture/xrr_gns_lane_separation.md`, motivation bullet 2, cites
  wave5 lines 1459-1467 as having "explicitly named `ConfigureConnectionLanes` as the instrument and rejected
  building it speculatively". Source: those lines reject a *reliable + chunked state bulk* and only note that
  `ConfigureConnectionLanes` is called nowhere. The fact the cite backs (the lease refill queued behind the
  join drain on the one reliable FIFO → the initial grant covers a whole drain) is in code: the comment on
  `xrr::idspace::LEASE_INITIAL` (`core/xrr_id_space.h`); `ConfigureConnectionLanes` has no call in `src/`.
  Replace the cite with that anchor. The gns §6 "held in reserve" mention is a fair reading (a bespoke
  workaround kept in reserve instead of lanes, i.e. the host-tick stamp) and can stand, minus the dead link.
  Settled by code.
- **C2 §6 "Host-side `MirrorRegistry`: nothing on the host reads it."** Code: the host calls
  `mirrors().ensure_weapon` for an avatar's queued weapon (avatar emit, `sync/xrr_alife_send.cpp`). Guide
  makes no peer-only claim; keep it that way. Settled by code.
- **C3 §5.4 "a refusal policy is deliberately NOT written; adopt-over-live stays a loud fallback".** Code now
  evicts a peer-local squatter and tears down a registered other creature (`claim_host_id` → `mirror stale
  teardown`, `MS`). Guide already describes the current behaviour ("Another creature: tear the old record
  down"). Settled by code; source-internal only.
- **C4 §6 lease size 2048.** Code: `LEASE_INITIAL` = 512. Source-internal; no guide states a size.

## 6. In-game test status

- Source gate records (§5.6b 3 machines, §5.5.1, §5.3.1, §5.2.1, §5.0.1) all predate the rows rebuild; they
  prove nothing about today's code beyond the then-new `queued_spawn_released` firing correctly
  (`DROP queued mirror spawn` ×4 at a world-entry boundary, §5.6b). Do not carry any as a current claim.
- Not covered even then: corpse drag (`CORPSE_DRAG`), `TELE_GRAB`, the host-side release → re-mint of the
  same id for an unrelated creature (the recycling case; never produced on demand in five gates).
- No memory note cites this doc. Nothing to ask the user for this part.

## 7. Suspected code defects

None found.

## 8. Wrong code comments (not edited)

- `sync/xrr_corpse_sync.cpp`, `mirror_corpse_at`: "resolve_obj also covers the corpse set a dead mirror moves
  into." No corpse set exists; `resolve_obj` accepts a corpse by `xrr_is_remote_authored_or_corpse`.
- `mirror/xrr_mirror_registry.h`, above `queued_spawn_died/moved/released`: "Player dummies are exempt" —
  true for died/moved, not for `queued_spawn_released(…, drop_avatars=true)` (the `.cpp` comment is right).
- Low confidence: `xrr_net_client.script`, `xrr_release_redundant_shadows`: "a peer-allocated shadow id can
  coincide with the host's" — with peer mints drawn from host-reserved lease ids this holds only on a
  starved (dry-pool) mint. Harmless guard; reword or leave.

## Drop list (gone)

Gone: sync-uid (`xrr_sync_uid.h`, allocators, `uid_of_client`, `client_id_by_uid`, `sync_uid` fields);
`m_pending_dead`/`m_pending_released` notes; `XrrNpcInventoryQueue` and `drop_npc_inventory`;
`m_corpse_ids`/`is_corpse`/`is_mirror_or_corpse`/`move_to_dead` corpse set; the mirror set and
`xrr_is_mirror_npc`/`xrr_is_mirror_corpse`; `m_host_to_client` & co., `XrrPlayerManager` id table,
`get_local_id_by_server_id`, `pstor_read_value` `ID_FIELDS`; Lua `XrrMirrors():IsMirror/IsMirrorOrCorpse/
Remove`, `XrrAlife():GetServerIDByLocalID/GetLocalIDByServerID/SendPeerNpcKilled`; `ResyncItemParts`
binding; workshop `host_release`; detectors `WORLD-BUILD DIVERGENT`, `ADOPT-OVER-RELEASED`/`s_aor_total`,
adopt fallback counter, occupancy census probe, draw trace, per-mint census, `dump_mint_stats`,
container `[diag] census`, `recv_container_snapshot`, `reconcile_set` lines; peer-side dormancy
(mirrors are pinned `can_switch_offline(false)`); `STATIC_LIVE_SET`; mirror children drawing lease ids
(children arrive in the rows); §8 corrections to the parent doc (parent doc is itself history);
all gate tables, counts, dates, compile-error anecdotes, sweep lessons.
