# docs/

Design records, audits, guides and mod-support notes for xrRazom. Folders say what a document *is*; the status column below says where it stands. Statuses were checked against the tree and git history on 2026-09-29, not copied from the documents' own headers, which are often stale. **†** marks a status not confirmed in-game or not fully verified. **⚠** marks a doc whose content has drifted from the tree.

| Folder | What lives there |
|---|---|
| `designs/<area>/` | Feature and refactor designs, grouped by area: `architecture`, `avatar`, `features`, `ids`, `peer-authority`, `session`, `world` |
| `audits/` | Dated audits, triage and analyses |
| `journeys/` | Post-mortem narratives of how a hard problem was worked out |
| `handoffs/` | One-shot task prompts written for another agent |
| `guides/` | Living how-to and reference for hosting, modding and the Lua API |
| `engine/` | Engine and vanilla behaviour, with xrRazom's additions, by subject; every fact names the code it describes |
| `mt/` | The multithreading track: stage plans, merge notes, diagnoses |
| `perf/` | Performance plans, audits and captures |
| `gamma/` | GAMMA mod-pack support: status matrix, hook surface, per-mod notes |
| `release/`, `moddb/` | Release notes (one `release/v<version>/` folder per release), release-packaging designs and the ModDB page sources |
| `archive/` | Superseded or abandoned designs and old history; do not edit |

Status: `proposed` (designed, not built), `in-progress` (partly built), `implemented` (in the tree), `superseded`, `abandoned`, `reference` (living or finished-record doc, no lifecycle).

When a doc's state changes, update its row here. The document's own header is not the source of truth.

## Open work

| Doc | Status | What it is |
|---|---|---|
| [audits/deferred_state_timer_audit_2026-08-29.md](audits/deferred_state_timer_audit_2026-08-29.md) ⚠ | in-progress | Audit of wall-clock deadlines that drop wire state in deferred queues, with fixes for the worst ones |
| [designs/architecture/xrr_architecture_direction.md](designs/architecture/xrr_architecture_direction.md) | in-progress | ADR-001: lifecycle contract, NetManager shrink, test seam, message-slot table |
| [designs/architecture/xrr_gns_lane_separation.md](designs/architecture/xrr_gns_lane_separation.md) | proposed | Split the single reliable FIFO into GNS lanes for QoS tiering, gated on a trigger condition |
| [designs/architecture/xrr_remote_authored_predicates.md](designs/architecture/xrr_remote_authored_predicates.md) | in-progress | Retire the mirror and corpse sets: a peer-world flag + class rule for mirrors, a task-shadow set for CSE ownership, avatars on their own registry, a host-death guard; per-site verdicts. Stages 1–3 in the tree and tested in-game; the §7 fixes are open |
| [designs/architecture/xrr_script_fingerprint.md](designs/architecture/xrr_script_fingerprint.md) | proposed | Add a Lua script fingerprint to the join handshake beside config/spawn hashes |
| [designs/architecture/xrr_step1_lifecycle_contract.md](designs/architecture/xrr_step1_lifecycle_contract.md) | proposed | Subsystem lifecycle contract: session-scope reset units replacing hand-listed teardown calls |
| [designs/features/party_hud_player_distinction_options.md](designs/features/party_hud_player_distinction_options.md) | proposed | Options for making party HUD player slots look distinct from NPC companion slots |
| [designs/features/xrr_coop_companions.md](designs/features/xrr_coop_companions.md) | implemented | Shared host-owned companions: peer orders, per-player follow, companion inventory and map spots |
| [designs/features/xrr_coop_map_marks.md](designs/features/xrr_coop_map_marks.md) | implemented | Engine point spots + map marks (solo and co-op), pings on the map, other players' selected-task arrows |
| [designs/features/xrr_paw_shared_pins.md](designs/features/xrr_paw_shared_pins.md) | superseded | Host-owned PAW map-pin board for every player, plus off-level seed deltas and a world-manifest apply callback |
| [designs/features/xrr_peer_task_setup_state.md](designs/features/xrr_peer_task_setup_state.md) | implemented † | Fetch items and multifetch lists reach peers: TASK_UPDATE carries the task's pstor key family, multifetch_data joins the world m_data manifest, peer task verdicts only from FORCED_TASK |
| [designs/features/xrr_proximity_voice_chat.md](designs/features/xrr_proximity_voice_chat.md) | proposed | Proximity voice chat: mic to Opus to GNS to positional OpenAL playback, mouth anim, VAD |
| [designs/features/xrr_quest_reward_relay.md](designs/features/xrr_quest_reward_relay.md) | in-progress † | Quest rewards run the installed effects instead of copied formulas; party items gathered to the host before completion |
| [designs/features/xrr_vehicle_passengers.md](designs/features/xrr_vehicle_passengers.md) | implemented † | Passenger seats in cars: an engine passenger mode, per-seat co-op sync, seat kept in the save sidecar |
| [designs/ids/xrr_mirror_register_before_online.md](designs/ids/xrr_mirror_register_before_online.md) | implemented † | Register a mirror's CSE at dispatch and online it later, so join inventory sets and item facts land in stream order (#89) |
| [designs/ids/xrr_mirror_spawn_cse_blob.md](designs/ids/xrr_mirror_spawn_cse_blob.md) | proposed | Build peer mirrors from the host CSE Spawn_Write blob instead of a hand-rolled 22-field record |
| [designs/world/xrr_squad_rows.md](designs/world/xrr_squad_rows.md) | implemented † | Squads ride host rows as real records on the peer, so `get_object_squad(mirror)` works; scope A (squads with held members) is built and untested in-game, B (every squad) is an extension |
| [designs/world/xrr_living_fire_fixes.md](designs/world/xrr_living_fire_fixes.md) | proposed | New Tasks' Living Fire: peer-shot crash patch, plus four gaps — info under the identity swap, peer hits on invulnerable stalkers, non-saved runtime zones, runtime explosives |
| [gamma/SUPPORT_STATUS.md](gamma/SUPPORT_STATUS.md) | in-progress | Living per-mod GAMMA co-op support matrix with status and follow-up findings |
| [guides/hosting_guide.md](guides/hosting_guide.md) ⚠ | in-progress | Player guide to hosting and joining a co-op session and the host settings |
| [mt/60_stage5_parallel_pathfinding.md](mt/60_stage5_parallel_pathfinding.md) | proposed | Optional Stage 5 plan for per-thread graph engines to parallelize A* pathfinding |
| [mt/99_potential_backlog.md](mt/99_potential_backlog.md) | proposed † | Uncommitted backlog of fixes and guards from the post-merge audits |

