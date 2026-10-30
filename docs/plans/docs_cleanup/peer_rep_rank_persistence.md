# Ledger: docs/designs/session/peer_rep_rank_persistence.md

Package P, cluster 2. Target `docs/guides/player_sync.md`, section "The player's record". `PR` (file)
= `src/xrGame/xrRazom/sync/xrr_peer_report.cpp`; `PP` = `src/xrGame/xrRazom/player/xrr_peer_proxy.cpp`;
`PDA` = `xrRazom/gamedata/scripts/xrr_patch_pda.script`; `IO` = `src/xrGame/InventoryOwner.cpp`.

## 1. Verdict

**FOLD → `guides/player_sync.md` (The player's record).** The authority split, `PEER_PROGRESS`,
`PEER_PROGRESS_DELTA` drift forwarding, the reporter arming and the ranking refresh are all built in
`PR`, `PP` and `PDA`. The guide already carries most of the mechanism, written from this doc, and in
two places carried a stale claim with it (PR6, PR7 below). The design's goodwill half is superseded by
`xrr_peer_faction_goodwill.md` (the `QUEST_REWARD` goodwill path it describes is gone). Its "Deferred:
kill counts" section is stale: the hit-relay `STAT_INCREMENT` path it describes no longer exists; kill
counters are counted on the peer and only heli and stealth-kill credits ride `STAT_INCREMENT`.

**Do not fold the design's function names** — most do not exist: `rpc_peer_progress_restore` (real:
the peer branch of `xrr_handle_peer_progress`, sent by `xrr_send_peer_progress_restore`),
`spawn_peer_proxy` (real: `xrr_proxy_spawn` → `restore_peer_session_state`, `PP`),
`snapshot_proxy_relations` / `restore_proxy_relations` (real: `xrr_snapshot_proxy_relations` /
`xrr_restore_proxy_relations`, `sync/xrr_relation_sync.cpp`), `snapshot_all_proxy_relations()` (real:
`xrr_proxy_snapshot_all_relations`, `PP`, called from `xrr_on_alife_save`), `on_ranking_request` (real:
Lua `OnRankingRequest` → `xrr_patch_pda.on_ranking_request`), `rpc_quest_reward` /
`xrr_proxy_apply_quest_goodwill` (gone). Hex slots "(0x80)", "(0xB7)" dropped.

## 2. Facts to fold

### Authority
- Goodwill is host-authored (the avatar is the source of truth); rank and reputation are peer-authored
  and host-persisted, because the peer accumulates them from about a dozen local `game_statistics`
  sources the host never sees (`xrr_peer_progress_poll` comment, `PR`). Rank and reputation are
  recorded scalars, not recomputed from statistics on load. **[in-guide: The model]** (owner
  decides rank/reputation); the "recorded scalar" reason is **[missing]** (one clause, decision-grade).

### PEER_PROGRESS
- Wire: `s32 rank, s32 rep, u32 money`, both directions; direction tells report from restore
  (`send_peer_progress_report`, `xrr_send_peer_progress_restore`, `PR`). **[in-guide: The player's
  record]** (table) except the wire line, **[missing]**.
- Peer report: `xrr_peer_progress_poll` (`PR`) runs every 30 calls (~0.5 s at 60 fps — frame-counted,
  not timed), only while the reporter is armed and no gear restore is pending
  (`pending_restore().has_pending()`), change-gated on all three values. It calls
  `xrr_sync_actor_se_progress` ahead of the change gate. **[in-guide]** for "polled about every 0.5 s";
  the pending-restore hold and the frame count are **[missing]**.
- Why money rides here: PeerDb otherwise only caught money on an equipment change, so a host save
  between two changes stored a stale amount. **[missing]**.
