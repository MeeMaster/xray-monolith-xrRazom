# Ledger: docs/designs/ids/xrr_wave5_creature_adoption.md — part 1 (§0–§4, §5 intro, §5.0, §5.2, §5.3, §5.3.2)

Package W2, target `docs/guides/world_sync_creatures.md` (secondary: `docs/engine/alife-objects-ids.md`,
`docs/guides/player_sync.md`). Part 2 (§5.4–§5.6: the recycling decision, map and uid deletion) is
another agent's ledger; nothing below restates it. Paths relative to `src/xrGame/xrRazom/` unless
stated.

## 1. Verdict

**HISTORY** (confirmed). The doc plans and records a staged migration against a world that was since
rebuilt: the peer's world is now the host's rows at the host's ids, creatures are host rows at the
online edge, there is no mirror set, and `sync/xrr_mirror_map.*` is the claim/adopt helper plus a bare
`net_Find`. Almost every mechanism the lines name is gone; the few survivors are listed in §2, most
already documented elsewhere.

**Gone (grep-verified absent from `src/`, scripts):** the occupancy probe and census
(`peer_probe_mirror_occupancy`, `reset_mirror_occupancy`, FREE/SAME-CREATURE/… buckets); the sync-uid
(`xrr_sync_uid.h`, `client_id_by_uid`, `uid_of_client`); `m_pending_dead` / `m_pending_released`; the
host↔client id maps (`m_host_to_client`, `m_dead_host_to_client`, `move_to_dead`, `known_corpse`,
`player_dummy_client_id_from_host`, `player_dummy_host_id`, `is_player_dummy_local`,
`XrrPlayerManager::register_id`, the `pstor_read_value` id rewrite); `STATIC_LIVE_SET`; the id
diagnostics (`ADOPT-OVER-RELEASED`, `xrr_diag_note_released_id`, `WORLD-BUILD DIVERGENT`,
`xrr_note_fresh_id_mint`, draw-trace — deleted in 1238a7dce); the frontier bound on the possession
mint (`host_static_frontier_block`, `frontier_block`); `fresh_rejoin_in_flight` /
`peer_capture_frontier` / `s_frontier_pending` (§5.3.2b's rejoin-lease fix — a same-level rejoin now
disconnects and rebuilds, `xrr_rpc_join.cpp` LOAD_LEVEL handler `fresh_rejoin`); `XrrNpcInventoryQueue`;
the `planner_state != 254` avatar exclusion; the "host_id == 0 is a VALID id" invariant comment in
`xrr_net_script.cpp`; the `xrr_tag_render.cpp` id-collision comment; §1's three-class table and §3B's
peer native creature roster (creatures are not in the peer's world build at all).

## 2. Facts to fold

- **A creature or avatar on the peer exists at the host's id or not at all; no translation table.**
  `sync/xrr_mirror_map.h` header; `xrr_resolve_host_id` is a bare `net_Find`. Rows: `register_row` →
  `xrr_host_row_claim_id` (`mirror/xrr_mirror_spawn.cpp`). Records (crows, psy-dog phantoms, avatars):
  `MirrorRegistry::claim_host_id` → `xrr_claim_host_id`, then `create_mirror_cse` spawns with
  `spawn_item(…, u16(entry.host_id))`. Creatures and items share the one helper.
  **[in-guide: Peer step 4 "claim the root's id"; overview "the claim"]**.
- **A refused record claim drops the entry; there is no fresh-mint fallback.** `claim_host_id` logs
  `mirror claim refused: host=… — entry dropped`; the avatar branch in `drain_pending_mirror_spawns`
  returns on any claim other than `Adopted`. **[missing]** (guide's "Records, not rows" says nothing
  about the id).
- **A record id held by a different entity is torn down as a missed release.** `claim_host_id`: "The
  host releases an id before re-minting it, so a different registered entity here is a release this
  peer missed" → `mirror stale teardown: …` + `teardown_registered`. **[missing]** (the rows path's
  equivalent is in-guide, Peer step 3 "Another creature").
