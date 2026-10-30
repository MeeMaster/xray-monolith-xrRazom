# Close-out: package P (player sync)

Status: phases 1–4 done; the shared edits below are proposed for the governing session. Phase 1 ran as
three parallel Opus check agents on disjoint source clusters instead of one, for context size (ledgers
stay one file per source). Phase 4 ran as three Opus reviewers after an app crash cut the first one
short: `review_P.md` (R1–R7), `review_P_2.md` (R20–R33), `review_P_3.md` (R40–R48). All findings were
applied; see (i) for the two settled by the user and the one partly applied.

## (a) Files changed and deleted

Changed:
- `docs/guides/player_sync.md` (596 → 1142 lines): new subsections Flags and stance (renamed from
  Flags), The outfit change, Phased gestures and the loot kneel, Literal player ids, A GAMMA triage rule,
  Health and vitals, Rank, reputation and money, The PDA ranking, Statistics; Wounded and rescue split
  into The flow, Arming and the numbers, Entry, The downed player, Exit, Rescue, The messages, What the
  rescuer sees, The session rules; Goodwill and relations, Decisions that stand, Known gaps, Where the
  code lives and Log lines rebuilt; every link to a deleted source removed. Anchors other docs use
  (`#wounded-and-rescue`, `#the-players-record`, `#goodwill-and-relations`, `#a-cactor-is-not-the-player`)
  kept.
- `docs/engine/actor-avatar-npc.md` (913 → 966): third-person render gate, `net_Spawn` spot removal and
  animation kick, the binder no-op, `flCanSave`, launcher `g_fireParams`, `CheckForMisfire`, the full-body
  and torso-pitch virtuals, the relaxed stance, identity-swap details, the full `MonsterEffectType` list;
  "save while downed loads downed" reworded from a known gap to intended behaviour (package E not running).
- `docs/engine/render-physics-anim.md` (242 → 282): new "Full-body gestures" section; attachment and
  first-person camera facts.
- Code comments only: see (g).

Created (ledger, deleted with the scope doc after phase 4): 11 source ledgers, `memory_P_avatar_notes.md`,
`memory_P_record_notes.md`, `memory_P_rescue_notes.md`, `contradictions_P.md` (+ `_1`, `_2`, `_3`),
`review_P.md`, `review_P_2.md`, `review_P_3.md`, this file.

Deleted (plain `rm`): `docs/designs/avatar/{xrr_actor_avatar_pivot, xrr_literal_zero_player_test,
xrr_peer_vitals_via_cse}.md`, `docs/designs/features/{xrr_peer_faction_goodwill, xrr_rescue_animation,
xrr_rescue_first_person, xrr_rescue_options, xrr_wounded_rescue}.md`,
`docs/designs/session/peer_rep_rank_persistence.md`, `docs/audits/xrr_pr26_review_findings.md`,
`docs/plans/xrr_loot_gesture.md`. No TRIM remainder. `docs/designs/session/` is now empty, and
`designs/avatar/` holds only `xrr_draftsman_identity_swap.md` (package E).

## (b) README edits

Remove these rows (all sources deleted):
- `designs/avatar/`: `xrr_actor_avatar_pivot.md` (≈64), `xrr_literal_zero_player_test.md` (≈66),
  `xrr_peer_vitals_via_cse.md` (≈67).
- `designs/features/`: `xrr_peer_faction_goodwill.md` (≈77), `xrr_rescue_animation.md` (≈79),
  `xrr_rescue_first_person.md` (≈80), `xrr_rescue_options.md` (≈81), `xrr_wounded_rescue.md` (≈84).
- `designs/session/`: `peer_rep_rank_persistence.md` (≈122); the section heading goes too (now empty).
- `audits/`: `xrr_pr26_review_findings.md` (≈158).
- `plans/`: `xrr_loot_gesture.md` (≈308).

Change the `player_sync.md` row (≈207) to:

`| [player_sync.md](guides/player_sync.md) | reference | How another player's `CXrrPeerAvatar` is fed: the registry, the channels, join seeding, applying state (movement, flags and stance, equipment, weapons, gestures, the outfit change, phased gestures and the loot kneel), the "a CActor is not the player" guard idioms and literal player ids, the PeerDb record (health and vitals, rank, reputation, money, the PDA ranking, statistics), faction, goodwill and disguise, wounded and rescue (arming, entry, exit, rescue, the first-person view, the session rules), standing decisions, known gaps |`

