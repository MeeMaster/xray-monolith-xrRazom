# Close-out: package I (item sync)

Status: phases 1–4 done; all review findings applied (i). Shared edits below are proposals for the
governing session. One user decision pending: D4 (h).

## (a) Files changed and deleted

Changed:
- `docs/guides/item_sync.md` (503 → 1169 lines; long because the 15 sources fold into it — cut candidates are the governing
session's call). New sections: Possession on the host (the
  transfer, the avatar's real inventory, death settlement), Which items ride the channels, Modular
  scopes, The attached flag, The runtime voice of se data, Routing and the in-flight guard, Money, How a
  peer applies host moves, Bolts, A dead player's body, Decisions that stand. Rewritten: Identity (the
  lease seam, the eight gear-id seams, the serve), Lua item data (key table, receive side, capture, four
  timing rules), Peer actions on items (the two directions, the handler table), Takes, Drops, Gifts,
  Container-held writes, Corpse loot, Stash reads, Logs, Known gaps (grouped). Every link to a deleted
  source removed. Two links stay that belong to other packages (see (c)).
- Code comments only: see (g).

Created (ledger, deleted with the scope doc after phase 4): `docs/plans/docs_cleanup/` I ledgers (15
sources + `memory_I_items.md`, `memory_I_verbs_loot.md`), `contradictions_I.md` and its four group
indices (`contradictions_I_{TB,W6,ID,VB}.md`), `review_I.md`, this file.

Deleted (plain `rm`):
- `docs/designs/ids/{xrr_track_b_possession, xrr_stable_peer_item_ids, xrr_lease_survives_host_reload}.md`
- `docs/designs/peer-authority/{xrr_wave6_reparent_verb, xrr_item_mdata, xrr_parts_ownership,
  xrr_modular_scope_index, xrr_anim_prop_items, xrr_container_item_mutate_forward,
  xrr_peer_item_take_seam, xrr_peer_nearby_stash_reads, xrr_corpse_open_signal}.md`
- `docs/designs/features/{xrr_thrown_bolt_pickup, xrr_money_transfer}.md`
- `docs/audits/item_fact_authority_triage_2026-09-14.md`

Verdicts after the check: track B, wave 6, the triage audit HISTORY; lease, container mutate, take
seam, stash reads, corpse open ABSORBED; the rest FOLD. No TRIM remainder: nothing unbuilt is still
wanted.

## (b) README edits

Remove these rows (all sources deleted):
- `designs/features/`: `xrr_money_transfer.md` (≈75), `xrr_thrown_bolt_pickup.md` (≈83).
- `designs/ids/`: `xrr_lease_survives_host_reload.md` (≈90), `xrr_stable_peer_item_ids.md` (≈95),
  `xrr_track_b_possession.md` (≈96).
- `designs/peer-authority/`: `xrr_anim_prop_items.md` (≈103), `xrr_container_item_mutate_forward.md`
  (≈104), `xrr_corpse_open_signal.md` (≈105), `xrr_item_mdata.md` (≈106), `xrr_modular_scope_index.md`
  (≈108), `xrr_parts_ownership.md` (≈109), `xrr_peer_item_take_seam.md` (≈114),
  `xrr_peer_nearby_stash_reads.md` (≈116), `xrr_wave6_reparent_verb.md` (≈119).
- `audits/`: `item_fact_authority_triage_2026-09-14.md` (≈150).

Change the `item_sync.md` row (≈201) to:

`| [item_sync.md](guides/item_sync.md) | reference | Items players hold, move and loot: one host id per item, the peer's lease and the gear-id seams, possession on the host (the transfer, the avatar's real inventory, death settlement), XrrItemSnapshot and bake-then-apply, which items ride the channels, ammo, scopes and the attached flag, Lua item data and parts, the peer's own inventory, intents (routing, takes, drops, gifts, money, container writes, applying host moves), bolts, stash reads, corpse and mutant loot, traders, a dead player's body, decisions and known gaps |`

## (c) Inbound links to deleted sources (outside files package I may edit)

