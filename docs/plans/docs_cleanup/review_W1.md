# Review: package W1 (phase 4)

Reviewer read the code for every new or changed claim in the two guides, the alife-objects-ids edit,
the rewritten restrictors design and the 15 code-comment edits. Scope: the W1 diff only.

Overall: the folded text is accurate. Every function, constant, message and log string named in the
new text exists (grepped one by one), and every value checked matches (64 KB chunks, 4096 / 256 MB
assembler caps, 16 MiB buffer + 256 KB tail, 256 KiB/s–4 MiB/s, 128 roots / 128 KB / 480 KB, 10 s park,
120 settle frames, 500 ms flush, 10 s analog, 3000 retry frames, 16 release lines/s, 5 s mirror claim
retry, 100 / 250 ms floors, 1 s box and 3 s trader deadlines, 5 s TTLs, 6 eager loots a tick, 3600 /
120 / 600 frames, 30 m teleport radius, 500 ms kill relay, 3 s / 2 s / 2 s×120 s zone layers, the
emission wire and the 28-number collector). All links in the changed text resolve, anchors included
(checked mechanically, GitHub slug rules). No error found in the sections the brief prioritised beyond
the four below; they are all small.

## World sync overview + objects guide

### ERRORS

- **R1** `world_sync_objects.md` Restrictors, team-predicate table, row 1: "`on_actor_inside` /
  `on_actor_in_zone` | any player is inside (`AnyPlayerInside`); in the three arena zones
  (`ALL_PLAYERS_ZONES`) every player (`AllPlayersInside`)". The arena rule applies to
  `on_actor_in_zone` only: `team_try_switch` (`xrr_patch_restrictor_logic.script`) routes
  `on_actor_in_zone` through `players_in_zone`, which checks `ALL_PLAYERS_ZONES[name]`, while
  `on_actor_inside` always calls `XrrPlayers():AnyPlayerInside(npc_id)`. The comment above
  `ALL_PLAYERS_ZONES` in `xrr_patch_common.script` says the same ("db.actor_inside_zones and …
  on_actor_in_zone"). Fix: split the row, or say "in the three arena zones `on_actor_in_zone` needs every
  player".
- **R2** `world_sync_overview.md` message map, `RESTRICTOR_EFFECT` reach "to the audience". Only the
  audience relays are addressed (`relay_audience` → `xrr_world_send_restrictor_effect_to`). A world
  sound (`play_sound` of a non-`actor_sound` theme), `stop_sound` and the looped pair go to every ready
  peer (`relay_all` → `EVERY_PEER` → `send_rpc_all`, Ready), and the joiner's replay goes to one peer
  (`SendRestrictorEffectTo`). Fix: "the audience, or every ready peer (world sounds); the joiner
  (replay)". The objects guide's Sounds paragraph is correct on this.
- **R3** `engine/alife-objects-ids.md` §Ids: "The generator gains only const probes (`bIsFree`,
  `uBlockUsedCount`, `uUsedCount`, `uUsedBlockTop`, exposed on `xrServer` as `xrr_id_*`)". The xrRazom
  block in `id_generator.h` also adds `uBlockCount` and `uBlockSize`, exposed as `xrr_id_block_count` /
  `xrr_id_block_size` (`xrServer.h`). "Only const probes" stays true; the list is short two. Either list
  all six or drop the list.