The `render-physics-anim.md` row gains "full-body gestures"; `actor-avatar-npc.md` row: no change needed.

## (c) Inbound links to deleted sources (outside files package P may edit)

| File | Link to | Replace with |
|---|---|---|
| `docs/gamma/mods/useful_idiots.md` ≈88 ("design: … §7") | `xrr_literal_zero_player_test.md` | `[player_sync.md](../../guides/player_sync.md#literal-player-ids)` (package G) |
| `docs/gamma/nito_pack_triage_2026-09-21.md` ≈876 | `docs/designs/features/xrr_peer_faction_goodwill.md`, "implemented outside this branch" | `docs/guides/player_sync.md#goodwill-and-relations`; drop "implemented outside this branch" (merged) (package G) |
| `docs/gamma/nito_pack_triage_2026-09-21.md` ≈1150 | `docs/designs/avatar/xrr_literal_zero_player_test.md:376-379` | `docs/guides/player_sync.md#literal-player-ids` (package G) |
| `docs/gamma/SUPPORT_STATUS.md` Killing Friends row ≈167 | "(plan `xrr_peer_faction_goodwill.md`)" | "(`guides/player_sync.md#goodwill-and-relations`)" (package G) |
| `docs/guides/item_sync.md` ≈499, end of the condition paragraph | "See also [xrr_peer_vitals_via_cse.md](…)" | "See also [player_sync.md](player_sync.md#health-and-vitals)." (package I, whose guide is being rewritten now: check the line still exists) |
| `docs/journeys/xrr_wounded_rescue_impl_results.md` ≈3 header | `xrr_wounded_rescue.md` | `[player_sync.md](../guides/player_sync.md#wounded-and-rescue)` (no owner; out-of-scope doc, governing session's call) |
| `docs/plans/docs_cleanup_scope.md` §2 rows | all P sources | inventory, governing session's call |
| `docs/guides/player_sync.md` (two links) | `audits/xrr_isstalker_avatar_sweep.md` (package E's, not deleted yet) | left as is; repoint to `../engine/actor-avatar-npc.md#class-tests` when E deletes it |

`git grep` over the whole repo found no hits in `.claude/`, `tools/` or code.

## (d) Memory edits

**`project-rescue-first-person-leer.md`.** New description: "Leer's rescue clips (FP hands + 3rd-person
kneel): committed cc88cc3dd, verified in-game; open: D4 HoC asset rights before shipping". New body:

> Mechanism: `docs/guides/player_sync.md` "Wounded and rescue" (first-person layer, hold lifecycle, assets).
>
> Open:
> - D4: confirm with Leer that the Heart of Chernobyl injector models and three texture sets may be
>   redistributed, and who to credit. Blocks shipping, not testing.
> - `volatile bool s_hold_was_valid` (`sync/xrr_wounded.cpp`): the Release-AVX LTCG build folded its reads
>   to false; fixed by `volatile` + a forced full rebuild together, so which one fixed it is unknown. Do
>   not drop `volatile` without a clean-build test (also in `code_issues_to_revalidate.md`).
>
> **How to apply:** a re-export of Leer's HUD models must reference `xrr_hoc_medkit_hud` alone; a missing
> motion ref is fatal at model load.

(The tilt-sign / degree-reading item is dropped: the user confirmed both in-game.)

**`project-outfit-change-gesture.md`.** New description: "Outfit-change gesture (Leer's clip as a
torso-only overlay) committed 247dd6de9, verified; open: join-restore masking, eat/use overlay re-check,
first-join spurious dress". New body:

