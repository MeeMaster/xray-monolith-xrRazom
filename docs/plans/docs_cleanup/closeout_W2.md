# Close-out: package W2 (world_sync_creatures)

Status: phases 1–4 done (review: (i)). Shared edits below are proposals for the governing session. Nothing
staged or committed.

## (a) Files changed and deleted

Changed:
- `docs/guides/world_sync_creatures.md` (354 → ~600 lines). New: the release as the invalidation edge; "Before
  the online" (queued-spawn mutation, death of a held record with no client object); records registering at
  dispatch and `MirrorRegistry::claim_host_id` (stale teardown, Retry 5 s, Refused, no fresh-id fallback);
  the two unreliable creature channels; MirrorRegistry rewritten around a predicate table (adds
  `xrr_peer_world_live`, the wire-id forms, the remote-authored family, `resolve_obj`, `remove_client`,
  the shadow set's mechanics and why, the `u16` death guard, `PEER_NPC_KILLED` and the id-0 refusals); the
  host-actor stand-in id; Squads expanded (arrival, create order fixed, `follow_commander`, the link
  invariant, refresh and section change, `_G.alife_release`, teardown, what it gives mods), "The engine facts
  squads rest on", "SQUAD_REGISTRY: map spots, beacons, offline squads" (scan, wire, beacons, task anchors,
  transitions); new log lines; a new "Decisions that stand" section; Known gaps rewritten (member-index gap
  removed: no such index exists).
- `docs/engine/actor-avatar-npc.md`: §Mirror NPCs gains the binder/`CCustomMonster` gate pairing, "Which
  predicate a site asks" (site table, the condition-skip health floor, the grenade initiator latch,
  `CAI_Stalker::Die`'s ammo skip); Contents line updated.
- `docs/designs/world/xrr_squad_rows.md`: rewritten in place as the TRIM remainder "Squads as host rows:
  scope B" (proposed): scope B + the companion items open after scope A.
- `tools/xrr_test/tests/squad_rows.lua`: header link → `docs/guides/world_sync_creatures.md#squads`.
- Code comments: see (g).

Deleted (plain `rm`):
- `docs/designs/architecture/xrr_remote_authored_predicates.md` — **FOLD**, not TRIM: every stage and every
  §7 fix is built (PR 98); nothing left for a proposed doc.
- `docs/designs/ids/xrr_mirror_register_before_online.md` — mostly SUPERSEDED by the creature rows (no join
  sets, no first-online hold); the survivors folded.
- `docs/designs/ids/xrr_wave5_creature_adoption.md` — HISTORY.
- `docs/designs/features/xrr_squad_registry_sync.md` — **FOLD** (not SUPERSEDED): the registry is built and
  still carries spots, beacons, offline squads and task anchors.
- `docs/audits/peer_squad_identity_analysis_2026-10-12.md` — SUPERSEDED; tiers/risks → Decisions.

Ledger (deleted with the folder): `xrr_remote_authored_predicates.md`, `xrr_mirror_register_before_online.md`,
`xrr_wave5_creature_adoption_part{1,2}.md`, `xrr_squad_rows.md`, `xrr_squad_registry_sync.md`,
`peer_squad_identity_analysis_2026-10-12.md`, `contradictions_W2*.md`, `review_W2.md`, this file.

## (b) README edits

Remove: `designs/architecture/xrr_remote_authored_predicates.md` (≈30 and ≈50),
`designs/ids/xrr_mirror_register_before_online.md` (≈36 and ≈80), `designs/features/xrr_squad_registry_sync.md`
(≈74), `designs/ids/xrr_wave5_creature_adoption.md` (≈84), `audits/peer_squad_identity_analysis_2026-10-12.md`
(≈121).

Replace both `xrr_squad_rows.md` rows (≈38, ≈102) with:

`| [xrr_squad_rows.md](designs/world/xrr_squad_rows.md) | proposed | Squads as host rows, scope B: every squad in the cut, the record replaces the beacon; plus the companion items open after scope A (built: guides/world_sync_creatures.md#squads) |`

Change the `world_sync_creatures.md` row (≈183) to:

`| [world_sync_creatures.md](guides/world_sync_creatures.md) | reference | Creatures: online/offline edges as rows, the release as the invalidation edge, peer create and refresh, the claim, before the online, the online drain, passivity gates, MirrorRegistry and the predicates, records, squads (rows, engine facts, SQUAD_REGISTRY spots and beacons), decisions, known gaps |`

## (c) Inbound links to deleted sources (outside W2's files)