- Host write (`xrr_handle_peer_progress`, `PR`): the sender's row comes from the connection
  (`xrr_peer_data_for_conn`); PeerDb rank/rep/money are written first, then any drift not yet forwarded
  is forwarded (`forward_progress_delta`), then the avatar gets `SetRank` / `SetReputation`, and the
  absolute values become the new baseline. **[in-guide: The player's record]** (step 3); the ordering
  reason ("the PeerDb write must precede the forward, which banks credit on top of it") is
  **[missing]** (one clause).
- Peer restore (same handler, peer branch): `SetRank` / `SetReputation`, `xrr_sync_actor_se_progress`,
  `set_money` and `pending_restore().drop_money()` (the gear bundle's money is older and only present
  with a non-empty inventory), seed the reporter baseline, then Lua `OnPeerProgressRestore`
  (`xrr_net_client.script`) re-runs `game_statistics.create_relations_tables` and
  `check_for_rank_change(true)` / `check_for_reputation_change(true)` so the first increment does not
  pop a spurious rank-change news (the peer never loads a save, so the notification baseline sits at
  new-game defaults). Log `[xrRazom][progress] restore rank=… rep=… money=…`. **[missing]** (the guide
  says only "Sent at the avatar spawn").

### Drift
- `xrr_peer_progress_delta_tick` (`PR`), host, every 500 ms of `Device.dwTimeGlobal`, for each avatar
  with a PeerDb row: `forward_progress_delta` computes avatar rank/rep minus the per-peer baseline
  (`fwd_rank_base` / `fwd_rep_base`), banks it into PeerDb at once, moves the baseline, sends
  `PEER_PROGRESS_DELTA` (`s32 dr, s32 dp`). **[in-guide: The player's record]** steps 1–4.
- The baseline is invalid for each new avatar incarnation (`restore_peer_session_state` clears
  `fwd_base_valid`); the first look adopts the current value instead of forwarding, because the
  pre-spawn CSE values read `NO_RANK` until `InitSpecificCharacter`, which would ship as fake progress.
  **[missing]**.
- Peer apply (`xrr_handle_peer_progress_delta`, `PR`): **`CInventoryOwner::ChangeRank` /
  `ChangeReputation`**, the same C++ setters the solo cascade uses (`relation_registry_actions.cpp`),
  never `game_statistics.increment_rank`, so a mod scaling Lua gains (GAMMA quarters `increment_rank`)
  does not scale engine cascade credit. Log `[xrRazom][progress] delta rank… rep… -> actor …`.
  **[guide wrong: "Peer: applies it through `game_statistics.increment_rank` /
  `increment_reputation`"]** (PR6).
- Disconnect: `xrr_absorb_proxy_progress_drift` banks the last drift (log `absorb id=…`).
  **[in-guide]**.
- Why drift, not per-event: attack reputation is granted per hit and the KILL branch runs on the
  victim's next update (deferred `KillEntity`), outside any hit-scoped window; drift also credits
  grenade kills, bleed-outs after the last hit and fight-help reputation. **[in-guide]** (first two);
  the "also credits grenade kills, bleed-outs, fight-help" is **[missing]** (one clause).
- `CEntityAlive::Die` skips the KILL cascade for a remote-authored or corpse mirror
  (`xrr_is_remote_authored_or_corpse`, `entity_alive.cpp`). **[in-guide]**.

### Reporter arming
- `PeerReporter` (`PR`): `armed()` compares `Actor()` to the last seen pointer, disarms on a change;
  `seed()` (called by each restore) records the pointer and arms, so poll-first and restore-first
  orderings both converge. One `PeerReportState` holds progress, stats and condition reporters, reset
  wholesale by `xrr_peer_report_session_reset` (which also clears the local peer vars). **[in-guide:
  The player's record]**.

### PDA ranking
- On a peer, `pda.calculate_rankings` is replaced (`PDA` `on_game_start`): it sends
  `RANKING_REQUEST` with the actor's client rank (5 s cooldown `RANKING_COOLDOWN_MS`, plus a prefetch
  3 s after `actor_on_first_update`); the host's Lua `OnRankingRequest` → `xrr_patch_pda.on_ranking_request`
  builds the list and the peer's place and answers `RANKING_RESPONSE` (an opaque Lua blob). **[missing]**
  (the guide never says the peer's leaderboard comes from the host).
- On the host, vanilla `calculate_rankings` filters its CSE sweep on `IsStalker`, so avatars are
  inserted afterwards by rank, read through the **client object** (`avatar_entry_obj`): the avatar CSE
  serves none of the trader/creature luabind methods (`rank()` resolves nil and crashes). **[missing]**.
- Render-once: `CUIRankingsCoC::Update` calls `set_name` / `set_description` only when a row enters the
  list. `coc_rankings_can_show` hides the actor's forced slot until a reply arrives
  (`_ranking_got_reply`), then `_forced_dirty` makes it false for one frame per response so the row
  re-renders. **[in-guide: The player's record]**.
- Rank title bands are wide (`game_relations.ltx`). **[in-guide]**.
- `xrr_sync_actor_se_progress` (peer) and the host's SE write in `xrr_handle_peer_progress` exist.
  **[guide wrong: "The PDA ranking reads the CSE rank, which a peer never refreshes. Vanilla refreshes
  the server entity's rank from the client's only on save"]** — vanilla `CInventoryOwner::SetRank` /
  `SetReputation` (`IO`) already write `trader->m_rank` / `m_reputation` on every change, and the
  rankings read avatars (host) and the peer's own rank (request) from client objects. What froze the
  row was the render-once behaviour alone. See PR7.

### Statistics / kill counters (cross-check of the design's deferred section)
- Kill counters are counted on the peer by its own death callbacks (`NPC_DIED` carries the host's
  killer); `patch_motivator_death_dispatch` and `patch_game_relations_avatar_killer`
  (`xrr_patch_common.script`) re-raise / re-register for avatar killers. `STAT_INCREMENT` (writer
  `xrr_rpc_pda.cpp`, Lua `XrrPda():SendStatIncrement`, peer `OnStatIncrement` →
  `game_statistics.increment_statistic`) is used by `patch_heli_kill_attribution` and
  `xrr_patch_stealth_kill_detection.script`. **[in-guide: The player's record]** for heli; the stealth
  user is **[missing]** (one word, or leave to the gamma docs).
- The design's "hit relay's lethal branch sends `STAT_INCREMENT` + `killed_stalkers_e/f/n`" and the
  `game_statistics.npc_on_death_callback` wrap: neither exists in the tree. Drop.

## 3. Decisions worth keeping

- **Making the host avatar the canonical rank/reputation accumulator is futile:** it cannot see the
  peer's local earnings. The peer owns the live value; the host persists it. (Guide's model says the
  rule; the reason is **[missing]**.)
- **Engine cascade credit is applied with the C++ setters, never `game_statistics.increment_*`**
  (mod scaling of Lua gains must not touch engine credit). Not in the guide's Decisions.
- **Drift, not per-event forwarding** (in the guide as "two rules follow").
- **Restores are sent even when empty** — they are what arms the reporter (in guide).

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| The poll's `has_pending()` gate stalls rank/rep/money reports while a gear restore is pending; memory says this includes "while the actor is dead" (review finding not applied) | gate exists (`xrr_peer_progress_poll`); the dead-actor case not traced here | — | guide known gaps (one line) or memory, user's call |
| Kill counters for grenade kills / bleed-outs (design: "no death-side counter hook yet") | moot: counters are now counted by the peer's own death callbacks with the host's killer | — | drop |
| Guide known gap "Reputation drift during a peer's arena fight is dropped" | **contradicted**: the peer applies drift with `ChangeReputation`, not `game_statistics.increment_reputation`, so vanilla's `bar_arena_fight` early-out never sees it (solo cascade has the same parity) | — | remove from guide (PR8) |
| Peer-applied drift skips vanilla's Lua clamps (rank 0..56000, rep ±4000 in `game_statistics`) | yes, but the solo engine cascade is unclamped too | — | not a gap (parity); optional note |
| `xrr_sync_actor_se_progress` and the host's avatar SE write look redundant with vanilla `SetRank` | yes (§8b) | — | `code_issues_to_revalidate.md` |

## 5. Contradictions (prefix PR)

- **PR6 drift apply.** Guide ("The player's record", step 2): "applies it through
  `game_statistics.increment_rank` / `increment_reputation`". Code: `xrr_handle_peer_progress_delta`
  calls `CInventoryOwner::ChangeRank` / `ChangeReputation`, with a comment saying why not
  `increment_rank`. Design agrees with code. Settled: guide wrong.
- **PR7 SE rank freshness.** Guide + design: the PDA ranking reads the CSE rank, which vanilla
  refreshes only on save, so the peer must mirror it (`xrr_sync_actor_se_progress`; host SE write
  "The PDA leaderboard reads the SE, which spawn seeds only once"). Code: vanilla `SetRank` /
  `SetReputation` (`IO`, upstream since 2019) write the trader CSE on every change; the host's ranking
  reads avatars through client objects (`avatar_entry_obj`, `PDA`) and the peer's place comes from the
  host. Settled from code: the stated reason is wrong; the writes are redundant but harmless. The
  in-game fix that mattered was `_forced_dirty`.
- **PR8 arena drift gap.** Guide known gaps: "Reputation drift during a peer's arena fight is dropped.
  Vanilla `game_statistics.increment_reputation` returns while `bar_arena_fight` is given …". Code:
  drift never goes through `increment_reputation` (PR6). Settled: the gap does not exist as written.
  (Whether the host's arena logic charges the avatar at all is not checked.)
- **PR9 RELATION_SYNC rank/rep.** Design: "`RELATION_SYNC` carries goodwill only now; it no longer
  touches rank/rep" — matches code; the guide and the msg-table comment say otherwise (see PR1).
- **PR10 deferred STAT_INCREMENT.** Design: host→peer `STAT_INCREMENT` from `xrr_on_host_npc_death` is
  "effectively dead … left in place"; hit relay lethal branch sends kill counters. Code: no
  `xrr_on_host_npc_death`; `STAT_INCREMENT` is live for heli and stealth kills only. Settled: design
  stale.

## 6. In-game test status (verbatim-ish)

- No status line in the doc (README row: "implemented"). The PDA ranking fix and the drift model are
  described as fixes to observed bugs ("PDA showed reputation, rank and faction goodwill zeroed or
  frozen"; "the row stayed at `#9999 Rookie 15`").
- Memory `project-gamma-triage-2026-10-09-fixes.md`: "verify in the next logs: … `[progress] restore …
  money=`."
- Questions for the user (yes/no):
  1. After a rejoin, does the peer's PDA show its saved rank, reputation and money (not Rookie 15 / old
     money)?
  2. Does the peer's own place in the PDA ranking update after it gains rank (the `_forced_dirty`
     refresh)?
  3. Does a peer's kill of a sympathy NPC or a fight-help event raise the peer's reputation (drift
     forward), seen as `[xrRazom][progress] fwd …` on the host?
  4. Has a peer been in a Bar arena fight while xrRazom forwarded reputation drift (to retire or keep
     the arena known gap, PR8)?

## 7. Drop list

- "Problem" section (three bugs found in sequence), the pre-fix description of `RELATION_SYNC`
  absolute-setting rank/rep.
- "Goodwill (host-authored)" section entirely (superseded by the goodwill design; its
  `xrr_proxy_apply_quest_goodwill` is gone).
- The narrative of the mirror hit relay moving "the same day this model landed".
- "Deferred: kill counts / achievements" section (stale, PR10).
- All non-existent function names (§1), hex slot numbers.

## 8. Code findings

(a) Wrong code comments:
- `sync/xrr_peer_report.cpp`, above `xrr_sync_actor_se_progress`: "SE-based displays refresh from the
  client actor on save, which a peer never does." — vanilla `SetRank` / `SetReputation` write the SE on
  every change (PR7). Correct text, if the function stays: none possible; it is redundant (§8b).
- `sync/xrr_peer_report.cpp`, `xrr_handle_peer_progress` host branch: "The PDA leaderboard reads the
  SE, which spawn seeds only once." — the leaderboard reads avatars through client objects, and
  `SetRank` just above already wrote the SE.
- `sync/xrr_peer_report.cpp`, `xrr_peer_progress_poll`: "Ahead of the change gate: the local kill
  cascade climbs the client between reports." — the peer's mirrors never run the kill cascade
  (`CEntityAlive::Die` skips it; credit arrives as drift). Stale with the SE-sync it justifies.
- `sync/xrr_peer_report.cpp`, `xrr_peer_progress_poll`: "a dozen local game_statistics sources" vs
  design's "~20" — cosmetic, leave.
- No doc-path citations in these files.

(b) Suspected defects:
- **Redundant SE writes** (`xrr_sync_actor_se_progress`, its calls in `xrr_peer_progress_poll` and the
  peer restore; the trader SE write in the host branch of `xrr_handle_peer_progress`). Sure from code
  (`CInventoryOwner::SetRank`, `IO`); harmless; a simplification candidate, not a bug.
- **Poll held while a gear restore is pending** (`xrr_peer_progress_poll` `has_pending()`): memory says
  this stalls rank/rep while the actor is dead. Not traced here; low-medium.

## 9. Stale claims in other docs

- `docs/README.md` row for this doc ("Authority model and fixes for a peer's reputation, rank and
  goodwill persistence") — removed at close-out.
- Memory `project-gamma-triage-2026-10-09-fixes.md` "doc nits in peer_rep_rank_persistence.md ((0x80),
  wrong function names)" — moot once this doc is deleted (see `memory_P_record_notes.md`).