> Mechanism: `docs/guides/player_sync.md` "Gestures" (outfit change). Tooling:
> [[reference-omf-animation-tooling]] (`rebake_root.py` also flips a keyed `bip01` translation; Leer's
> source kept as `xrr_leer_outfit_src.omf` in `D:\Playground\prison\xRazom-anims\`).
>
> Open:
> - Peer-join restore masking not exercised (`pending_restore().has_pending()` should mask the re-wear).
> - Re-check eat/use/guitar avatar overlays: `m_xrr_gesture_playing` now also covers a torso overlay
>   (held item hidden, aim bend off) and their deadline moved.
> - Watch for a spurious dress on a fresh peer's first join (no restore) and on the first poll after a
>   level change if the outfit slot fills after the baseline seeds.
> - Declined for now: gear hooks waking the 4 Hz equipment poll on the next frame.

**`project-peer-progress-credit-design.md`.** User (D6): drop the pointer. New description: "Unbuilt
proposal: anchor peer kill credit at CEntityAlive::Die + a Lua stat-key query; never written up as a doc".
New body:

> What exists is in `docs/guides/player_sync.md#the-players-record` (drift as the rank/rep chokepoint,
> counters as Lua state, the known counter gaps).
>
> Open, memory only:
> - Proposal (not agreed): anchor kill credit in C++ at `CEntityAlive::Die` (the killer is in scope at
>   `xrr_on_entity_die`); classify through a Lua query returning stat keys, read at call time. The heli
>   wrapper stays (`CHelicopter` never reaches `CEntityAlive::Die`; same for `CPhysicObject` boxes).
> - Open questions it listed: bridge widening vs a sibling function, the Lua-error fallback, deferring
>   `boxes_smashed` / `enemies_surrendered`.
>
> **Why:** future credit work must not re-add per-callback Lua wrappers.
> **How to apply:** if the user approves, write the design first (`docs/designs/`), then implement.

**`project-gamma-triage-2026-10-09-fixes.md`**, the "Review findings deliberately NOT applied" sentence
becomes:

> Review findings deliberately NOT applied: the take guard misses raw `alife():release` (mark s_rel_now
> inside xrr_on_alife_actor_item_release); CLAUDE.md has no stated exception for the shared mute file.
> The progress poll's has_pending stall is a known gap in docs/guides/player_sync.md. The peer crash
> itself (GAMMA ui_inventory context-menu "Use" on a consumed item → nil into actor_on_item_before_use)
> was left unfixed, guard decision still open.

**`project_proxy_to_avatar_naming_sweep.md`.** Drop the "How to apply" sentence about the dead
`"stalker_xrr_proxy"` compares (they were removed in 817bc7148; the guide never listed them). Keep the
rest; point it at `docs/guides/player_sync.md` "Decisions that stand".

**`project-peer-state-freshness-after-1-4.md`.** No change (its subject is `session_lifecycle.md`).

**`MEMORY.md` index lines** to match: the rescue line ("Rescue animation (Leer)") becomes "— Leer's FP +
3rd-person rescue clips, committed cc88cc3dd, verified; D4 (HoC rights) open before shipping."; the
credit-design line becomes "— unbuilt kill-credit proposal (death anchor + Lua query); awaiting sign-off."

## (e) Suspected code defects

Rows for `code_issues_to_revalidate.md`. Reasoning in the named ledger's §8b.

| Issue | Where | Status | Found by |
|---|---|---|---|
| The disguise exposure's reputation hit is likely always 0: `XrrDisguiseExposePenalty` passes a faction name to `change_factions_community_num`, which takes an id, so the Lua errors before the reputation line (vanilla `expose_actor` fails the same way) | `xrr_patch_disguise.script` `disg_lua_expose_penalty`, `sync/xrr_disguise_sync.cpp` | inferred from luabind overloads, no log evidence; user has not seen it either way | P |
| `fighting_with_actor_npcs` is never written for an avatar: the host raises `npc_on_fighting_actor` for it but fills no table, so companions and `is_enemy_fighting_actor` condlists miss NPCs fighting a peer | `xrr_patch_common.script` / vanilla `xr_combat_ignore` reader | confirmed in code; moderate impact in GAMMA companion play | P |
| The condition blob is not flushed at disconnect: `send_final_peer_reports` flushes pstor and m_data only, so up to 5 s of radiation, wounds and satiety is lost | `net/xrr_net_manager.cpp` `send_final_peer_reports`, `xrr_condition_report_flush` | confirmed in code; low | P |
| `PEER_PROGRESS` stalls while the peer is dead with an equip pending: `xrr_peer_progress_poll` waits on `has_pending()`, and `try_deferred_equip` returns early while dead, so the host's totals miss the peer's own credit until it lives again | `sync/xrr_peer_report.cpp` `xrr_peer_progress_poll`, `player/xrr_pending_restore.cpp` | confirmed shape; impact unmeasured; low–medium | P |
| `stashes_found` is credited to the host when a stash is cleaned for a peer | `xrr_net_server.script` `xrr_on_stash_cleaned` | memory claim, function present, caller context not traced; medium-low | P |
| The rescue relay forwards `RESCUE_REQUEST` / `RESCUE_RESULT` to netids read from the payload, not the sending connection | `sync/xrr_wounded.cpp` `xrr_wounded_handle_msg` | confirmed in code; low (a forged request can only revive a downed player) | P |
| `volatile bool s_hold_was_valid` may mask a stale-obj build artefact rather than an LTCG miscompile; never root-caused | `sync/xrr_wounded.cpp` | medium; revalidate with a clean build without `volatile` | P |
| The first-person injector skin is picked at `begin_hold` but the medkit spent is `cheapest_medkit()` at completion, so they can differ if the inventory changes mid-hold | `sync/xrr_wounded.cpp` `xrr_wounded_frame` | confirmed in code; cosmetic | P |
| Redundant server-entity writes: vanilla `CInventoryOwner::SetRank` / `SetReputation` already write the trader CSE, so `xrr_sync_actor_se_progress` and the SE write in `xrr_handle_peer_progress` do nothing new (their stated reasons were wrong and are deleted, see (g)) | `sync/xrr_peer_report.cpp` | confirmed in code; harmless, simplification candidate | P |
| `proxy_section_for_faction` ignores its faction argument; callers still compute one | `player/xrr_peer_proxy.cpp` | dead parameter, cleanup only | P |
| The avatar's weapon is activated from two places (`Activate(active_slot)` and `MirrorRegistry::ensure_weapon`) | `player/xrr_peer_avatar.cpp` `apply_equipped` | design smell, no observed bug; low | P |

