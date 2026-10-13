# GAMMA co-op session triage — 2026-10-13

One run on the GAMMA host install with one remote peer (pes). Both logs are archived in `D:\Playground\xrr-logs\2026-10-13_epilepsy-15_gamma\`.

| Side | Log | Window | Ended |
|---|---|---|---|
| Host | `xray_riabk_HOST.log` (249k lines) | 01:50–03:54 | Clean exit |
| Peer | `xray_epilepsy_PEER_pes.log` (350k lines, `xray_epilepsy (15).log`) | 01:52–03:54 | Clean quit |

**Build.** The host ran essentially the current develop-mt. The exe is dated 2026-10-11 22:39, the deployed xrRazom scripts are byte-identical to HEAD, and the protocol is 121 (set by b9be08f86). The `xrCore build 10106, Oct 9` stamp comes from a DLL that was not rebuilt, so it does not date the build. The peer runs protocol 121 with a matching config fingerprint (`adec90dc`); its exact exe is unknown.

**Supported session.** `xrr_skip_mod_check` was on at host boot, but it was turned off at 01:53:46, before the peer's HELLO, and the fingerprints match. Both machines ran `-dbg`.

**Shape.** The peer connected 17 times: the initial join, a quit-and-rejoin at 02:08, 5 cross-level transitions, and 10 host save loads. The peer clock runs about 1.2 s ahead of the host's.

Seven of the ten host save loads follow a death or a party wipe (`[wounded] EXIT reason=2`, both players DOWN at 02:45 and 02:51). Three are rollbacks with no preceding death: 02:27 to `harb_pes_11`, 02:54 to `quicksave_6`, and 02:55 to `quicksave_5`. The players were choosing a route under a timed quest.

There was no crash, no FATAL and no transport loss: 0 dropped packets and 98–100 % quality.

## Findings

| # | Severity | Class | Finding |
|---|---|---|---|
| 1 | Latent | gap | The peer's `-dbg` flags `debug_mode_flag_on` and `remove_outfits_hack` replicate to the host |
| 2 | Visible (peer) | mod-specific | Haruka Skill System's scavenging dupes for a peer's corpse loot are rolled with the host's skill; the peer's own roll is blocked |
| 3 | Latent | xrRazom | PeerDb drifts from the peer's real inventory during play, and saves bake the drift in |
| 4 | Perf | xrRazom | On save-load joins every NPC container snapshot is sent twice (already tracked in a GitHub issue) |
| 5 | Latent | xrRazom | On cross-level joins PEER_LIVE is sent before JOIN_PRE_COMPLETE arrives (user verdict: not a problem) |
| 6 | Minor visible | xrRazom | The host avatar's weapon arm runs before the new item's fact when a craft changes the weapon's section |
| 7 | Noise | GAMMA | The peer runs GAMMA Snipers Remover's release sweep |
| 8 | Diagnostics | xrRazom | Several log lines are spam, misleading, or missing the id that would make them actionable |
| 9 | Noise | various | Classes checked and cleared |

### 1. `-dbg` info portions leak from the peer into the host's run

- **What happens.** GAMMA Economy's `game_statistics.on_game_load` gives `debug_mode_flag_on` when DEV_DEBUG is set and the actor lacks it. The peer's actor lacks it on every world entry. The peer therefore sent `InfoP send +debug_mode_flag_on` 12 times (peer L9391 … L335870), and the host received each one. `remove_outfits_hack` did the same, 12 times.
- **Why it matters.** The flag gates GAMMA's hardcore achievement (`game_achievements.script:722`) and is written into the host save. A `-dbg` peer would therefore permanently disqualify a non-debug host's run. Here both machines ran `-dbg`, so nothing was visible.
- **`remove_outfits_hack`.** This is vanilla's one-shot load latch (`bind_stalker_ext.script:46-58`), and it no longer gates any work. Replicating it is harmless but redundant.
- **Fix.** Add both names to the per-machine latches in `kLocalInfoPortions` (`src/xrGame/xrRazom/net/xrr_info_filter.cpp`, beside `ironman_flag_off` and `diff_*_flag_change`). Only `debug_mode_flag_on` matters.
- **State:** open.

### 2. Haruka scavenging dupes are rolled with the wrong player's skill

- **The mod.** G.A.M.M.A. Skill System Balance's `haru_skills.script:328-363` wraps `death_manager.create_release_item`. 0.1 s later, `scavanger_effect` grants scavenging XP when the local actor is looting that corpse. It then dupes random non-weapon corpse items with `alife_create_item`, at a chance equal to the local scavenging skill. (RPG-XP/CXV, first suspected, is disabled in the profile and never loads.)
- **What happens on a peer's open.** Both machines run the roll.
  - The peer runs it from its own use_callback, with its own skill. The peer create gate blocks every dupe: `alife():<powder_*|bullet_*|casing_*> blocked on client`, 39 times. Each burst ends at the peer's `[use] → verb=gso:corpse_stash`.
  - The host runs it from `xrr_ensure_corpse_loot` (`xrr_rpc_npc_trade.cpp:77`), with the host's skill. Those dupes reach the peer in the solicited snapshot. For example, host 02:39:26.093 `items=17` includes freshly minted ids.
  - So the peer gets dupes at the host's rate, not its own.
- **Class.** Mod-specific. The mechanism is a looter-scaled loot roll on a corpse, which is general. The second instance is in the same mod: `monster_on_loot_init` scales mutant parts by the local hunting skill. It is not checked yet.
- **Fix (applied, untested).**
  - `xrr_ensure_corpse_loot` raises `xrr_looting_for_peer` around its `create_release_item` call. The flag is seeded in `xrr_core`.
  - `xrr_patch_skills` runs the peer's roll with skill 0, which keeps the XP grant and creates nothing. It then sends its real skill as the `skills:scavenge` use-intent verb.
  - On a peer's behalf, the host cancels Haruka's pending timer. When the verb arrives, the host runs the mod's own `scavanger_effect` with the peer's skill (clamped 0–100) on the authoritative corpse.
- **Verify in-game.**
  - The peer logs no `blocked on client` while looting.
  - The host logs `[use] ← verb=skills:scavenge` and `[xrRazom][skills] scavenge for <netid>: skill=N`.
  - Dupes appear in the open loot window.

### 3. PeerDb drifts from the peer's real inventory

- **What the logs show.** The host's served bundle and the peer's first full `store_inventory` report disagree on 5 joins: 276/271, 219/218, 262/258, 262/260 and 279/277. Neither side logs a drop, release or ItemRemove for the missing ids.
- **What the sidecar diffs show.** The drift is not caused by the join injection.
  - The 03:21 shrink followed a keep-live level transition that injected nothing.
  - The missing items (`wpn_aug_freedom` 18918, `ammo_5.7x28_ss190` 29610, `ammo_5.7x28_ss195` 29662) all reached the peer between 03:12:06 and 03:12:49, by transfer from stancia containers 18900/18916. After that they leave no trace.
  - The AUG was missing from `quicksave_11` (03:35) and present again in `quicksave_12` (03:41), with no transfer in between.
  - At 03:37, 20231 `ammo_9x19_fmj` (13 rounds) and 34426 `ammo_7.92x33_fmj` (9 rounds) dropped out; neither id appears in either log.
- **Mechanism.** `store_inventory` replaces the record wholesale (`xrr_peer_db.cpp:173-190`), while `on_item_add`/`on_item_remove` (`:195-207`) patch it silently in between. The intent-maintained record and the peer's `m_all` disagree in both directions. A save taken while the record is ahead bakes the extra entries in, and the next load injects them.
- **Ruled out.** Mags Redux is disabled in the active MO2 profile and `magazine_binder` never loads, so neither it nor f91b12996 is involved. GAMMA ammo aggregation preserves round totals, and no surviving box grew.
- **Not proven:** actual item loss. The many rollbacks were deliberate route-planning under a timed quest, so most count differences are expected. Two cases do not fit that explanation: the 03:21 shrink had no rollback, and the 03:37 ammo vanished inside one timeline. Low priority.
- **To settle it.** Log the section and id on `on_item_add`/`on_item_remove`. Log the id-level difference in `store_inventory`. Log the peer's join-time ITEM_INTENT verbs: 64 went unattributed at 03:37:57.
- **State:** open.

### 4. Save-load joins send every NPC snapshot twice

- **How it happens.**
  1. On a host load, each NPC coming online schedules a one-off seed snapshot (`xrr_alife_send.cpp:343/361`). The seed is released 0.6–3 s later (`xrr_container_sync.cpp:909-962`).
  2. The m_data-prime replay of CLIENT_READY marks the peer ready inside that window.
  3. The join bundle sends the NPC snapshots, and the seed queue sends them again.
- **Size.** 79–96 NPCs per join, about 1,900 extra items, roughly 40 % of the burst (host L58162, L162126, L238013).
- **Cross-level joins are not affected,** because the seeds fire while the peer is still joining (`skipped_joining`).
- **Visible symptom:** the host's `STALL(backlog)` lines after joins, with up to 287 KB of pending reliable data. These are false alarms on a normal burst made worse by the duplicate. They clear in 0.3–3 s, and shroud release was not measurably delayed.
- **Fix.** The join bundle cancels the seed entries it covers.
- **State:** open.

### 5. PEER_LIVE can precede JOIN_PRE_COMPLETE

- **What happens.** On cross-level joins the peer finishes loading first, so `send_peer_live_if_settled` (`xrr_net_manager.cpp:464`) sends PEER_LIVE before JOIN_PRE_COMPLETE arrives. Example: PEER_LIVE at 02:25:37.697, JOIN_PRE_COMPLETE at 02:25:48.717.
- **Why it matters.** The host's "is live" flag releases transitions and save loads that would otherwise wait (`xrr_net_level_change.cpp:739`).
- **This run:** the host always processed PEER_LIVE after it had sent JOIN_PRE_COMPLETE, so nothing broke.
- **Fix.** Gate PEER_LIVE on JOIN_PRE_COMPLETE received.
- **State:** open.

### 6. Weapon arm runs before the item fact on section-changing crafts

- **When it fires.** When the host avatar spawns or re-equips on the peer, `drain_pending_slot_activations` (`mirror/xrr_mirror_weapon.cpp:313-379`) decides whether the weapon is "coming". It does not look at `s_pending_parented` (`sync/xrr_item_facts_peer.cpp:390-395`), where host-actor item facts wait. On the first tick it logs `weapon arm … found no inventory item — NOT minting one` (14 times on the peer).
- **13 of them** are inside join windows, behind the load shroud.
- **The live case.**
  - At 03:44:56 the host attached a scope to AK 54042, which changes the section, so the old weapon was destroyed and a new `wpn_ak101_1pn93n2_1gs` created.
  - PLAYER_EQUIPPED arrived 68 ms before the new item's fact.
  - The 6 s retry armed it: no `mirror weapon arm timeout` follows.
  - The host looked empty-handed to pes for under 6 s, probably under 1 s.
- **Fix.** Count a parked parented fact as "coming", or demote the warning for avatars.
- **State:** open.

### 7. GAMMA Snipers Remover sweeps on the peer

- **What happens.** `grok_sniper_remover.script` calls `alife():release` on the peer (3 lines, peer L98025–98029, 02:34:39). The B4 guard blocks it, and the host removes the same snipers itself (host L79247).
- **Fix.** A row in `xrr_patch_peer_world_init`.

### 8. Diagnostics worth fixing

| Line | Problem | Change |
|---|---|---|
| `PLAYER_STATE: no avatar for peer=<host netid>` (peer 560, host 1) | One per packet in each join window before the avatar registers (`net/xrr_rpc_player_sync.cpp:60-66`) | Log the first miss per netid per join, then count |
| `RELIABLE SEND FAILED … res=8 — receiver will desync` (host 3) | All three are 0–35 ms after the peer closed. Steam has already freed the handle (`xrr_link.cpp:~410`), but `drain_pending_disconnects` still sends to the leaver | Drop the connection from the send set when its disconnect is queued, or stay silent on InvalidParam for a pending-disconnect handle |
| `inbound queue: dropped N messages that preceded LOAD_LEVEL` (peer, 5 times) | By design (`xrr_rpc_join.cpp:615/653`), but it logs a count only | Log the type names |
| `container-take: N divergent id(s) … corrective snapshot` (host 3) | Self-corrects; the NoEntity/Dead causes are silent (`xrr_container_intent.cpp:319-353`) | Log the id, section and cause |
| `lease id … already taken AT ALIFE LOAD` (host 17, on rollback loads only) | Harmless: the lease belongs to the abandoned timeline and is re-minted within about 1 s (`xrr_id_space.cpp:490-531`) | Suppress on save-load |
| `ADOPT-OVER-RELEASED (ph_skeleton_object)` (peer 48 lines + 12 caps) | False positive: the static live-set sweep frees ids and the world seed adopts them in the same tick, all with `was_online=0` (`sync/xrr_mirror_map.cpp:112-131`) | Skip when `was_online=0` and the gap is 0 ms |
| `possess … avatar N drops money_*/roubles — transferred` (host 62) | `item_money` converts the pickup to cash; the reason label is wrong | Cosmetic |

### 9. Checked and cleared

- **02:08 drop.** pes quit through the escape menu. On the peer: `end_session` → `CloseConnection(…, "session_end")`. The host saw `end_reason=1000 end_dbg='session_end'`. Nothing failed beforehand.
- **Peer `SAVING: Sleep/Water deprivation` every 5 s** (1435 each). This is `xrr_condition_report_update` (`xrr_net_client.script:1268-1276`) reading the two GAMMA files' locals through their `save_state`. Both bodies are pure reads, and the line is printed only because of `-dbg`. It is not a save fan-out: the full `save_state` passes (56) happen only at world entries and autosaves.
- **Peer autosaves at level change** (5). These are by design.
- **Peer money.** It is consistent across the rejoin and every rollback, and each restore matches the sidecar of the save that was loaded. The −27082 change is a real purchase made in both timelines (`wpn_knife8` from Ashot). 046ef3015 behaved.
- **Gear bundle.** It materialised fully on every load: `0 not materialised`, `0 id fallback(s)`. At 02:40 lease id 21649 went to a never-promoted peer bolt (bolts are never saved).
- **`save load blocked — waiting for 'pes'`** (03:37:36). A second load request came 23 ms after the first, probably a doubled quickload keypress, and was refused correctly. Minor: the refusal also queues a "waiting" toast to the peer (`xrr_net_level_change.cpp:495`).
- **`CLIENT_READY grant skipped — already holds its LOAD_LEVEL lease`.** This is the expected path: every LOAD_LEVEL mints the lease inline (`xrr_net_send_level.cpp:98`).
- **Host `CInventory::Drop item not found in ruck/inventory`** (33 pairs). Unrelated to the money drops; there is no xrRazom line within about 37 s. The pattern recurs across older sessions. The caller is unattributed.
- **`script health write … refused`** (peer 58, 37 ids). All targets are `sim_default_*` mirrors and never the actor; the gate (`xrr_mirror_registry.cpp:312-322`) cannot refuse id 0. The writer is GAMMA CQC `grok_bo.npc_on_before_hit` running on the peer's hit, and the host applies the real damage.
- **`ItemState … sec=<none> → refused`** (peer 22). These are host parts-resyncs broadcast to ids the peer never had. Any later spawn carries the blob.
- **Worldseed id collision** (`placeable_rug` vs `ammo_pkm_100`, initial join). Repaired by the squatter release.
- **`pending item props EXPIRED`** (512, known X10). By window: 02:25 221, 03:10 11, 03:20 254, 03:29 26. None has `cont=0`, so the peer lost nothing of its own.
- **`mirror weapon arm timeout`** (3, first join only). Same as finding 7 of the 10-04 triage.
- **`get_object_by_id … no game object`** (host 173, peer 185). These are real ids of the level just left, and the bursts are the same on both machines after Soulslike `actor_on_first_update`. The caller (`_g_patches.script:1158`) is not identified. GAMMA noise.
- **GAMMA baseline.** mags_patches/a_faction_prices/better_stats_bars load errors, MCM bad paths, treasure_manager, ogg comments, the missing brain_scorcher sounds behind the `xrr_patch_restrictor_logic(371)` stacks, the `StopScriptAnim` stacks under `xrr_callbacks.script(189/251)`, and `no effects exist for wpn_k98_mauser_kit`.

## Commit verification

The comparison baseline is the 2026-10-08 long session (`D:\Playground\xrr-logs`). The peer loads `xrr_patch_oleh_misc_sounds`, so its scripts are 10-11 or newer. Peer-side C++ verdicts assume its exe matches the host's. 5ac5f1488 and cb7fd3d7d were committed after the host exe was stamped, though the code may already have been in the build.

| Commit | Verdict | Evidence |
|---|---|---|
| 2802b817a world-init mutes | PASS | The old run had about 4,300 refusals plus 3,748 ItemProcessor errors from `tb_stsh`/`inventory_box`/`zone_radioactive_*`/`veh_*`. This run: 0. |
| ca35cbae0 no bolt in offline CSE | PASS | 1,225 of 1,472 offline applies are exactly one short of the set size (the bolt skip). `vs local bolt` collisions fell from 2 to 0. |
| 046ef3015 money via PEER_PROGRESS | PASS | Loading quicksave_7 restores 80063 (P120215) and loading quicksave_10 restores 81666 (P161942). PEER_PROGRESS is the only writer that could have carried these values. |
| eddfb1eab no ADD after take-release | PASS | 8 taken `ammo_*_bad` boxes were dropped as depleted on the host. Phantom promotions fell from 12 to 0. |
| c2ac2da9f level music | PASS, one miss | 31 of 32 host track starts were followed, at plausible offsets. Miss: `the_hospital_of_lost_hope` (H79157 02:33:29) has no peer `following` line, and none of the logged early-return lines either. It self-healed on the next track 27 s later. |
| 615885e25 worldseed clear on save load | PASS | After the first load, the host sent 83 deltas and the peer applied all 83 clean. `mutation gave up` fell from 3 to 0. |
| b998b97cb keep id-matched children | PASS | Over 1,472 offline applies: `kept` totals 1,930, and `released=0` in every one. |
| 160a05f93 mirror rev 6 | No regression | 0 `OFFLINE spawn FAILED`. ADOPT-OVER-RELEASED is flat (40 → 49). |
| b9be08f86 fire/GL mode | PASS (storage) | `harb_pes_11` migrated from v17 to v18; later sidecars load without a migration. Whether the modes are restored is not logged. |
| 33ad1dc80 se data on held items | PASS | 9 trader opens on large kept stock, with 0 `spairs`/`build_desc_header` errors. |
| 9a335dc94 oleh mute | PASS (code path) | 33 `host_disassemble … for avatar`, 0 throws. Whether the host stayed silent is not logged. |
| 44d06c8ef refusal cap | Not exercised | At most 3 refusals per frame, so the overflow branch never ran. |
| aacbf8ec8 crow death | Not exercised | No crow died. |
| 70fb22fc1 oasis teleport | Not exercised | 0 `jup_teleport_actor`. |
| f91b12996 mags vest rider | Not exercised | Mags Redux is disabled in the profile. |
| 3c48ca88f hull collision | Not exercised | No destroyable release. |
| 0c1fcdb4f, 9ccab062d radio folder | Not exercised | No station folder was empty. |
| 1cd7d3fdb news, 55292b526 laser, 334c09c6b/5ac5f1488/cb7fd3d7d host-clock playback, 1867cd57f loot panel | Not verifiable from logs | These are silent or visual only. The user or tester has to confirm them. |

**Open follow-ups from verification:**

- **The music miss.** The peer logs no message names, and the music code has two more silent early returns: offset past the end of the track, and a resend of the track already playing.
- **X10 count rose from 298 to 512.** Two parts are specific:
  - 9 expired at 02:27:49, after `DROP queued mirror spawn host=21804` (P54045, trader Nimble).
  - 109 ids (36915–37023) expired at 03:28:03 and appear nowhere else in either log, even though Nimble had been back online on the peer since 03:25:06. Worth tracing.
