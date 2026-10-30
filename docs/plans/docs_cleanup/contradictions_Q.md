# Docs cleanup: contradictions, package Q

Doc-vs-code (and doc-vs-doc) contradictions found in phase 1 for `guides/quest_task_sync.md`, one section per source.

### docs/designs/features/xrr_peer_task_setup_state.md

| # | Doc says | Code does | Resolution |
|---|---|---|---|
| S1 | Status: implemented, untested in-game (2026-10-26) | Memory `project-fetch-item-icon-peer-marks.md` (2026-10-28): user verified join marks, host-accepted fetch, peer-side completion | Memory newer; ask user which test steps ran (multifetch) |
| S2 | Suffix table introduced in `xrr_pstor_essentials.cpp` | `XrrPstorEssentials::TASK_KEY_SUFFIXES` lives in `xrr_pstor_essentials.h:9` | Naming only; guide names the header |
| S3 | Protocol 143 → 144 | Proto has moved on (145 per memory) | History; drop |
| S4 | Guide Known gaps links `xrr_peer_task_setup_state.md#not-covered` | Source is deleted in phase 3 | Make the guide's gap text self-contained |

### docs/designs/features/xrr_quest_reward_relay.md

| # | Doc says | Code does | Resolution |
|---|---|---|---|
| R1 | "DRX money tasks (10 in base Anomaly) take a fee" | The 10 are the change-factions tasks `drx_sl_*_cf_task_1`; `on_complete` runs `drx_sl_money_task_payment(<tid>_fetch)` then `drx_sl_change_factions` | Guide names it as the cf-task fee, a known gap |
| R2 | Gather uses "the same smallest-first order" | `collect_party_candidates`: belt copies last, then smallest first (`xrr_possession.cpp:1558-1592`) | Fold the code's order |
| R3 | Five effects relayed | Ten relayed (adds DRX rifle/artefact, `increase_rank`, `decrease_rep`, `devushka_quest_one_reward`) | Fold the code's set |
| R4 | Guide: a reward effect "fired by a restrictor (id `restrictor`)" | Any captured effect from any host condlist outside a completion (`xrr_patch_quest_story_effects.script:233-235`) | Fix guide wording |
| R5 | Guide points to the design for "formula history and open items" | Design deleted | Move the DRX fee gap into guide known gaps |

### docs/designs/features/xrr_task_replication_guards.md

| # | Doc says | Code does | Resolution |
|---|---|---|---|
| T1 | `install_top10_text_rebuild` stays until a follow-up after Gate 5 (§5.0, §6) | Deleted in the G0 commit itself (83f34407f) | Superseded; drop |
| T2 | G1 floor substitutes on `nil` only (`v ~= nil`, `current_title ~= nil`) | Truthiness: `false` also falls through (`xrr_patch_task_guards.script:107`, `:114-115`) | Guide already states the code; doc stale |
| T3 | Synced text cleared "on task removal and on session reset" (§8 step 5) | Cleared only by `xrr_session_cleanup` (`xrr_core.script:27`) or an update with two empty strings (`xrr_net_client.script:153-155`) | Harmless (each give re-stashes first); record in guide as-is |
| T4 | Guards in `XrrNetManager::rpc_get_task` / `rpc_forced_task_state` (`xrr_net_manager_send.cpp`) | Free functions `xrr_pda_send_task_update` / `_forced_task_state` / `_quest_accept` / `_quest_reward` in `net/xrr_rpc_pda.cpp:74,161,344,364` | Naming only; guide correct |
| T5 | G3: `xrr_patch_paw.apply()` registered from `xrr_callbacks`; PAW active in sessions with a local waypoint | Self-applies from its own `on_game_start`; PAW switched off in sessions (`xrr_patch_paw.script:19-37`, a22ee58aa); local declaration kept for a save-carried task | Superseded; guide "Local tasks" gets the switch-off line |
| T6 | Gate 3: a peer places its own local waypoint | PAW is off on a connected peer (`xrr_patch_paw.script:22`) | Gate obsolete; drop |
| T7 | `xr_ToUTF8` at `x_ray.cpp:356/362`; Discord call `GametaskManager.cpp:208/234` | `x_ray.cpp:368/374`; `GametaskManager.cpp:225-236` | Line drift; anchor by function name |
| T8 | README row: `implemented †` (untested) | Design status: "each verified in-game" (doc-vs-doc) | Ask user which gates ran (Gate 7 especially) |
| T9 | Guide `quest_task_sync.md:12` defers text floor / local tasks to this design | Design deleted in phase 3 | Drop the row; guide sections stand alone with the ledger ADDs |

### docs/designs/features/xrr_news_broadcast_policy.md

| # | Doc says | Code does | Resolution |
|---|---|---|---|
| N1 | Restrictor pick runs in a share scope when `relayed_restrictor(npc)` holds (flag set by the pick wrap) | `patch_pick_news` keys on `hosting_peers() and storage_of(npc).xrr_local == false`; its comment says `relayed_restrictor()` cannot hold there (wrap order) (`xrr_patch_restrictor_logic.script:678-690`) | Built differently; fold the code |
| N2 | A "new `has_active_peers()` gate" replacing `is_session_active` | `hosting_peers()` = host and `has_active_peers()` (`xrr_rpc_world.cpp:177-181`) | Consistent; drop history |
| N3 | Line refs `xrr_net_server.script:305`, `xrr_patch_client.script:479`, `:363` | Now `:287`, `:547-558`, `:389-393` | Rot; anchor by name |
| N4 | Guide defers the model, origins and audit to the design | Design deleted | Guide must carry model + origins list |

### memory: project-fetch-reward-pricing.md, project-fetch-item-icon-peer-marks.md, project-living-fire-peer-shot-and-explosions.md

| # | Doc says | Code does | Resolution |
|---|---|---|---|
| M1 | Message `FORCED_TASK_STATE` (fetch-item-icon note) | Row is `FORCED_TASK` (`xrr_msg_table.h:75`) | Fix memory wording in phase 3 |
| M2 | Fixed mark `s_verb_moving_own` (reward note) | `s_verb_moved_own` + `xrr_verb_is_moving_own_item` (`xrr_possession.cpp:251-261`) | Naming; package I |
| M3 | "user-verified" (fetch-item-icon note) vs design "untested in-game" | — | Memory newer; multifetch part unrecorded — ask user |
| M4 | Notes point at the three designs | Designs deleted in phase 3 | Repoint at `guides/quest_task_sync.md` |