| File | Link to | Replace with |
|---|---|---|
| `docs/designs/architecture/xrr_gns_lane_separation.md` (STAY), motivation bullet 2 | `xrr_wave5_creature_adoption.md:1459-1467` "which explicitly named `ConfigureConnectionLanes` as the instrument and rejected building it speculatively" | "(the comment on `xrr::idspace::LEASE_INITIAL`, `src/xrGame/xrRazom/core/xrr_id_space.h`; `ConfigureConnectionLanes` has no call in `src/`)". The paraphrase overstated the source: wave 5 rejected a reliable + chunked state bulk; it never named lanes as the instrument. The "held in reserve" mention in its §6 can stand (governing session) |
| `docs/designs/ids/xrr_mirror_spawn_cse_blob.md` (STAY) header | `xrr_mirror_register_before_online.md` "once that split lands … §4.3's drain steps run at dispatch … dropped there, §3" | "Builds on the create-at-dispatch model ([world_sync_creatures.md](../../guides/world_sync_creatures.md#at-dispatch-in-stream-order)): rows now register the record and its inventory at dispatch, and `register_mirror` remains only for records and the rows' fallback." The design itself may be largely moot now that creatures ride `Spawn_Write` rows — worth a STAY re-check (governing session) |
| `docs/designs/architecture/xrr_world_connect_spawn_plan.md` (two cites) | `xrr_squad_rows.md`, `xrr_mirror_register_before_online.md:283` | none if W1 deletes it (HISTORY) |
| `docs/gamma/SUPPORT_STATUS.md` #11 | `audits/peer_squad_identity_analysis_2026-10-12.md` | replace the whole item (package G) with: "11. **Mirror squad identity: built for squads with a held member.** A peer holds the host's squad as a record whenever it holds one of its members ([squads](../guides/world_sync_creatures.md#squads)): `get_object_squad(mirror)` answers and `group_id` is set, so mods that read a mirror's squad take their real branch. The recruit-family dialogs this made reachable run on the host (fanat, `rescue_hostage`, Tronex paid companions, G_FLAT Individually Recruitable Companions). A squad none of whose members the peer holds still has no record (scope B, [xrr_squad_rows.md](../designs/world/xrr_squad_rows.md)); squad story ids stay unregistered." |
| `docs/README.md` | see (b) | — |
| `docs/plans/docs_cleanup_scope.md` §2 | all W2 rows | governing session |

`git grep` found no other hits (no `.claude/`, code or tools links besides `squad_rows.lua`, fixed).

## (d) Memory edits

**`project-retire-mirror-set.md`** — new body:

> MirrorRegistry membership sets retired for `xrr_peer_world` + the class rule; PR 98 merged `ff958d579`
> (2026-10-25), all stages and the §7 fixes, no protocol change. Mechanism and decisions:
> `docs/guides/world_sync_creatures.md` (MirrorRegistry) and `docs/engine/actor-avatar-npc.md` (Which predicate
> a site asks). Confirmed tested in-game by the user (2026-10-30): the harness cases, the host avatar's
> throws, a same-level reload. **Never tested:** looting a corpse through the UI; psy phantoms; a corpse
> forced offline and back online; the corpse-logic refusal on a story NPC with real `[logic]`; a thrower
> killed during its grenade fuse; GAMMA. **How to apply:** use `xrr_peer_world()` / `xrr_is_npc_mirror` /
> `xrr_is_remote_authored`; no list of mirrors exists. If a bug shows up in a never-tested area, suspect this
> change first.