## designs/architecture/

| Doc | Status | What it is |
|---|---|---|
| [xrr_architecture_direction.md](designs/architecture/xrr_architecture_direction.md) | in-progress | ADR-001: lifecycle contract, NetManager shrink, test seam, message-slot table |
| [xrr_config_manifest_exact.md](designs/architecture/xrr_config_manifest_exact.md) | implemented | HELLO config-mismatch diff uses exact per-file byte CRCs instead of DLTX winners |
| [xrr_container_sync_split.md](designs/architecture/xrr_container_sync_split.md) | implemented | Split xrr_container_sync.cpp into sync plus xrr_container_intent, wire-identical |
| [xrr_gns_lane_separation.md](designs/architecture/xrr_gns_lane_separation.md) | proposed | Split the single reliable FIFO into GNS lanes for QoS tiering, gated on a trigger condition |
| [xrr_remote_authored_predicates.md](designs/architecture/xrr_remote_authored_predicates.md) | in-progress | Retire the mirror and corpse sets: a peer-world flag + class rule for mirrors, a task-shadow set for CSE ownership, avatars on their own registry, a host-death guard; per-site verdicts. Stages 1–3 in the tree and tested in-game; the §7 fixes are open |
| [xrr_world_connect_spawn.md](designs/architecture/xrr_world_connect_spawn.md) | implemented | Direction: the peer's world is the host's object registry sent as vanilla connect-spawn rows (filtered, measured), retiring the join reconcilers. How it works now: [guides/world_sync_overview.md](guides/world_sync_overview.md) |
| [xrr_world_connect_spawn_plan.md](designs/architecture/xrr_world_connect_spawn_plan.md) | implemented | Stage-by-stage record of the connect-spawn refactor (PR 97, protocol 130 → 141): each stage's check against the code, reviews, as-built deviations and in-game sessions. Squads took the narrow fix; the per-entry item-state park and G1 stay deferred |
| [xrr_manager_cleanup_plan.md](designs/architecture/xrr_manager_cleanup_plan.md) | implemented | Move host transition, Lua bind table and other non-member code out of XrrNetManager (P1-P7) |
| [xrr_manager_separation_plan.md](designs/architecture/xrr_manager_separation_plan.md) ⚠ | implemented | Separate XrrNetManager into a link type, a lifecycle sequencer and refiled domain senders |
| [xrr_script_event_channel.md](designs/architecture/xrr_script_event_channel.md) | implemented | Named mod-facing script event channel between players, replacing SendPeerScreenMsg |
| [xrr_script_fingerprint.md](designs/architecture/xrr_script_fingerprint.md) | proposed | Add a Lua script fingerprint to the join handshake beside config/spawn hashes |
| [xrr_step1_lifecycle_contract.md](designs/architecture/xrr_step1_lifecycle_contract.md) | proposed | Subsystem lifecycle contract: session-scope reset units replacing hand-listed teardown calls |
| [xrr_step2_netmanager_decoupling.md](designs/architecture/xrr_step2_netmanager_decoupling.md) | implemented | Widened decoupling of XrrNetManager: delete XrrSendChannel, move state and senders to modules |

## designs/avatar/

| Doc | Status | What it is |
|---|---|---|
| [xrr_actor_avatar_pivot.md](designs/avatar/xrr_actor_avatar_pivot.md) | implemented | Replace the CProxyStalker peer proxy with a CActorMP-derived CXrrPeerAvatar, staged with gap sweeps |
| [xrr_draftsman_identity_swap.md](designs/avatar/xrr_draftsman_identity_swap.md) ⚠ | implemented | Scoped db.actor/AC_ID swap around before-hit callbacks so peer hits count as player hits |
| [xrr_literal_zero_player_test.md](designs/avatar/xrr_literal_zero_player_test.md) | implemented | Census and fix for Lua gates testing the player by literal id 0 |
| [xrr_peer_vitals_via_cse.md](designs/avatar/xrr_peer_vitals_via_cse.md) | implemented | Restore peer health through the actor CSE instead of the ad-hoc condition blob |

## designs/features/