- **The host's own avatar rides a minted stand-in id, never 0.** `host_actor_wire_id`
  (`player/xrr_peer_proxy.cpp`): minted lazily at the first join bulk from
  `xrr::idspace::host_mint_possession_id` (a host reservation, so in no peer's lease), cached so every
  peer gets the same number, dropped — never freed — at `xrr_on_alife_load` ("alife load",
  `mirror/xrr_mirror_registry.cpp`) and at session end (`net/xrr_net_manager.cpp`). Log lines
  `[xrRazom][idspace][w5] host-actor wire id minted: N` / `… dropped (reason): N`.
  **[engine-doc: alife-objects-ids.md §ids has the stand-in; player_sync.md has it]**; lifecycle and
  log lines **[missing]** in both; creatures guide "Records, not rows" **[missing]** (one clause + link).
- **Peer avatars are minted the same way.** `xrr_proxy_spawn`: `host_mint_possession_id` → `FreeID` →
  `spawn_item(…, requested id)`, guard `!= u16(-1)`; registered with `host_id == client_id`
  (`register_player_dummy(peer_netid, proxy_id, proxy_id)`). `host_mint_possession_id` is now a plain
  `PerformIDgen(u16(-1))` clamped by `host_free_id_count` (`HOST_ID_RESERVE`) — no frontier.
  **[engine-doc: `host_id == client_id` is in alife-objects-ids.md]**; the mint path **[missing,
  → player_sync]** (see §7: the dance is vestigial).
- **The host's actor on the wire is `XRR_PARENT_HOST_ACTOR`,** resolved on the peer through
  `xrr_proxy_host_avatar_host_id` (`xrr_resolve_aim_target`, `mirror/xrr_mirror_apply.cpp`).
  **[in npc_mirror_sync.md + alife-objects-ids.md]** — nothing to fold.
- **`XrrPlayerDummyRegistry` keeps `m_host_ids` / `m_client_ids` apart although equal** ("the host
  reads one side, the peer the other", `player/xrr_player_dummy_registry.h`). **[engine-doc: covered]**.
- **The release edge is the invalidation edge for every id-keyed deferred structure.**
  `xrr_teardown_mirror` (`net/xrr_rpc_alife.cpp`, `ENTITY_RELEASED`): forgets npc info, squad
  membership, bolts, the queued spawn (`queued_spawn_released`, avatars included), then
  `teardown_registered`; it rides the ordered reliable stream ahead of any re-mint of the id.
  **[missing]** (guide Edges table: "the only delete" — add the invalidation role).
- **Unreliable state on a recycled id: guarded by class, not by generation.**
  `xrr_apply_npc_state_bulk` resolves `net_Find(npc_id)` and skips anything `getDestroy()` or
  `!xrr_is_npc_mirror`; reordered packets are dropped by `server_tick`; health is never written on a
  dead mirror. A stale packet on an id re-minted to another *creature* is not prevented. **[missing]**
  (one sentence; part 2 owns the decision text).
- **A psy-dog phantom's destroy is a real release edge.** `CPsyDogPhantom::destroy_me` (only while
  `g_Alive`) and `destroy_from_parent` call `xrr_send_entity_released` (`ai/monsters/pseudodog/psy_dog.cpp`;
  host + session gate in `xrr_send_entity_released`, `mirror/xrr_mirror_registry.cpp`). **[missing]**
  (low priority, "Records, not rows").
- A killed NPC frees no id; a corpse keeps it until its cleanup release. **[engine-doc: in
  alife-objects-ids.md]**.
- Task shadows are the one creature class off the host id: `_G.xrr_shadow_dedup[host_id] = local_id`
  (`xrr_net_client.script` `xrr_create_shadow_npc`), minted by `xrr_create_task_shadow` with
  `spawn_item(…, u16(-1))` (lease draw). **[in quest_task_sync.md + world_sync_objects.md]** — not this
  guide's.

## 3. Decisions worth keeping

- **Never a wire 0 for the host's actor** (it is every receiver's own actor); a minted stand-in instead.
  In alife-objects-ids.md and player_sync.md. Missing there: **why cached** (all peers must see one
  number) and **why dropped, not freed** (a reservation with no entity is invisible to a rebuilt
  generator; `vfFreeID` across that boundary is the unchecked free — engine fact already in
  alife-objects-ids.md "vfFreeID is unchecked"). Cost: one leaked reservation per session per world
  entry, deliberate.
