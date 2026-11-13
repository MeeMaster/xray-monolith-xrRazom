# docs/

Guides, engine reference, unbuilt designs and mod-support notes for xrRazom. Folders say what a document *is*; the status column below says where it stands. Every implemented design and audit was folded into a guide or engine doc and checked against the tree in the 2026-10 docs cleanup; `designs/` holds only work not yet built. **†** marks a status not confirmed in-game or not fully verified. **⚠** marks a doc whose content has drifted from the tree.

| Folder | What lives there |
|---|---|
| `designs/<area>/` | Designs not yet built (proposed or partly built), grouped by area: `architecture`, `features`, `ids`, `tooling`, `world` |
| `journeys/` | Post-mortem narratives of how a hard problem was worked out |
| `guides/` | How each co-op subsystem works (mechanism, decisions that stand, known gaps), plus hosting, modding and the Lua API |
| `plans/` | Cross-cutting worklists: the suspected code defects to revalidate |
| `engine/` | Engine and vanilla behaviour, with xrRazom's additions, by subject; every fact names the code it describes |
| `mt/` | The multithreading track: standing decisions and the upstream MT merge record; how the MT engine behaves is in `engine/` |
| `perf/` | Performance plans, audits and captures |
| `gamma/` | GAMMA mod-pack support: status matrix, hook surface, per-mod notes |
| `release/`, `moddb/` | Release notes (one `release/v<version>/` folder per release), release-packaging designs and the ModDB page sources |

Status: `proposed` (designed, not built), `in-progress` (partly built), `implemented` (in the tree), `superseded`, `abandoned`, `reference` (living or finished-record doc, no lifecycle).

When a doc's state changes, update its row here. The document's own header is not the source of truth.

## Open work