| File | Link to | Replace with |
|---|---|---|
| `docs/gamma/HOOK_SURFACE.md` `se_save_var` row | `xrr_parts_ownership.md` | `docs/guides/item_sync.md#the-runtime-voice-of-se-data` (package G) |
| `docs/gamma/HOOK_SURFACE.md` take-callback row | `xrr_peer_item_take_seam.md` ("Design and the handler survey") | "How it works: `docs/guides/item_sync.md#takes`" (the survey is gone; G) |
| `docs/gamma/mods/mags_redux.md` (2 places) | `xrr_item_mdata.md` | `docs/guides/item_sync.md#lua-item-data-se-data-and-m_data-riders` (G) |
| `docs/gamma/mods/mags_reloaded.md` | `xrr_item_mdata.md` §4.4 ("the polled design … does not") | "the poll in `docs/guides/item_sync.md#lua-item-data-se-data-and-m_data-riders` does not" (G) |
| `docs/designs/architecture/xrr_gns_lane_separation.md` (STAY), two cites with line ranges | `xrr_wave6_reparent_verb.md:2545-2551`, `:3854-3860` | drop the cites; the facts they back (an intent and its fact ride one reliable lane) are in `item_sync.md#peer-actions-on-items` (governing session; no package owns STAY docs) |
| `docs/designs/ids/xrr_mirror_register_before_online.md` | `xrr_anim_prop_items.md` (step B) | `../../guides/item_sync.md#the-attached-flag` (W2, folding it anyway) |
| `docs/designs/ids/xrr_shared_id_space.md` (several) | track B, wave 6 | none needed if W1 deletes it (ABSORBED); else `../../guides/item_sync.md` |
| `docs/designs/ids/xrr_wave5_creature_adoption.md` | wave 6 | none: HISTORY, W2 deletes it |
| `docs/designs/peer-authority/xrr_peer_item_fact_authority.md` header | `../../audits/item_fact_authority_triage_2026-09-14.md` | drop the evidence line (W1) |
| `docs/designs/world/xrr_peer_emission_schedule_mirror.md` | `xrr_peer_nearby_stash_reads.md` §6 | `../../guides/item_sync.md#stash-reads-the-world-m_data-mirror` (W1) |
| `docs/designs/world/xrr_runtime_world_seed.md` | `xrr_peer_nearby_stash_reads.md` §8 | same as above (W1) |
| `docs/audits/peer_local_minting_audit_2026-09-13.md` | `xrr_stable_peer_item_ids.md` | `../guides/item_sync.md#peer-held-items-keep-their-ids` (W1, HISTORY anyway) |
| `docs/audits/xrr_live_session_385427c39.md` | wave 6 line refs | none: HISTORY (C) |
| `docs/plans/docs_cleanup_scope.md` §2 rows | all I sources | inventory, governing session's call |

The `xrr_peer_workshop_release_forwarding.md` link to the container-mutate design is gone (package A
deleted that doc). `git grep` found no hits in `.claude/`, `tools/` or code.

Links in `item_sync.md` left for other packages: `../designs/avatar/xrr_peer_vitals_via_cse.md` (P:
repoint to `player_sync.md` when P deletes it) and
`../designs/peer-authority/xrr_peer_container_content_authority.md` (W1: repoint to
`world_sync_objects.md`).

## (d) Memory edits

**`project-peer-item-fact-authority.md`** (only the parts in I's scope): drop "evidence
`docs/item_fact_authority_triage_2026-09-14.md`" (deleted; the death-strip race is fixed, `xrr_handle_item_remove`
releases wherever the item sits). Replace "Related: `docs/designs/ids/xrr_stable_peer_item_ids.md` §7" with
"Related: `docs/guides/item_sync.md` (Identity, Rules, Known gaps)". The rule in "How to apply" is now
the guide's Rules line; the rest is W1's.

**`project-mags-redux-support.md`.** New body (drops the wrong `save_state` line, ID19):