- **R4** `world_sync_overview.md` "When a cut is made", row 1 ("A first join, or another peer joining
  mid-session | yes | `xrr_level_send_world_create`, from `PEER_CHARACTER_SELECT`") and the new
  `with_seed` paragraph under it. A returning peer (one with a PeerDb record) is cut from Lua:
  `OnPlayerConnected` (`xrr_net_server.script`) → `XrrPlayers():SendLoadLevel` →
  `lua_players_send_load_level` (`net/xrr_net_script.cpp`), `with_seed = true`. The paragraph lists the
  `same_level` and `false` callers and the DETACH destination but not the two `true` callers (that one
  and `PEER_CHARACTER_SELECT` in `net/xrr_rpc_join.cpp`). Both also go through
  `xrr_level_send_load_level`, which calls `xrr_level_send_world_create`. Fix: row 1 "from
  `PEER_CHARACTER_SELECT`, or `OnPlayerConnected` for a returning peer"; paragraph "a join passes `true`".
  (The `false` callers are complete: the `CLIENT_READY` redirect, `net/xrr_rpc_join.cpp`, and the DETACH
  `LOAD_LEVEL` in `xrr_level_on_host_save_load`, covered by "a host save load cuts only at its
  destination".)
- **R13** `world_sync_overview.md` message map, `WORLD_CREATE` "Follows the cut: …". On a transition
  (`with_seed = false`) no cut precedes it (`xrr_level_send_world_create` sends rows only `if
  (with_seed)`; its log line prints `cut=0`). "Follows the cut, when there is one".

### LOSSES

- **R5** Live-NPC ledger decision "why a reused id is safe in a restock" (`REMOVE` goes out inside
  `Process_event_destroy`, a creation drains at least a frame later, the generator returns a freed block
  last). The ledger asked for "only the ordering sentence" in the guide; the objects guide has none
  (no `Process_event_destroy` anywhere in it). The overview's new "the host releases an id before it
  re-mints it" covers creatures, not the restock's item case. One sentence in "Boxes, corpses and
  traders" (step 2, trader) would carry it.
- **R6** Dyn-anomaly ledger decision "No peer-side `dyn_anomalies` table" kept its verdict but lost its
  reason (DAO's id classification falls back to its own `vanilla_anomaly_cache`; a peer save is not a
  supported load). Objects guide Decisions, zones bullet, ends "The peer keeps no `dyn_anomalies`
  table." Add the half-clause.
- **R7** Restrictors ledger decision "Effectors stay broadcast … New Storylines needed its own gated
  effects": the guide keeps the first half; the second (why New Storylines registers effects) is gone.
  Low value; acceptable to drop, noted for completeness.
- **R8** Connect-spawn plan ledger routed the three unmuted first-run mods (`TB_Remove_Bugged_Stashes`,
  Fair Fast Travel `fft_restrictors_spawned`, ZCP `item_removal_done`'s release half) to G "and a pointer
  in the overview D6". The overview's "The peer world-init mutes stay" has no pointer. Closeout (f) F9
  routes the fact to G, so nothing is homeless; only the pointer is missing. `INVESTIGATION_RESULTS.md`
  already lists `TB_Remove_Bugged_Stashes`; the other two are not in any doc yet (G's to add).

No open item is homeless. Checked every ledger §4 (and the plan ledger §3) against the guides' Known
gaps and closeout (d)–(f): the rows marked guide known gap are all present (incl. `peer_forget` root-only,
the popped exclusion, root flags, deferred se blobs †, `ITEM_MOVE` no section, heli residuals †, zone-layer
crc, host toxic-anomaly visual, peer fixture writes, the two emission gaps, `end_final_peace`, respawned
avatar audience, `ht_npc_set_visual`, `level_changer` †); the rest are routed to W2 / N / G / memory /
code_issues rows in the closeout, or asked and answered (user batch, closeout (h)). X10 absent as
instructed.

### NITS

- **R9** `world_sync_objects.md` creation-row skip table: the code's `parent gone` skip (a top whose
  parent chain breaks, `st.gone`, in the per-second log line) has no row. One more row or fold into
  "roots the cut filters".
- **R10** `world_sync_objects.md` The stream: "`SendRateMin` 256 KiB/s and `SendRateMax` 4 MiB/s
  (`net/xrr_net_sockets.h`)". Those are the GNS option names; the file's constants are
  `XRR_NET_SEND_RATE_MIN` / `XRR_NET_SEND_RATE_MAX`. Name the constants, since the path points at the
  header.
- **R11** `world_sync_objects.md` Restrictors, functors: "All of them skip local restrictors." True for
  the distance, see and smart functors; `actor_has_item` on a local restrictor is not skipped but
  answered from the host's own inventory (`db.actor:object`). Say "fall back to vanilla on a local
  restrictor (`actor_has_item`: the host's own inventory)".
- **R12** `world_sync_objects.md` Restrictors, effect-mode table: the `ROUTED` / `SOUND` / `PEER` rows
  have empty Host / Peers cells ("see below", blank). Fill or merge the cells: `ROUTED` peers get what
  `xrr_patch_teleport` routes; `SOUND` see Sounds; `PEER` is peer-only.
- **R14** `world_sync_objects.md` Releases table row 1, "anything with a spawn id": the branch is
  non-creatures only (`!se->cast_creature_abstract()`); the row's "What the host releases" column reads
  as all objects. "any non-creature with a spawn id".
- **R15** `engine/alife-objects-ids.md` requested-id paragraph: "Every peer spawn at a host id uses it
  (`xrr_spawn_item_with_snapshot`…; `MirrorRegistry::create_mirror_cse`…)". Also the world-object spawn
  (`sync/xrr_world_objects.cpp`), the peer grenade (`mirror/xrr_mirror_spawn.cpp`) and the gear restore
  (`player/xrr_pending_restore.cpp`). Prefix the examples with "e.g." or list them.

## Restrictors design (`docs/designs/world/xrr_host_authoritative_restrictors.md`)

Accurate about what is unbuilt. Checked: `ph_door` / `ph_idle` / `ph_button` logic has no peer gate
(`try_switch` / `determine_section` / `switch_to_section` in `xrr_patch_restrictor_logic.script` act only
when `st.stype == STYPE_RESTRICTOR` or `st.xrr_local == false`, which only restrictors get);
`xrr_patch_logic_section.script` `classify` returns only `door` / `restrictor`; a door's section is
written by any machine (`xrr_world_send_logic_section` sends to the host from a peer, `handle_logic_section`
refuses only restrictors on the host); `_G.xrr_suppress_condlist_info_sync` is set in the
`xr_effects.create_squad` wrap (`xrr_patch_quest_story_effects.script`) and read in `net/xrr_rpc_join.cpp`.
The Noah oscillator paragraph is configs, not code; not re-checked. No errors.

## Code-comment edits

All 15 edits are comment-only (diffed each file; no code line changed) and true against the code:
`CustomZone.cpp` (the `IsEnabled() || !xrr_zone_state_is_remote()` guard), `alife_dynamic_object.cpp`,
`alife_human_abstract.cpp` (gear does ride the `WORLD_CREATE` body, `xrr_level_send_world_create`),
`inventory_item.cpp` and `script_game_object.cpp` (match `xrr_on_item_condition_set`: own + free-standing
via `xrr_own_item_to_voice`, box/corpse via `xrr_container_held_item`, companion / NPC ruck only on
`discrete`), `xrServer.h`, `xrr_id_space.h` (both), `xrr_rpc_join.cpp` (the `host_has_lease` else-branch
grants), `xrr_alife_send.cpp`, `xrr_container_intent.cpp` (the early return defers props only),
`xrr_item_facts_host.cpp`, `xrr_item_se_data.h` (callers: `flush_pending_blobs`,
`drain_pending_mutations`, `xrr_mint_parts_on_look`), `xrr_world_objects.cpp`, `xrr_world_seed.cpp`
(`CSE_PHSkeleton::load` sets `source_id = u16(-1)`).

- **R17** (nit) `net/xrr_net_level_change.cpp`, above `xrr_world_seed_clear()`: "Spots, queued creation
  rows and the se_object send state …". `xrr_world_seed_clear` also clears the squad rows
  (`xrr::squadrows::clear()`). Add "squad rows" or say "the world-seed state".

## Counts

Errors 5 (R1–R4, R13; all small), losses 4 (R5–R8, none homeless), nits 7 (R9–R12, R14, R15, R17;
R16 unused).

Also verified, no finding: the 0.15 m anti-sink lift (`sync/xrr_item_facts_peer.cpp`, `pos.y + 0.15f`);
the 120 s / 2 s prop deferral (`HOLDER_ONLINE_PROPS_DEADLINE_MS`, `xrr_defer_item_props` default); the
host's door relay (`dispatch` → `handle_logic_section` true → `relay_raw_reliable_except(…, World)`).