## (f) Stale claims in docs other packages own

| Doc | Stale claim | What the code does | Owner |
|---|---|---|---|
| `guides/quest_task_sync.md` "The Bar arena" | "death is vanilla … no revive" in the arena | No arena exemption in `armed()` (`sync/xrr_wounded.cpp`): with two players a lethal arena hit downs. User: downing in the arena is fine, drop the claim | Q (done; governing session) |
| `engine/actor-avatar-npc.md` "co-op lets a save carry the downed state" known gap | Called a gap | Intended (quicksaving out of being downed was the bug) | P made the edit (package E not running) — see (a) |
| `engine/vanilla-game-logic.md` "Goodwill limits and dead fields" | "every row is 0.0 … changes no faction goodwill" | True of the community table, but `sim_squad_scripted:set_squad_sympathy` sets per-character sympathy from squad descriptions (`sympathy = 1` in several base squads): a live writer for those NPCs | E |
| `audits/vanilla_substitution_audit_2026-09-05.md` `REWARD_CAPTURE.inc_faction_goodwill_to_actor` | "unclear — needs a design call"; "the peer sets `is_enemy = RETURN_FALSE`" | The capture is gone: the setter hook shares the host's actual write; the `is_enemy` claim is stale (PA10) | E |
| `designs/avatar/xrr_draftsman_identity_swap.md` §4c | `arti_jamming` `reduce_damage` row | Its registration is commented out (dead) | E |
| `gamma/mods/useful_idiots.md` §3 | May still name the earlier Lua-side searcher as the fix | The fix is the `xrr_rewrites/xrr_useful_idiots.ltx` rewrite | G |
| `gamma/nito_pack_triage_2026-09-21.md` | "implemented outside this branch" for the goodwill work | Merged | G |
| `docs/journeys/xrr_wounded_rescue_impl_results.md` | Hysteresis "exit 0.30 > enter 0.20"; "a wounded player that rides a save load arrives fresh"; "No special [rescuer] anim shipped" | ENTER 0.10 / EXIT 0.20; a save keeps you down; Leer's kneel and FP clips shipped | none (out of scope; later structure step) |
| `net/xrr_net_manager.h` above `send_peer_goodwill` | "On the manager: reads m_live_sent." | `peer_live_sent()` is public (used by `xrr_level_music_sync.cpp`), so the stated reason for the placement no longer holds | C (placement call; comment left as is) |
| `docs/archive/perf-legacy/40_broadcast_micro.md` | `strncmp("stalker_xrr_proxy")` in `xrr_ai_broadcast.cpp` | Removed (817bc7148) | archive (open question 1) |

## (g) Code comments fixed

Comment-only; no behaviour change. Files with other sessions' edits (`xrr_msg_table.h`) were read right
before each edit and only the two rows below touched.

