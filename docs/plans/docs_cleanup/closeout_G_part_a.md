# Close-out G, part a: DAO + Living Fire (phase 2 writer)

Ledgers: `xrr_dao_coop_support.md`, `xrr_living_fire_fixes.md`, `memory_G_living_fire.md`,
`contradictions_G_1.md`, with `closeout_G.md` (h) applied (all named gates tested; D1 stands; Living
Fire design deleted outright, no TRIM remainder).

## Files changed

| File | Change | Lines |
|---|---|---|
| `docs/gamma/mods/dynamic_anomalies_overhaul.md` | new | 128 |
| `docs/gamma/mods/new_tasks_itheon.md` | new section "The Living Fire" (+ Decisions), Verification line, Open turned into a list with the Sin-stalker † item | 63 → 131 (+74 / −6) |
| `src/xrGame/xrRazom/sync/xrr_entity_release.cpp` | one comment | ±1 |

Neither note links the deleted designs. † used once in each note: DAO "flash vs a monster with the peer
adjacent" (seen host-side only, not in (h)); NTA "a peer kills a quest Sin stalker" (G3's unrun half, not
in (h)). Dropped as unverifiable without re-reading the mod: the DAO `vanilla_anomaly_cache` /
`build_anomalies_pos_tree` sentence (the ledger's condition).

## Proposed README rows

The existing mod-note rows use status `implemented`; the template asked for `reference`. Orchestrator
picks.

```
| [dynamic_anomalies_overhaul.md](gamma/mods/dynamic_anomalies_overhaul.md) | reference | DAO: the zone lifecycle runs on the host only (nine peer no-ops), the flash mine's time jump applies once on the host, peer artefact pickups reach DAO's tables |
```

`new_tasks_itheon.md` row, updated summary:

```
| [new_tasks_itheon.md](gamma/mods/new_tasks_itheon.md) | reference | New Tasks (iTheon): stage machines gated on the host's actor made party-aware, The Living Fire's revenge and finale split per machine, and the techniques the patch uses |
```

Delete the `xrr_living_fire_fixes.md` row (stale "proposed") and the `xrr_dao_coop_support.md` row.

## Code-issue rows (for `docs/plans/code_issues_to_revalidate.md`)

| Issue | Where | Status | Found by |
|---|---|---|---|
| DAO's flash-mine time jump is its own use-intent verb (`drx_da:flash_time`) beside the general `XrrWorld():ArmTimeForward` / `TIME_ADVANCE_REQUEST` path: two mechanisms do one job. Proposal: move it onto `ArmTimeForward` / `TIME_ADVANCE_REQUEST`; the per-zone dedupe (10 s) then needs a home there | `xrr_patch_drx_da.script` `flash_time_travel`, `host_apply_flash_time`; `net/xrr_time_authority.cpp` | confirmed in code, works as built; design debt (user's call: record, move later) | G |
| A host explosion of a runtime-minted explosive whose peer copy is offline (far away) is queued for 600 frames and then logged as a drop: the runtime-mint arm queues regardless of online state, and nothing onlines a distant copy | `sync/xrr_destroyable_sync.cpp` `xrr_handle_explosive_explode`, `xrr_tick_pending_explosions` | confirmed in code; log noise only (PR 88 review finding 1) | G |
| Script `explode` on a peer returns silently for a ground explosive item; a peer-only caller detonates nothing and leaves no trace | `src/xrGame/script_game_object2.cpp` `CScriptGameObject::explode` | confirmed in code; no known peer-only caller. Low (PR 88 review finding 4) | G |
| `xrr_item_rides_world_channel` still excludes all.spawn explosive items on the ground "because the peer loaded those too", but the peer builds no static from all.spawn now; such an item rides the cut, yet its later item facts (state, take routing, rejects) are not on the item channel. Whether a host take of an all.spawn ground grenade leaves a stale copy on the peer is unchecked | `sync/xrr_item_facts_host.cpp` `xrr_item_rides_world_channel` and its callers | read in code only, low confidence; package I to judge | G |

## Memory rewrite: `project-living-fire-peer-shot-and-explosions.md`

Review finding 2 closed (peer `check_task` cut); finding 3 closed as by design; all gates in (h) tested.
`<fix-3 guide home>` is a placeholder until fix 3 has a guide (see below).