> Mags Redux co-op support: patch `xrRazom/gamedata/scripts/xrr_patch_mags_redux.script` (riders
> `mags_storage` + `carried_mags`, ground eject, starter mags, the `print_err` shim), mod note
> `docs/gamma/mods/mags_redux.md`, item-state mechanism `docs/guides/item_sync.md` (Lua item data).
> **Mags Redux has never been run in-game**: its three folders (`Mags Redux`, `207- Mags Redux …`,
> `207- Anomaly Magazines …`, byte-identical) are disabled in the `G.A.M.M.A` MO2 profile; enable on both
> machines before testing. Open cases: [[project-mags-redux-carried-rider-open-cases]].

**`project-mags-redux-carried-rider-open-cases.md`.** Keep the five cases (still true in code) until
package G moves them into `mags_redux.md`; add "Case 1 is also a row in
`docs/plans/code_issues_to_revalidate.md`" and the How to apply: "in a host+peer GAMMA run with Mags Redux
enabled on both machines, have the host reload while the peer holds vested mags, toggle a host vest mag,
rejoin the peer, check its vest; grep `[xrRazom][mags] carried target`."

**`project-gamma-session-2026-10-14-triage.md`.** Replace the long bolt bullet with: "**Bolt lease
collision** — fixed c97bd10a6, both halves verified in-game (the promote half confirmed by the user
2026-10-30); mechanism in `docs/guides/item_sync.md` "Bolts". User requirement: never leave the peer
without bolts (don't drop bolts from PeerDb). Separate: a peer `device_pda` at an id the host holds as a
jar (host no-ops; `REMOVE` carries no section) — in the guide's known gaps." Description: drop "and the
promote half".

**`project-anomalous-stash-and-map-spot-seams.md`** (stash part): "Anomalous Stash peer support:
verified in-game 2026-10-14; mechanism in `docs/guides/item_sync.md` (stash reads) and
`modding_guide.md` §5.6 (`on_apply`)." Leave the Quick Release and map-spot items to their owner (U/G).

**`project-x10-pending-item-props-expiry.md`** (W1 owns the gap; proposed only because I checked it):

> X10 (pending item props expire, "object never came online"): open, nothing implemented; the user's rule
> is no bigger timeout — key it to an engine event or don't queue. Root cause and proposed design: the X10
> row in `docs/mt/upstream/known_defects.md`; gap listed in `docs/guides/world_sync_objects.md` known gaps.
> Since the note: the peer queue keeps one entry per id; `reconcile_set` is gone, so that constraint no
> longer applies. The state-merge half (`xrr_merge_pending_item_props`) is built.

**`project-fetch-reward-pricing.md`.** "How to apply": the two possession leftovers are now known gaps
in `docs/guides/item_sync.md` and rows in `code_issues_to_revalidate.md`; drop them from the note. Keep
the "session report" sentence (the user has not said which gaps it meant).

**`project_mutant_loot_sync.md`.** Drop the last bullet: the `MUTANT_LOOT` row comment is fixed (g).

**`MEMORY.md`.** "Peer item-fact authority" line: unchanged (W1). No new memory notes.

## (e) Suspected code defects (rows for `code_issues_to_revalidate.md`)

| Issue | Where | Status | Found by |
|---|---|---|---|
| A peer `DROP` for an id the host has already destroyed re-creates the item: no avatar-held entity and nothing at the id → `xrr_promote_leased_id` adopts the free id. A host destroy of an avatar item (turn-in consume, host script) racing the drop does it | `net/xrr_rpc_player_sync.cpp` `xrr_handle_player_item_drop`; `sync/xrr_possession.cpp` `xrr_promote_leased_id` | path certain, race window not measured | I |
| `s_verb_applying` is set and cleared around the synchronous event sends in `xrr_move_item`, while the client `OnItemTake` / place hooks it silences run a step later (the deferral `s_verb_moved_own` was fixed for). Seams checking `xrr_verb_applying()` may voice a host move back | `sync/xrr_possession.cpp` `xrr_move_item`, `xrr_verb_applying` | medium | I |
| `ADD` and `REMOVE` on the avatar do not check the section: `ADD` writes the peer's blob onto whatever the avatar holds at the id; `REMOVE` destroys it | `net/xrr_rpc_player_sync.cpp` `xrr_handle_inv_item_op`; `sync/xrr_possession.cpp` `xrr_destroy_avatar_item` | low | I |
| Corpse-loot generation runs on a dead avatar: a peer's `CONTAINER_OPEN` kind corpse reaches `xrr_ensure_corpse_loot` → `create_release_item` with no `xrr_is_player_dummy` check on either side | `net/xrr_rpc_npc_trade.cpp` `handle_container_open`; `sync/xrr_container_sync.cpp` `xrr_request_container_open` | path certain; user: a dead player's body was opened and the gear was fine. Low | I |
| Host-as-giver transfer failure: the host releases its copy and sends `GIVE` with that id; the recipient's claim races the id's `ITEM_REMOVE`, likely losing the gift | `net/xrr_item_intent_send.cpp` `xrr_item_intent_give` | low, rare (recipient avatar not materialised) | I |
| `xrr_spike_move` (debug re-parent console command) ships in release builds; a player can desync an item with it. **User: remove** (with its `xrr_sync_reference.md` section) | `console_commands.cpp` `CCC_XrrSpikeMove`; `sync/xrr_possession.cpp` | confirmed; cleanup | I |
| Mags Redux carried-mags reconcile runs on the host too: the host can toggle peer magazine ids into its own vest (memory carried-rider case 1) | `xrr_patch_mags_redux.script` `peer_on_update` / `reconcile_carried_targets` | medium; Mags Redux never run | I |
| `tasks_pump_station_defense.script` `cleanup()` releases with no host guard (host safety rests on other files' gating) | xrRazom's override of `tasks_pump_station_defense.script` | low | I |
| `xrr_move_item` log strings cite "duty 7", a list in the deleted design | `sync/xrr_possession.cpp` `xrr_move_item` | trivial (log text) | I |
| `drain_pending_grenades`: `e.entity_id == u16(e.host_grenade_id)` is always true on a peer now (no fresh-id fallback) | `mirror/xrr_mirror_spawn.cpp` | trivial cleanup | I |

## (f) Stale claims in docs other packages own

| Doc | Stale claim | What the code does | Owner |
|---|---|---|---|
| `guides/world_sync_objects.md` "Item facts" | Condition is voiced "when `discrete`" | True for companion / NPC-ruck items; a box or corpse item's condition is voiced on every write (`xrr_on_item_condition_set`) | W1 |
| `guides/world_sync_objects.md` "Item facts" | `host_voices_item` covers "items the host owns" | On the host it also admits live free-standing items (`xrr_host_free_standing_item`), because `bind_item`'s first-update restore writes ground items after the spawn went out | W1 |
| `guides/world_sync_objects.md` known gaps | The item props timer "has not fired since creation rows landed" | Memory X10 records 116 expiries in a 2026-10-01 log; ask the user whether `pending item props EXPIRED` still shows | W1 |
| `designs/peer-authority/xrr_live_npc_item_facts.md` | A `device_torch`-only `anim_item` exemption in `xrr_item_withheld_from_peers` | Gone: withheld = transient anywhere, or cform-less on the ground | W1 |
| `designs/peer-authority/xrr_peer_item_fact_authority.md` PR 70 review | "a dead peer avatar refused as a `CONTAINER_MUTATE` container" | Accepted (`dead_avatar` branch, `xrr_handle_container_intent`) | W1 |
| `guides/xrr_sync_reference.md` "ITEM_INTENT wire layout" | One per-item report layout (`u32 item_id`) for every op, peer → host only | That layout is ops 0–2; the verbs have their own bodies, and `GIVE` also flows host → recipient | governing session |
| `guides/quest_task_sync.md` "Turn-in" | Lacks the why of over-consume and the open rows | Add: over-consume rather than split (a split needs a host state fact on the peer's hands, which `xrr_apply_item_state` refuses); known gaps: `CONSUME_WINDOW_MS` 2000 wide, PeerDb-only items unreachable (`SHORT`), no "item removed" news on the peer, dialog `relocate_item_*` / `xr_effects.remove_item` callers never audited | Q (closed; governing session) |
| `guides/player_sync.md` | No avatar-torch restore facts; no link to the bolt rules | `PLAYER_EQUIPPED` carries the torch-slot id; `xrr_restore_head_torch` toggles it after the gear restore; night vision is not restored; the detector-slot devices stay cosmetic. Link `item_sync.md#bolts` | P |
| `gamma/SUPPORT_STATUS.md` item 2 | Asks whether corpse-loot generation is host-only | It is host-only and lazy; peers get the results as facts | G |
| `gamma/SUPPORT_STATUS.md` item 3 | `xrr_patch_workshop` captures originals at file scope | It wraps `InitCallBacks` in `on_game_start` and resolves the method at click time | G |
| `gamma/INVESTIGATION_RESULTS.md` Craft From Stashes / Serious Workshop / Keep Crafting Window / Oleh's sounds rows | Chain-order collision with `xrr_patch_workshop` | None: the click callback is re-registered after `InitCallBacks` | G |
| `gamma/mods/mags_redux.md` §7 | "`carried_mags` is lost on a peer reload"; cites `xrr_send_container_snapshot` | `carried_mags` is declared (five open cases replace the row); the snapshot function is gone | G |
| `guides/modding_guide.md` §5.6 | Manifest read "when the first peer joins" | At the first rotation tick with peers, a touch, or the first join push, whichever comes first (`ensure_armed`) | M |
| `engine/alife-objects-ids.md` §Ids | Missing the exhaustion discriminator and reuse order | `Not enough IDs` (`CID_Generator::tfGetID`) fires only when every block is empty; `Requesting ID has already been used!` (`tfGetFromBlock`) is a collision, a reservation bug; `HOST_ID_RESERVE` (1024); `FreeID(id, 0)` puts a block at the front of reuse, an engine release (`Device.TimerAsync()`) at the back | E |
| `engine/alife-objects-ids.md` §Items | No modular-scope paragraph (the guide states the core fact inline and does not link it) | Vanilla kept `m_cur_scope` only in the client save, and `CWeapon::net_Spawn` rolled `randI(1, size)` when the scope bit was set and the index 0. Now `CSE_ALifeItemWeapon::m_cur_scope` is written last in `STATE_Write` and read when `m_wVersion > 128` and the packet has bytes left (`utils_stpk.set_weapon_data` builds short packets); `SPAWN_VERSION` 129; not in `UPDATE_*`. `CWeapon::sync_cur_scope_to_server` copies it from `Attach`, `DetachScope`, `set_cur_scope` and the end of `net_Spawn`, which takes it when in range | E |
| `engine/alife-objects-ids.md` release and destroy | — | `! ERROR on rejecting: entity not found` on the host is vanilla noise: `alife_release` destroys the server entity under a live client object, and the later drop fails in `Process_event_reject` (from the audit; not re-traced) | E |
| `engine/lua-script-env.md` | — | ltx `useN_action_functor` resolves `module.fn` by name at call time; `custom_functor_autoinject.add_functor` and `RegisterScriptCallback` hold the function value, so a wrap must re-register | E |
| `mt/decisions.md` ungated SP edits | — | The `CSE_ALifeItemWeapon::m_cur_scope` STATE byte and the `net_Spawn` read: solo keeps a modular optic across offline. **User signed it off** | T |
| `guides/code_architecture.md` | — | Candidate decision "no dual-model session flag during a migration" (both models behind a flag double every seam). User asked for an explanation; pending | C |

## (g) Code comments fixed

Comment-only (`git diff -- src/` checked before editing; no other session had touched these files).

| File | Site | Was | Now |
|---|---|---|---|
| `sync/xrr_possession.h` | file header | "Host-only except xrr_move_item, …" | "Host-side unless a declaration says "Peer:"; xrr_move_item is the peer-side counterpart …" |
| `sync/xrr_possession.h` | `xrr_section_is_bolt` | "a peer's bolt id names an unrelated entity on the host" | "a peer re-mints its bolts from its own save and their ids are the peer's" |
| `sync/xrr_item_se_data.h` | file header | "carried across the respawn-under-a-new-id every cross-machine transfer performs" | "that travels with an item between machines" |
| `net/xrr_net_rpc.h` | `INV_F_ADDON_STATE` | "u8 addon_state (…bitfield)" | "u8 addon_state (scope/silencer/GL bits), u8 scope_index" |
| `net/xrr_msg_table.h` | `ITEM_INTENT` row | "peer → host" | "peer → host (GIVE also host → recipient)" |
| `net/xrr_msg_table.h` | `MUTANT_LOOT` row | "the host rolls mutant parts exactly once" | "the host locks and stores; the first looter rolls" |
| `console_commands.cpp` | `CCC_XrrSpikeMove` + its `CMD1` | "(Wave 6 stage 0)", "Wave 6 stage 0 spike" | label dropped / "debug command" |
| `game_cl_base.cpp` | include + `SendPickUpEvent` | "(wave 6 §4)" | label dropped |
| `script_game_object_inventory_owner.cpp` | `TransferItem`, `TakeItem` | "(wave 6 §4)" | label dropped |
| `script_game_object_inventory_owner.cpp` | after `UnloadMagazine` / `ForceUnloadMagazine` (2) | "→ push to peers" | "→ ITEM_STATE to peers" |
| `Missile.cpp` | `CMissile::net_Destroy` | mirror-map scrub (3 lines) | "drop this missile's physics-broadcast entry" |
| `mirror/xrr_mirror_spawn.cpp` | `drain_pending_grenades` seeding | "Never for a fresh-id fallback: nothing would drive it." | sentence dropped |

Not fixed: `CWeaponRG6::RefillMagazineForMirror` (`WeaponRG6.cpp`) cites a wrong `id_generator.h`
line and an unlikely "exhaust the ID block pool" mechanism (mirror weapons, package N's call);
`xrr_handle_inv_item_op`'s MUTATE "anything else is real drift" also skips `SE_DATA` (unclear which side
is intended).

## (h) User's answers about in-game status

Asked 2026-10-30 in one batch. **All confirmed tested in-game**: bolt promote after a transition (and
grenades), lease "0 lost" on a transition chain, stable-id gates G3/G8/G9, m_data with host + 2 peers,
parts (WPO), MAS scopes, stash workbench writes, the take seam (artefacts, litter), money transfer, FDDA
body search, stash join (G2), a dead player's body opened with the gear fine. No † in the guide.

Decisions: D1 softcore death stated as a decision — **yes**. D2 MAS solo optic change — **signed off**.
D3 remove `xrr_spike_move` — **yes** (code-issue row). D4 "no dual-model session flag" — the user asked
for an explanation; given in chat, answer pending (row in (f) for C). D5 the two possession leftovers —
defaulted to both (known gaps + code-issue rows); the "session report" gaps unanswered.

## (i) Review (phase 4)

`review_I.md`: 3 errors, 6 losses, 9 nits, all from an independent Opus pass that read the code. **All
18 applied.** The three errors came from ledger wording, not the sources:
- R1: the take seam with no live item. The ledger said the take still runs, but `xrr_transfer_item`
  refuses, so there is no seam and no take (the old guide was right).
- R2: the "take without the seam" known gap was false. Replaced by the real gap: such a take is refused
  with no answer, and the peer's click unlocks after the 5 s in-flight mark.
- R3: the bolt-expiry anchor is `xrr_on_world_item_destroy`, not `xrr_on_world_object_destroy`.

The ledgers are left as they are (deleted with the folder). Every anchor was grepped and every link
resolves.

## (k) Package A's (c2) facts

All eight checked against the code and folded into "Container-held writes: the chain window", its
Decisions entry and two Known gaps: the creature/squad exception and `RequestEntityDespawn`
(`alife_release`), `run_peer_chain`'s `pcall`, `reset_session_flags`, the host/solo plain path, the C++
gate bypass, `OnEntityDespawnRequest`'s refusals, "scoped, never global" and "run the mod chain", the
one-flag nesting gap, the asynchronous release. The `CUIDialogWndEx::AddCallback` replace-by-control
fact sits in the guide; package E may also want it in `engine/ui-dxml-fonts.md`.

## (j) Shared file

`src/xrGame/xrRazom/net/xrr_msg_table.h` also carries package P's comment edits (the `PEER_CONDITION`
and `RELATION_SYNC` rows). Package I's rows are `ITEM_INTENT` and `MUTANT_LOOT`; split the hunks per
package at commit time.
