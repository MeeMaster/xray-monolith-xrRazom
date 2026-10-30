# Contradictions: package P, cluster 2

Doc-says / code-does pairs from the cluster-2 ledgers (`xrr_peer_faction_goodwill.md`,
`peer_rep_rank_persistence.md`, `xrr_pr26_review_findings.md`, `memory_P_record_notes.md`).

## From xrr_peer_faction_goodwill.md

- **PR1 RELATION_SYNC content.** Guide: "`RELATION_SYNC` brings the avatar's resulting goodwill, rank
  and reputation back to its peer"; `xrr_msg_table.h` row: "community goodwill + rep/rank after the
  cascade". Code (`xrr_send_relation_sync` / `xrr_handle_relation_sync`): full community vector + NPC →
  avatar personal goodwill; no rank/rep. Settled: code right.
- **PR2 writer placement rationale.** Design D5 / `xrr_net_manager.h` comment: `send_peer_goodwill` is
  on the manager because `m_live_sent` is private. Code: public `peer_live_sent()` exists and is used
  by `xrr_level_music_sync.cpp`. Settled: rationale stale (package C).
- **PR3 restore clear site.** Design: `ClearRelations` at the top of `xrr_restore_proxy_relations`.
  Code: in `restore_peer_session_state` before the call. Settled.
- **PR4 trace function.** Design: `xrr_debug_community_goodwill_write`. Code: does not exist;
  `xrr_on_community_goodwill_written`. Settled.
- **PR5 disguise expose penalties.** Guide: host applies vanilla's expose hits, peer runs the
  reputation hit. Code (inferred): `XrrDisguiseExposePenalty` errors at `change_factions_community_num`
  (faction name passed as an int id), so `rep_hit` returns 0. **UNSETTLED** (luabind behaviour inferred,
  no log evidence).

## From peer_rep_rank_persistence.md

- **PR6 drift apply.** Guide: the peer applies `PEER_PROGRESS_DELTA` through
  `game_statistics.increment_rank` / `increment_reputation`. Code (`xrr_handle_peer_progress_delta`):
  `CInventoryOwner::ChangeRank` / `ChangeReputation`, deliberately not `increment_rank`. Settled: guide
  wrong.
- **PR7 SE rank freshness.** Guide + design: the ranking reads the CSE rank, which vanilla refreshes
  only on save. Code: vanilla `CInventoryOwner::SetRank` / `SetReputation` write the trader CSE on every
  change; rankings read client objects. Settled: rationale wrong, writes redundant (harmless).
- **PR8 arena drift gap.** Guide known gap: drift during a Bar arena fight is dropped by
  `increment_reputation`'s `bar_arena_fight` early-out. Code: drift never goes through it. Settled: gap
  does not exist as written.
- **PR9 RELATION_SYNC.** Design: goodwill only, no rank/rep — matches code (see PR1).
- **PR10 deferred STAT_INCREMENT.** Design: host→peer kill-stat path from `xrr_on_host_npc_death` /
  hit-relay lethal branch "effectively dead, left in place". Code: neither exists; `STAT_INCREMENT` is
  live for heli and stealth-kill credit only. Settled: design stale.

## From xrr_pr26_review_findings.md

- **PR11 loss armor.** Audit: `AI_FLAGS` OR'd while dirty + `change_linger` 3-packet full tail. Code
  (`xrr_player_sync.cpp`): no linger (removed in 761a80059), `AI_FLAGS` on every packet. Settled: audit
  describes a removed mechanism; guide already right.

## From memory_P_record_notes.md

- **PR12 missing design doc.** Memory: `docs/plans/xrr_peer_progress_credit.md` awaits sign-off. Tree:
  no such file, never committed. Settled as a dead pointer; ask the user whether it exists elsewhere.
- **PR13 stale proposal parts.** Memory: the proposal retires `patch_game_statistics_avatar_killer` and
  moves killed_monsters off the hit handler. Tree: neither exists any more. Settled.

## UNSETTLED

- PR5 (disguise expose reputation hit is 0) — needs a log line or a luabind check.
