# Ledger: docs/audits/gamma_session_triage_2026-10-13.md

Package G. Verdict **HISTORY** (confirmed). Open findings move to `code_issues_to_revalidate.md`,
`gamma/SUPPORT_STATUS.md` or a guide's known gaps; the commit-verification table becomes test-status
input for the packages that own those features (and for memory). Run narrative, counts and log line
numbers are dropped. Lua paths under `xrRazom/gamedata/scripts/`, C++ under `src/xrGame/xrRazom/`.

## 1. Findings

| # | Finding | State | Evidence in the tree | Home |
|---|---|---|---|---|
| 1 | Peer `-dbg` info portions `debug_mode_flag_on` / `remove_outfits_hack` replicate to the host; `debug_mode_flag_on` gates GAMMA's hardcore achievement and is written into the host save | **open** | `net/xrr_info_filter.cpp` `kLocalInfoPortions` lists `ironman_flag_off` etc. but neither name | `code_issues_to_revalidate.md` (row below). Contradicts `quest_task_sync.md` known gaps ("known noise") — see C13-1 |
| 2 | Haruka scavenging dupes rolled with the host's skill; the peer's roll blocked | fixed, **untested** in-game | 83aa8d12b: `xrr_patch_skills.script` (`SCAVENGE_VERB = "skills:scavenge"`, `haru_skills.scavanger_effect` wrap), `xrr_net_client.script` (`xrr_looting_for_peer` around `create_release_item`), seed in `xrr_core.script` | ALREADY in `SUPPORT_STATUS.md` `G.A.M.M.A. Skill System Balance` row, incl. the unchecked `monster_on_loot_init` hunting hook. Nothing to add |
| 3 | PeerDb drifts from the peer's real inventory; saves bake it in | **open**, not proven to lose items | `player/xrr_peer_db.*` `store_inventory` replaces the record; `on_item_add` / `on_item_remove` patch it silently; no added logging found | `player_sync.md` known gaps (one bullet: mechanism + "to settle it: log section/id on add/remove and the id-level diff in `store_inventory`"). Also overlaps the open "rejoin/save PeerDb staleness" memory item (`project-peer-state-freshness-after-1-4`) |
| 4 | Save-load joins send every NPC container snapshot twice (seed queue + join bundle) | superseded | the seed-snapshot queue and `skipped_joining` are gone (removed by fc4c07578, stage 7b-3); a live NPC's inventory now rides its rows (`world_sync_objects.md` "Every holder class takes facts") | drop. The doc says "already tracked in a GitHub issue" — that issue may need closing (ask the user) |
| 5 | Cross-level joins: `PEER_LIVE` can be sent before `JOIN_PRE_COMPLETE` arrives | open; **user verdict: not a problem** | `net/xrr_net_manager.cpp` `send_peer_live_if_settled` has no `JOIN_PRE_COMPLETE` gate | drop, or one Decisions line in `session_lifecycle.md` ("PEER_LIVE is not gated on JOIN_PRE_COMPLETE; the host processes it after it sent JOIN_PRE_COMPLETE, so the order is harmless") |
| 6 | Avatar weapon arm runs before the item fact on a section-changing craft; warns "found no inventory item", retries after 6 s | open, minor | `mirror/xrr_mirror_weapon.cpp` `MirrorRegistry::drain_pending_slot_activations`: `held_or_coming = held \|\| xrr_avatar_gear_pending(...)`, still blind to `s_pending_parented` (`sync/xrr_item_facts_peer.cpp`); warning in `player/xrr_peer_avatar.cpp` `CXrrPeerAvatar::mint_local_bolt` | `code_issues_to_revalidate.md` (row below) |
| 7 | GAMMA Snipers Remover's `actor_on_update` release sweep runs on the peer (B4 guard blocks it) | **open** | `xrr_patch_peer_world_init.script` `CALLBACKS` has no `grok_sniper_remover` row; mod: `G.A.M.M.A. Snipers Remover` (enabled, modlist line 300), `grok_sniper_remover.script` registers `actor_on_update` in `on_game_start` | `SUPPORT_STATUS.md` (Snipers Remover row: "peer runs the sweep; B4 refuses it; mute row `{ "grok_sniper_remover", "actor_on_update" }` owed") |
| 8 | Diagnostics | mixed, see §2 | | |
| 9 | Checked and cleared | run history | | drop |

## 2. Diagnostics (finding 8)

| Line | State now | Home |
|---|---|---|
| `PLAYER_STATE: no avatar for peer=…` per packet in join windows | open: `net/xrr_rpc_player_sync.cpp` `resolve_dummy_object` still logs every miss | code_issues (log spam, low) |
| `RELIABLE SEND FAILED … res=8` to a leaver | open (message unchanged, `net/xrr_net_rpc.cpp` `XrrRpcDispatcher::send_reliable_pkt`); whether `drain_pending_disconnects` still sends to the leaver not re-checked | code_issues (low) |
| `inbound queue: dropped N messages that preceded LOAD_LEVEL` logs a count only | open: `net/xrr_net_rpc.cpp` (both drop sites) | code_issues (low) |
| `container-take: N divergent id(s) … corrective snapshot` | moot: the line no longer exists | drop |
| `lease id … already taken AT ALIFE LOAD` on rollback loads | partly addressed: capped at 8 per load and names the occupant (`core/xrr_id_space.cpp`); not suppressed on save-load | drop (cosmetic) |
| `ADOPT-OVER-RELEASED (ph_skeleton_object)` false positive | moot: no such line in the tree | drop |
| `avatar N drops money_* — transferred` wrong label | open, cosmetic: `sync/xrr_possession.cpp` `release_avatar_item` `kReason` | drop or code_issues (cosmetic) |