- **One adopt helper for creatures and items** (`xrr_adopt_host_id` / `xrr_claim_host_id`), probing
  before `PerformIDgen` because a taken id there is an `R_ASSERT`. Header comment in
  `xrServer::xrr_id_is_free` says the same. Implicitly in-guide via "the claim".
- **No second never-recycled correlation key**; ordering plus the release-edge invalidation instead.
  Not in the guide; part 2's ledger carries the resolution — write once.

## 4. Open items

| Item | Still open in code? | Home |
|---|---|---|
| Stand-in leaks one host reservation per session per world entry | yes, by design | Decisions clause, not a gap |
| §5.2/§5.3 "host-side teardown → re-adopt untested" | moot: the rows model re-claims on every online edge; no separate path | drop |
| §5.3.2a beacon squatting a host item id (19457) | root cause (pool-less rejoin window) gone with the rebuild-on-rejoin; beacons still draw from the lease | drop |
| `host_actor_wire_id` failure path drops the host's avatar on every peer (see §7) | yes | code_issues_to_revalidate |

## 5. Contradictions

None against the current guide. One against a living engine doc — see
`contradictions_W2_W5a.md` row 1 (`alife-objects-ids.md` "The peer mints ids only for its own actor's
items": task shadows and squad beacons also mint from the lease). Frontier wording: no living doc
mentions it (`grep frontier docs/guides docs/engine` empty).

## 6. Test status

- Source: stages 0, 2, 3, 3.2 and 3.2b each "gate-PASSED 2026-07-31" on 2–3 machines (§5 table,
  §5.3.2a/b); commits `c0a8f3432` (stage 2), `5a8f466ec` (stage 5, part 2). All pre-rebuild; the
  mechanisms they tested are mostly deleted.
- README row: `implemented ⚠`. Memory: no wave-5 note.
- The survivors (stand-in, proxy mint, claim helper) run on every join; last recorded GAMMA exercise is
  the connect-spawn PR 97 run (memory `project-world-connect-spawn`). No `†` needed for what folds.
- §5.3.2 heading says "UNTESTED" while §5.3.2a records it PASSED — internal inconsistency, moot.

## 7. Suspected code defects

- **`host_actor_wire_id` mint failure (`player/xrr_peer_proxy.cpp`).** On failure it logs "avatar falls
  back to the relative id 0 this join" and `bulk_add_host_actor` sends `a->ID()` = 0. On the peer,
  `claim_host_id(0)` → `xrr_claim_host_id`: id 0 not free → `xrr_release_squatter` →
  `xrr_is_own_actor_or_item` → `Refused` → entry dropped. So the "fallback" is no host avatar on that
  peer, not a degraded one. Only reachable when the host generator is within `HOST_ID_RESERVE` of
  exhaustion. Confidence: high on the trace, low on impact.
- **Peer-proxy mint dance is vestigial (`xrr_proxy_spawn`).** With the frontier bound gone,
  `host_mint_possession_id` + `FreeID(want, 0)` + requested `spawn_item` yields what a plain
  `spawn_item(…, u16(-1))` would, except the reserve clamp (and on clamp failure it falls to the plain
  mint anyway). Side effect: `FreeID(…, 0)` stamps the block's `m_tTimeID` with 0, which
  `SID_Block::operator<` treats as the oldest-freed block, so later fresh mints prefer it. Simplification
  candidate, not a bug. Confidence: medium.

## 8. Wrong code comments

- `player/xrr_peer_proxy.cpp` `host_actor_wire_id`: "avatar falls back to the relative id 0 this join"
  and "Not cached: that would pin the fallback" imply a working fallback; the peer drops it (§7).
- `player/xrr_peer_proxy.cpp` `xrr_proxy_spawn`: "A minted id lets other peers adopt the avatar" — any
  host id is adoptable now; the mint no longer differs from a plain spawn in that respect.
- `player/xrr_peer_proxy.cpp` log tag `[idspace][w5]` is a dev-process label (wave 5) in a shipped log
  line; harmless, but the tag rots.
