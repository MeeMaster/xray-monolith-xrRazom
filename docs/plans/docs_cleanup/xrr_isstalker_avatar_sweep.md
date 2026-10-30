# Ledger: `audits/xrr_isstalker_avatar_sweep.md`

Package E, phase 1. Target: `docs/engine/actor-avatar-npc.md` → `### Class tests` (keep the heading
name; `guides/player_sync.md` links `#class-tests`).

## Verdict

**ABSORBED → `engine/actor-avatar-npc.md#class-tests`, confirmed.** The sweep was implemented in
`6c804e861` (feat(avatars): IsStalker sweep) and reworked since (`1819f105b` kill tracker; PAW
switched off in session; faction-ID patch removed). Class tests already holds the core (the
`IsStalker` / `character_community` split, the scoped swap, the death-dispatch patch, two
keep-excluding gates). It lacks the CSE rule, the reachability facts, the other patched gates,
and the deliberately-unfixed sites. The per-site counts, lens method, and GAMMA profile-resolution
statistics are audit history: drop them.

Tested status (from the commit body and the audit): **user-verified in-game**: the PDA
rankings board (after the rework) and peer mutant-kill gossip. **Untested (†)**: the faction-relation
change on a peer kill, the death-dispatch re-raise and the no-double-count claim (gate G1), the
kill-tracker name (G3), the stealth parity (G4), the solo regression check (G5). Runtime-observed once
(2026-08-16 diag log line, quoted in the audit, the probe is gone): avatar CSE clsid = `clsid.xrr_avatar`,
and `alive` / `rank` / `character_name` on it resolve nil.

## Facts to add (anchor → where in Class tests)

1. **One registration backs both class identities.** `ADD(CXrrPeerAvatar, CSE_ALifeCreatureActor,
   CLSID_XRR_PEER_AVATAR, "xrr_avatar")` (`src/xrServerEntities/object_factory_register.cpp`), so
   `se_obj:clsid()` is `clsid.xrr_avatar` as `obj:clsid()` is. Every `IsStalker(nil, se_obj:clsid())`
   alife sweep (e.g. vanilla `pda.calculate_rankings`, repo-root `aaaa_script_fixes_mp.script`'s
   override of it) therefore also rejects the avatar. → first paragraph, after "`XRRAVATR`, is none of
   them".
2. **Read avatar state through the client object, never the CSE.** The avatar CSE serves none of the
   trader/creature luabind methods (`alive`, `rank`, `character_name` resolve nil), so a Lua `se:` call
   on it errors; C++ `smart_cast` is unaffected. Anchors: `avatar_entry_obj` (`xrr_patch_pda.script`)
   and the comment on `_G.XrrAvatarAwareCall` (`xrr_patch_common.script`). Consequence for the swap:
   never let a swap admit an avatar into vanilla/mod code that then calls CSE methods on it — the
   reason `xrr_patch_kill_tracker.script` wraps only `ish_kill_tracker.safename`, not `new_kill`
   (whose `kse_obj:character_name()` branch errors on the avatar CSE). → new paragraph after the
   `XrrAvatarAwareCall` bullet. Runtime-observed once, not re-checked.
3. **Where an avatar can reach an `IsStalker` gate.** No Lua binder (`xrr_core.bind_avatar` is
   empty), so it is never in `db.OnlineStalkers` or the natural `db.storage` (the host's heli-poll
   stub, `heli_sync_proxy_targets`, is the exception). Its CSE is in the live alife registry on both
   machines (`flCanSave` excludes it from saves only), so `alife():object(i)` sweeps meet it, as do
   `level.object_by_id`, death/hit `who`, zone `obj`. → short paragraph before "Some vanilla
   `IsStalker` gates are correct". (The binder and `can_save` facts are already in "The peer avatar";
   link, don't repeat.)
4. **Host/peer asymmetry.** On a peer only the other players are avatars; mirrors keep their real
   clsid, so `IsStalker` is right for them. AI-side streams run only on the host, which is why the
   patched gates are host-side. → same paragraph as 3.