## 3. Commit verification → test status for other packages

Record as in-game status (2026-10-13 GAMMA run, host + 1 peer), not as history:

- **PASS**: 2802b817a world-init mutes; ca35cbae0 no bolt in offline CSE; 046ef3015 money via
  `PEER_PROGRESS`; eddfb1eab no ADD after take-release; 615885e25 worldseed clear on save load;
  b998b97cb keep id-matched children; 33ad1dc80 se data on held items; c2ac2da9f level music (one miss,
  below); b9be08f86 fire/GL mode (storage migration only; restore not logged); 9a335dc94 oleh mute (code
  path only); 160a05f93 mirror rev 6 (no regression).
- **Not exercised** (keep `†`): 44d06c8ef refusal-cap overflow; aacbf8ec8 crow death; 70fb22fc1 Oasis
  teleport; f91b12996 mags vest rider (Mags Redux disabled); 3c48ca88f hull collision; 0c1fcdb4f /
  9ccab062d radio folder.
- **Not verifiable from logs** (ask the user): 1cd7d3fdb news; 55292b526 laser; 334c09c6b / 5ac5f1488 /
  cb7fd3d7d host-clock playback; 1867cd57f loot panel.

Several of these have since been superseded (e.g. the worldseed items by the rows rework) — the owning
package decides whether the `†` still applies to code that still exists.

## 4. Open follow-ups from verification

| Item | State | Home |
|---|---|---|
| Level-music miss (`the_hospital_of_lost_hope` had no peer follow line); the peer's music handler has silent early returns (offset past the end, resend of the playing track) | open, unexplained; `sync/xrr_level_music_sync.cpp` logs only the host send | code_issues (low). No guide documents level music at all — flag to the governing session |
| X10 count rose 298 → 512; 109 ids (one burst) appear nowhere else in either log; 9 after a dropped queued mirror spawn | open | `mt/upstream/known_defects.md` X10 row (package T), one sentence |

## 5. Contradictions (also in `contradictions_G_2.md`)

- **C13-1** `quest_task_sync.md` known gaps: "The `remove_outfits_hack` and `debug_mode_flag_on` latches at
  join are known noise." Triage F1 + `xrr_info_filter.cpp`: `debug_mode_flag_on` from a `-dbg` peer reaches
  the host and is saved, disqualifying a non-debug host's hardcore achievement. Noise only when both run
  `-dbg`. The guide understates it; fold the consequence or fix the code first.
- **C13-2** Doc F4 "State: open". Code: the seed queue is gone (fc4c07578); superseded.
- **C13-3** Doc §8 rows for `ADOPT-OVER-RELEASED` and `corrective snapshot`: neither line exists any more.

## 6. Suspected code defects (→ `code_issues_to_revalidate.md`)

| Issue | Where | Status | Found by |
|---|---|---|---|
| A `-dbg` peer's `debug_mode_flag_on` (GAMMA Economy `game_statistics.on_game_load`) replicates to the host and is saved there, disqualifying a non-debug host's hardcore achievement; `remove_outfits_hack` replicates too (harmless). Fix shape: both names into the per-machine latches | `net/xrr_info_filter.cpp` `kLocalInfoPortions` | confirmed in code (names absent); consequence from the triage, not re-run | G |
| The avatar weapon arm counts a gear reservation as "coming" but not a parked parented item fact, so a section-changing craft warns `found no inventory item` and waits for the 6 s retry | `mirror/xrr_mirror_weapon.cpp` `drain_pending_slot_activations`; `sync/xrr_item_facts_peer.cpp` `s_pending_parented` | confirmed in code: the gear reservation (`sync/xrr_possession.cpp` `s_gear_inflight`) is written only by `xrr_promote_peer_item_into_avatar`, the PeerDb materialize and `xrr_queue_avatar_materialize` (host side, a peer's avatar), never by the peer's parked facts; minor visible (host empty-handed under 6 s) | G |
| `PLAYER_STATE: no avatar for peer=…` is logged once per packet until the avatar registers (hundreds per join) | `net/xrr_rpc_player_sync.cpp` `resolve_dummy_object` | confirmed in code; log spam | G |
| The level-music peer handler has silent early returns; one host track start had no peer follow and no log | `sync/xrr_level_music_sync.cpp` | one observed miss, unexplained; low | G |

## 7. Ask the user

1. Haruka scavenging (83aa8d12b) — tested in-game since 2026-10-13? `SUPPORT_STATUS.md` still lists it as a
   test to run.
2. The "not verifiable from logs" commits (news 1cd7d3fdb, laser 55292b526, host-clock playback, loot panel
   1867cd57f) — confirmed visually?
3. Finding 4's GitHub issue (duplicate NPC snapshots): close it, since the seed queue is gone?

## 8. Wrong code comments

None found at the sites checked.