| Doc | Status | What it is |
|---|---|---|
| [party_hud_player_distinction_options.md](designs/features/party_hud_player_distinction_options.md) | proposed | Options for making party HUD player slots look distinct from NPC companion slots |
| [xrr_coop_companions.md](designs/features/xrr_coop_companions.md) | implemented | Shared host-owned companions: peer orders, per-player follow, companion inventory and map spots |
| [xrr_coop_map_marks.md](designs/features/xrr_coop_map_marks.md) | implemented | Engine point spots + map marks (solo and co-op), pings on the map, other players' selected-task arrows |
| [xrr_mounted_gun_sync.md](designs/features/xrr_mounted_gun_sync.md) | implemented † | Replay the host's scripted mounted gun on peers: one unreliable state message, visual-only peer bullets |
| [xrr_money_transfer.md](designs/features/xrr_money_transfer.md) | implemented † | Send money to another player from the inventory screen via a MONEY_TRANSFER message |
| [xrr_news_broadcast_policy.md](designs/features/xrr_news_broadcast_policy.md) | implemented | Host PDA news stays local by default; share by declared origin with a stack-walk classifier |
| [xrr_pda_taskboard_coop.md](designs/features/xrr_pda_taskboard_coop.md) | implemented | Make iTheon's PDA Taskboard list tasks on a peer via host-answered availability requests |
| [xrr_paw_shared_pins.md](designs/features/xrr_paw_shared_pins.md) | superseded | Host-owned PAW map-pin board for every player, plus off-level seed deltas and a world-manifest apply callback |
| [xrr_peer_faction_goodwill.md](designs/features/xrr_peer_faction_goodwill.md) | implemented | Keep a peer's faction goodwill in step with the host, including side effects and negatives |
| [xrr_peer_task_setup_state.md](designs/features/xrr_peer_task_setup_state.md) | implemented † | Fetch items and multifetch lists reach peers: TASK_UPDATE carries the task's pstor key family (protocol 144), multifetch_data joins the world m_data manifest, peer task verdicts only from FORCED_TASK |
| [xrr_player_rename.md](designs/features/xrr_player_rename.md) ⚠ | implemented † | Mid-session player rename validated by the host, re-keying the peer identity |
| [xrr_proximity_voice_chat.md](designs/features/xrr_proximity_voice_chat.md) | proposed | Proximity voice chat: mic to Opus to GNS to positional OpenAL playback, mouth anim, VAD |
| [xrr_quest_reward_relay.md](designs/features/xrr_quest_reward_relay.md) | in-progress † | Quest rewards run the installed effects: relay calls for per-player rolls, frar's price range, party items gathered to the host before completion, multifetch payout |
| [xrr_rescue_animation.md](designs/features/xrr_rescue_animation.md) | implemented | Rescuer's dinamit gesture during the wounded-rescue hold, reusing PEER_ANIM |
| [xrr_rescue_options.md](designs/features/xrr_rescue_options.md) | implemented | Session rules to switch off the wounded state or the rescue medkit, plus a Lua seam applying an item section's effects |
| [xrr_squad_registry_sync.md](designs/features/xrr_squad_registry_sync.md) ⚠ | implemented | Host-authoritative squad registry so peers see all squad PDA marks |
| [xrr_task_replication_guards.md](designs/features/xrr_task_replication_guards.md) ⚠ | implemented † | Peer task replication guards after PAW waypoint CTD: host-resolved task text, local-task opt-out |
| [xrr_thrown_bolt_pickup.md](designs/features/xrr_thrown_bolt_pickup.md) | implemented † | Thrown-bolt pickup for peers under limited bolts, dropping the LINK round trip |
| [xrr_vehicle_passengers.md](designs/features/xrr_vehicle_passengers.md) | implemented † | Passenger seats in cars: an engine passenger mode, per-seat co-op sync, seat kept in the save sidecar |
| [xrr_vehicle_sync.md](designs/features/xrr_vehicle_sync.md) | implemented † | Co-op cars: seating, driving replay, damage, destruction, the car gun and level changes (PR 93) |
| [xrr_wounded_rescue.md](designs/features/xrr_wounded_rescue.md) | implemented | Wounded and rescue-teammate co-op state with crawl clips and hold-to-rescue |

## designs/ids/

| Doc | Status | What it is |
|---|---|---|
| [xrr_lease_survives_host_reload.md](designs/ids/xrr_lease_survives_host_reload.md) | implemented † | Peer id leases must survive the host world reload so ids do not collide |
| [xrr_mirror_register_before_online.md](designs/ids/xrr_mirror_register_before_online.md) | implemented † | Register a mirror's CSE at dispatch and online it later, so join inventory sets and item facts land in stream order (#89) |
| [xrr_mirror_spawn_cse_blob.md](designs/ids/xrr_mirror_spawn_cse_blob.md) | proposed | Build peer mirrors from the host CSE Spawn_Write blob instead of a hand-rolled 22-field record |
| [xrr_shared_id_space.md](designs/ids/xrr_shared_id_space.md) | implemented | Peer adopts host alife ids: leased id pool, kill the id-matching layer and mirror_map |
| [xrr_static_id_table.md](designs/ids/xrr_static_id_table.md) | superseded | The host decided which statics the peer builds and at which ids (spawn_id→id table). The peer now builds from the host's rows ([guides/world_sync_objects.md](guides/world_sync_objects.md)), and the table is deleted; the `spawn_supplies` guards remain |
| [xrr_stable_peer_item_ids.md](designs/ids/xrr_stable_peer_item_ids.md) | implemented | Peer-held items keep their ids across rejoin, save load and transition |
| [xrr_track_b_possession.md](designs/ids/xrr_track_b_possession.md) ⚠ | implemented | Wave 2 staged plan: items become one host-id entity, possession changes are parent transfers |
| [xrr_wave5_creature_adoption.md](designs/ids/xrr_wave5_creature_adoption.md) ⚠ | implemented | Wave 5: creature and avatar mirrors adopt host ids, sync-uid removed |

## designs/peer-authority/

