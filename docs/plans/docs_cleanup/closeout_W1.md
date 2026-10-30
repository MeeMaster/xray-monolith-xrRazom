# Close-out: package W1 (world sync: overview + objects)

Status: phases 1–4 done; all review findings applied (i). Shared edits below are proposals for the
governing session. No user decision is open (H1 answered: keep as written).

## (a) Files changed and deleted

Changed:
- `docs/guides/world_sync_objects.md` (444 → 920 lines; long because the restrictor and zone models had
  no guide before; cut candidates are the governing session's call). New sections: Fixture se data
  (`SE_MUTATE`); Restrictors and doors (the as-built model: local vs replicated, team predicates, the peer
  gate, `LOGIC_SECTION`, `RESTRICTOR_EFFECT` modes, the audience, kill gates, sounds); Anomaly zones
  (`ZONE_STATE` authority, the `CustomZone.cpp` seams, the peer apply, the host's dyn table, zone layers);
  Decisions that stand. Rewritten or widened: the cut (debris discriminator, DETACH riders, the transport's
  dictionary refusal and send rate), the peer build (assembler bounds, `BEGIN` drops the old world's queues,
  superseded and malformed boots, the forward-only clock, the release-build reason for subtree drops,
  story-id duplicates, the `[spawn]` supply guards and the actor's PDA, the client create gate), creation
  rows (no level filter, the queue cleared when no peer can take it, the suppression ledger excludes,
  the flags tail), releases (squads, the forget list, the fixture predicate, the binder-tick guard), the
  claim (squatter in flight, `xrr_client_slots_clear` in full, the squad-row caller, peer mints outside the
  claim), outside the rows (the reject re-test, split copies, car wrecks), item facts (holder classes, the
  classifier, voicing and the condition rule, parented spawns into offline holders, parking and supersede,
  the ground link, the pin seam), boxes/corpses/traders (the per-kind host prep, floors, convergence, the
  latch), what the peer saves, logs, known gaps (grouped).
- `docs/guides/world_sync_overview.md` (214 → 352 lines). New: World-wide state (the emission
  schedule mirror), Decisions that stand, Known gaps (emission). Changed: the top paragraph (design links
  gone), the lease link, the ordered-stream reliance on release-before-re-mint, `host_owns` wording,
  the Phase B order, the cut-decision argument, message map (`WORLD_CREATE` contents, `ITEM_SPAWN` reject,
  new `LOGIC_SECTION`, `RESTRICTOR_EFFECT`, `ZONE_STATE`, `ANOMALY_ZONES_SYNC`, `EMISSION` rows), the code
  map (`xrr_world_seed.*`, `xrr_zone_state_sync.*`), `xrr_rows_drop_chunk` is one-shot.
- `docs/engine/alife-objects-ids.md` (§Ids: the generator probes and `log_high_water`, the requested-id
  `spawn_item`; the lease link → `item_sync.md#the-lease`; §Online and offline: the settle counter holds
  non-item creation rows, not "world-seed onlining").
- `docs/designs/world/xrr_host_authoritative_restrictors.md`: rewritten in place as a short proposed doc
  (TRIM): host-authoritative physics-object logic (`ph_door` / `ph_idle` / `ph_button`) and the Noah
  oscillator to fix first. Title now "Host-authoritative physics-object logic"; the filename stays.
- Code comments only: see (g).

Created (ledger, deleted with the scope doc after phase 4): `docs/plans/docs_cleanup/` W1 ledgers (14
sources + `memory_W1_{connect_spawn,emission,restrictors,item_facts}.md`), `contradictions_W1.md` and its
four group files `contradictions_W1_G{1..4}.md`, `review_W1.md`, this file.

Deleted (plain `rm`):
- `docs/designs/architecture/{xrr_world_connect_spawn, xrr_world_connect_spawn_plan}.md`
- `docs/designs/world/{xrr_static_world_seed, xrr_runtime_world_seed, xrr_dyn_anomaly_seed_migration,
  xrr_seed_transition_skip, xrr_se_object_mutation, xrr_peer_emission_schedule_mirror}.md`
- `docs/designs/ids/{xrr_shared_id_space, xrr_static_id_table}.md`
- `docs/designs/peer-authority/{xrr_live_npc_item_facts, xrr_peer_container_content_authority,
  xrr_peer_item_fact_authority}.md`
- `docs/audits/peer_local_minting_audit_2026-09-13.md`

Verdicts after the check: connect-spawn design ABSORBED; the plan and the minting audit HISTORY; static,
runtime and transition-skip seeds SUPERSEDED (their live predicates folded); dyn-anomaly migration mixed
(stage 1 superseded, stage 2 folded); se mutation, emission, item-fact authority FOLD; shared id space
ABSORBED; static id table SUPERSEDED; live-NPC item facts and container content authority SUPERSEDED in
model, a few facts and the decisions folded; **restrictors TRIM** (was FOLD).

## (b) README edits

Remove these rows (sources deleted): `designs/architecture/` `xrr_world_connect_spawn.md` (≈51),
`xrr_world_connect_spawn_plan.md` (≈52); `designs/ids/` `xrr_shared_id_space.md` (≈82),
`xrr_static_id_table.md` (≈83); `designs/peer-authority/` `xrr_live_npc_item_facts.md` (≈90),
`xrr_peer_container_content_authority.md` (≈91), `xrr_peer_item_fact_authority.md` (≈94); `designs/world/`
`xrr_dyn_anomaly_seed_migration.md` (≈101), `xrr_peer_emission_schedule_mirror.md` (≈105),
`xrr_runtime_world_seed.md` (≈106), `xrr_se_object_mutation.md` (≈107), `xrr_seed_transition_skip.md`
(≈108), `xrr_static_world_seed.md` (≈109); `audits/` `peer_local_minting_audit_2026-09-13.md` (≈120).

Change `designs/world/xrr_host_authoritative_restrictors.md` (≈103) to:

`| [xrr_host_authoritative_restrictors.md](designs/world/xrr_host_authoritative_restrictors.md) | proposed | Host-authoritative physics-object logic (ph_door / ph_idle / ph_button), the remainder of the restrictor work; fix the Noah oscillator first. The built restrictor model: [guides/world_sync_objects.md](guides/world_sync_objects.md#restrictors-and-doors) |`

Change the two guide rows (≈181, ≈182) to:

`| [world_sync_overview.md](guides/world_sync_overview.md) | reference | How the host's world reaches a peer: the model (the peer holds the host's registry), shared rules, the join end to end, when a cut is made, world-wide state (the emission schedule), message map, code map, decisions (why rows, why not the host's save, why the whole registry, the id model) and known gaps; links into the two guides below |`

`| [world_sync_objects.md](guides/world_sync_objects.md) | reference | Non-creatures: the cut, the peer build, creation rows, fixture se data (SE_MUTATE), releases, the id claim, outside the rows (debris, split copies, car wrecks), item facts, boxes, corpses and traders, helis, stashes, restrictors and doors, anomaly zones, what the peer saves, decisions and known gaps |`

## (c) Inbound links to deleted sources (outside files W1 may edit)

| File | Link to | Replace with |
|---|---|---|
| `docs/guides/item_sync.md` "Container contents across the offline switch" (≈843) | `xrr_peer_container_content_authority.md` | drop the "The design is …" line (the paragraph is the mechanism; `world_sync_objects.md#boxes-corpses-and-traders` covers only the open/ready exchange). Also fix the paragraph's first sentence, see (f) F1 |
| `docs/guides/quest_task_sync.md` doc table (≈12) and the restrictor paragraph (≈618) | `xrr_host_authoritative_restrictors.md` (still exists, now the proposed remainder) | `world_sync_objects.md#restrictors-and-doors` for the mechanism; keep the design link only where the paragraph means the open part |
| `docs/gamma/mods/hideout_furniture.md` (≈6) | `xrr_runtime_world_seed.md` | `docs/guides/peer_world_actions.md#hideout-furniture` (package G) |
| `docs/gamma/SUPPORT_STATUS.md` (≈126, Preblowout Murder) | the emission schedule design, if it links it | `docs/guides/world_sync_overview.md#world-wide-state` (G) |
| `docs/gamma/nito_pack_triage_2026-09-21.md` (≈778) | `peer_local_minting_audit_2026-09-13.md` | drop the cite, or `docs/guides/world_sync_objects.md#the-claim` (G) |
| `docs/designs/world/xrr_dao_coop_support.md` (≈6, ≈39, ≈514) | `xrr_dyn_anomaly_seed_migration.md` | `../../guides/world_sync_objects.md#anomaly-zones` (G) |
| `docs/designs/world/xrr_living_fire_fixes.md` (≈386, ≈398, ≈451) | dyn-anomaly migration, `xrr_static_world_seed.md:135-136`, `xrr_seed_transition_skip.md` §2 | `world_sync_objects.md#anomaly-zones`; drop the static-seed line cite (the `flCanSave`-read-directly rule is in `engine/alife-objects-ids.md` Saving); `world_sync_overview.md#a-join-end-to-end` "When a cut is made" (G, Living Fire owner) |
| `docs/archive/xrr_dyn_anomaly_ownership.md` (≈4, ≈76), `docs/archive/xrr_nearest_player_actor_gates.md` (≈3) | runtime seed; restrictors design | archive: the governing session's call (open question 1 of the scope doc) |
| `docs/plans/docs_cleanup_scope.md` §2 and §6 rows | all W1 sources | inventory, the governing session's call |

`git grep` found no hits in `.claude/`, `tools/` or code. `docs/guides/world_sync_creatures.md` (W2) and
`npc_mirror_sync.md` (N) do not link any W1 source.

## (d) Memory edits

**`project-world-connect-spawn.md`** — new body; description `"World connect-spawn (PR 97, 46beba366); how it works is in the world-sync guides; memory keeps two leftovers"`:

> Shipped as PR 97 (46beba366, 2026-10-22). How it works: `docs/guides/world_sync_overview.md` (model,
> rules, decisions) with `world_sync_objects.md` and `world_sync_creatures.md`; open gaps are in their
> "Known gaps". Since PR 97 the user has played a same-level ChangeLevel with a peer, a second peer joining
> mid-session and an NPC pickup in the join window.
>
> **Only memory holds**
> - The `no avatar for peer=…` line (`resolve_dummy_object`, `net/xrr_rpc_player_sync.cpp`) floods while
>   the join bulk applies; not budgeted.
> - Only the DRX dialogs record a squad as task giver; `npc_give_task` records the NPC, so the squad lookup
>   matters only for DRX squad members (Lukash's bodyguards). *(Drop once W2 or Q places it.)*

MEMORY.md line: `- [World connect-spawn](project-world-connect-spawn.md) — PR 97 merged (46beba366); mechanism in the world-sync guides; two leftovers.`

**`project-x10-pending-item-props-expiry.md`** — **user: retire X10.** Delete the note and its MEMORY.md
line. This supersedes closeout_I (d)'s X10 text and the G4 ledger's proposal. The `known_defects.md` X10
row moves to "Fixed since recorded" (package T's file; proposed text: "X10 — no `pending item props
EXPIRED` in any peer log since creation rows (2026-10-21); retired by the user 2026-10-30. The queue
(`xrr_defer_item_props`) and its wall-clock deadline remain in code").

**`project-peer-item-fact-authority.md`** — new body (replaces I's partial proposal); description `"Peer item-fact authority shipped v1.4 (fcea9c396, 040505979, 889c89856); mechanism in item_sync + world_sync_objects; open: the quit-CTD gate (bf3e15315)"`:

> Peer item-fact authority (id-perfect peer: every host fact lands or logs a divergence) shipped in v1.4:
> `fcea9c396`, `040505979`, `889c89856` (corpses online on the peer, `NPC_DIED` resting spot). Mechanism:
> `docs/guides/item_sync.md` ("How a peer applies host moves", Rules) and `docs/guides/world_sync_objects.md`
> ("Item facts"). The design's gates, G12 and the PR 70 review gates were confirmed by the user 2026-10-30.
>
> Host quit CTD (a click replayed during the quit freeze reaches `OnButton_last_save` → `start` after
> `KERNEL:quit`): fixed bf3e15315, `CCC_Start::Execute` returns while a quit is queued
> (`src/xrEngine/xr_ioc_cmd.cpp`). Gate not run: click during the quit freeze on a GAMMA host, expect a clean
> exit and no second `CLevel::CLevel()`. Evidence: `D:\Anomaly\appdata\logs\xray_riabk_2026-09-23_HOST_quit-ctd-detector-dtor.log`
> + `xray_player_09-23-26_20-07-27.mdmp`.
>
> **Why:** a dropped fact is missed state for the whole session and a ghost id the host recycles.
> **How to apply:** a peer fact handler lands the fact or alarms, never drops it on its own liveness view; no
> detection payloads on facts; no peer-side sweep of ejected items.

MEMORY.md line: `- [Peer item-fact authority + quit CTD](project-peer-item-fact-authority.md) — shipped v1.4; mechanism in the guides; open: the quit-CTD gate bf3e15315 not run.`

**`project-host-authoritative-restrictors-pr83.md`** — new body; description `"Host-authoritative restrictors (PR 83, 1721682116) shipped and confirmed in-game; open: x10 kill at zero, solo regression"`:

> PR 83 (host-authoritative restrictors) merged 2026-09-28 as `1721682116`; its three review follow-ups
> (`3f52ee5fb`, `42dff447d`, `f71fcd546`) are on develop-mt. Mechanism:
> `docs/guides/world_sync_objects.md` "Restrictors and doors"; the unbuilt remainder (physics-object logic,
> the Noah oscillator) is `docs/designs/world/xrr_host_authoritative_restrictors.md`. The user confirmed
> 2026-10-30 the arena all-players gate, the X-16 / X-10 audiences, the joiner megaphone replay and the New
> Storylines effects / x10 kill. Warlab chains are untestable (cut content).

MEMORY.md line: `- [Host-authoritative restrictors (PR 83)](project-host-authoritative-restrictors-pr83.md) — shipped and confirmed; remainder is a proposed design.` Since the user also ticked "x10 kill" and
nothing open stays, the governing session may instead delete the note and its line.

**`project-peer-emission-managers-first-update.md`** — new body; description `"Peer emission managers created at world entry (a616c65f8, scripted-test verified)"`:

> Mechanism: `docs/guides/world_sync_overview.md` "World-wide state" (peer side). Trigger was tester
> kajus (1.4) crashing on rejoin during a psi storm; `tools/xrr_test/tests/peer_emission_managers.lua`
> forces the condition (FATAL without the fix, 5/5 PASS with it). A join during a live emission was
> confirmed in-game by the user 2026-10-30. See [[reference-scripted-ingame-tests]].

(The rejoin path and GAMMA were the note's other open items; the user confirmed a join mid-emission, not
those two. Keep "open: the same-level rejoin path, GAMMA" in the description if the governing session
wants to be strict.)

**`project-time-authority-chokepoint.md`** — no change; optionally add "Emission edges and the schedule
mirror: `docs/guides/world_sync_overview.md` "World-wide state"."

**`bug_host_static_objects_destroyed.md`** — the `DESPAWN_REQUEST` half moves to a code-issue row (e). New
body once package E has folded the `xr_logic` "nil" save trap into `engine/lua-script-env.md` (proposed
paragraph in `memory_W1_connect_spawn.md` §2):

> The vanilla `xr_logic` "nil" save poison and its heal are in `docs/engine/lua-script-env.md`
> ("Vanilla script state traps").
>
> **Open:** the pickup direct path may release whatever id a peer names — not re-audited since the
> shared-id rework; check before acting. (The despawn request is a row in `code_issues_to_revalidate.md`.)

## (e) Suspected code defects (rows for `code_issues_to_revalidate.md`)

| Issue | Where | Status | Found by |
|---|---|---|---|
| A peer-side split copy re-onlined by the peer's own a-life before a peer save spawns as a ghost: its CSE still has `flSpawnCopy`, so `CPHSkeleton::Spawn` takes the copy branch, finds no source (early return) or no parked shell (`UnsplitSingle`), and the object is drawn whole with no physics shell | `sync/xrr_world_objects.cpp` `spawn_world_object`; `PHSkeleton.cpp` `CPHSkeleton::Spawn`; `PhysicsSkeletonObject.cpp` `net_Spawn` | traced in code; user has never seen one. Low | W1 |
| `DESPAWN_REQUEST` carries a bare id: the host releases any non-creature, non-avatar id a peer names, with no section check (a stale id releases a successor at a recycled id) | `net/xrr_rpc_world.cpp` `xrr_world_request_entity_despawn`; `xrr_net_server.script` `OnEntityDespawnRequest` | confirmed in code; partly hardened (creatures, avatars refused) | W1 |
| The task text-functor failure line is not rate-limited (2,665 lines on one peer in 3.5 h) | `xrr_patch_task_guards.script`, the title/descr wrapper (`functor threw for …`) | confirmed in code; log noise only | W1 |
| `ANOMALY_ZONES_SYNC` carries `{id, layer}` with no section fingerprint, and the peer's queue holds an entry 120 s by id, so a recycled id that is another layered anomaly field would take the old layer | `xrr_patch_anomalies.script` `on_anomaly_zone_layer` / `try_zone_layer`; `net/xrr_rpc_world.cpp` `xrr_world_send_anomaly_zones_sync` | suspected; needs `layers_count > 1`. Low | W1 |
| A peer avatar touching a host level changer: `CLevelChanger::feel_touch_contact` / `feel_touch_new` accept any alive `CActor`, avatars included, with no xrRazom filter, so a silent-mode changer would send `M_CHANGE_LEVEL` for the host. **User tested a peer in a level changer and nothing happened on the host**; the reason is not found in code | `level_changer.cpp` `CLevelChanger::feel_touch_contact`, `feel_touch_new`, `update_actor_invitation` | not reproduced in-game; revalidate (find the filter) or withdraw | W1 |
| A peer `alife_create` of a `level_changer` section goes through the ungated `xrr_create_direct`: a peer-local object at a lease id that no channel announces | `xrr_patch_client.script`, the `_G.alife_create` shim | no base-game caller; mod callers unknown. Low | W1 |
| `stop_cam_effector` joins the sorted `FX` table only when `utils_slht.script` exists, so a host and peer that disagree on New Storylines number every later `RESTRICTOR_EFFECT` code differently | `xrr_patch_new_storylines.script` (file scope), `xrr_patch_restrictor_logic.script` `apply` | low: the config fingerprint likely rejects such a pair | W1 |

V rows ("check with W1"):
- **Car-wreck debris** (row "A joiner probably never receives the host's car-wreck debris"): **confirmed, by
  design** — close the row: "confirmed; by design (debris is never persisted until a host save, as in vanilla
  MP); a known gap in `world_sync_objects.md`". A joiner gets no debris and no hull: the host releases the
  hull once its pieces notify.
- **Broken-off car parts** (row "Broken-off car parts: …"): **partly confirmed** — replace the row with the
  split-copy ghost row above and note: "(1) a joiner never gets a split copy — confirmed, but an online source
  arrives with the part missing, not attached; (2) a copy is skipped when its source is not live — confirmed;
  both by design and in the guide's known gaps; (3) the ghost — traced through the peer's own re-online, not
  seen in-game".

## (f) Stale claims in docs other packages own

| Id | Doc | Stale claim | What the code does | Owner |
|---|---|---|---|---|
| F1 | `guides/item_sync.md` "Container contents across the offline switch" | "The peer does not save its container children: their `flCanSave` is off" | Rows keep the host's flags; `xrr_move_item` sets `flCanSave` on; nothing clears it on a box child. Proposed first sentences: "Vanilla's offline switch releases a child that `!can_save()`. A peer holds the host's items with the host's flags, so such a child is a host item, and releasing it would delete it on the peer. Two engine guards keep them: …" | governing session (I done) |
| F2 | `guides/item_sync.md` "The lease" | Missing: a grant is reserved in the local generator on receipt, a taken id dropped (`peer_apply_lease_grant`); the first lease rides the `WORLD_CREATE` head, `ID_LEASE_GRANT` carries refills and the `CLIENT_READY` fallback; a refill is one in flight, wanted = `LEASE_INITIAL` − pool, clamped by the host, and trusts the sending connection; a mint before the first grant logs nothing | as stated (`core/xrr_id_space.cpp`, `net/xrr_net_send_level.cpp`) | governing session |
| F3 | `guides/item_sync.md` "The runtime voice of se data" step 2 | "the fixture channel" | link `world_sync_objects.md#fixture-se-data-se_mutate` | governing session |
| F4 | `guides/item_sync.md`, the log quote `already holds its LOAD_LEVEL lease` | quotes a log string that names LOAD_LEVEL | the string is unchanged in code (`net/xrr_rpc_join.cpp`); W1 changed only the comment above it. If the string is changed later, change both | — |
| F5 | `engine/alife-objects-ids.md` (package E), or `vanilla-game-logic.md` | Missing vanilla facts: `keep_saved_data_anyway()` is true only for `CSE_ALifeAnomalousZone` (campfires included) and the companion `se_projector` / `se_stmgun`; smart-terrain job state rides `STATE_Write` (the `USE_MARSHAL` early return is commented out); statics have no persisted pstor (`CALifeStorageManager_before_save`); the tail id block holds 255 ids; zones never switch offline (`CSE_ALifeSpaceRestrictor::can_switch_offline`) | as stated | E |
| F6 | `engine/lua-script-env.md` "Vanilla script state traps" | Missing the `xr_logic` "nil" save poison (text in `memory_W1_connect_spawn.md` §2) | — | E |
| F7 | `guides/world_sync_creatures.md` known gaps | Missing: creature rows carry no attach tail, so a torch lit before a join may stay off; `CSE_ALifeMonsterBase::on_spawn` is ungated on the peer (whether a runtime path calls it is untraced); the `mirror weapon arm timeout` burst after a load stall | `xrr_write_creature_rows` writes no flags byte; `alife_monster_base.cpp` | W2 |
| F8 | `guides/npc_mirror_sync.md` | The NPC torch: `AI_TORCH` is level-triggered (on an edge and every heartbeat entry, `xrr_ai_broadcast.cpp`); `MirrorRegistry::apply_npc_torch` (`mirror/xrr_mirror_torch.cpp`) switches the light only on the mirror's own `device_torch`, caches and re-checks it; the attach is `ITEM_STATE` `INV_F_ATTACHED`; `on_mirror_died` → `put_out_npc_torch`. Known gap: a corpse already dead at join may show a lit torch †. Mirror-AI peer-only drops are not swept | as stated | N |
| F9 | `gamma/INVESTIGATION_RESULTS.md` | Unmuted first-run mods on the peer: `TB_Remove_Bugged_Stashes`, Fair Fast Travel (`fft_restrictors_spawned`), the release half of ZCP `item_removal_done` (none in `xrr_patch_peer_world_init.script`) | — | G |
| F10 | `designs/world/xrr_living_fire_fixes.md` | cites `xrr_static_world_seed.md:135-136` for the peer-side mint convention | the source is gone; the convention is `engine/alife-objects-ids.md` Saving | G / Living Fire owner |
| F11 | `net/xrr_net_level_change.h` | The parameter `with_seed` now means "with the cut" | propose a rename to `with_cut` (a code change, not done) | later |
| F12 | `src/xrGame/alife_simulator_base.cpp`, the release-seam comment | Rewritten by another session to "… ENTITY_RELEASED for a creature" | also `STATIC_RELEASED` for an offline parentless non-creature, a spawn-id object, a fixture or a held squad. W1 left it alone (another session's uncommitted edit); its owner may add the clause | W2 / N |

## (g) Code comments fixed

Comment-only (`git diff` checked; none of these files had other sessions' changes except as noted).

| File | Site | Was | Now |
|---|---|---|---|
| `CustomZone.cpp` | `CCustomZone::net_Spawn`, the idle-particle guard | 7 lines, "the world seed carries the host's save-time client data" | 3 lines, "the cut carries the host's client data" |
| `alife_dynamic_object.cpp` | `CSE_ALifeInventoryBox::add_offline` | "…host-mirrored, so releasing here emptied the box … Same fix as alife_trader_abstract.cpp:269" | "…every box child is the host's item, so it is kept" |
| `alife_human_abstract.cpp` | `CSE_ALifeHumanAbstract::spawn_supplies` | "delivered via ALIFE_NPC_INVENTORY sync … reconciled from the LOAD_LEVEL bundle" | "arrive with their inventory in their rows … gear comes from the WORLD_CREATE bundle" |
| `inventory_item.cpp` | `CInventoryItem::ChangeCondition` | "actor-owned filter … NPC items are skipped" | "voices only own, free-standing and box/corpse items; NPC and companion wear stays theirs" |
| `script_game_object.cpp` | `CScriptGameObject::SetCondition` | "Bridge filters to actor-owned items" | "The bridge decides who voices it; a discrete write also covers companion and NPC-ruck items" |
| `xrServer.h` | `xrr_lease_draw` declaration | "(shared ID space, Wave 1)" | label dropped |
| `core/xrr_id_space.h` | `LEASE_INITIAL` | "must cover a join drain … lands only after the drain" | "must cover a world entry's own mints … behind the join bulk" |
| `core/xrr_id_space.h` | `host_mint_lease_inline` | "Returned for LOAD_LEVEL to carry" | "Returned for WORLD_CREATE's head to carry" |
| `net/xrr_rpc_join.cpp` | `handle_client_ready`, before the lease grant | "Before the join drain, so its mints draw the pool" | "A peer whose WORLD_CREATE carried no lease gets one here" (log string unchanged, F4) |
| `net/xrr_net_level_change.cpp` | `xrr_level_on_host_save_load`, above `xrr_world_seed_clear()` | "Spots and the seeded-id set …" | "Spots, queued creation rows and the se_object send state …" |
| `sync/xrr_alife_send.cpp` | `xrr_on_object_net_spawn`, above the zone apply | "the join bulk races the seed's world-create apply" | "a creation row or the peer's own switch-online may not have spawned it yet" |
| `sync/xrr_container_intent.cpp` | container put, the duplicate-PUT return | "the promote would … fresh-mint an identity-less copy" | "finds the item already in the container: refresh its props, nothing else" |
| `sync/xrr_item_facts_host.cpp` | `holder_takes_item_facts` | "Snapshots only seed a live NPC's inventory" | "Every holder class takes facts: a live NPC's inventory reaches a peer with its rows" |
| `sync/xrr_item_se_data.h` | `xrr_se_data_ready` | "A seed applied at world-create … polls this" | "Polled by everything that stores remote se data outside a live world: …" |
| `sync/xrr_world_objects.cpp` | `xrr_on_world_object_destroy` | "the seed must forget … inherits the suppression" | "the se_object send state must forget … a stale crc suppresses a recycled id's first mutation" |
| `sync/xrr_world_seed.cpp` | `xrr_is_break_spawn_debris` | "until a save load clears it" | "until the next save clears it (ClientSave → CSE_PHSkeleton::load)" |

## (h) User's answers about in-game status

Asked 2026-10-30 in one batch (four rounds of the asking tool). **Confirmed tested:** a same-level
ChangeLevel with a peer, a second peer mid-session, an NPC pickup in the join window; solo since the
`shedule_Update` guard and near anomaly clusters since the `CustomZone.cpp` gates; a mid-session fixture
across a cross-level round trip; se mutation lamp-off idle, host key delete, pickup in the wait window; the
emission forecast on a peer and a join mid-emission; the arena all-players gate, the X-16 / X-10 audiences,
the joiner megaphone replay, the New Storylines effects / x10 kill; the GAMMA live-NPC run, G12 / PR 70
gates, a host write into an offline box. **Not picked:** an all.spawn static carrying mod se data at a join
(the one † in the guide). **Never seen:** the split-copy ghost (†, code-issue row). **Level changer:**
"tested, it's fine" (code-issue row worded as not reproduced). **X10:** retire. **Restrictors remainder:**
short proposed doc.

**H1 (open).** On "ground items are not host-owned on the peer, so a peer script may still release them"
the user answered **"not sure this statement is true"**. The code bears it out: `host_owns`
(`sync/xrr_entity_release.cpp`) returns false for every parentless item, because `s_row_owned` holds only
non-items (`xrr_peer_build_rows`). The old guide's "so a peer script may still release it" was a
consequence, not a reason. The reason, from the comment the #79/#81 sweep shortened (`f9f299377`): the peer
kept no id set for ground items, minting one is a new id-keyed registry with the recycled-id hazard, and the
one destructive sweep (`release_item_manager.clear`) is gated in `xrr_patch_client.script`. The guide now
states that as a decision and lists the consequence as a known gap (a peer mod that releases ground items
releases host items there). That reason predates rows: `s_row_owned` is now an id set, section-fingerprinted,
so extending it to row-built ground items would cost little. **User (2026-10-30): keep as written.** The
decision and the known-gap line stand; no code change.

## (i) Review (phase 4)

`review_W1.md`: an independent Opus pass that read the code. 5 errors, 4 losses, 7 nits, **all 16 applied**:
- R1: the arena all-players rule applies to `on_actor_in_zone` only; `on_actor_inside` is always any player
  (the table row is split).
- R2: `RESTRICTOR_EFFECT` reaches the audience, every ready peer (world sounds) or the joiner (replay).
- R3: the generator probes include `uBlockCount` / `uBlockSize`.
- R4: a returning peer is also cut, from `OnPlayerConnected` → `SendLoadLevel`; "a join passes `true`".
- R13: `WORLD_CREATE` follows the cut only when there is one.
- R5–R8 restored: the restock id-reuse ordering, the no-`dyn_anomalies`-table reason, the New Storylines half
  of "effectors stay broadcast", the three unmuted first-run mods in the world-init decision.
- Nits: the `parent gone` skip row, the send-rate constant names, the functor fallback on a local
  restrictor, the effect-mode table's empty cells, "non-creature with a spawn id", the requested-id callers,
  squad rows in the `xrr_world_seed_clear` comment (one more comment edit in (g)'s `xrr_net_level_change.cpp`
  row).

The reviewer confirmed every name and value in the new text by grep, every link and anchor, the 15 comment
edits as comment-only and true, and the restrictors design as accurate about what is unbuilt (the Noah
oscillator configs were not re-checked). The ledgers are left as they are.
