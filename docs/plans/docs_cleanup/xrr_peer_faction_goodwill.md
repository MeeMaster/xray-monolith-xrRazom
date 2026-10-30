# Ledger: docs/designs/features/xrr_peer_faction_goodwill.md

Package P, cluster 2. Target `docs/guides/player_sync.md`, section "Faction, goodwill and disguise" →
"Goodwill and relations". `RS` = `src/xrGame/xrRazom/sync/xrr_relation_sync.cpp`; `RR` =
`src/xrGame/relation_registry.cpp`; `PP` = `src/xrGame/xrRazom/player/xrr_peer_proxy.cpp`; `NM` =
`src/xrGame/xrRazom/net/xrr_net_manager.cpp`; bare `*.script` = `xrRazom/gamedata/scripts/`.

## 1. Verdict

**FOLD → `guides/player_sync.md` (Goodwill and relations).** All four steps (D1–D8) are built:
engine-setter hook in `RR`, host share / peer forward in `RS`, `PEER_GOODWILL` row in
`xrr_msg_table.h`, `ClearRelations` at avatar respawn (`PP` `restore_peer_session_state`), signed
values end to end, full-vector `RELATION_SYNC`, the Lua goodwill capture removed from
`REWARD_CAPTURE` (`xrr_patch_quest_story_effects.script`, comment "Goodwill has no capture"), no
`xrr_proxy_apply_quest_goodwill` left in the tree, the own-scope binding and its two users. The guide
already has the share/forward core; it lacks the own-scope sources, the restore clear, the signed
model, the live gate and the decisions. Nothing unbuilt remains, so no TRIM.

## 2. Facts to fold

### The hook
- Every live community-goodwill write ends in `RELATION_REGISTRY::SetCommunityGoodwill` (absolute)
  or `ChangeCommunityGoodwill` (relative, calls `Set`) in `RR`; both call
  `xrr_on_community_goodwill_written(community, to, value, is_delta)` (`RS`) **after** the write.
  `Change` holds `XrrCommunityGoodwillChangeScope` (`xrr_engine_bridge.h`) across its inner `Set`, so
  that `Set` does not report and the write travels once, as its requested delta. **[missing]** (the
  guide names the function but not where it sits or the delta/set rule).
- Why a depth counter, not a flag: the host's apply calls `Change(avatar)` inside the hook, whose
  nested `Set` would consume a flag (`s_change_depth`, `RS` anon namespace). **[missing]** — decision-
  grade detail; one line.
- A relative write travels as its delta, so players holding different values each gain the same
  increment, clamped on their own; an absolute write travels as its value. **[missing]**.