(The user's answer covered the throws and the reload, not the five older never-tested rows, so those stay.)

**`project-mirror-register-before-online.md`** — the three open items are gone in code (item adopts no
longer mint; no join sets, so no dead-before-online parking and no duplicate sets #92); gates 4/5 (host kill
or offline during a peer's load) the user confirmed tested. Proposed: **delete the note**, and its MEMORY.md
line. Two leftovers, if the user wants to keep them: the `160a05f93` triage hint ("if GL grenades vanish on
rejoin or props misapply around squatter evictions, suspect it") — mostly moot, its pieces are now
newest-wins enqueue, later-deadline props and `xrr_server_entity_lost`; and issue #92 (ask before closing).

**`project-peer-real-squads-feasibility.md`** — new body:

> Squads as host rows, scope A: merged PR 99 (`4ba99dc4e`, 2026-10-25, proto 143); mechanism, engine facts
> and decisions in `docs/guides/world_sync_creatures.md#squads`. Tested (user, 2026-10-30): harness tests
> squad_rows (vanilla + GAMMA), squad_task_giver, irc_preconditions, smoke, mirror_lifecycle; in-game Lazarus
> and G_FLAT recruits from the peer; registry marks, beacons and task anchors seen working. Open, user: "leave
> them until someone notices": the list in `docs/designs/world/xrr_squad_rows.md` "Open after scope A" (cap
> counts task companions, no host cap re-check, `non_task_companions` leak, npcx infos on recycled ids, G_FLAT
> reopen, six flows not run in-game). Scope B is the next step if wanted. See [[project-coop-companions]].

MEMORY.md lines: "Retire the mirror set" — "… PR 98 merged ff958d579 (2026-10-25); never-tested list inside";
"Squads as host rows" — "… open: `docs/designs/world/xrr_squad_rows.md` "Open after scope A""; drop "Mirror
register before online (#89)" if the note is deleted.

`reference-scripted-ingame-tests.md`, `project-world-connect-spawn.md`: no change (they cite the guide, which
keeps its anchors).

## (e) Suspected code defects (rows for `code_issues_to_revalidate.md`)

| Issue | Where | Status | Found by |
|---|---|---|---|
| PDA-3 squad marks on a peer use the static community relation actor → squad (`factions_enemy_of(my_comm, fac)`); vanilla `sim_squad_scripted:show()` uses `get_squad_relation()` (members' personal goodwill, else the actor's faction goodwill + squad→actor relation), so a peer sees a different set after goodwill changes. **User: log as code issue** | `sync/xrr_squad_sync.cpp` `XrrSquadSync::render` | confirmed mismatch; medium impact | W2 |
| `host_actor_wire_id` mint failure: logs "falls back to the relative id 0" and sends id 0; every peer refuses the claim (`xrr_is_own_actor_or_item`) and drops the host's avatar. Only near host id exhaustion (`HOST_ID_RESERVE`). The comment ("falls back", "Not cached: that would pin the fallback") describes a fallback that does not exist | `player/xrr_peer_proxy.cpp` `host_actor_wire_id`, `bulk_add_host_actor` | trace certain, impact low | W2 |
| Peer-avatar mint dance is vestigial: `host_mint_possession_id` → `FreeID(want, 0)` → requested `spawn_item` equals a plain `spawn_item(…, u16(-1))` but the reserve clamp; `FreeID(…, 0)` stamps the block's time 0, so later fresh mints prefer it. Comment "A minted id lets other peers adopt the avatar" is stale (any host id is adoptable) | `player/xrr_peer_proxy.cpp` `xrr_proxy_spawn` | simplification; medium | W2 |
| `xrr_move_item` tests its destination with `net_Find` + `!getDestroy()`, not `xrr_live_object`: a destination freshly re-claimed over an evicted occupant (its destroy not yet processed) reads as a live holder | `sync/xrr_possession.cpp` `xrr_move_item` | low; never observed | W2 |
| An avatar entry dropped by `MirrorRegistry::claim_host_id` leaves `m_deferred_equipped[netid]` until the registry's `clear()` | `mirror/xrr_mirror_spawn.cpp` drain avatar branch; `player/xrr_player_dummy_registry.*` | minor leak, low | W2 |
| `SQUAD_REGISTRY` UPSERT still carries the member list, and a member-crc change still forces an UPSERT, though no peer reads it (bandwidth only; scope B drops it) | `sync/xrr_squad_sync.cpp` `diff_and_broadcast`, `apply_upsert` | certain; low priority | W2 |
| The possession spike move walks every `xrr_is_remote_authored` object near the actor, avatars included. Moot if `xrr_spike_move` is removed (closeout_I (e), user: remove) | `sync/xrr_possession.cpp` | low | W2 |
| `[xrRazom][idspace][w5]` log tag carries a dev-process label (wave 5) in shipped log lines | `player/xrr_peer_proxy.cpp` | trivial (log text) | W2 |
| `XrrPlayerDummyRegistry` keeps pairwise-identical sets (`m_host_ids`/`m_client_ids`, `m_netid_to_host`/`m_netid_to_client`): host registers `(proxy_id, proxy_id)`, the peer spawns at the host id | `player/xrr_player_dummy_registry.*` | simplification candidate, not a defect | W2 |

## (f) Stale claims in docs other packages own, and facts routed elsewhere

| Doc | Claim / missing fact | What the code does | Owner |
|---|---|---|---|
| `docs/README.md` predicates rows | "§7 fixes are open" | all built; the rows go anyway (b) | governing |
| `gamma/HOOK_SURFACE.md`, `gamma/nito_pack_triage_2026-09-21.md` | name `xrr_is_mirror_npc` | gone: `xrr_is_npc_mirror` / `xrr_peer_world` | G |
| `gamma/SUPPORT_STATUS.md` #11 | mirrors carry no squad identity | text in (c) | G |
| `engine/alife-objects-ids.md` §Ids | "The peer mints ids only for its own actor's items" | task shadows (`xrr_create_task_shadow`) and squad beacons (`xrr_squad_beacon`) also mint from the lease (`PerformIDgen(0xffff)` → `xrr_lease_draw`) | E |
| `engine/alife-objects-ids.md` | could also host the squad engine facts | W2 wrote them into the guide ("The engine facts squads rest on") because E is not running; E may move them and leave a link | E |
| `engine/alife-objects-ids.md` / `player_sync.md` host-actor stand-in | lifecycle missing | now in the guide's "Records, not rows" (minted, cached, dropped not freed, log lines); they may link it | E / governing |
| `guides/lua_api.md` `xrr_squad_pda_shows` | "every monster squad passed as `"monster"`" | monster squads never reach the registry (`classify_squad`) | M |
| `guides/world_sync_overview.md` file table | `sync/xrr_squad_sync.*` = "`SQUAD_REGISTRY` and the member index" | no member index; "`SQUAD_REGISTRY`: squad spots, beacons, task anchors" | W1 |
| `guides/world_sync_objects.md#the-claim` | "withdrawn from the pool" only | `xrr::idspace::peer_pool_withdraw` erases the id and `FreeID`s it only when the pool belongs to this world (`s_pool_world_gen == s_world_gen`), else forgets it: the unload frees every pool id | W1 |
| `guides/world_sync_objects.md` known gaps | — | host-named occupants (world statics, items parented to a mirror or avatar) are evicted by `xrr_release_squatter` silently, not reported as an id-space break | W1 |
| `guides/item_sync.md` (how a peer applies host moves / deferred props) | — | `xrr_defer_child_props` (`sync/xrr_container_sync.cpp`): a holder with a queued online (`MirrorRegistry::awaiting_online`) → defer 120 s (`HOLDER_ONLINE_PROPS_DEADLINE_MS`); a live holder → default defer; otherwise bake into the item's offline CSE and drop any older pending entry. Why bake: a 120 s defer for every child of a distance-offline holder would expire en masse. And: on a peer `xrr_defer_item_props` keeps one entry per item with the later deadline; `xrr_tick_pending_item_props` drops an entry whose server entity is gone silently, one whose id now wears another section with `DROPPED … recycled id` | governing (I closed) |
| `guides/coop_ui.md` §Squad and stash marks | render policy only partly there | `render` every 500 ms: no spot while the commander carries a role spot (`XrrPdaSync::role_spot_on_srv`); warfare squads → `warfare_visible` (the viewer's warfare display options); else Lua `xrr_squad_pda_shows` per faction once per pass if defined; else vanilla `show()` tiers from the PDA slot (tier 2 same community, tier 3 not enemy), same level only; hint = translated faction; spots not serialized. Also R5: its "(squad, actor) order" holds for `warfare_visible`, not for the PDA-3 path ((e) row 1) | governing (U closed) |
| `guides/npc_mirror_sync.md` | companion pieces that landed with squad rows (`execute_script_on_squad` wrap, dialog delegates, `__paid_companion`, IRC, no host cap re-check) | N's ledger `xrr_coop_companions.md` already has them; hand-over note `W2_to_N_companions.md` in the shared notes folder lists the rest (the "don't expand orders per NPC on the host" decision, the open rows) | N |
| `guides/quest_task_sync.md` (optional) | — | `check_task`'s 50 m drift re-broadcast skips squad targets (`XrrAlife():HostIdIsSquad`); now in this guide's registry section | Q (closed) — optional link |
| `journeys/xrr_mirror_story_identity.md` | not checked; the identity audit flagged a stale surge warning there | — | structure step |

Deliberately not folded (low value, per ledgers): the stage-1b avatar-state move (`CXrrPeerAvatar::ensure_detector`
etc.; belongs to player_sync if anywhere); `on_mirror_died`'s field list is in, the "no Lua alias for
`IsMirror`" note is not (nothing out of tree called it); the wire `XRR_MAX_ENTRY_BYTES` detail.

## (g) Code comments fixed

`git status -- src` showed no other session's changes in these files before editing.

| File | Site | Was | Now |
|---|---|---|---|
| `entity_alive.cpp` | `CEntityAlive::Die` | "NPC_DIED moves the mirror to the corpse set before Die()" | "inside XrrHostDeathScope the mirror already reads dead" |
| `xrRazom/sync/xrr_corpse_sync.cpp` | `mirror_corpse_at` | "resolve_obj also covers the corpse set a dead mirror moves into" | "resolve_obj accepts corpses (xrr_is_remote_authored_or_corpse)" |
| `alife_simulator_base.cpp` | above `xrr_on_alife_entity_release` | "(Stage C) … no-op on peer / solo / for items" | "release seam. Every machine forgets the id's task shadow and rows; a host in a session voices the release to peers (ENTITY_RELEASED for a creature)" |
| `alife_online_offline_group.cpp` | `try_switch_online` | "never let the peer's own native squads bring members online" | "a peer squad never onlines its members: the host's edges do" |
| `xrRazom/mirror/xrr_mirror_registry.h` | above `queued_spawn_*` | "Player dummies are exempt" | "… except a release with drop_avatars" |
| `xrRazom/mirror/xrr_mirror_spawn.cpp` | `enqueue_spawn` | "The entity's inventory set and item facts follow" | "Item facts follow" |
| `xrRazom/mirror/xrr_mirror_spawn.cpp` | `reonline_mirror` | "cleared … by register_mirror" | "cleared … when the record is pinned" (also `adopt_row`, `refresh_from_rows`) |

W2's src changes are exactly these six files (13+/14−, comments only). `WeaponRG6.cpp`,
`WeaponMagazinedWGrenade.cpp` and `WeaponSSRS.cpp` are modified in the tree by another package (N), not W2;
`docs/designs/features/xrr_coop_companions.md` and the two `peer-authority/xrr_peer_hit_*` deletions are N's too.

Not fixed: `host_actor_wire_id` and `xrr_proxy_spawn` comments in `player/xrr_peer_proxy.cpp` (they describe
defective/vestigial code; the (e) rows carry them — fix with the code). Low confidence, left:
`xrr_peer_blocks_online` ("a corpse the peer offlined by distance": mirrors are pinned `can_switch_offline(false)`),
`xrr_offline_mirror` ("forcing one offline lets redundant() release a body": `redundant` returns false in a peer
session, maybe true after it ends), `xrr_net_client.script` `xrr_release_redundant_shadows` ("a peer-allocated
shadow id can coincide with the host's": only on a dry-pool mint).

## (h) User's answers about in-game status (2026-10-30, one batch)

- Squads scope A: **tested** (harness runs + Lazarus / G_FLAT recruits count) → no †. The six flows never run
  stay listed in the scope-B doc.
- SQUAD_REGISTRY marks, beacon hand-off, task markers on off-bubble squads: **seen working** → no †.
- Host avatar throws grenade/bolt and fires at an NPC: **tested**. Same-level reload: **tested**. Host kill /
  offline during the peer's load (old register-before-online gates 4/5): **tested**.
- Thrower killed during its grenade fuse: **not tested** → † on that known-gap bullet.
- PDA-3 relation mismatch: **log as code issue** → (e) row 1 + known gap.

Open questions for the user (not asked yet, none blocks the commit):
1. Close GitHub issue #92 (duplicate join sets)? Join sets no longer exist. (Ask before touching GitHub.)
2. Delete `project-mirror-register-before-online.md`, or keep the `160a05f93` triage hint?

## (i) Review (phase 4)

`review_W2.md`: an independent Opus pass that read the code. 2 errors, 1 loss, 10 nits; **all applied** (#13 is
the inbound-link reminder, which (b)/(c) carry). Both errors came from ledger wording:
- R1: the `resolve_obj` users named physics (bare `net_Find` via `xrr_resolve_host_id`) and missed the grenade
  throw.
- R2: `xrr_offline_mirror` returns for a held corpse right after the bolts, before the setup and queue drops, so
  a corpse's queued online survives `ENTITY_OFFLINE` (Edges table and "Before the online" fixed).
- R3 (loss): "the host actor's wire id is never 0" → "meant never to be"; the failed-mint case is now a known gap.

Nits applied: avatar registration dropped inside `teardown_registered`; link vs unlink resetting `m_group_id`;
`CSE_ALifeMonsterAbstract::kill`'s file; `STATIC_RELEASED` for a squad with a spawn id; when a beacon is released
off-level; the heli's `xrr_is_mirror_heli` mark (engine doc); `PEER_NPC_KILLED`'s host-actor killer fallback;
`CSSafeMapIterator::add` throws in Debug; the scope-B doc's cap row now carries the "deliberate" why.

The review's "checked and correct" list covers `NPC_DIED` on a held record with no client object (written once,
from both ledgers), `claim_host_id`, the predicate table, the shadow set, the squad paths, the registry wire and
beacons, every engine-doc predicate site, `CAI_Stalker::Die`, and the seven code comments.