| File | Site | Was | Now | Ledger |
|---|---|---|---|---|
| `src/xrGame/ActorAnimation.cpp` | `Spin1Callback`, `ShoulderCallback` | "proxy parity — see xrr_torso_pitch_active()" | "see xrr_torso_pitch_active()" | pivot |
| `src/xrGame/ActorAnimation.cpp` | `g_SetAnimation`, above `xrr_strapped` | 6 lines incl. "see CXrrPeerAvatar::g_WeaponBones" | 2 lines: slung weapon stays active, body poses empty-handed; who sets `strapped_mode()` | pivot |
| `src/xrGame/ActorAnimation.cpp` | `g_SetAnimation`, above `xrr_relaxed` | 7 lines with "user decision 2026-07-09" | 3 lines, "deliberately not session-gated", no date | pivot |
| `src/xrGame/ActorAnimation.cpp` | above the `xrr_wounded_full_body_clip` call | "crawl / rescuer gesture … for the local player's third-person body and peer avatars alike" | "the wounded crawl (any actor) and the local rescuer's own kneel" | wounded |
| `src/xrGame/Weapon.cpp` | `CWeapon::CheckForMisfire` | "peer proxies (host side) and mirror NPCs (peer side)" | "peer avatars and mirror NPCs" | pivot |
| `src/xrGame/Actor.h` | `m_xrr_wounded` | set on avatars too; drives the crawl override; "always false solo" | local actor only (avatars carry `XRR_MSTATE_WOUNDED`); gates crawl speed, sprint/jump, vehicle attach/exit; `xrr_wounded_debug` forces it | wounded (PW8) |
| `src/xrGame/xrRazom/core/xrr_engine_bridge.h` | "Wounded / rescue-teammate" block header | "Every seam below is inert unless armed (≥ 2 connected players, or xrr_wounded_debug)" | "The xrr_wounded_* seams are inert unless armed: a session with ≥ 2 players and the xrr_rescue rule on, or xrr_wounded_debug" (the block also holds gesture/goto decls that run regardless) | wounded |
| `src/xrGame/xrRazom/net/xrr_msg_table.h` | `PEER_CONDITION` row | "hunger/thirst/sleep" | "condition blob (satiety, thirst, sleep, boosters, radiation, wounds)" | vitals |
| `src/xrGame/xrRazom/net/xrr_msg_table.h` | `RELATION_SYNC` row | "community goodwill + rep/rank after the cascade" | "the avatar's community goodwill vector + NPCs' personal goodwill toward it" | goodwill (PR1) |
| `src/xrGame/xrRazom/sync/xrr_peer_report.cpp` | above `xrr_sync_actor_se_progress`; in `xrr_peer_progress_poll`; host branch of `xrr_handle_peer_progress` | three reasons ("refresh … on save", "kill cascade climbs the client", "leaderboard reads the SE, which spawn seeds only once") | deleted: all three are false (PR7); the redundancy is in (e) | rep/rank |
| `src/xrGame/xrRazom/player/xrr_player_sync.cpp` | above `derive_player_mstate` | "… or a joiner loses the high-bit extensions until a delta happens to carry AI_FLAGS" | "Both PLAYER_STATE writers use this, so the join seed carries the high-bit extensions too." | PR 26 |
| `xrRazom/gamedata/configs/xrr_rewrites/xrr_useful_idiots.ltx` | header | "Upstream one-token fix requested (== AC_ID); when it lands, delete this file." | "If the mod changes the compare to == AC_ID, both rewrites stop matching (INSTALL FAILED); then delete this file." | literal zero |

| `src/xrGame/xrRazom/sync/xrr_wounded.h` | `XrrWoundedCause` / `XrrWoundedReason` | "ENTER cause / EXIT reason bytes (news + log flavour only)." | "ENTER cause (log only) / EXIT reason (news + log) bytes." (`news_remote_enter` drops the cause) | review R40 |

Not fixed: `xrr_net_manager.h` `send_peer_goodwill` placement reason (package C, see (f));
`relation_registry.cpp` include comment (harmless).

## (h) User's answers about in-game status

Asked 2026-10-30, one batch. **User: all 14 test items were run in-game**, so no † carries over.
D1 → downing in the arena is fine: drop the "arena keeps vanilla death" decision (here and in
`quest_task_sync.md`, see (f)). D2 → unknown: suspected defect, see (e). D3 → keep `xrr_relaxed`,
recorded as a decision. D4 → drop the recipe step. D5 → clip speeds final; knife prop dropped. D6 → drop
the pointer.