| Doc | Status | What it is |
|---|---|---|
| [xrr_anim_prop_items.md](designs/peer-authority/xrr_anim_prop_items.md) | implemented | Animation props as ordinary items: replace the anim_item guard with cform + transient rules, attach state as an item field, avatar torch as its real item |
| [xrr_container_item_mutate_forward.md](designs/peer-authority/xrr_container_item_mutate_forward.md) | implemented † | Peer writes to container-held items reach the host; workshop gate window re-anchored |
| [xrr_corpse_open_signal.md](designs/peer-authority/xrr_corpse_open_signal.md) ⚠ | implemented | Return corpse loot generation to first-open so mod hooks (Haruka scavenging) fire |
| [xrr_item_mdata.md](designs/peer-authority/xrr_item_mdata.md) | implemented † | Per-item mod state rides declared top-level m_data keys on the se_object carrier |
| [xrr_live_npc_item_facts.md](designs/peer-authority/xrr_live_npc_item_facts.md) | implemented | Live-NPC inventories ride the item-fact channel instead of snapshots |
| [xrr_modular_scope_index.md](designs/peer-authority/xrr_modular_scope_index.md) | implemented † | Carry a modular weapon's m_cur_scope on the server object and wire, plus peer addon-detach routing |
| [xrr_parts_ownership.md](designs/peer-authority/xrr_parts_ownership.md) | implemented † | Per-item parts (item_parts) evaluation follows ownership to stop peer CTD and double-mint |
| [xrr_peer_container_content_authority.md](designs/peer-authority/xrr_peer_container_content_authority.md) | implemented | Seed every container's contents to peers at join and keep them across the a-life offline cycle |
| [xrr_peer_hit_callback_seam.md](designs/peer-authority/xrr_peer_hit_callback_seam.md) | implemented | Raise the victim's hit callback on a peer's shot via a host echo (PEER_NPC_HIT_ECHO) |
| [xrr_peer_hit_scale.md](designs/peer-authority/xrr_peer_hit_scale.md) | implemented † | Land a peer's own hit perks on the host: damage factors on PEER_NPC_HIT, death loot/explosions and bleed as use-intent verbs |
| [xrr_peer_item_fact_authority.md](designs/peer-authority/xrr_peer_item_fact_authority.md) | implemented | Make the peer follow every host item fact (remove, move, corpse online) so ids are perfect |
| [xrr_peer_item_take_seam.md](designs/peer-authority/xrr_peer_item_take_seam.md) | implemented † | Fire the host's actor_on_item_take for a peer's ground pickup (issue 64) |
| [xrr_peer_mdata_sweep.md](designs/peer-authority/xrr_peer_mdata_sweep.md) | implemented | Persist a peer's m_data as per-key deltas swept every 5 s instead of key rotation |
| [xrr_peer_monster_use_seam.md](designs/peer-authority/xrr_peer_monster_use_seam.md) ⚠ | implemented | Let a peer trigger a live monster's use callback (the rat kick) through PEER_NPC_USE |
| [xrr_peer_nearby_stash_reads.md](designs/peer-authority/xrr_peer_nearby_stash_reads.md) | implemented | Mirror the host's world stash registry (WORLD_MDATA) so a peer can read nearby stashes |
| [xrr_peer_use_intent_seam.md](designs/peer-authority/xrr_peer_use_intent_seam.md) | implemented | A generic peer-to-host WORLD_USE_INTENT envelope with dynamically registered string-named verbs |
| [xrr_peer_workshop_release_forwarding.md](designs/peer-authority/xrr_peer_workshop_release_forwarding.md) | implemented | Peer workshop runs the mod chain with scoped release forwarding so crafting consumes items |
| [xrr_wave6_reparent_verb.md](designs/peer-authority/xrr_wave6_reparent_verb.md) ⚠ | implemented | Wave 6: item re-parent verb, channel collapse to intents, and host routing |

## designs/session/

| Doc | Status | What it is |
|---|---|---|
| [locale_sync_deferred.md](designs/session/locale_sync_deferred.md) | reference | What a mixed-locale peer still sees differently and designs to close each gap if it ever matters |
| [peer_rep_rank_persistence.md](designs/session/peer_rep_rank_persistence.md) | implemented | Authority model and fixes for a peer's reputation, rank and goodwill persistence |
| [xrr_actor_pstor_ownership.md](designs/session/xrr_actor_pstor_ownership.md) | implemented | Host essentials pstor goes down, the peer's own pstor and m_data persist through PeerDb |
| [xrr_actor_state_before_first_update.md](designs/session/xrr_actor_state_before_first_update.md) | implemented | Join-time actor state (pstor, info portions) lands before the peer's first update via SNAPSHOT_END |
| [xrr_coop_save_gate.md](designs/session/xrr_coop_save_gate.md) | implemented | Make peer saves honour the host campfire/save gate and fix the YACS peer crash |
| [xrr_dbg_pstor_patch.diff](designs/session/xrr_dbg_pstor_patch.diff) | reference | Appliable patch restoring the stage 0 actor-pstor measurement script |
| [xrr_host_authored_settings.md](designs/session/xrr_host_authored_settings.md) | implemented | Umbrella for host-authored MCM settings: settings migration, menu patching, host overlay |
| [xrr_join_notify_and_ready_barrier.md](designs/session/xrr_join_notify_and_ready_barrier.md) | implemented | Staged join notifications plus a transition/save-load readiness barrier |
| [xrr_load_hold_shroud.md](designs/session/xrr_load_hold_shroud.md) ⚠ | implemented † | Seal the peer player (input, god, level requests) during the false load-screen hold |
| [xrr_main_menu_patch_not_replace.md](designs/session/xrr_main_menu_patch_not_replace.md) | implemented | Replace whole-file main-menu overrides with dxml injection, class patches and a C++ menu pump |
| [xrr_mcm_host_authority.md](designs/session/xrr_mcm_host_authority.md) ⚠ | implemented | Host authors peer MCM values through a store-instance overlay and a MCM_AUTHORITY message |
| [xrr_settings_migration_from_mcm.md](designs/session/xrr_settings_migration_from_mcm.md) | implemented † | Move xrRazom options from MCM to engine console variables and an Options page |

## designs/world/