```markdown
---
name: project-living-fire-peer-shot-and-explosions
description: "New Tasks' Living Fire: PR 88 merged (proto 116), all fixes in the tree and tested; open: two explosive review findings (code issues), G3's Sin-stalker half, an unanalysed exit crash"
metadata:
  node_type: memory
  type: project
---

GAMMA `403- New Tasks - iTheon`, The Living Fire. Merged as PR 88 (2026-10-02, proto 116). Mechanism:
`docs/gamma/mods/new_tasks_itheon.md` (the patch, D1), `engine/actor-avatar-npc.md` (info forwarding,
invulnerability on relayed hits), `world_sync_objects.md` (unsaved zones ride the cut), and
<fix-3 guide home> (runtime explosives).

Tested in-game (GAMMA, host + 1 peer): every gate, G2b, G5, G8 and G10–G14 included. D1 stands: the
revenge is a real death on host and peer.

Open:
- G3's Sin-stalker half (a peer kills a quest Sin stalker): not run; the poltergeist half passed.
- Review findings 1 and 4 → `docs/plans/code_issues_to_revalidate.md` (offline runtime explosive parks
  600 frames then logs a drop; peer `explode` refusal is silent). Finding 2 closed by the peer
  `check_task` cut; finding 3 is by design (one `[srm] refused` line per death).
- Host exit crash 2026-10-02 (`Feel::Touch::~Touch` ← `~CCustomDetector` ← `OnGameEnd`), dump in
  `xrr-logs\2026-10-02_living-fire-gates_gamma`, unanalysed, did not recur.
- Saved runtime explosives reach a joiner through the cut; whether they show as loose grenade models is
  unchecked.
- `ITEM_STATE` before the explosive's spawn (one `[diag]` refusal each): probably gone (creation rows +
  `merge_into_parked`), unverified.

Related: [[project-perk-based-artefacts-investigation]].
```

MEMORY.md line (replaces the current one):

```
- [Living Fire: peer-shot CTD, zones, explosives](project-living-fire-peer-shot-and-explosions.md) — PR 88 merged 2026-10-02 (proto 116), gates tested; open: review findings 1 + 4 (code issues), G3 Sin stalker, exit crash.
```

## Items for other packages

- **Fix 3 (runtime explosives) has no guide home.** All four parts are built:
  membership by origin (`xrr_item_rides_world_channel`, `m_tSpawnID == -1`; saveable mint → creation row,
  unsaved → `ITEM_SPAWN` at the online edge via `xrr_on_world_item_online`), the peer `explode` refusal
  (`CScriptGameObject::explode` + `xrr_is_explosive_item`), the `EXPLOSIVE_EXPLODE` wait
  (`xrr_handle_explosive_explode` → `PendingExplosion`, `xrr_tick_pending_explosions` via
  `xrr_drain_deferred`, 600 frames), and replay through `GE_GRENADE_EXPLODE` (`xrr_force_explode_object`,
  `replay_explosion`, `s_peer_explosion_in_progress`). Ledger: `xrr_living_fire_fixes.md` §2 "Fix 3".
  Proposed home: package I, `item_sync.md` "Which items ride the channels" + a replay subsection. Once
  it lands, `new_tasks_itheon.md` "The explosions ride the general runtime-explosive path" should link
  it, and the memory placeholder above gets the path. Decision to carry: membership is by origin, not a
  tag, so a player-dropped runtime explosive (`explo_metalcan_powder`) rides too.
- **I:** CI-G-3 and the held comment above `xrr_item_rides_world_channel` (below).
- **W1 (`world_sync_objects.md`):** runtime `ZONE_STATE` is silent — `xrr_on_zone_state_switch` and the
  runtime `apply_state` (`sync/xrr_zone_state_sync.cpp`) log nothing; known gaps / logs section. The
  creation-row skip table's "an unsaved top or root" row lacks the zone exemption
  (`sync/xrr_creation_rows.cpp` exempts `CSE_ALifeCustomZone`).
- **E (`engine/actor-avatar-npc.md` "Info portions"):** fix 0's two rejected shapes — binding the
  avatar's registry to id 0 (leaves `OnReceiveInfo` on the avatar, so host `actor_on_info_callback`
  listeners miss a swapped give) and redirecting `TransferInfo` alone (leaves `has_info` under the swap
  reading the avatar).
- **G (whoever owns `SUPPORT_STATUS.md` / `INVESTIGATION_RESULTS.md`):** the DAO row in
  `SUPPORT_STATUS.md` says the lifecycle is host-only "via ZONE_STATE (0xB3); user-verified per baseline
  #5". Proposed: "Dedicated support: `xrr_patch_drx_da` runs DAO's world-mutating lifecycle on the host
  only (peer no-ops + the release ownership gate; zone state rides `ZONE_STATE`) and applies the flash
  mine's time jump once on the host. Verified in-game. [Note](mods/dynamic_anomalies_overhaul.md)."
  Repoint both docs' DAO rows to the new note.
- **Close-out:** `docs/plans/docs_cleanup/xrr_dyn_anomaly_seed_migration.md` §4 routes "gate 9 / DAO
  flicker parity" to this note; (h) says flicker parity is tested, so it is not a known gap.

## Comment edits

| File | Site | Was | Now |
|---|---|---|---|
| `src/xrGame/xrRazom/sync/xrr_entity_release.cpp` | `host_owns`, the `xrr_is_static_world_seed_se` arm | `// host world fixtures (seed cargo)` | `// host world fixtures (script-created, parentless)` |

Held, not edited (ledger: change together with the rule once CI-G-3 is judged):
`sync/xrr_item_facts_host.cpp`, above `xrr_item_rides_world_channel` — "the peer loaded those too, so
announcing one would mint a same-id duplicate there" no longer holds.