Avatar:
1. Spinning several full turns: no torso snapping on the observer since the yaw-normalize fix. → ___
2. A holstered weapon shows slung on the avatar's back, with the holster/draw gesture (not a teleport). → ___
3. Literal-zero sites on the host: a peer's stealth kill judged silent; a squad that watches a peer kill
   its member turns hostile to that peer; a peer's friendly kill costs only the peer goodwill. → ___
4. Vitals since health moved to `WORLD_CREATE`: quit at half health → rejoin at half; died → rejoin
   finishes the load then dies normally; host save with a peer dead → its `load_last_save` back at 1 %, no loop. → ___

Record and goodwill:
5. After a rejoin the peer's PDA shows its saved rank, reputation and money; its ranking row updates on a rank gain. → ___
6. A peer's sympathy kill / fight help raises its reputation (`[progress] fwd` on the host). → ___
7. Goodwill: negative goodwill on a peer survives a transition and a reload; a dialog goodwill reward
   (host- and peer-run) lands once on both; a reward during a peer's transition reaches it; a
   disconnected peer gets none on rejoin. → ___
8. `net_cl_interpolation 0` with two or more peers since the pin. → ___ (low priority)

Wounded and rescue:
9. A player joining while someone is down sees them crawling with the red tint. → ___
10. Two-rescuer race (one medkit spent, the loser keeps theirs). → ___
11. A save taken while downed loads downed. → ___
12. Options: live grey-out of the medkit row; `xrr_rescue` switched off while a peer is down stands it up at low HP. → ___
13. First person §9 checks: rescuer downed/killed mid-hold; peer disconnects mid-hold (nothing stays
    locked/zoomed); `xrr_rescue_medkit` off (general injector, nothing spent); F while reloading arms
    once the hands free. Also: 25° tilt sign and injector angle right? → ___
14. Loot gesture: "downed while kneeling, the crawl wins" and Redone `auto_loot_all`. → ___

Decisions (intent):
- D1 PW5 Bar arena: should the arena keep vanilla death (code is missing the exemption), or is downing
  in the arena fine (drop the decision)? → ___
- D2 PR5 Disguise exposure: has a peer ever been seen losing reputation on exposure? If unknown, list
  as a suspected defect. → ___
- D3 The `xrr_relaxed` stance changes the solo third-person body too (not session-gated). Keep, as a
  recorded decision? → ___
- D4 Literal-zero recipe step "file the `== AC_ID` fix with the mod author": keep or drop? (We never
  contact upstream; mod authors are a separate question.) → ___
- D5 Loot gesture: clip speeds final? Knife prop during skinning wanted? → ___
- D6 `project-peer-progress-credit-design.md` points at `docs/plans/xrr_peer_progress_credit.md`, which
  was never committed. Does it exist somewhere, or drop the pointer? → ___

Asked after the review: R5 → the outfit-change gesture playing in solo is deliberate (recorded beside
the relaxed stance in Decisions). R33 → keep "the exposure's goodwill hit stays dead" as a decision.

## (i) Unresolved

- **Guide length.** 1142 lines, about the same as `session_lifecycle.md`. The writer kept every ledger
  fact; the review's cut candidates (R7, R22, R31, R46) are applied. A further cut would drop facts, not
  wording: governing session's call.
- **R43 (applied in part).** The three wounded code issues (payload-netid rescue routing, the
  `volatile s_hold_was_valid`, first-person skin vs spent medkit) are rows in (e); only the cosmetic one
  is also in the guide's "Accepted cosmetic gaps". If (e) is not applied to `code_issues_to_revalidate.md`,
  the other two need a Known gaps line.
- **R33 (dropped on purpose).** "Drift from before the fix is not repaired" is history, so it was left
  out.
- **Torch paragraph (governing session's input from package I).** Checked against `xrr_pending_restore.cpp`
  and `xrr_callbacks.script` `xrr_restore_head_torch`, then folded under Equipment; night vision is a
  Known gaps line; the bolts link sits with the bolt-throw paragraph. "Detector-slot devices stay
  cosmetic" was not folded, since it is `item_sync.md`'s prop rule.
- **Ledger errors caught by review** (ledgers left as is, deleted with the folder): the goodwill ledger's
  "a depth counter, because the apply nests" (R29), and the "news + log" use of the ENTER cause (R40).