- Three counters in `RS`: `s_change_depth` (inside `Change`'s inner `Set`), `s_own_depth`
  (`XrrOwnGoodwillScope`, own-scope), `s_apply_depth` (`GoodwillApplyScope`: xrRazom's own writes — the
  restore, the `RELATION_SYNC` apply, the avatar share — never re-report). **[missing]**.
- A write whose target is an avatar id is not shared or forwarded: outside an apply scope it is logged
  (`[xrRazom][goodwill] … -> avatar …`) with a Lua traceback (`log_lua_traceback`, one `Msg` per
  line), so a stray writer names itself. **[missing]**.
- Early outs: delta 0; community outside `CHARACTER_COMMUNITY::GetMaxIndex()`; no session or level.
  **[missing]** (minor; could stay out).

### Host side
- A write toward the host actor is **shared** unless inside an own-scope: `share_with_peers` (`RS`)
  applies it to every **connected** peer (`get_player_manager()->peers()`), to the live avatar via
  `apply_to_peer` (needs both a registered host id and the live object — an id can be stale after a
  QuickLoad) then `xrr_request_relation_sync` (coalesced, `REL_SYNC_WINDOW_MS` 250 ms), otherwise to
  that peer's PeerDb row. **[in-guide: Goodwill and relations]** (share to avatar or PeerDb row);
  "connected only" is **[in-guide]** ("every connected peer"); the stale-id check and the 250 ms
  coalescing are **[missing]**.
- The saved-row path bypasses the engine setter, so `write_saved_community_goodwill` (`RS`)
  find-or-appends the entry and clamps **per write** to `community_goodwill_limits` — clamping once at
  restore would turn +3500 then −600 into 2900, not 2400. **[missing]**.
- A disconnected peer's saved row is left alone: a player not in the session does not come back to a
  reward for a story it was not part of. **[missing]** (as a rule; see Known gaps).

### Peer side
- A write toward the peer's own actor goes up as `PEER_GOODWILL` unless it is xrRazom's own apply
  (`s_apply_depth`) or a condlist replay (`in_condlist_replay` reads the Lua global
  `xrr_in_condlist_effects`; only a boolean `true` counts). **[in-guide: Goodwill and relations]**.
- The condlist bracket in `xrr_patch_quest_story_effects.script` seeds the global `false` and runs
  `_orig_pick` under `xpcall` (`condlist_error_traceback`), restoring the globals before rethrowing, so
  an error inside cannot leave forwarding silenced. **[missing]**.
- `in_condlist_replay` is a `lua_getglobal` read at write time, not a call into Lua — not a DLL → Lua →
  DLL loop. **[missing]** (one clause).
- Live gate: `XrrNetManager::send_peer_goodwill` (`NM`) sends only when `!m_is_host &&
  is_session_active() && m_game_loaded && g_pGameLevel && m_live_sent`; `m_game_loaded` closes the load
  window `m_live_sent` alone reads as live. It keeps out the Survival start's −5000
  (`ui_mm_faction_select`, `IsSurvivalMode()` only) and any load-window write. Gated writes log `world
  not live, not forwarded`. **[missing]**.
- The peer keeps its local write for instant feedback; the next `RELATION_SYNC` sets the value from
  the avatar. **[missing]**.
- Wire: `PEER_GOODWILL` = `u8 count`, then per entry `u8 community`, `u8 kind`, `s32 value`; kind bits
  `GW_KIND_SET` (absolute, clear = delta) and `GW_KIND_OWN` (clear = shared) (`RS` anon enum). The
  writer always sends count 1. **[missing]** (one line).
- Host handler `xrr_handle_peer_goodwill` (`RS`): the sender is taken from the connection
  (`netid_by_conn`), not the payload. Own → `apply_to_peer` for that peer only (avatar, else saved row,
  else dropped); shared → written on the host actor, whose hook re-shares it to every peer, the sender
  included. Log `PEER_GOODWILL from '<nick>': … , <outcome>`. **[in-guide]** for shared/own routing;
  sender-from-connection is **[missing]** (worth a clause: it follows the guide's own payload-netid
  rule).

### Own-scope
- `XrrOwnGoodwillScope` (`xrr_engine_bridge.h`) is held across the engine's hit/kill cascade in
  `RELATION_REGISTRY::Action` (`relation_registry_actions.cpp`): the cascade penalises the attacker
  alone. **[missing]**.
- Lua: `XrrWorld():BeginOwnGoodwill()` / `EndOwnGoodwill()` (`xrr_net_script.cpp`), a depth counter.
  The wrap shape is always Begin, `pcall(orig, ...)`, End, rethrow — a raw Begin/call/End leaves the
  scope stuck on the first error. **[missing]**.
- Users: `patch_reset_goodwill_own` (`xrr_patch_common.script`) wraps `game_relations.reset_goodwill`
  on both machines (each machine rolls it for its own actor; reached from `change_faction_relations`
  only under `war_goodwill_reset`); `xrr_patch_killing_friends.script` wraps the GAMMA mod's
  `relation_kill_check` and re-registers it on `npc_on_death_callback` (the registry holds it by
  value). Both wraps are inert outside a session (`XrrIsClient() or XrrIsHosted()`). **[missing]** (the
  GAMMA one is already in `docs/gamma/SUPPORT_STATUS.md`; the guide needs only the pointer).
- A write is shared unless inside an own-scope; an absolute set is not own by itself
  (`game_relations.set_level_faction_community` is an absolute story set and stays shared). The same
  rule on host and peer. **[missing]**.

### Signed values and the respawn clear
- `restore_peer_session_state` (`PP`) calls `RELATION_REGISTRY().ClearRelations(proxy_id)` before
  `xrr_restore_proxy_relations`: nothing unregisters an avatar's `RELATION_DATA` (only
  `CSE_ALifeMonsterAbstract::on_unregister` clears), so a reused id would inherit another avatar's
  entries. **[missing]**.