5. **The other patched gates** (all in `xrr_patch_common.script` unless named; each engages only when
   `XrrPlayers():IsPlayerDummy` holds for the killer/target). → extend the "Other gates are patched"
   paragraph into a list:
   - `patch_motivator_death_dispatch`: after the original `motivator_binder.death_callback`, re-raises
     `npc_on_death_callback` and sets `death_time` (`game.get_game_time()`) as well as `death_by_id`.
     Vanilla's own dispatch stays gated out, so a listener sees the death once. †
   - `patch_game_relations_avatar_killer`: wraps `game_relations.online_npc_on_death` in the swap and
     re-registers it on `npc_on_death_callback` (vanilla registers it by function value). †
   - `patch_dynamic_news_avatar`: class patches of `DynamicNewsManager:monster_on_death_callback` and
     `:RadioInHeli`; the manager registers `self`, so a class patch covers the GAMMA override too.
     Mutant-kill gossip user-verified. On a peer both are stubbed out (`xrr_patch_client.script`).
   - `patch_combat_ignore_proxy_bypass` → `xr_combat_ignore.is_enemy`: the dummy bypass dispatches
     `on_enemy_eval` under the swap and honours `flags.override` before its relation check. The
     vanilla body it skips is `on_enemy_eval`'s only dispatch point, so without this every mod hooking
     it (truce zones, alliances, companion protection; e.g. `xrr_patch_rostok_peace_zone`,
     `xrr_patch_pba`) is inert for peers. On a peer `is_enemy` is relation-only
     (`xrr_patch_client.script`), so `on_enemy_eval` never fires there. †
   - PDA rankings (`xrr_patch_pda.script`): vanilla `calculate_rankings` runs untouched; the
     `on_game_start` wrapper then inserts each live avatar into the visible slice by
     `character_rank()`. `on_ranking_request` builds avatar rows and counts the peer's place through
     `avatar_entry_obj`. Routing avatars through the CSE sweep is the rejected first attempt (see
     Decisions). User-verified.
   - GAMMA, one patch per mod, each a no-op without its mod: `xrr_patch_kill_tracker.script`
     (`ish_kill_tracker.safename` under `XrrAvatarAwareCall`) †; `xrr_patch_stealth.script`
     (`visual_memory_manager.get_visible_value`, gated on `stealth_mcm`; the engine looks the functor up
     by name per call, so no re-registration) †.