| Doc | Status | What it is |
|---|---|---|
| [xrr_dao_coop_support.md](designs/world/xrr_dao_coop_support.md) | implemented | Co-op support for Dynamic Anomalies Overhaul: release guard, take callback, host-only lifecycle |
| [xrr_dyn_anomaly_seed_migration.md](designs/world/xrr_dyn_anomaly_seed_migration.md) | implemented | Dynamic anomalies become world-seed cargo, then host-authoritative ZONE_STATE channel |
| [xrr_squad_rows.md](designs/world/xrr_squad_rows.md) | implemented † | Squads ride host rows as real records on the peer, so `get_object_squad(mirror)` works; scope A (squads with held members) is built and untested in-game, B (every squad) is an extension |
| [xrr_host_authoritative_restrictors.md](designs/world/xrr_host_authoritative_restrictors.md) | implemented | Restrictor logic runs host-authoritatively so a peer cannot burn spawn triggers |
| [xrr_living_fire_fixes.md](designs/world/xrr_living_fire_fixes.md) | proposed | New Tasks' Living Fire: peer-shot crash patch, plus four gaps — info under the identity swap, peer hits on invulnerable stalkers, non-saved runtime zones, runtime explosives |
| [xrr_peer_emission_schedule_mirror.md](designs/world/xrr_peer_emission_schedule_mirror.md) | implemented | Replicate the host's pre-blowout emission schedule so peers hear the crow countdown |
| [xrr_runtime_world_seed.md](designs/world/xrr_runtime_world_seed.md) | implemented | Runtime world seed voice plus se_object rider for script-created world fixtures |
| [xrr_se_object_mutation.md](designs/world/xrr_se_object_mutation.md) | implemented | Runtime se_object mutation voice: host broadcasts se_save_var changes to peers |
| [xrr_seed_transition_skip.md](designs/world/xrr_seed_transition_skip.md) | implemented | Skip the world-seed re-send on cross-level transitions, send only on fresh world builds |
| [xrr_static_world_seed.md](designs/world/xrr_static_world_seed.md) | implemented | Host-authoritative JOIN_WORLD_SEED replicating script-created static fixtures to peers |

## audits/

| Doc | Status | What it is |
|---|---|---|
| [anomaly_modding_book_notes.md](audits/anomaly_modding_book_notes.md) ⚠ | reference † | Study notes on the community Anomaly modding book, cross-checked against engine source and our tree |
| [deferred_state_timer_audit_2026-08-29.md](audits/deferred_state_timer_audit_2026-08-29.md) ⚠ | in-progress | Audit of wall-clock deadlines that drop wire state in deferred queues, with fixes for the worst ones |
| [gamma_session_triage_2026-10-04.md](audits/gamma_session_triage_2026-10-04.md) | reference | Two-run GAMMA session triage: peer drop-callback export, role flip on session loss, join item-move drops, emission statics, settlement vs PeerDb reload |
| [gamma_session_triage_2026-10-13.md](audits/gamma_session_triage_2026-10-13.md) | in-progress | GAMMA session (host + pes, 17 joins): peer -dbg info leak, Haruka scavenging rolled with the host's skill, PeerDb drift, duplicate NPC snapshots on save-load joins; per-commit in-game verdicts |
| [item_fact_authority_triage_2026-09-14.md](audits/item_fact_authority_triage_2026-09-14.md) | reference | Triage of a tester session where a looted item showed a placeholder icon: a death-strip race |
| [modded_exes_gamedata_audit.md](audits/modded_exes_gamedata_audit.md) ⚠ | reference | Audit of the modded-exes gamedata bundle: hidden dependencies and unused tools |
| [peer_local_minting_audit_2026-09-13.md](audits/peer_local_minting_audit_2026-09-13.md) | reference | Inventory of every place a peer creates an entity without a host-issued identity |
| [peer_squad_identity_analysis_2026-10-12.md](audits/peer_squad_identity_analysis_2026-10-12.md) | reference | Whether peers should carry real squad CSEs: tiers, what each enables, engine and mod risks; verdict not now |
| [shipped_host_save_considerations_2026-10-17.md](audits/shipped_host_save_considerations_2026-10-17.md) | reference | What loading the host's save on the peer would retire and cost; why it looks like brute force; directions to weigh instead |
| [single_game_type_guard_audit_2026-10-12.md](audits/single_game_type_guard_audit_2026-10-12.md) | reference | Every IsGameTypeSingle / eGameIDSingle site classified: why the game type stays "single" and which MP branches xrRazom already reimplements |
| [upstream_contribution_candidates_2026-10-12.md](audits/upstream_contribution_candidates_2026-10-12.md) | reference | Our engine edits that fix vanilla and upstream still lacks, ranked; plus ungated edits that change single-player |
| [upstream_delta_2026-08-27.md](audits/upstream_delta_2026-08-27.md) | superseded | Verdict on which upstream modded-exes fixes to cherry-pick; policy replaced by full merges ([mt/upstream/00_plan.md](mt/upstream/00_plan.md)), analysis still used as its watch list |
| [vanilla_substitution_audit_2026-09-05.md](audits/vanilla_substitution_audit_2026-09-05.md) | reference | Audit of places xrRazom replaces a vanilla function with its own answer |
| [xrr_actor_pstor_stage0_results.md](audits/xrr_actor_pstor_stage0_results.md) | reference | Stage 0 measurement results for actor pstor/m_data sizes and save_state cost |
| [xrr_isstalker_avatar_sweep.md](audits/xrr_isstalker_avatar_sweep.md) | reference | Per-site audit of IsStalker calls that misclassify the peer avatar clsid |
| [xrr_live_session_385427c39.md](audits/xrr_live_session_385427c39.md) | reference | Findings from the first live session after the shared-id refactor, with fixes and retests |
| [xrr_manager_state_of_the_code.md](audits/xrr_manager_state_of_the_code.md) | reference | Analysis of XrrNetManager flaws F1-F15 and the shape of its responsibilities |
| [xrr_pr26_review_findings.md](audits/xrr_pr26_review_findings.md) | reference | Code-review findings for PR 26 (avatar netcode: CrPr blend, loss armor, net-sim command) |
| [xrr_step2_decoupling_datapack.md](audits/xrr_step2_decoupling_datapack.md) | reference | Raw census data behind the XrrNetManager decoupling design (members, clusters, Lua binds) |
| [xrr_world_items_analysis_2026-09-14.md](audits/xrr_world_items_analysis_2026-09-14.md) ⚠ | implemented | Structural analysis of the old xrr_world_items file and the plan to split it |

## journeys/

