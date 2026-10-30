# Contradictions: W1, group G1 (connect spawn)

Ledgers: `xrr_world_connect_spawn.md` (CS1–CS4), `xrr_world_connect_spawn_plan.md` (CS5–CS10, GW1–GW6),
`memory_W1_connect_spawn.md` (M1–M3, V/U rows). Paths relative to `src/xrGame/xrRazom/`.

| id | ledger | doc says | code does | settled |
|---|---|---|---|---|
| CS1 | design | "Status: proposed … a direction, not a plan" | built and merged (PR 97) | settled by code |
| CS2 | design | step one carries items, containers, world objects, anomalies, ~0.35 MB | the cut writes every parentless root `filter_root` keeps, statics included (`build_cut`) | settled by code |
| CS3 | design | `STATIC_RELEASED` retires in step one | it is the live voice for offline parentless non-creature releases, spawn-id objects, seed fixtures and held squads (`xrr_on_alife_entity_release`); only its join journal went | settled by code |
| CS4 | design | one row message replaces `ALIFE_ENTITY_ONLINE`'s record and the `ITEM_SPAWN` variants | `ITEM_SPAWN`, `WORLD_OBJECT_SPAWN` and kind-0 records remain for what rows never carry | settled by code |
| CS5 | plan | reuse `JOIN_WORLD_SEED`, 4 MB buffer, no pacing | own `WORLD_ROWS` slot; 16 MiB buffer cap checked up front (`net/xrr_net_sockets.h`, `xrr_world_rows_send`) | settled by code |
| CS6 | plan | `take_boot_cut` takes every `JOIN_WORLD_SEED` | takes `WORLD_ROWS` only (`XrrRpcDispatcher::take_boot_cut`) | settled by code |
| CS7 | plan | an overflowing cut sends `BEGIN` + `END` only | `send_failed` closes the connection | settled by code |
| CS8 | plan | `peer_prepare_world_ids(true, …)` with frontier capture | `peer_prepare_world_ids("peer build (rows)")`, no frontier | settled by code |
| CS9 | plan | the stash anchor claims with `spawns_online = false` | the anchor never claims or spawns (`sync/xrr_pda_stash.cpp`) | settled by code |
| CS10 | plan / guide / §6 I-row | guide: the pending item props timer "has not fired since creation rows landed"; I-row: "X10's 116 expiries" | C5 census: 0 `EXPIRED` in the six sessions from 7b-2 on; the 116 predate creation rows (2026-10-01) | **OPEN-ask-user**: has any `pending item props EXPIRED` appeared in a peer log after 2026-10-22? If not, keep the guide line |
| GW1 | plan §4 | objects guide, Releases: "Squads send nothing, because the peer holds none" | `STATIC_RELEASED` goes for a squad the host sent a row for (`xrr::squadrows::host_held`); the overview's message map already says so | settled by code: guide wrong |
| GW2 | plan §4 | objects guide: peer `STATIC_RELEASED` forgets row, mutation, zone, heli, stash state | also `xrr::squadrows::peer_forget` (`xrr_handle_static_released`) | settled by code: incomplete |
| GW3 | plan §4 | objects guide: "about a second at the 4 MiB/s send rate" | 4 MiB/s is `SendRateMax`; min 256 KiB/s; GNS's estimator picks the rate | settled by code: imprecise |
| GW4 | plan §4 | overview message map: `WORLD_CREATE` = lease + host clock | also time factor, faction, health, the m_data body + `mdata_at`, and the PeerDb gear (`xrr_level_send_world_create`) | settled by code: incomplete |
| GW5 | plan §4 | objects guide skip table: the suppression ledger keeps the host's echo away from the dropper (as a skip) | the row is sent to every peer except the dropper (`send_single`); only "announced elsewhere" skips | settled by code: imprecise |
| GW6 | plan §4 | overview links both designs for measurements, decisions, history | both deleted by W1 | phase 3 repoint to the overview's Decisions |
| C1 | plan §3 | §4 "why does `host_owns()` exclude ground items?" | `host_owns` says "Host-dropped ground items are deliberately not covered" with no reason; the guide says "so a peer script may still release it" | **OPEN-ask-user**: is "a peer script may still release a host-dropped ground item" the intended reason (peer mods that clean up ground loot), or is there another? The answer becomes a Decisions line |
| M1 | memory §1 | "remaining `xrr_release_in_flight` users moved to `xrr_client_slots_clear`" is open | done by cleanup C3; one caller kept by design (`xrr_release_squatter`) | settled by code: stale |
| M2 | memory §1 | "the mirror weapon as a slot switch" is open | C4: already vanilla's slot switch; refactor rejected; addon fix shipped (`XRR_ADDONS_UNSTATED`) | settled by code: stale |
| M3 | memory §2 | `OnEntityDespawnRequest` releases any valid id | refuses creatures and avatars; otherwise releases any id, no section (`xrr_net_server.script`) | settled by code: partly open → code_issues row |
| U | memory §3 | creation rows may have no level filter (off-level gap) | no level filter, by design; off-level creations reach peers and register offline | settled by code |
| Va | memory §3 | a joiner never receives car-wreck debris | confirmed, and no hull (the host releases it once its pieces notify); except a piece that re-onlines on the host, or a permanent piece after a host save | settled by code: by design, guide known gap |
| Vb | memory §3 | split copy: never to a joiner (source still whole); dropped when source not live; ghost when source gone | 1st confirmed, but an online source arrives with the part missing; 2nd confirmed; 3rd traced through the peer's own re-online, not observed | settled by code, ghost **OPEN-ask-user**: has a frozen duplicate of a broken object been seen on a peer? |

## Questions for the user (one batch)

1. CS10: any `pending item props EXPIRED` in a peer log after 2026-10-22?
2. C1: the reason a host-dropped ground item is not host-owned on the peer.
3. Vb: a frozen, physics-less duplicate of a broken object on a peer, ever?
4. Plan §5: since PR 97, has a same-level ChangeLevel with a peer, a second peer joining mid-session, or
   an NPC pickup in the join window been played?