6. **More keep-excluding gates worth naming** (add to the "correct as they stand" list):
   - `xr_corpse_detection` corpse scan (`IsStalker(obj) or IsMonster(obj)` on dead objects): admitting
     an avatar would queue a downed player's body and end in `corpse:transfer_item` — an NPC stripping
     the player.
   - `xr_motivator.motivator_binder` hit-side `IsStalker(who) and who:alive()` gate: inert in vanilla.
   - `bind_heli.heli_binder` and `bind_physic_object` killer branches: peer credit has its own path
     (`patch_heli_kill_attribution` for helis). Do NOT carry the audit's "credited from C++
     `xrr_rpc_npc_hit.cpp`" reason — see contradiction E-IS5.
   - `xrs_facer` (and repo-root `aaaa_script_fixes_mp.script`'s copy): `IsStalker` is not the binding
     constraint, `xrs_facer.check_enemy` refuses an avatar regardless.
   - `IsStalker` is the only `Is*` helper in `_g.script` that names actor clsids; the base scripts'
     direct `clsid.actor` checks (e.g. `utils_obj.is_actor`) are real actor-identity tests.
7. **`character_community` patch nuance.** `patch_character_community_avatar` returns
   `obj:character_community()` only when non-empty, else falls back to vanilla (→ `"monster"`). The
   avatar carries `actor_<faction>` (it tracks the disguise outfit; armour-less reads `actor_stalker`),
   matching vanilla's raw return for the real actor. → the first bullet under "xrRazom fixes the two
   differently".
8. **Class lesson for mods.** A mod that keys a table by plain faction names drops avatars even after
   an `IsStalker` fix, because the avatar's community is `actor_*`; `xrr_patch_meet`'s
   `player_faction` strips it (already in "Meet, talk and conditions" — cross-link). → one sentence.

## Decisions worth keeping (→ a Decisions note under Class tests)

- **No global `IsStalker` patch.** Many vanilla gates must keep excluding the avatar, several as
  safeguards (corpse looting, divergent second credit). Per-site wrappers through the one primitive
  `XrrAvatarAwareCall`.
- **The low-confidence AI sites stay unfixed until a tester reports the behaviour**:
  `xr_danger.npc_on_hear_callback` (already in the actor-anchored table), `xr_camper`
  `action_patrol:process_danger` (urgent-danger test on `best_danger_object`), `mob_camp:select_state`
  (`h.who` gate). Add the last two as known gaps.
- **Rankings via the client object, not the CSE sweep**: the first implementation (avatars through the
  vanilla sweep) crashed `on_ranking_request` at `se:alive()` and left the peer's board empty.
- **The faction-ID card was dropped** (user's call, no demand): three attempts failed to render;
  `factionID_hud_mcm` stays unhandled. Keep one line, no postmortem.
- **GAMMA target-ID mods are one class**, handled with the shared primitive, one patch file per mod.

## Open items and where they go

| Item | Goes to |
|---|---|
| `xr_camper` `action_patrol:process_danger` and `mob_camp:select_state` reject a peer (low confidence, unproven) | Class tests known gaps (with `npc_on_hear_callback`, already listed) |
| GAMMA `factionID_hud_mcm` `actor_on_update`: no faction-ID card on a teammate (decided not to fix) | Class tests known gap, or `gamma/INVESTIGATION_RESULTS.md` if that package prefers |
| Milspec kill log: `ish_kill_tracker.new_kill` takes `kname` from the patched `safename`, but `IsStalker(killer)` still fails, so `k_comm` stays "The Zone" and `ktyp` 0 for a peer killer | code_issues row (below) |
| PAW reticle / waypoint pin on a teammate: no longer patched; `xrr_patch_paw.switch_off_in_session` turns PAW off in a session. Whether the reticle (`ui_paw_reticle`) is fully stopped by `unregister_all_callbacks` was not traced; the audit noted `npc_ident` is absent in GAMMA so the reticle id layer is inert there | nothing (note only); `coop_ui.md` already owns PAW |
| Transient `IsPlayerDummy` false for a live avatar id (one log line in the faction-ID attempt: `cleared: to=30163`) | code_issues row (below), low |
| Gates G1, G3, G4, G5 never run | † on the Class tests paragraphs above |

Proposed rows for `docs/plans/code_issues_to_revalidate.md`:

| Issue | Where | Status | Found by |
|---|---|---|---|
| Milspec PDA's kill log credits a peer kill with the peer's name but community "The Zone" and killer type 0: `xrr_patch_kill_tracker` wraps only `safename`, so `new_kill`'s `IsStalker(killer)` branch still fails for an avatar (wrapping `new_kill` errors on the avatar CSE) | `xrr_patch_kill_tracker.script`; GAMMA `ish_kill_tracker.script` `new_kill` | read in code, not run; cosmetic | E |
| `XrrPlayers():IsPlayerDummy(id)` read false for a live avatar id once (faction-ID probe, crosshair still on the avatar) | `XrrPlayers():IsPlayerDummy` | one log line, unexplained, never reproduced; low | E |

## Contradictions (doc-says / code-does)

Audit vs code (the audit is stale; write what the code does):
- **E-IS1** Audit: `xrr_patch_kill_tracker` re-registers `new_kill` on both death callbacks and wraps
  `safename`. Code: `safename` only; `1819f105b` removed the `new_kill` wrapper (the swap drove it into
  `kse_obj:character_name()` on the avatar CSE). Settled: code right.
- **E-IS2** Audit: `xrr_patch_paw.script` patches `ui_paw_reticle.IsValidTagTarget` / `GetTargetName`
  and `valid_waypoint_target`. Code: no `IsStalker` handling; PAW is switched off in a session
  (`switch_off_in_session`). Settled: code right.
- **E-IS3** Audit/commit: `xrr_patch_faction_id.script` exists. Code: file absent (removed; the audit's
  own note says so). Settled.
- **E-IS4** Audit: `patch_combat_ignore_proxy_bypass` suppresses `on_enemy_eval`; `xrr_patch_pda`'s
  comment contradicts its code. Code: both fixed (`is_enemy` dispatches `on_enemy_eval`; the
  rankings comment in `on_game_start` matches). Settled.
- **E-IS5 (unsettled, minor)** Audit: keep-excluding `bind_monster` / `bind_heli` /
  `bind_physic_object` because "the peer's counter is already credited authoritatively from C++
  (`xrr_rpc_npc_hit.cpp`)". Code: `xrr_rpc_npc_hit.cpp` sends no stat increment; rank/reputation credit
  is drift (`forward_progress_delta`, per `guides/player_sync.md`), heli credit is
  `patch_heli_kill_attribution`. Where a peer's `killed_monsters` / `killed_stalkers` statistic is
  credited was not located in this check. Class tests does not state this reason, so nothing is wrong
  in the target; the writer must not import it.

Class tests vs code (omissions, not errors):
- **E-IS6** Doc: `patch_character_community_avatar` "returns the object's own `character_community()`".
  Code: only when non-empty, else vanilla. Add the fallback.
- **E-IS7** Doc: `patch_motivator_death_dispatch` "re-raises `npc_on_death_callback` and stamps
  `death_by_id`". Code: also `death_time`, after the original runs. Add.