| Doc | Status | What it is |
|---|---|---|
| [monster_locomotion_journey.md](journeys/monster_locomotion_journey.md) | reference | Post-mortem of iterating monster animation sync on mirror NPCs, stream inputs not outputs |
| [physics_push_sync_journey.md](journeys/physics_push_sync_journey.md) ⚠ | reference | Post-mortem of iterating co-op physics prop push sync and the ODE asymmetry |
| [xrr_mirror_story_identity.md](journeys/xrr_mirror_story_identity.md) | reference | Why a peer mirror lost its story id: the task shadow NPC claimed it first, and the fix |
| [xrr_se_mutation_analog_drift.md](journeys/xrr_se_mutation_analog_drift.md) | reference | Triage of se_object mutation flooding from drifting lamp fuel, fixed by a shape-crc gate |
| [xrr_sequencer_input_receiver_lifetime.md](journeys/xrr_sequencer_input_receiver_lifetime.md) | reference | Root cause of CUISequencer dangling input receiver crash after level change, and its fix |
| [xrr_wounded_rescue_impl_results.md](journeys/xrr_wounded_rescue_impl_results.md) | reference | End-of-day implementation results and polish backlog for the wounded/rescue feature |

## handoffs/

| Doc | Status | What it is |
|---|---|---|
| [xrr_issue62_wire_shapes_handoff.md](handoffs/xrr_issue62_wire_shapes_handoff.md) | reference | Handoff for the issue-62 wire-shape audit: one struct per recurring request form |
| [xrr_step2_decoupling_grounding_task.md](handoffs/xrr_step2_decoupling_grounding_task.md) | reference | Task spec for the multi-agent grounding pass on XrrNetManager decoupling |

## engine/

| Doc | Status | What it is |
|---|---|---|
| [actor-avatar-npc.md](engine/actor-avatar-npc.md) | reference | The actor's movement, condition and health writes, the peer avatar and how vanilla code and Lua see it, hits and before-hit callbacks, what a mirror NPC still runs, monster abilities on mirrors, NPC refresh and interpolation |
| [alife-objects-ids.md](engine/alife-objects-ids.md) | reference | Ids, create/spawn/register, ownership events, release, online/offline, teardown, saving, items and id-keyed queues — vanilla engine and xrRazom |
| [lua-script-env.md](engine/lua-script-env.md) | reference | The Lua VM's lifetime, modules and globals, load-time rewrites, luabind binding rules, callbacks, monkey-patch capture timing, lifecycle points seen from Lua, formatting and ini traps |
| [networking.md](engine/networking.md) | reference | Network threads, the inbound queue and dispatch pumps, sending and reach, keeping the world clock in step, the host's NPC stream rates, wire and container traps |
| [threads-timing.md](engine/threads-timing.md) | reference | The MT frame and what runs on which thread, Lua and physics on workers, frame time during a join, merging the MT upstream |

## guides/

| Doc | Status | What it is |
|---|---|---|
| [attachment_tuner.md](guides/attachment_tuner.md) | reference | How to use the in-game console tool that live-tunes attachment, prop and weapon offsets |
| [hosting_guide.md](guides/hosting_guide.md) ⚠ | in-progress | Player guide to hosting and joining a co-op session and the host settings |
| [lua_api.md](guides/lua_api.md) | reference | Reference for every Lua-callable accessor and function xrRazom exports |
| [modding_guide.md](guides/modding_guide.md) | reference | Guide for mod authors on making their Anomaly mod work in xrRazom co-op |
| [money_icons.md](guides/money_icons.md) | reference | How money items show as hryvnia icons and how to regenerate the atlas |
| [world_sync_overview.md](guides/world_sync_overview.md) | reference | How the host's world reaches a peer: the model (the peer holds the host's registry), shared rules, the join end to end, message map; links into the two guides below |
| [world_sync_objects.md](guides/world_sync_objects.md) | reference | Non-creatures: the cut, the peer build, creation rows, releases, the id claim, item facts, boxes and traders, helis, stashes, debris, known gaps |
| [world_sync_creatures.md](guides/world_sync_creatures.md) | reference | Creatures: online/offline edges as rows, peer create and refresh, the online drain, passivity gates, MirrorRegistry, records, squads, known gaps |
| [xrr_sync_reference.md](guides/xrr_sync_reference.md) | reference | Wire tables and layouts moved out of header comments: transfers, release-gate ownership, item intents |

## mt/