- No positive-only filter anywhere: `xrr_snapshot_proxy_relations`, `xrr_restore_proxy_relations`
  (`RS`), the sidecar save/load (`XrrPeerDb`, `player/xrr_peer_db.cpp`) and `xrr_send_relation_sync`
  carry signed `s32`. Engine limits are −3000..3000. **[missing]** ("negatives survive" is nowhere in the
  guide).
- `xrr_send_relation_sync` (`RS`) sends **every** community index with the avatar's value, 0 where it
  has none; the peer's `xrr_handle_relation_sync` sets each one under `GoodwillApplyScope`. This
  replaces a clear-then-apply: there is no communities-only clear in the engine, and `ClearRelations`
  would take the actor's personal map with it. **[missing]**.
- The same message then carries up to 128 NPC → avatar personal-goodwill entries (effective
  `GetGoodwill`, so the actor-inherited fallback is included), applied on the peer as mirror → actor
  (`mirrors().set_actor_goodwill`). Community goodwill is sympathy-gated to 0 and mirrors never run the
  hit cascade, so this is how aggro reaches the peer. **[guide wrong: "`RELATION_SYNC` brings the
  avatar's resulting goodwill, rank and reputation back to its peer"]** — it carries community and
  personal goodwill only; rank and reputation are peer-authored and restored by
  `xrr_send_peer_progress_restore` (`restore_peer_session_state`: "RELATION_SYNC would clobber the
  live value"). See PR1.
- Join order: in `restore_peer_session_state` the clear and restore precede
  `xrr_send_community_relations_snapshot` and then `xrr_send_relation_sync`, so a joining peer's first
  full vector is already restored. **[missing]** (one clause).

### Quest rewards
- `QUEST_REWARD` no longer carries goodwill: `REWARD_CAPTURE` has no goodwill entries and the goodwill
  effects stay in `SUPPRESS_ON_PEER` (`xrr_patch_quest_story_effects.script`). Dialog rewards outside
  a condlist run on whichever machine runs the dialog and reach everyone through the hook.
  **[missing]** here; check `guides/quest_task_sync.md` (package Q, done) says the same — it is that
  guide's subject, so player_sync needs one sentence and a link.

### Tracers
- The community-goodwill trace the design named (`xrr_debug_community_goodwill_write`) does not exist;
  the community hook logs itself. `[rel-dbg]` survives as `xrr_debug_goodwill_write` (personal
  `SetGoodwill` sites in `RR`; host only; skips no-op rewrites) and `xrr_debug_log_npc_attitude`
  (once per npc/avatar per 30 s). **[in-guide: Goodwill and relations]** ("kept on purpose; they are
  throttled") — accurate enough; "throttled" is strictly true of the attitude line only, the write line
  is deduplicated. Do not fold the design's function name.

## 3. Decisions worth keeping

None of these is in the guide's Decisions yet, except the cross-faction term.
- **Capture at the engine setter, not in Lua.** `inc_faction_goodwill_to_actor`'s two side changes are
  random (vanilla fact already in `engine/vanilla-game-logic.md` "Goodwill rewards"), so the host's
  roll cannot be recomputed or replayed; measuring around wrapped Lua effects misses any script that
  writes through `change_factions_community_num` directly. Rejected: extend the Lua recompute; measure
  in Lua; a pending list drained per tick (loses writes across avatar release and host load).
- **The avatar is the only source of truth for a peer's goodwill;** the peer's own actor is a display
  copy set by `RELATION_SYNC`.
- **Shared by default, own only inside a scope.** Over-sharing (a per-player host writer nobody scoped)
  is fixed at that source with the scope, never with a filter.
- **Negative goodwill is legal and kept.** Rejected: keeping the old positive-only filter — it hid an
  unidentified −3000 writer and discarded every legitimate negative.
- **Disguise `goodwill_hit` stays dead** (see §8b): making it work would turn it into a shared write.
- **Warfare / Azazel** `set_community_goodwill_for_faction` (absolute writes of the host faction toward
  id 0) are not supported in co-op; shared to a peer of another faction they would be wrong.
- **Shared side effects can push a peer negative.** Vanilla's `> 0` guards on the side changes are
  evaluated on the host actor; a peer at 0 for that faction goes negative. Accepted as the shared model.
- **Restrictor penalties stay shared** (e.g. the mercs' theft penalty in `cit_killers_smart_logic.ltx`).
- (Already in guide) the cross-faction community term in the personal fallback is not compensated.

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| Goodwill gained while a peer is fully disconnected never reaches it (share is connected-only) | yes, by design (`share_with_peers`) | — | guide known gaps |
| Drift from before the fix is not repaired (a save at 750 vs 650 stays) | n/a (no repair code) | — | guide known gaps, one line, or drop |
| The July −3000 writer toward an avatar was never identified; the avatar-reuse candidate is closed by the respawn clear, anything else names itself in the avatar-target traceback | open (diagnostic only) | — | memory open item (needs a run to watch the log) |
| A peer-side writer outside a condlist that the host also runs would apply twice; none found | unknown | — | guide known gaps (one line: watch `forwarded shared` lines) |
| Disguise expose: `goodwill_hit` dead, and with it the forwarded reputation hit (§8b) | inferred | — | `code_issues_to_revalidate.md` + guide known gap if confirmed |
| `send_peer_goodwill` on the manager "because it reads private `m_live_sent`" — a public `peer_live_sent()` exists | yes | — | package C note (placement), §8a for the comment |

## 5. Contradictions (prefix PR)

- **PR1 RELATION_SYNC content.** Guide ("Goodwill and relations"): "`RELATION_SYNC` brings the avatar's
  resulting goodwill, rank and reputation back to its peer." `xrr_msg_table.h` row comment: "community
  goodwill + rep/rank after the cascade". Code: `xrr_send_relation_sync` / `xrr_handle_relation_sync`
  (`RS`) carry the full community vector plus personal NPC → avatar entries; no rank or reputation.
  Settled: code right, guide and table comment stale.
- **PR2 writer placement rationale.** Design D5 and the declaration comment in `net/xrr_net_manager.h`
  ("On the manager: reads m_live_sent"): the writer sits on `XrrNetManager` because `m_live_sent` is
  private. Code: `XrrNetManager::peer_live_sent()` is public (`net/xrr_net_manager.h`) and already used
  by `sync/xrr_level_music_sync.cpp`. Settled: the rationale no longer holds; whether to move the
  writer is package C's call. Not a behaviour issue.
- **PR3 restore clear location.** Design D6: `ClearRelations` "at the top of
  `xrr_restore_proxy_relations`". Code: it is in `restore_peer_session_state` (`PP`), just before the
  call. Settled: same effect, fold the real site.
- **PR4 trace function.** Design D2/§3.3: `relation_registry.cpp` → `xrr_debug_community_goodwill_write`.
  Code: no such function; `xrr_on_community_goodwill_written` replaced it. Settled.
- **PR5 disguise expose penalties (inferred).** Guide Disguise step 3/4: the host "applies the faction
  penalties through `XrrDisguiseExposePenalty` (vanilla's `expose_actor` hits)" and the peer runs "the
  reputation hit". Code: `XrrDisguiseExposePenalty` (`xrr_patch_disguise.script`) calls
  `game_relations.change_factions_community_num(comm, true_faction, goodwill_hit)`, which passes a
  faction name to `relation_registry.change_community_goodwill`'s `int _entity_id`
  (`g_change_community_goodwill`, `level_script.cpp`); luabind cannot match it, the function errors
  before `return`, `xrr_lua_pcall` fails and `disg_lua_expose_penalty` (`sync/xrr_disguise_sync.cpp`)
  returns 0. So the relation hit applies, the goodwill hit does not, and `rep_hit` is 0 on every
  expose. Vanilla `expose_actor` has the identical line before its own `increment_reputation`, so this
  is parity. **UNSETTLED** from code alone (luabind overload behaviour inferred, no log evidence);
  §6 question.

## 6. In-game test status (verbatim-ish)

- Status: "steps 1–4 implemented 2026-09-25 … GAMMA-verified the same day, host + 1 peer: a peer's
  friendly kills reached its avatar as own (−140 dolg each, host untouched); a host Duty task reward
  shared +50 dolg and its random −34 csky side effect to both. The rest of §7 is untested."
- `docs/gamma/SUPPORT_STATUS.md` Killing Friends row test: "as peer, kill a neutral — only the peer
  loses goodwill and keeps it after a level transition; as host, kill one — only the host loses it."
- Questions for the user (each yes/no):
  1. Has negative faction goodwill on a peer been seen to survive a level transition and a reload?
  2. Has a dialog goodwill reward (e.g. Marsh Ecolog / Clear Sky / Mercs) been run once by the host and
     once by a peer, with both PDAs gaining the same amount once?
  3. Has a host reward landing while a peer was mid-transition reached that peer?
  4. Has a fully disconnected peer been confirmed NOT to receive a host reward on rejoin?
  5. Has a peer joining or transitioning mid-session been confirmed to leave the host's goodwill
     untouched (live gate)?
  6. With `war_goodwill_reset` on, have peer and host kills been confirmed to touch only the killer's
     goodwill?
  7. Has the "keeps it after a level transition" half of the Killing Friends test been run?
  8. Has a peer ever lost reputation on a disguise exposure (PR5)? A host log line `disguise expose: …
     rep_hit=0` would settle it.
  9. Has the avatar-target traceback (`[xrRazom][goodwill] … -> avatar …`) ever fired, naming a −3000
     writer?

## 7. Drop list

- §1 symptom narrative (650 vs 750 merc report), §2 "how goodwill reaches a peer today" (pre-fix
  pipeline), §3.1–3.4 findings as findings (the vanilla side-effect fact is already in
  `engine/vanilla-game-logic.md`), §3.5 writer census beyond the decisions, §6 steps, §7 test plan (to
  §6 questions), §5 risks beyond the kept decisions.
- Origin commit `3480c054a` and the July investigation story.
- Every `file:line` reference and the proto numbers (105/107/108).
- `xrr_debug_community_goodwill_write`, `xrr_proxy_apply_quest_goodwill`, `gw_from`,
  `gw_by_tasker_id`, the `reward_goodwill` parse — all gone from the tree.

## 8. Code findings

(a) Wrong code comments:
- `src/xrGame/xrRazom/net/xrr_msg_table.h`, `RELATION_SYNC` row: "community goodwill + rep/rank after
  the cascade" → "community goodwill (full vector) + NPCs' personal goodwill toward the avatar".
- `src/xrGame/xrRazom/net/xrr_net_manager.h`, above `send_peer_goodwill`: "On the manager: reads
  m_live_sent." — the stated reason no longer holds (`peer_live_sent()` is public). Correct text depends
  on package C's placement call; at minimum drop the justification.
- `relation_registry.cpp` include comment "xrRazom: proxy personal-goodwill fallback" — the header now
  also serves the community hook and the change scope; harmless, optional.
- No doc-path citations in the code this source touches.

(b) Suspected defects:
- **Disguise expose reputation hit is always 0** (`XrrDisguiseExposePenalty`,
  `xrr_patch_disguise.script` → `disg_lua_expose_penalty`, `sync/xrr_disguise_sync.cpp`). Medium-sure
  (luabind overload inference, as the design itself labels it). Vanilla parity: vanilla's
  `expose_actor` errors at the same line before its reputation hit. If it is to stay dead, the clean
  shape is to drop the `change_factions_community_num` call so the reputation hit actually returns —
  but that changes behaviour vs vanilla; user's call.
- Avatar-targeted community writes outside an apply scope are logged but still land on the avatar
  (they are written before the hook). Intended (diagnostic), not a defect.

## 9. Stale claims in other docs

- `docs/audits/vanilla_substitution_audit_2026-09-05.md` (package E), row
  `REWARD_CAPTURE.inc_faction_goodwill_to_actor`: "peer gets only the primary delta … **unclear** —
  needs a design call" — answered: the capture is gone, the setter hook shares the host's actual write
  side effects included.
- `docs/engine/vanilla-game-logic.md` (package E), "Goodwill limits and dead fields": "every row is 0.0
  … so it changes no faction goodwill" — true of the community table, but `sim_squad_scripted:
  set_squad_sympathy` sets per-character sympathy from squad descriptions (`sympathy = 1` in several
  base squads), so the cascade is a live faction-goodwill writer for those NPCs. Add the exception.
- `docs/gamma/SUPPORT_STATUS.md` Killing Friends row: "(plan `xrr_peer_faction_goodwill.md`)" — repoint
  to `guides/player_sync.md#goodwill-and-relations` at close-out.
- `docs/gamma/nito_pack_triage_2026-09-21.md` "Deferred … to the peer faction goodwill work
  (`docs/designs/features/xrr_peer_faction_goodwill.md`, implemented outside this branch)" — repoint;
  "outside this branch" is stale (merged).
- `docs/README.md` row for this doc — removed at close-out.