| Doc | Status | What it is |
|---|---|---|
| [designs/ids/xrr_deferred_queue_deadlines.md](designs/ids/xrr_deferred_queue_deadlines.md) | proposed | Wall-clock deadlines that still drop one-shot wire state in deferred queues (avatar materialize, grenade phase 2, PDA role, three parks to classify); the rule and the fixed queues: [engine/alife-objects-ids.md](engine/alife-objects-ids.md#deferred-and-id-keyed-queues) |
| [designs/architecture/xrr_network_architecture.md](designs/architecture/xrr_network_architecture.md) | proposed | The target model for the network and sync layer as one design: the declared envelope (F1), owner classes with engine gates by mutation kind, one dispatch context and one apply-scope shape (F2), one writer per kind, replacing snapshots, facts written to the record or waiting with its row, one reliable digest repaired by re-sending the snapshot domains (F3); how the other designs fit, the migration order with gates, rejected alternatives, Mermaid diagrams |
| [designs/architecture/xrr_declared_message_semantics.md](designs/architecture/xrr_declared_message_semantics.md) | proposed | The three design flaws behind most known gaps, the Stage 0 fixes and the envelope rules E1–E6 (table columns enforced by the dispatcher, a shared `RESULT` reply, lifetime-tagged facts); amended and placed by `xrr_network_architecture.md` |
| [designs/architecture/xrr_gns_lane_separation.md](designs/architecture/xrr_gns_lane_separation.md) | proposed | Split the single reliable FIFO into GNS lanes for QoS tiering, gated on a trigger condition |
| [designs/architecture/xrr_packed_reliable.md](designs/architecture/xrr_packed_reliable.md) | proposed | One `PACKED` wrapper LZO-compresses any reliable payload over 4 KB, unwrapped at enqueue; why encode/send stay on the caller's thread |
| [designs/architecture/xrr_script_fingerprint.md](designs/architecture/xrr_script_fingerprint.md) | proposed | Add a Lua script fingerprint to the join handshake beside config/spawn hashes |
| [designs/architecture/xrr_npc_stream_budget.md](designs/architecture/xrr_npc_stream_budget.md) | built, verified on base Anomaly † | Far mirrors step and snap: schedule NPC sends by lateness within a byte budget, crow to the 200 m send cone, and a lateness allowance on the mirror timeline (Option B decided; overturns a standing rule at Stage 3) |
| [designs/architecture/xrr_equip_sampling.md](designs/architecture/xrr_equip_sampling.md) | proposed | `PLAYER_EQUIPPED` sampled every frame through one allocation-free struct instead of a 250 ms poll; how vanilla MP carries gear; why dirty-flag hooks were rejected |
| [designs/features/party_hud_player_distinction_options.md](designs/features/party_hud_player_distinction_options.md) | proposed | Options for making party HUD player slots look distinct from NPC companion slots |
| [designs/features/xrr_proximity_voice_chat.md](designs/features/xrr_proximity_voice_chat.md) | proposed | Proximity voice chat: mic to Opus to GNS to positional OpenAL playback, mouth anim, VAD |
| [designs/features/xrr_map_navigation.md](designs/features/xrr_map_navigation.md) | partly implemented † | Fewer steps to a map arrow: follow existing map spots, debug teleport and Fair Fast Travel to a mark built; quick mark and mark list on hold |
| [designs/ids/xrr_item_rows.md](designs/ids/xrr_item_rows.md) | proposed | Where each item field lives in the engine's serializers; why `ITEM_STATE`'s field mask stays and `net_Import` is not used; the two record fields step D3 needs; PeerDb as the last hand-rolled whole-item format |
| [designs/tooling/xrr_test_suites.md](designs/tooling/xrr_test_suites.md) | in-progress (stages 1–3 built) | A whole scripted-test pass in one game launch: worlds behind an in-game save load, a failed test ending only itself, roles booting together; stage 4 (helper library) only if needed |
| [designs/world/xrr_host_authoritative_ph_logic.md](designs/world/xrr_host_authoritative_ph_logic.md) | proposed | Host-authoritative physics-object logic (ph_door / ph_idle / ph_button), the remainder of the restrictor work; Noah oscillator first |
| [designs/world/xrr_squad_rows.md](designs/world/xrr_squad_rows.md) | proposed | Squads as host rows, scope B: every squad in the cut, the record replaces the beacon; plus the companion items open after scope A (built: guides/world_sync_creatures.md#squads) |
| [gamma/SUPPORT_STATUS.md](gamma/SUPPORT_STATUS.md) | in-progress | Living per-mod GAMMA co-op support matrix with status and follow-up findings |
| [guides/hosting_guide.md](guides/hosting_guide.md) ⚠ | in-progress | Player guide to hosting and joining a co-op session and the host settings |
| [plans/code_issues_to_revalidate.md](plans/code_issues_to_revalidate.md) | in-progress | Suspected code defects from the docs cleanup, to revalidate and fix |
| [known-debt.md](known-debt.md) | reference | Structural debt in the C++ known and not fixed yet (deferred-queue clocks, join latches, two squad systems, two creation ledgers, oversized files, manager null checks, gesture table, mixed conventions), each with where it lives and the direction |

## designs/architecture/

| Doc | Status | What it is |
|---|---|---|
| [xrr_network_architecture.md](designs/architecture/xrr_network_architecture.md) | proposed | The target model for the network and sync layer: declared envelope (F1), owner classes with engine gates by kind, one dispatch context and one apply-scope shape (F2), one writer per kind, replacing snapshots, facts to the record or waiting with its row, one reliable digest repaired by the snapshot emitter (F3); the other designs as stages, migration order, rejected alternatives, diagrams |
| [xrr_declared_message_semantics.md](designs/architecture/xrr_declared_message_semantics.md) | proposed | The three design flaws behind most known gaps, the Stage 0 fixes and the envelope rules E1–E6; amended and placed by `xrr_network_architecture.md` |
| [xrr_gns_lane_separation.md](designs/architecture/xrr_gns_lane_separation.md) | proposed | Split the single reliable FIFO into GNS lanes for QoS tiering, gated on a trigger condition |
| [xrr_packed_reliable.md](designs/architecture/xrr_packed_reliable.md) | proposed | One `PACKED` wrapper LZO-compresses any reliable payload over 4 KB, unwrapped at enqueue; why encode/send stay on the caller's thread |
| [xrr_script_fingerprint.md](designs/architecture/xrr_script_fingerprint.md) | proposed | Add a Lua script fingerprint to the join handshake beside config/spawn hashes |
| [xrr_npc_stream_budget.md](designs/architecture/xrr_npc_stream_budget.md) | built, verified on base Anomaly † | Far mirrors step and snap: lateness-ordered, byte-budgeted NPC sends; the crow wedge to 200 m; a lateness allowance on the mirror timeline (Option B decided) |
| [xrr_equip_sampling.md](designs/architecture/xrr_equip_sampling.md) | proposed | `PLAYER_EQUIPPED` sampled every frame through one allocation-free struct instead of a 250 ms poll; why dirty-flag hooks were rejected |

## designs/features/

| Doc | Status | What it is |
|---|---|---|
| [party_hud_player_distinction_options.md](designs/features/party_hud_player_distinction_options.md) | proposed | Options for making party HUD player slots look distinct from NPC companion slots |
| [xrr_proximity_voice_chat.md](designs/features/xrr_proximity_voice_chat.md) | proposed | Proximity voice chat: mic to Opus to GNS to positional OpenAL playback, mouth anim, VAD |
| [xrr_map_navigation.md](designs/features/xrr_map_navigation.md) | partly implemented † | Fewer steps to a map arrow: follow existing spots, debug teleport, Fair Fast Travel to marks built; quick mark and mark list on hold |

## designs/ids/

| Doc | Status | What it is |
|---|---|---|
| [xrr_deferred_queue_deadlines.md](designs/ids/xrr_deferred_queue_deadlines.md) | proposed | Wall-clock deadlines that still drop one-shot wire state in deferred queues; the rule and the fixed queues are in [engine/alife-objects-ids.md](engine/alife-objects-ids.md#deferred-and-id-keyed-queues) |
| [xrr_item_rows.md](designs/ids/xrr_item_rows.md) | proposed | Engine item serializers field by field; why `ITEM_STATE`'s field mask stays; the two record fields step D3 needs; PeerDb as the last hand-rolled whole-item format |

## designs/tooling/

| Doc | Status | What it is |
|---|---|---|
| [xrr_test_suites.md](designs/tooling/xrr_test_suites.md) | in-progress (stages 1–3 built) | Many scripted tests per game launch: the 55 tests by slot, the runner (suite file, go/end barrier, `t.peers_done`, an abort ending only its test, `t.defer`, the cursor and `reloads` re-entry, `t.main` for engine calls, per-test clock), worlds behind an in-game save load with the peer following or rejoining, roles booting together, the test fixes, two merges and a split; a GAMMA pass from 48 launches to one |

## designs/world/

| Doc | Status | What it is |
|---|---|---|
| [xrr_squad_rows.md](designs/world/xrr_squad_rows.md) | proposed | Squads as host rows, scope B: every squad in the cut, the record replaces the beacon; plus the companion items open after scope A (built: guides/world_sync_creatures.md#squads) |
| [xrr_host_authoritative_ph_logic.md](designs/world/xrr_host_authoritative_ph_logic.md) | proposed | Host-authoritative physics-object logic (ph_door / ph_idle / ph_button), the remainder of the restrictor work; fix the Noah oscillator first. The built restrictor model: [guides/world_sync_objects.md](guides/world_sync_objects.md#restrictors-and-doors) |

## journeys/

| Doc | Status | What it is |
|---|---|---|
| [monster_locomotion_journey.md](journeys/monster_locomotion_journey.md) | reference | Post-mortem of iterating monster animation sync on mirror NPCs, stream inputs not outputs |
| [physics_push_sync_journey.md](journeys/physics_push_sync_journey.md) ⚠ | reference | Post-mortem of iterating co-op physics prop push sync and the ODE asymmetry |
| [xrr_mirror_story_identity.md](journeys/xrr_mirror_story_identity.md) | reference | Why a peer mirror lost its story id: the task shadow NPC claimed it first, and the fix |
| [xrr_se_mutation_analog_drift.md](journeys/xrr_se_mutation_analog_drift.md) | reference | Triage of se_object mutation flooding from drifting lamp fuel, fixed by a shape-crc gate |
| [xrr_sequencer_input_receiver_lifetime.md](journeys/xrr_sequencer_input_receiver_lifetime.md) | reference | Root cause of CUISequencer dangling input receiver crash after level change, and its fix |

## engine/

| Doc | Status | What it is |
|---|---|---|
| [actor-and-avatar.md](engine/actor-and-avatar.md) | reference | The actor's movement, condition and health writes, the peer avatar and how vanilla code and Lua see it (class tests, the before-hit identity swap), hits and before-hit callbacks |
| [mirror-npcs.md](engine/mirror-npcs.md) | reference | What a mirror NPC still runs, which predicate a site asks, monster abilities on mirrors, NPC refresh and interpolation, bones and perception on the host |
| [npcs-against-players.md](engine/npcs-against-players.md) | reference | How host NPCs choose and hold a player as enemy, what the avatar sees, the Lua enemy filter, aim and spread, the actor-only hit roll, GAMMA stealth visibility |
| [build-configs.md](engine/build-configs.md) | reference | Which build configurations evaluate VERIFY, what the shipping build does not check, how xrRazom's cross-module includes resolve, the vanilla 1.5.3 engine commit |
| [alife-objects-ids.md](engine/alife-objects-ids.md) | reference | Ids (generator reuse order, the lease), create/spawn/register, ownership events, release, online/offline, teardown, saving, items and deferred / id-keyed queues (the frame-deadline rule) — vanilla engine and xrRazom |
| [lua-script-env.md](engine/lua-script-env.md) | reference | The companion gamedata, the Lua VM's lifetime, modules and globals, load-time rewrites, luabind binding rules, callbacks and functors, monkey-patch capture timing, lifecycle points seen from Lua, vanilla script state traps (the xr_logic "nil" save poison), formatting traps |
| [networking.md](engine/networking.md) | reference | Network threads, the inbound queue and dispatch pumps, sending and reach, keeping the world clock in step, forced vs deferred weather, the host's NPC stream rates, why the game type stays single, wire and container traps |
| [rendering.md](engine/rendering.md) | reference | Objects spawned during load that are never drawn, outfit visuals and attachments, bone callbacks lost on a visual change, the first-person camera and HUD |
| [animation.md](engine/animation.md) | reference | The actor's torso hold clips, full-body gestures, HUD hand animations |
| [physics.md](engine/physics.md) | reference | Dead-body collision, ragdoll playback, grabs, corpse weapon geoms, throws, the live creature's capsule, collision damage |
| [profiling.md](engine/profiling.md) | reference | The rs_stats frame profiler and why its timers read 0, Optick threads in ProfiledDX11 |
| [upstream-divergence.md](engine/upstream-divergence.md) | reference | Every ungated engine change from upstream MT `871e24912`: formats, features, co-op runtime that also runs in solo, fixes, the owed gates and restores (L1–L10), and the open decisions; the upstream-merge checklist |
| [threads-timing.md](engine/threads-timing.md) | reference | The MT frame and what runs on which thread, the scheduler's queues, Lua and physics on workers, the xrRazom worker-side hook table and rules, threading console variables and cross-machine divergence, the level loader and load-screen hold, frame time during a join, merging the MT upstream |
| [ui.md](engine/ui.md) | reference | Script-window callbacks and keyboard capture, the Lua inventory and trade windows, the main-menu patch, map spots, fonts and HUD text |
| [config-loading.md](engine/config-loading.md) | reference | dxml dispatch and XML file names, string tables, ltx and DLTX loading, system ini reloads |
| [options-store.md](engine/options-store.md) | reference | The options store and console variables |
| [vanilla-game-logic.md](engine/vanilla-game-logic.md) | reference | Info portions and their two-way replication, the encyclopedia unlock funnel, condlists, the attitude formula, goodwill reward side effects, the reset_all_relations bug, level-transition seams, time events, the input lock, level sizes |

## guides/

| Doc | Status | What it is |
|---|---|---|
| [attachment_tuner.md](guides/attachment_tuner.md) | reference | How to use the in-game console tool that live-tunes attachment, prop and weapon offsets |
| [code_architecture.md](guides/code_architecture.md) | reference | How xrRazom's own C++ is cut: the engine boundary, what XrrNetManager still is (composition root, session sequencer, routing primitives) and what moved off it (XrrLink, XrrHostTransition, XrrWorldEntry, domain modules), writers beside readers, the inbound dispatch chain, message-table mechanics, the broadcast guards, the item and container module map, decisions and known gaps |
| [coop_ui.md](guides/coop_ui.md) | reference | What players see of each other: the party panel, map arrows and palette colours, engine point spots and sticky arrows, map marks, ping tags, party focus, PAW switched off in co-op, squad and stash mark traps, connection health, message boxes, locked option panels, text rebuilt in the reader's language, known gaps |
| [hosting_guide.md](guides/hosting_guide.md) ⚠ | in-progress | Player guide to hosting and joining a co-op session and the host settings |
| [item_sync.md](guides/item_sync.md) | reference | Items players hold, move and loot: one host id per item, the peer's lease and the gear-id seams, possession on the host (the transfer, the avatar's real inventory, death settlement), XrrItemSnapshot and bake-then-apply, which items ride the channels, ammo, scopes and the attached flag, Lua item data and parts, the peer's own inventory, intents (routing, takes, drops, gifts, money, container writes, applying host moves), bolts, stash reads, corpse and mutant loot, traders, a dead player's body, decisions and known gaps |
| [lua_api.md](guides/lua_api.md) | reference | Reference for every Lua-callable accessor, global, engine-class addition and script callback xrRazom exports, with each one's gates and limits; changes since 1.3 and since 1.4 |
| [modding_guide.md](guides/modding_guide.md) | reference | Guide for mod authors on making their Anomaly mod work in xrRazom co-op: which machine runs what, peer-aware patching, saving per-player / world / per-item data, use-intent and script events (with their contract and decisions), smaller tools, plain-Anomaly scripting traps, testing |
| [money_icons.md](guides/money_icons.md) | reference | How money items show as hryvnia icons and how to regenerate the atlas |
| [npc_mirror_sync.md](guides/npc_mirror_sync.md) | reference | Mirror NPCs once they exist: the per-peer NPC stream and view LOD, the sim bubble and scope tier, fire and reload replay, hits both ways (the peer's relayed hit and the host's echo, the host's hits on a peer, GAMMA before-hit consumers), player-owned hit perks (the hit-scale trailer, haru skills, PBA death perks), monster abilities, telekinesis, helis, meet/talk/wounded dialog, co-op companions (shared roster, orders, leader, inventory), teardown, decisions and known gaps |
| [peer_world_actions.md](guides/peer_world_actions.md) | reference | How a peer changes the shared world: use-intent verbs and the verb list, Hideout Furniture (place, pick up, lamps, linked stashes, showcases), placed stashes and backpack deploys, glowsticks, beds, mines, using a live monster (PEER_NPC_USE), the host-owned world clock, the RF receiver, decisions and known gaps |
| [player_sync.md](guides/player_sync.md) | reference | How another player's `CXrrPeerAvatar` is fed: the registry, the channels, join seeding, applying state (movement, flags and stance, equipment, weapons, gestures, the outfit change, phased gestures and the loot kneel), the "a CActor is not the player" guard idioms and literal player ids, the PeerDb record (health and vitals, rank, reputation, money, the PDA ranking, statistics), faction, goodwill and disguise, wounded and rescue (arming, entry, exit, rescue, the first-person view, the session rules), standing decisions, known gaps |
| [quest_task_sync.md](guides/quest_task_sync.md) | reference | Quests and tasks in co-op: the host-owned journal, offer → accept → completion, what a peer never runs, task text, the task pstor rider and multifetch lists, targets and shadows, local tasks, the silent restore, team progress, rewards (relayed calls, fetch pay, party gather), dialog actions the host runs (DRX), info portions, PDA news (share by origin), achievements, the Bar arena, decisions, known gaps |
| [session_lifecycle.md](guides/session_lifecycle.md) | reference | A session from the main menu to quit: the connect UI, the HELLO checks and the nickname identity, join and character select, the boot hold and the load-screen hold, join notices, the `LOAD_LEVEL` branches, the loading-peer barrier and the host's save load, saves and the PeerDb sidecar, host-authored settings (console variables, the MCM/options overlay, the read-only lock, difficulty, the clock), actor pstor and the m_data sweep, decisions, known gaps |
| [vehicle_sync.md](guides/vehicle_sync.md) | reference | Cars, passengers and car guns: seating and the host echo, the driver's machine simulates and the rest replay (the motion stream and its shared gate), damage levels and the explode edge, the 10 Hz gun stream, join, level-change carry, the seat sidecar, teardown, known gaps |
| [world_sync_overview.md](guides/world_sync_overview.md) | reference | How the host's world reaches a peer: the model (the peer holds the host's registry), shared rules, the join end to end, when a cut is made, world-wide state (the emission schedule), message map, code map, decisions (why rows, why not the host's save, why the whole registry, the id model) and known gaps; links into the two guides below |
| [world_sync_objects.md](guides/world_sync_objects.md) | reference | Non-creatures: the cut, the peer build, creation rows, fixture se data (SE_MUTATE), releases, the id claim, outside the rows (debris, split copies, car wrecks), item facts, loose bodies in motion (the prop and artefact pose channels, the shared motion gate), boxes, corpses and traders, helis, stashes, restrictors and doors, anomaly zones, what the peer saves, decisions and known gaps |
| [world_sync_creatures.md](guides/world_sync_creatures.md) | reference | Creatures: online/offline edges as rows, the release as the invalidation edge, peer create and refresh, the claim, before the online, the online drain, passivity gates, MirrorRegistry and the predicates, records, squads (rows, engine facts, SQUAD_REGISTRY spots and beacons), decisions, known gaps |
| [xrr_sync_reference.md](guides/xrr_sync_reference.md) | reference | Wire tables and layouts moved out of header comments: transfers, release-gate ownership, item intents |

## mt/

| Doc | Status | What it is |
|---|---|---|
| [README.md](mt/README.md) | reference | What the MT track holds and where MT engine behaviour is documented |
| [decisions.md](mt/decisions.md) | reference | Standing decisions: MT defaults in co-op, unsynced cvars accepted, merges not cherry-picks, frozen develop, engine-edit fidelity and the ungated single-player edits (accepted / owed), multicore Lua a non-goal with reopen criteria; open unscheduled items |
| [upstream/00_plan.md](mt/upstream/00_plan.md) | reference | The merge procedure for every upstream MT release: rules, mechanics, standing conflict resolutions, the checks (incl. the vanilla fixes we carry), the release-doc template; used 2026.7.6 → 2026.10.11 |
| [upstream/01_2026.7.6.md](mt/upstream/01_2026.7.6.md) | reference | Batch B1: what upstream 2026.7.6 brought, overlap checks, defects noted |
| [upstream/02_2026.7.13.md](mt/upstream/02_2026.7.13.md) | reference † | Batch B2: 2026.7.13, pseudogiant stomp-dodge conflict, car rework notes |
| [upstream/03_2026.7.22.md](mt/upstream/03_2026.7.22.md) | reference | Batch B3: 2026.7.22, FS_Path publish-then-leak conflict, loading callback, reload callbacks |
| [upstream/04_2026.7.31.md](mt/upstream/04_2026.7.31.md) | reference | Batch B4: 2026.7.31, dynamic PDA tabs, upgrade-driven scopes, texture reload defects |
| [upstream/05_2026.8.9.md](mt/upstream/05_2026.8.9.md) | reference | Batch B5: 2026.8.9, move_to_slot activation byte, AI binds, Lua mouse hooks |
| [upstream/06_2026.8.16-8.17.md](mt/upstream/06_2026.8.16-8.17.md) | reference | Batch B6: 2026.8.16 + 8.17, actor visibility move, dxml/font/frameline UI, enemy-manager and actor.cpp-include fixes |
| [upstream/07_2026.9.12.md](mt/upstream/07_2026.9.12.md) | reference | Batch B7: 2026.9.12, sound hooks, destroy queue under the before-render lock, jit.profile, stagger helper |
| [upstream/08_2026.10.11.md](mt/upstream/08_2026.10.11.md) | implemented | Batch 2026.10.11: merged 91ae14ff9, develop-mt fast-forwarded; create_on_level gate, spawn-overlay fingerprint, axr_main ordering, SSRS mirror guard |
| [upstream/known_defects.md](mt/upstream/known_defects.md) | reference | Upstream + xrRazom defects found across the 7.6 → 10.11 merges and later sessions, anchored by function, re-checked 2026-10-30: 42 hold, 13 fixed, 10 withdrawn |

## perf/

| Doc | Status | What it is |
|---|---|---|
| [80_steady_state_host_cost.md](perf/80_steady_state_host_cost.md) | reference | Measured host frame cost with one peer on GAMMA and where the milliseconds went |
| [81_host_optimization_ladder.md](perf/81_host_optimization_ladder.md) | implemented | Ordered ladder of host optimizations W1-W9 built from the report 80 capture |
| [82_avatar_inventory_dematerialization.md](perf/82_avatar_inventory_dematerialization.md) | abandoned | Dependency map and candidate design for not materializing the avatar inventory |
| [83_complexity_audit.md](perf/83_complexity_audit.md) | reference | Code-only sweep for algorithmic-complexity hot spots across the xrRazom tree |
| [86_optick_host_captures_2026-09-15.md](perf/86_optick_host_captures_2026-09-15.md) | reference | Optick captures comparing solo, peerless host and one-peer host frame costs |
| [87_gamma_coop_profile_2026-11-10.md](perf/87_gamma_coop_profile_2026-11-10.md) | reference | Scripted GAMMA co-op profile: host cost by peer position, across a transition, and the engine waste it found |

## gamma/

| Doc | Status | What it is |
|---|---|---|
| [BLOCKER_PLAN.md](gamma/BLOCKER_PLAN.md) | implemented | Remediation plan for the MVP GAMMA blockers B0 to B4 (MO2 deploy, file shadows, peer release sweep) |
| [HOOK_SURFACE.md](gamma/HOOK_SURFACE.md) | reference | Inventory of every vanilla hook xrRazom touches, ordered by GAMMA collision risk |
| [INVESTIGATION_GUIDE.md](gamma/INVESTIGATION_GUIDE.md) | reference | Method, verdict vocabulary and brief template for the broad GAMMA compat investigation |
| [INVESTIGATION_RESULTS.md](gamma/INVESTIGATION_RESULTS.md) | superseded | Per-mod verdicts for 577 GAMMA mods from the first investigation pass |
| [PEER_PERSISTENCE.md](gamma/PEER_PERSISTENCE.md) | reference | Survey of GAMMA mods whose saved state is per-player versus world |
| [SUPPORT_STATUS.md](gamma/SUPPORT_STATUS.md) | in-progress | Living per-mod GAMMA co-op support matrix with status and follow-up findings |
| [nito_pack_triage_2026-09-21.md](gamma/nito_pack_triage_2026-09-21.md) | implemented | Audit of a third-party 18-package GAMMA fixes collection: what to import or adapt |

## gamma/mods/

| Doc | Status | What it is |
|---|---|---|
| [dynamic_reload_speeds.md](gamma/mods/dynamic_reload_speeds.md) | reference | Investigation of Dynamic Reload Speeds mod: verdict no patch needed |
| [hideout_furniture.md](gamma/mods/hideout_furniture.md) | implemented | Root-cause inventory of Hideout Furniture and satellite mods crashing co-op; the artifact harvester's ephemeral box |
| [dark_signal_footsteps.md](gamma/mods/dark_signal_footsteps.md) | reference | Dark Signal Amplified Footsteps Extended silences the engine's actor steps; the scripted layer is ported onto avatars |
| [gamma_economy.md](gamma/mods/gamma_economy.md) | reference | G.A.M.M.A. Economy quarters Lua-sourced rank gains; which co-op credit goes through Lua and which through the engine setters |
| [useful_idiots.md](gamma/mods/useful_idiots.md) | reference | Useful Idiots replaces base-script functions from `illish/patches/*.lua`; finding the live body with `debug.getinfo`; why NPCs ignored a peer's gunfire (literal-0 `is_danger`) and the patch |
| [new_storylines.md](gamma/mods/new_storylines.md) | implemented † | New Storylines' story scanner: the peer FATAL on a refused create, and the host's party-inventory view |
| [new_tasks_itheon.md](gamma/mods/new_tasks_itheon.md) | implemented | New Tasks (iTheon): stage machines gated on the host's actor made party-aware, a peer's kill credited in the kill tasks, Skyfall's cover blown per shooter, The Living Fire's revenge and finale split per machine, and the techniques the patch uses |
| [body_health_system.md](gamma/mods/body_health_system.md) | implemented | Body Health System's head/torso lethal latch re-downing a rescued player, and the revive floor |
| [psy_rework.md](gamma/mods/psy_rework.md) | implemented | G.A.M.M.A. Psy rework's psy-health lethal latch re-downing a rescued player, and the revive lift |
| [zcp.md](gamma/mods/zcp.md) | implemented | ZCP `smr_loot` peer crash on opening a box; host-generated container loot and how box-open listeners are contained |
| [3dss.md](gamma/mods/3dss.md) | implemented † | 3DSS canted-sight and magnifier state registered to travel with the weapon; the magnifier half untested; shader swaps from NPC slot changes and an unpinned peer reticle-pass CTD |
| [immersive_sleep.md](gamma/mods/immersive_sleep.md) | implemented | Immersive Sleep / G.A.M.M.A. Sleep Balance tiredness veto made party-wide through peer vars |
| [powered_exos.md](gamma/mods/powered_exos.md) | implemented | Powered Exos recipe books unlocked only `workshop_autoinject`'s local `known_recipe`; an interactivity row routes them through the shared encyclopedia |
| [quick_action_wheel.md](gamma/mods/quick_action_wheel.md) | implemented | Quick Action Wheel layout carried in the peer m_data blob; id-bearing entries validated at the first update |
| [warfare.md](gamma/mods/warfare.md) | in-progress | Warfare A-Life overhaul on a peer: its second simulation suppressed; warfare state replication still absent |
| [fair_fast_travel.md](gamma/mods/fair_fast_travel.md) | implemented † | Fair Fast Travel 2.7+: travel and guide items on a map mark's menu in a session, replacing PAW pin travel; lands on the AI graph |
| [fair_autocomplete_tasks.md](gamma/mods/fair_autocomplete_tasks.md) | implemented † | Fair Autocomplete Tasks' `task_callback` lost to our file-scope capture; fixed, untested (the mod is disabled) |
| [mags_redux.md](gamma/mods/mags_redux.md) | implemented † | Anomaly Magazines Redux: peer crash, container verbs as use intents, per-item m_data riders; never run in-game (disabled in the profile); five carried-rider cases open |
| [perk_based_artefacts.md](gamma/mods/perk_based_artefacts.md) | implemented | Perk-Based Artefacts on GAMMA: Scar psy kill, host-only perks, the GBO path declined at process_artefacts, reading traps; Cell crash open |
| [dynamic_anomalies_overhaul.md](gamma/mods/dynamic_anomalies_overhaul.md) | implemented | DAO: the zone lifecycle runs on the host only (nine peer no-ops), the flash mine's time jump applies once on the host, peer artefact pickups reach DAO's tables, its moving artefacts replayed on the prop channel; debug console commands to build fields and reach artefacts |
| [pda_taskboard.md](gamma/mods/pda_taskboard.md) | implemented | PDA Taskboard (478 over 293): a peer's board asks the host for each nearby NPC's tasks and renders the host's text; patch is thin glue over xrRazom's off-dialog availability and accept |
| [experience_framework.md](gamma/mods/experience_framework.md) | reference † | Experience Framework (tester mod, off in the profile): player XP and skills persist through sub-keyed m_data; NPC levels are rolled per machine |
| [mags_reloaded.md](gamma/mods/mags_reloaded.md) | implemented | Investigation of GAMMA Mags Reloaded 1.05 as a fork of Mags Redux |

## release/

| Doc | Status | What it is |
|---|---|---|
| [release_notes_v1.3.html](release/v1.3/release_notes_v1.3.html) | reference | ModDB article version of the v1.3 release notes |
| [release_notes_v1.3.md](release/v1.3/release_notes_v1.3.md) | reference | Player-facing release notes for xrRazom v1.3 |
| [release_notes_v1.4.html](release/v1.4/release_notes_v1.4.html) | reference | ModDB article version of the v1.4 release notes |
| [release_notes_v1.4.md](release/v1.4/release_notes_v1.4.md) | reference | Player-facing release notes for xrRazom v1.4 |
| [release_notes_v1.5.html](release/v1.5/release_notes_v1.5.html) | in-progress | ModDB article version of the v1.5 release notes |
| [release_notes_v1.5.md](release/v1.5/release_notes_v1.5.md) | in-progress | Player-facing release notes for xrRazom v1.5 |
| [xrr_fomod_package.md](release/xrr_fomod_package.md) | implemented † | FOMOD installer in the release zip: what MO2 does with it, the options layer in the archive, the wizard pages |

## plans/

Cross-cutting worklists.

| Doc | Status | What it is |
|---|---|---|
| [code_issues_to_revalidate.md](plans/code_issues_to_revalidate.md) | in-progress | Suspected code defects found by the docs cleanup, held for a later revalidate-and-fix pass |