| Doc | Status | What it is |
|---|---|---|
| [00_overview.md](mt/00_overview.md) | superseded | Original roadmap of staged serial-wins then threading work for NPC-heavy performance |
| [100_peer_bubble_starvation_diagnosis.md](mt/100_peer_bubble_starvation_diagnosis.md) | reference | Long diagnosis of peer-far NPC dullness, from scheduler theories to the bones-thread root cause |
| [101_peer_think_rate_bug_handoff.md](mt/101_peer_think_rate_bug_handoff.md) | reference | Prompt to analyze crowdbg think-vs-calc log for the peer think-rate bubble bug |
| [102_host_saveload_crash_lua_diagnosis.md](mt/102_host_saveload_crash_lua_diagnosis.md) | reference | Crash forensics and fix for host save-load CTD caused by LSVM lua_State race in renderer |
| [103_dirty_merge_sweep.md](mt/103_dirty_merge_sweep.md) | reference | Sweep of upstream-MT code silently lost across the M2 merge; no further losses found |
| [103_dirty_merge_sweep_prompt.md](mt/103_dirty_merge_sweep_prompt.md) | reference † | Prompt for a read-only agent sweep hunting silent upstream-MT regressions after the merge |
| [104_actor_anchor_inventory.md](mt/104_actor_anchor_inventory.md) | reference † | Inventory of every actor/camera-anchored behavior site, as backlog for peer parity |
| [105_gamma_regression_audit_handoff.md](mt/105_gamma_regression_audit_handoff.md) | reference | Prompt to audit and restore upstream fidelity between modded-exes and develop-gamma |
| [106_gamma_fidelity_certification.md](mt/106_gamma_fidelity_certification.md) | reference | Certification that engine deviations from upstream MT are only xrRazom additions |
| [107_upstream_mt_delta_ai_investigation_handoff.md](mt/107_upstream_mt_delta_ai_investigation_handoff.md) | reference | Prompt to find which upstream MT change causes peer-far NPC dullness |
| [108_upstream_mt_ai_race_candidate_report.md](mt/108_upstream_mt_ai_race_candidate_report.md) | reference | Candidate report ending in CalculateBonesThread host-camera-only root cause and its fix |
| [109_bones_peer_bubble_refinement_handoff.md](mt/109_bones_peer_bubble_refinement_handoff.md) | reference | Prompt to review and refine the peer-anchored bones bubble fix shape |
| [10_stage0_profiling_baseline.md](mt/10_stage0_profiling_baseline.md) | superseded | Stage 0 plan for Optick profiling baseline and NPC-heavy measurement scenario |
| [20_stage1_serial_wins.md](mt/20_stage1_serial_wins.md) | superseded † | Stage 1 plan to cut serial Lua/AI cost via caches and C++ promotion |
| [30_stage2_mt_prerequisites.md](mt/30_stage2_mt_prerequisites.md) | superseded | Stage 2 plan for thread-safety prerequisites (shared_str, BoxQuery lock, cvar gating) |
| [40_stage3_render_side_mt.md](mt/40_stage3_render_side_mt.md) | superseded | Stage 3 plan for selectively porting upstream render-side MT pieces |
| [50_stage4_parallel_perception.md](mt/50_stage4_parallel_perception.md) | superseded | Optional Stage 4 plan for parallel Feel/Vision perception on worker threads |
| [60_stage5_parallel_pathfinding.md](mt/60_stage5_parallel_pathfinding.md) | proposed | Optional Stage 5 plan for per-thread graph engines to parallelize A* pathfinding |
| [70_stage6_lua_wall.md](mt/70_stage6_lua_wall.md) | abandoned | Standing NON-GOAL record on true multicore Lua VM with reopen criteria |
| [80_upstream_mt_architecture_review.md](mt/80_upstream_mt_architecture_review.md) | reference | Code-level architecture review of the upstream MT branch frame model and fragility |
| [90_gamma_mt_merge_strategy.md](mt/90_gamma_mt_merge_strategy.md) | implemented | Strategy for merging wpo catch-up then wpo-mt delta into our fork |
| [91_gamma_mt_merge_prompts.md](mt/91_gamma_mt_merge_prompts.md) | reference † | Staged Claude Code prompts for executing the M1/M2 merge one session at a time |
| [92_merge_conflict_map.md](mt/92_merge_conflict_map.md) | reference | Hunk-level conflict map measured with merge-tree for M1 and M2 |
| [93_mt_merged_core_changes.md](mt/93_mt_merged_core_changes.md) | reference | Post-merge inventory of what changed in core engine mechanics from MT |
| [94_mt_coop_attention_items.md](mt/94_mt_coop_attention_items.md) | reference | Ranked co-op impact items from the MT merge, incl. decision to run MT defaults |
| [95_worker_side_hook_audit.md](mt/95_worker_side_hook_audit.md) | reference | Audit of which xrRazom code runs on worker threads and where races exist |
| [96_join_levelload_vs_mt_loader.md](mt/96_join_levelload_vs_mt_loader.md) | reference | Trace of join and level-change flows against the MT async level loader |
| [97_scheduler_cadence_rebaseline.md](mt/97_scheduler_cadence_rebaseline.md) | reference | Post-MT scheduler cadence model and re-baseline measurement plan |
| [98_runtime_cvar_divergence.md](mt/98_runtime_cvar_divergence.md) | reference † | Classification of runtime cvars the HELLO fingerprint does not cover, for co-op |
| [99_potential_backlog.md](mt/99_potential_backlog.md) | proposed † | Uncommitted backlog of fixes and guards from the post-merge audits |
| [upstream/00_plan.md](mt/upstream/00_plan.md) | implemented | Merge upstream MT releases 2026.7.6 → 2026.9.12 in documented batches; develop-mt fast-forwarded to the tested tip 2026-09-30 |
| [upstream/01_2026.7.6.md](mt/upstream/01_2026.7.6.md) | reference | Batch B1: what upstream 2026.7.6 brought, overlap checks, defects noted |
| [upstream/02_2026.7.13.md](mt/upstream/02_2026.7.13.md) | reference † | Batch B2: 2026.7.13, pseudogiant stomp-dodge conflict, car rework notes |
| [upstream/03_2026.7.22.md](mt/upstream/03_2026.7.22.md) | reference | Batch B3: 2026.7.22, FS_Path publish-then-leak conflict, loading callback, reload callbacks |
| [upstream/04_2026.7.31.md](mt/upstream/04_2026.7.31.md) | reference | Batch B4: 2026.7.31, dynamic PDA tabs, upgrade-driven scopes, texture reload defects |
| [upstream/05_2026.8.9.md](mt/upstream/05_2026.8.9.md) | reference | Batch B5: 2026.8.9, move_to_slot activation byte, AI binds, Lua mouse hooks |
| [upstream/06_2026.8.16-8.17.md](mt/upstream/06_2026.8.16-8.17.md) | reference | Batch B6: 2026.8.16 + 8.17, actor visibility move, dxml/font/frameline UI, enemy-manager and actor.cpp-include fixes |
| [upstream/07_2026.9.12.md](mt/upstream/07_2026.9.12.md) | reference | Batch B7: 2026.9.12, sound hooks, destroy queue under the before-render lock, jit.profile, stagger helper |
| [upstream/08_2026.10.11.md](mt/upstream/08_2026.10.11.md) | implemented † | Batch 2026.10.11: merged 91ae14ff9, develop-mt fast-forwarded; create_on_level gate, spawn-overlay fingerprint, axr_main ordering, SSRS mirror guard |
| [upstream/known_defects.md](mt/upstream/known_defects.md) | reference | Upstream + xrRazom defects found across the 7.6 → 10.11 merges, re-verified at the 9.12 tip and updated for 10.11, plus the first updated-GAMMA session: 38 hold, 12 fixed, 7 withdrawn |
| [luajit_blocker_solutions.md](mt/luajit_blocker_solutions.md) | reference | Study of options for the single-LuaJIT-state blocker to multicore AI, ranked by feasibility |

