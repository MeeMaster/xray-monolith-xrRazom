# Ledger: memory notes for package Q

Sources (in `C:\Users\riabk\.claude\projects\D--Playground-prison-xray-monolith-xrRazom\memory\`):
`project-fetch-reward-pricing.md`, `project-fetch-item-icon-peer-marks.md`, and the "Task-functor news"
bullet of `project-living-fire-peer-shot-and-explosions.md`. Treated as claims; each checked against
the tree. Commits cited all exist: ef50eff57, de65ded55, eea4b9c9b, b342d4c3b (all 2026-10-26).

## 1. Verdict

Not deleted by this pass (memory). After the guide holds the mechanism, each note shrinks to a pointer
at `guides/quest_task_sync.md` plus the items only memory holds (§4). The `s_verb_*` possession facts
belong to package I (`guides/item_sync.md`), not this guide.

## 2. Facts to fold (verified)

### From `project-fetch-reward-pricing.md`
- `calc_fetch_money` and `eco_rewards` deleted: grep finds neither in `xrRazom/gamedata/scripts`,
  repo-root `gamedata/` or `src/xrGame/xrRazom`. → guide Decisions (see reward ledger).
- `REWARD_CAPTURE` → `relay_call`, `reward_random_money_by_dist` = host money delta:
  `xrr_patch_quest_story_effects.script:50-78`. ALREADY IN GUIDE (Rewards).
- frar pay relayed as `@reward_random_money:min:max` via a task-id FIFO:
  `xrr_patch_quest_story_effects.script:118-133`, `:221-225`, `:243-255`. Guide has the relay; ADD the
  FIFO + 3 s expiry (reward ledger).
- `XrrAlife():GatherPartyItems` → `xrr_gather_party_section` shares the collector with consume, belt
  copies last: `sync/xrr_possession.cpp:1558-1623`; gate on `CRandomTask:task_complete`:
  `xrr_patch_quests.script:1052-1071`. Guide has the gather; ADD the belt-last order (reward ledger).
- multifetch `required_item_<i>` in `pass` (`xrr_patch_quests.script:385-397`) and the
  `multifetch_remove` money delta (`xrr_patch_task_guards.script:146-158`). ALREADY IN GUIDE.
- The drop-mark fix (de65ded55): the peer's own-item move mark is an id→tick map with a 2 s TTL —
  `s_verb_moved_own`, `VERB_MOVED_OWN_TTL_MS = 2000`, `xrr_verb_is_moving_own_item`
  (`sync/xrr_possession.cpp:251-261`, set `:529`, erased `:602`; reader
  `net/xrr_item_intent_send.cpp:241`) — because `CActor::OnItemDrop` runs from the client event queue a
  step after the call. → package I (`item_sync.md`), not this guide.

### From `project-fetch-item-icon-peer-marks.md`
- `fetch_item_icon.script` (GAMMA `337- QoL Bundle - Utjan`) reads `<tid>_fetch`, `pstor[tid].item_1_sec`
  and `m_data.multifetch_data[tid]` — mod behaviour, not in tree; keep as the guide's one-line "found
  through" or in a `gamma/` note.
- TASK_UPDATE pstor family + multifetch over `WORLD_MDATA` + verdicts only from `FORCED_TASK`: verified
  (see `xrr_peer_task_setup_state.md` ledger). Guide: part 2 ADD.
- Peer `check_task` swaps to an empty condlist for non-local tasks: `xrr_patch_quests.script:849-869`.
  ALREADY IN GUIDE.

### From `project-living-fire-peer-shot-and-explosions.md` ("Task-functor news")
- The host's `check_task` runs under `xrr_with_news_broadcast` (`xrr_patch_quests.script:874`) and a
  `CreateTimeEvent` armed inside a share scope fires inside one (`xrr_news_share_scope_open`,
  `xrr_patch_common.script:134-145`, `net/xrr_rpc_world.cpp:183-186`). Verified. First half ALREADY IN
  GUIDE; timer inheritance ADD (news ledger).

## 3. Decisions worth keeping

- The installed code is the authority for reward amounts; copied formulas drifted (artefact fetch
  overpaid ≈2.5×). (Same as the reward ledger.)

## 4. Open items

| Item | Code confirms open? | In-game | Home |
|---|---|---|---|
| 3-player per-peer reward rolls | — | not run | stays in memory |
| Solo regression of the reward paths | statically early-outs present | not run | stays in memory |
| Host accepts a peer `DROP` for an id it destroyed | not checked (possession path, package I) | — | memory / package I known gaps |
| `s_verb_applying` is call-scoped with the same deferral as the fixed mark | yes: plain bool set/cleared around the verb (`xrr_possession.cpp:263`, `:532`, `:595`) | — | package I known gaps |
| "Known gaps listed in the session report" (fetch-reward note) | unverifiable (session report not in tree) | — | drop, or ask the user what they were |
| fetch-item-icon: 3-player case | — | untested | stays in memory |
| Vanilla load bug: `last_check_task` not restored, `_fetch` / `_M` never cleared → completed quest still marked after load | yes (no clearing in our scripts) | — | guide known gaps |
| No reconciliation for a completion a peer missed (ghost tasks) | yes | unverified | guide known gaps (already) |
| `wrap_fetch_setup` ADOPT keeps a repeatable fetch's previous item | yes (`xrr_patch_quests.script:806-829`) | — | guide known gaps |
| "README rows stay `in-progress †` until 3-player + solo pass" | n/a — the design rows go away in phase 3 | — | rewrite: the gates stay as memory items, no README row |

## 5. Contradictions (also in `contradictions_Q.md`)

- **M1** `project-fetch-item-icon-peer-marks.md` calls the message `FORCED_TASK_STATE`. The row is
  `FORCED_TASK` (`net/xrr_msg_table.h:75`). Fix the memory wording at phase 3.
- **M2** `project-fetch-reward-pricing.md` names the fixed mark `s_verb_moving_own`. Code:
  `s_verb_moved_own` (map) with accessor `xrr_verb_is_moving_own_item` (`xrr_possession.cpp:251-254`).
  Naming only.
- **M3** `project-fetch-item-icon-peer-marks.md` says "user-verified"; the design's status line says
  "untested in-game". Memory (2026-10-28) is newer → same as S1; the guide carries no † for part 1/3,
  but multifetch (part 2) has no recorded test.
- **M4** Both notes and the Living Fire bullet point at designs that phase 3 deletes
  (`xrr_quest_reward_relay.md`, `xrr_peer_task_setup_state.md`, `xrr_news_broadcast_policy.md`);
  repoint at `guides/quest_task_sync.md`.

## Code comments

- See the source ledgers (`xrr_pstor_essentials.h:13-14` merge-apply wording;
  `xrr_patch_quest_story_effects.script:5-6` stale header). None new from memory.

## Suspected defects

- None beyond the source ledgers. The `s_verb_applying` deferral (§4) is the note's own open item; it
  is package I's to judge.

## In-game questions for the user

1. The reward note says "known gaps listed in the session report" — are any of them still wanted, and
   which?
2. Was multifetch (part 2 of the setup-state fix) part of the run that verified the marks?

## 6. Drop list (when the notes are rewritten in phase 3)

- Commit-by-commit chronology and the "How to apply: README rows stay in-progress" line.
- Mechanism paragraphs now in the guide (relay, FIFO, gather, multifetch, pstor family, WORLD_MDATA,
  verdict-only-from-FORCED_TASK, check_task share scope).
- The Living Fire bullet's policy-doc pointer (repoint at the guide's PDA news section).
