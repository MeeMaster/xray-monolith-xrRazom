# Ledger: docs/designs/features/xrr_squad_registry_sync.md

Package W2. `SQ` = `src/xrGame/xrRazom/sync/xrr_squad_sync.cpp`. Targets: `guides/world_sync_creatures.md` §Squads
(the registry as a data path) and `guides/coop_ui.md` §Squad and stash marks (the render policy; package U is done,
so W2's writer makes that small edit or hands it back to the governing session).

## 1. Verdict

**FOLD, not SUPERSEDED** (changed from "SUPERSEDED?"). Squad rows scope A did not replace the registry: it keeps
`SQUAD_REGISTRY` for map spots, beacons, offline squads and `IsTrackedSquad` (and only retired the peer member
index, which this design never had). The design is built — Phase 1 and Phase 2 — and then grown: warfare
rendering, a Milspec PDA-rule hook, per-peer catch-up, a chunked scan, the member list. Its header ("design, not
implemented") is wrong. What scope B would supersede later (beacons, `IsTrackedSquad`) is still proposed, so it
goes in the guide as current and is named in the scope-B remainder.

Most of the mechanism is not in any guide yet: world_sync_creatures has five sentences, coop_ui has the catch-up.

## 2. Facts to fold (all verified)

Host (→ world_sync_creatures §Squads, `SQUAD_REGISTRY` paragraph):
- `XrrSquadSync::update` (from `XrrNetManager`, every frame) runs on the host only with `has_active_peers()`, a
  level and an a-life. A pass starts every `SCAN_INTERVAL_MS` (2000) and walks `alife().objects()` a chunk per
  frame (`collect_chunk`: `n/64+1`, at least 256; an `xr_map` `lower_bound` cursor survives churn), because the
  registry runs to tens of thousands of objects. **[missing]**
- `classify_squad`: a `CSE_ALifeOnlineOfflineGroup` with members; community = the first member that is a
  `CSE_ALifeTraderAbstract` (so monster squads have none and are skipped); `monster`/`zombied` and communities
  outside `FACTION_NAMES` are skipped; position and game vertex from the commander's CSE, or the squad's when
  there is none; an invalid vertex is skipped; a crc of member ids. **[in-guide: Known gaps, partly]**
- `diff_and_broadcast`: new squad or changed commander / faction / warfare flag / member crc → UPSERT (with
  `read_members`, at most `MAX_WIRE_MEMBERS` 255); vertex change or > 10 m (`MOVE_THRESHOLD_SQ`) → MOVE; absent
  from the pass → re-checked with `classify_squad` before REMOVE, since the amortized walk can miss an entry and a
  false REMOVE flickers the spot on every peer. One `SQUAD_REGISTRY` per sub per pass, `send_rpc_all` (ready
  peers). Log `[xrRazom][SQD] scan t=…: N upsert / N move / N remove (N tracked)`. **[missing]** (guide has
  "scans every 2 s … upserts, moves and removes … crc")
- Warfare flag from Lua `xrr_collect_warfare_squads` (`xrr_patch_warfare.script`), one bulk read per pass. **[missing]**
- Wire (`SquadEntry`): `SQUAD_REGISTRY` = `u8 sub` (1 UPSERT, 2 MOVE, 3 REMOVE), `u16 count`; UPSERT
  `{u32 squad, u32 commander, u8 fac, u16 gvid, vec3 pos, u8 flags (0x01 warfare), u8 n, n×u16 member}`; MOVE
  `{u32 squad, u16 gvid, vec3 pos}`; REMOVE `{u32 squad}`. `JOIN_SQUAD_REGISTRY` = chunked UPSERTs
  (`JoinBulkChunker`), first join only. Both rows in `net/xrr_msg_table.h`. **[missing]**
- Per-peer tick: `s_peer_tick[netid]` advances for ready peers after each pass; REMOVEs are kept as tombstones
  until every peer's tick passes them. `emit_join_bulk` (from `xrr_player_manager.cpp`) reads the peer's tick
  *before* `host_scan()`, then sends only newer UPSERT/MOVE/REMOVE; no tick → full `JOIN_SQUAD_REGISTRY`.
  `on_peer_disconnected` erases the tick. **[in coop_ui §Squad and stash marks]**
- `host_id_is_squad` (`XrrAlife():HostIdIsSquad`): `check_task`'s 50 m drift re-broadcast skips squad targets,
  which peers follow through the registry (`xrr_patch_quests.script`). **[missing]** (→ quest_task_sync or here;
  one line)

Peer:
- `apply_upsert` keeps `{commander, fac, gvid, pos, warfare}` and a commander → squad index; **the member list
  is read and ignored**. `apply_move` ignores an unknown squad (the bulk carries it). `apply_remove` hides the
  spot and releases the beacon. **[guide-wrong: Squads says "An upsert carries the member ids (up to 255)" without
  saying no peer uses them; Known gaps says members past 255 are "dropped" from an index that no longer exists]**
- Render every `RENDER_INTERVAL_MS` (500): no spot while the commander carries a role spot
  (`XrrPdaSync::role_spot_on_srv`); warfare squads → `warfare_visible` (the viewer's own warfare display
  options via `xrr_get_warfare_display_opts`: fog distance, friendly-squad reveal, hide unfriendly); else, if
  Lua defines `xrr_squad_pda_shows`, it answers per faction once per pass (same level); else vanilla `show()`
  tiers from the PDA slot: tier 2 same community, tier 3 not enemy (`factions_enemy_of`, goodwill ≤ −1000), same
  level only. Hint = `CStringTable().translate(faction)`; spots `SetSerializable(false)`. **[coop_ui has the
  warfare-options line only; rest missing]** → coop_ui.
- Anchor: an online live commander mirror (`commander_mirror_here`: `xrr_is_npc_mirror` +
  `xrr_peer_world_live`), else a beacon (`ensure_beacon`). **[guide-wrong: "The peer anchors the spot on the
  commander's mirror" — omits the beacon]**
- Beacon: `alife->spawn_item("xrr_squad_beacon", pos, 0, gvid)`, `[xrr_squad_beacon]:space_restrictor` in
  `configs/mod_system_xrr_proxy.ltx`; `can_switch_online(false)`, `can_switch_offline(false)`,
  `flCanSave = FALSE`. A space restrictor has no AI locations, so it sits only in the level registry.
  `update_beacon_position` writes `m_tGraphID` / `o_Position` directly (CMapLocation draws from them); off-level
  it is released unless warfare or task-referenced. Parked (kept, still moved) while a mirror anchors the spot;
  released when the spot hides, unless a task referenced it within `TASK_REF_GRACE_MS` (12 s). **[missing]**
- Phase 2, task markers: `anchor_for_host_id` (`XrrAlife():SquadAnchor`) takes a squad or commander id, returns
  the mirror or a beacon, stamps the task reference; `xrr_net_client.script` tries it before the shadow spawn.
  Log `[xrRazom][SQD] task anchor host=… -> squad … anchor …`. **[missing]**
- Level transition: `invalidate_local_anchors` (from the LOAD_LEVEL path, `net/xrr_rpc_join.cpp`) forgets spots and
  beacon ids, keeps the registry for the catch-up. Session end: `clear()` hides spots and releases beacons.
  **[missing]**
- `is_tracked_squad` (`XrrAlife():IsTrackedSquad`) for `task_giver_alive`. **[in-guide]**

## 3. Decisions worth keeping

1. **Host scan-diff, not the host's own `show()`**: the old faction-spot path was filtered by the host's PDA tier
   and the host's relations, so a peer allied with the host's enemies saw nothing and PDA-1 hosts sent no
   mid-session spots. Peers apply vanilla's policy themselves. **[missing]**
2. **Scan-diff, no event hooks**: one source of truth; any change (death, warfare spawn, faction flip) shows within
   a pass. **[missing]**
3. **Beacon over the alternatives**: an engine "ownerless" `CMapLocation` would need edits in a hot UI class plus a
   synthetic id that must never collide with real ids; a task shadow NPC is a real, interactable stalker. A
   space restrictor is what vanilla already renders from. **[missing]**
4. **Monster and zombied squads are never sent**: vanilla shows them only on the debug HUD. **[missing]** (Known gaps has the fact)
5. **Spots are not serialized**: re-derived from the registry each session. **[missing]**
6. Scope B (proposed) would replace beacons with the squad's own record; until then the registry stays. **[TRIM remainder]**

## 4. Open items

| Item | Open in code? | Home |
|---|---|---|
| UPSERT member list + member-crc UPSERTs unused by any peer | yes | squad-rows scope B (drops it); `code_issues_to_revalidate.md` low |
| PDA-3 uses community relation `(actor, squad)` order and threshold, not vanilla `get_squad_relation()` (squad goodwill to the actor) | yes | contradiction W2SQ-R5; ask/revalidate |
| Rich `get_warfare_info` hint deferred | per coop_ui | already in coop_ui |

## 5. Contradictions

| # | Doc says | Code does | Settled? |
|---|---|---|---|
| R1 | "Status: design, not implemented" (README: implemented ⚠) | Built, Phase 2 included | code |
| R2 | Wire entry `{squad, comm, fac, gvid, pos}` | Plus a flags byte (warfare) and the member list | code |
| R3 | `JOIN_FACTION_SPOTS` repurposed; a transition re-bulk replaces the registry wholesale | New `JOIN_SQUAD_REGISTRY`, first join only; re-join gets catch-up deltas, the peer keeps its registry and only drops anchors | code |
| R4 | Beacon released after a grace period of hidden spot | Released at once when hidden, unless task-referenced (12 s) | code |
| R5 | coop_ui: "Relation checks use the (squad, actor) argument order" | True for `warfare_visible`; the PDA-3 path calls `factions_enemy_of(my_comm, fac)` (actor first) | unclear whether intended; flag to user |
| R6 | lua_api `xrr_squad_pda_shows`: "every monster squad passed as `\"monster\"`" | Monster squads never reach the registry (`classify_squad`), so the hook is never asked about them | code; lua_api wrong (package M) |
| R7 | world_sync_overview file table: `sync/xrr_squad_sync.*` = "`SQUAD_REGISTRY` and the member index" | No member index on the peer since `71e29e212` | code; overview wrong (package W1) |
| R8 | Writer in `xrr_net_manager_send.cpp` | All in `SQ` | code |

## 6. Test status

- Design: a testing checklist; no record of any run. No memory note covers the registry's tests.
- The squad-rows harness (`squad_rows.lua`) does not exercise the registry's spots or beacons.
- Question for the user: has the squad-mark path (off-bubble marks stepping, beacon ↔ mirror hand-off, task marker
  on an off-bubble squad) been seen working in-game? It has been in the tree long enough that this is probably
  yes; otherwise the guide's registry paragraph carries `†`.

## 7. Suspected code defects

- PDA-3 visibility (`render`, `SQ`): code = `factions_enemy_of(my_comm, fac)`, i.e. the static community
  relation actor → squad faction ≤ −1000. Vanilla `sim_squad_scripted:show()` uses `self:get_squad_relation() ~=
  "enemy"` (`sim_squad_scripted.script`): the average `general_goodwill(db.actor)` of members in `db.storage`,
  else `db.actor:community_goodwill(squad faction)` + `get_factions_community(squad faction, actor community)` —
  squad first, and with the actor's personal faction goodwill added. So a peer whose faction goodwill has moved
  (quests, kills) sees a different PDA-3 set than vanilla would. Confidence: medium (behavioural mismatch, not a
  crash).

## 8. Wrong code comments

- None. (The header comment of `xrr_squad_sync.h` is accurate.)

## 9. Drop list

- §1 problem statement's line-number walk of `xrr_pda_faction.cpp` (file gone), volume estimates, §5 edge-case
  list except what is folded, the test checklist, the `97ec9b9` reference.