## perf/

| Doc | Status | What it is |
|---|---|---|
| [80_steady_state_host_cost.md](perf/80_steady_state_host_cost.md) | reference | Measured host frame cost with one peer on GAMMA and where the milliseconds went |
| [81_host_optimization_ladder.md](perf/81_host_optimization_ladder.md) | implemented | Ordered ladder of host optimizations W1-W9 built from the report 80 capture |
| [82_avatar_inventory_dematerialization.md](perf/82_avatar_inventory_dematerialization.md) | abandoned | Dependency map and candidate design for not materializing the avatar inventory |
| [83_complexity_audit.md](perf/83_complexity_audit.md) | reference | Code-only sweep for algorithmic-complexity hot spots across the xrRazom tree |
| [84_pr27_review_findings.md](perf/84_pr27_review_findings.md) | reference | PR 27 review findings with per-candidate verification verdicts |
| [85_pr27_review_round2.md](perf/85_pr27_review_round2.md) | reference | Second PR 27 review round with confirmed, latent and refuted findings |
| [86_optick_host_captures_2026-09-15.md](perf/86_optick_host_captures_2026-09-15.md) | reference | Optick captures comparing solo, peerless host and one-peer host frame costs |

## gamma/

| Doc | Status | What it is |
|---|---|---|
| [BLOCKER_PLAN.md](gamma/BLOCKER_PLAN.md) | implemented | Remediation plan for the MVP GAMMA blockers B0 to B4 (MO2 deploy, file shadows, peer release sweep) |
| [HOOK_SURFACE.md](gamma/HOOK_SURFACE.md) ⚠ | reference | Inventory of every vanilla hook xrRazom touches, ordered by GAMMA collision risk |
| [INVESTIGATION_GUIDE.md](gamma/INVESTIGATION_GUIDE.md) | reference | Method, verdict vocabulary and brief template for the broad GAMMA compat investigation |
| [INVESTIGATION_PROMPT.md](gamma/INVESTIGATION_PROMPT.md) | implemented | One-shot kickoff prompt for the broad GAMMA investigation session |
| [INVESTIGATION_RESULTS.md](gamma/INVESTIGATION_RESULTS.md) | superseded | Per-mod verdicts for 577 GAMMA mods from the first investigation pass |
| [PEER_PERSISTENCE.md](gamma/PEER_PERSISTENCE.md) ⚠ | reference | Survey of GAMMA mods whose saved state is per-player versus world |
| [SUPPORT_STATUS.md](gamma/SUPPORT_STATUS.md) | in-progress | Living per-mod GAMMA co-op support matrix with status and follow-up findings |
| [nito_pack_triage_2026-09-21.md](gamma/nito_pack_triage_2026-09-21.md) | implemented | Audit of a third-party 18-package GAMMA fixes collection: what to import or adapt |

## gamma/mods/

| Doc | Status | What it is |
|---|---|---|
| [dynamic_reload_speeds.md](gamma/mods/dynamic_reload_speeds.md) | reference | Investigation of Dynamic Reload Speeds mod: verdict no patch needed |
| [hideout_furniture.md](gamma/mods/hideout_furniture.md) | implemented | Root-cause inventory of Hideout Furniture and satellite mods crashing co-op |
| [mags_redux.md](gamma/mods/mags_redux.md) | implemented | Investigation of Anomaly Magazines Redux peer crash and the patch design |
| [perk_based_artefacts.md](gamma/mods/perk_based_artefacts.md) | reference | Investigation of Perk-Based Artefacts on GAMMA: Scar psy kill, host-only perks, the undeclined GBO path |
| [mags_reloaded.md](gamma/mods/mags_reloaded.md) | implemented | Investigation of GAMMA Mags Reloaded 1.05 as a fork of Mags Redux |

## release/

| Doc | Status | What it is |
|---|---|---|
| [release_notes_v1.3.html](release/v1.3/release_notes_v1.3.html) | reference | ModDB article version of the v1.3 release notes |
| [release_notes_v1.3.md](release/v1.3/release_notes_v1.3.md) | reference | Player-facing release notes for xrRazom v1.3 |
| [release_notes_v1.4.html](release/v1.4/release_notes_v1.4.html) | in-progress | ModDB article version of the v1.4 release notes |
| [release_notes_v1.4.md](release/v1.4/release_notes_v1.4.md) | in-progress | Player-facing release notes for the release after v1.3-mt-fixed (version number not yet set in the tree) |
| [xrr_fomod_package.md](release/xrr_fomod_package.md) | implemented † | FOMOD installer in the release zip: what MO2 does with it, the options layer in the archive, the wizard pages |

## archive/

| Doc | Status | What it is |
|---|---|---|
| [xrr_dyn_anomaly_ownership.md](archive/xrr_dyn_anomaly_ownership.md) | superseded | Design note asking whether the world seed should own dynamic anomalies |
| [xrr_nearest_player_actor_gates.md](archive/xrr_nearest_player_actor_gates.md) | superseded | Make xr_logic on_actor_dist gates use the nearest player instead of the db.actor singleton |
| [xrr_step2_netmanager_shrink.md](archive/xrr_step2_netmanager_shrink.md) | superseded | Narrow six-field shrink of XrrNetManager, later widened into the decoupling design |
| [xrr_step4_msg_table.md](archive/xrr_step4_msg_table.md) | superseded | Fixed-value message-slot table design, replaced by compiler-numbered rows and fingerprint |

## plans/

Holding area for docs still being written; file each into its folder once it settles.

| Doc | Status | What it is |
|---|---|---|
| [xrr_loot_gesture.md](plans/xrr_loot_gesture.md) | implemented | Phased kneeling loot/skin gesture, on the avatar and the looter's own body, from new OMF clips |

## archive/perf-legacy/

Early perf-probe history (batch state, instrumentation notes, probe prompts). Not reviewed.
