# Ledger: docs/designs/avatar/xrr_literal_zero_player_test.md

Package P, cluster 1. Target `docs/guides/player_sync.md`, section "A CActor is not the player" (the
guard idioms). Secondary: `docs/engine/actor-avatar-npc.md` (`ENG`). `PC` =
`xrRazom/gamedata/scripts/xrr_patch_common.script`; `RW` = `xrRazom/gamedata/configs/xrr_rewrites/`.

## 1. Verdict

**FOLD → `player_sync.md` (guard idioms), confirmed, but most of the mechanism already lives in two
engine docs.** Built: `XrrIsPlayerId` (`PC`), the danger-surface identity swap
(`xr_danger.evaluator_danger:evaluate` wrap in `patch_combat_ignore_proxy_bypass`, `PC`), the load-time
exact-string rewrite (`src/xrGame/xrRazom/core/xrr_script_rewrite.cpp`: `xrr_rewrite_script_source`
from `CScriptStorage::do_file`, `xrr_install_lua_rewrite_searcher` from `CScriptStorage::reinit`,
`src/xrServerEntities/script_storage.cpp`) and its rows (`RW` `xrr_useful_idiots.ltx`,
`xrr_silent_kills.ltx`, `xrr_gamma_ai.ltx` `[xr_danger]`, plus `xrr_nta_brain_game.ltx`,
`xrr_trader_autoinject.ltx`). The rewrite is fully described in `engine/lua-script-env.md` "Rewriting a
script at load"; `XrrIsPlayerId` and the danger swap are in `ENG` "The identity swap". The guide lacks
the *class* (what a literal-0 test is, why it is host-side only, which tool fits which site) — that is
what folds. The doc's deferrals (silent kills, killing friends, corpse action) have since been built;
two items stay open (§4).

## 2. Facts to fold

### The class (→ guide "A CActor is not the player")
- A literal player test compares an id against `0` (`obj:id() == 0`, `killer_id ~= 0`,
  `parent_id == 0`) instead of `AC_ID` / `db.actor`. Every process burns id 0 for its own actor, so a
  peer passes its own literal tests; the class is **host-side**, about other players: an avatar on the
  host has an ordinary minted id. The identity swap (`XrrPlayerIdentityCall`) rebinds references
  (`db.actor`, `AC_ID`, `IsStalker`), never a literal. **[missing]**; `ENG` "Hits" has the peer-side
  half ("draftsman is id 0 on that process").
- `obj:id()` is the same accessor scripts use as a table key (`db.storage`, `level.object_by_id`,
  stored `killer_id` / `death_by_id`, `set_script_danger`), which is why no shim on `id()` can work (§3).
  **[missing]** (one sentence, as the reason for the decision).
- Two neighbouring classes, two different fixes:
  - **identity** sites run inside a scoped surface (before-hit, danger): the literal is rewritten to
    `XrrIsPlayerId(...)` and the surface's identity swap does the rest;
  - **"any player"** sites (polling loops, task conditions, companion updates, `npc_on_death_callback`
    readers such as `tasks_*` `best_enemy():id() == 0`, `parent_id == 0` quest-item checks,
    `axr_task_manager` bounty credit, `axr_companions` assist) have no acting player to swap to; the fix
    is per task with `XrrIsPlayerId`, when that task is reported broken.
  **[missing]**.

### The tools (→ guide guard-idiom table, one new row + recipe)
- `XrrIsPlayerId(id)` (`PC`): `id == 0`, or in a session (`XrrSessionActive`) any player-dummy id.
  **[in-engine-doc: The identity swap]**; **[missing]** as a guide idiom row ("a Lua `id == 0` player
  test → `XrrIsPlayerId`, via an `xrr_rewrites` row when the literal is in a mod body").
- Danger surface: the `evaluator_danger:evaluate` wrap resolves `self.object:best_danger()`, takes the
  source (`dependent_object() or object()`; for a grenade danger `object()`, which is the thrower), and
  for a player dummy runs the original under `call_with_player_identity`; any other danger keeps the
  `IsStalker`-only class swap (`call_with_proxy_isstalker`), because `is_danger`'s corpse branch tests
  `IsStalker(killer)` by id. With `XrrPeerCount == 0` it calls the original under `pcall` only.
  **[in-engine-doc: The identity swap]** (one line, "runs under the identity of the peer behind a
  danger"); grenade inversion and the non-dummy class-swap branch **[missing-engine]**.
- The swap is placed at `evaluate`, not `is_danger`: `eval_danger` picks `DangerInertionActor` vs
  `DangerInertion` and evaluates the inertion condlist against `db.actor` before calling `is_danger`; a
  swap at `is_danger` alone would let a peer's shot through and then hold NPCs in danger far longer
  (GAMMA `ai_tweaks\xr_danger.ltx`: `attack_sound` 3000 ms for a non-enemy actor vs 45000 ms otherwise).
  **[missing]** (as a decision).
- Load-time rewrite rules (exactly-once match, `INSTALL FAILED … file runs untouched`, no added lines,
  inert without `xrr_rewrites`, fingerprinted) — **[in-engine-doc: lua-script-env.md Rewriting a script
  at load]**. Guide needs a link only.
- Log lines: `[xrRazom][rewrite] <section>: N site(s) registered from <file>`, `… N site(s) rewritten`,
  `[xrRazom][rewrite] INSTALL FAILED: …` (`xrr_script_rewrite.cpp`). **[missing]** in guide Log lines
  (optional; lua-script-env.md lists only INSTALL FAILED).

### Recipe for a new literal site (→ guide, short)
1. Confirm the body runs (`debug.getinfo(module.fn, "S")` at `apply()`; a grep is not evidence).
2. Wrap at the surface; `XrrPlayers():IsPlayerDummy(x:id())` on the actor-shaped argument is the only
   test; non-dummies call the original untouched.
3. Re-ask, do not re-implement: replicate only when the literal is the last gate and guards a line or
   two; a literal in a mod body → an `xrr_rewrites` row (one ltx per mod); a long prefix or body → defer
   and record the consequence.
4. If the mod registered by value, unregister and re-register the wrapper.
5. One install line and one `INSTALL FAILED` line.
**[missing]** (steps 1–5 condensed; the doc's step 6 "file the upstream change" — see §3).

## 3. Decisions worth keeping

- **No engine-side id or relation lie.** Returning 0 from `CScriptGameObject::ID` corrupts every table
  keyed by it; making a neutral peer read as friend through `RELATION_REGISTRY` flips `is_enemy`,
  crosshair, meet, dialogs and companion targeting, unscoped. `xrr_proxy_goodwill_fallback` is real
  quest-goodwill inheritance, not a precedent to extend. **[missing]**.
- **No Lua `game_object.id` shim** (feasible through luabind's class table): one accessor is both a
  comparison and a key, ids leak out of the window into stored fields, and `:id()` is the hottest call in
  the VM. **[missing]**.
- **A literal in a mod body is rewritten, never replicated** around a long prefix: a replica of Useful
  Idiots' last five gates would skip safe-zone and story gates. **[missing]**.
- **The danger swap sits at `evaluate`**, keyed on the danger's source (§2). **[missing]**.
- **"Any player" sites are fixed per task when reported**, not swept. **[missing]**.
- Upstream fixes: the doc's recipe says to file `== 0` → `== AC_ID` with the mod author. The project's
  never-contact-upstream rule concerns the engine upstream (themrdemonized), not mod authors, so this does
  not conflict — but whether to keep "file upstream" as a recipe step is the user's call (§6 Q4).

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| `fighting_with_actor_npcs` is written only for `ene_id == AC_ID`; for an avatar the host now raises `npc_on_fighting_actor` (`process:enemy_callback` wrap, `PC`) but never writes the table, so `xr_conditions.is_enemy_fighting_actor` and `sim_squad_scripted`'s empty-table test stay host-only | yes: no `fighting_with_actor_npcs` write in xrRazom scripts | — | guide known gaps |
| `xr_combat_ignore.is_enemy` / `ignore_enemy_by_overrides` realign: avatars still get a hand-rolled answer (`relation >= 2`, `on_enemy_eval` dispatched avatar-aware) instead of the mod body; exposing the three illish literals behind them needs the same rewrite rows | yes (`patch_combat_ignore_proxy_bypass`, `PC`) | "unverified in-game" | guide known gaps (belongs with the substitution audit's package if it owns it) |
| §2c "any player" sites (tasks, bounty credit, companion assist, heli flags) | not re-checked per site; no `XrrIsPlayerId` use in `xrr_patch_task_guards` | — | guide known gaps (one line, "fixed per task when reported") |
| Silent kills, killing friends, corpse action (deferred in the doc) | **closed**: `RW` `xrr_silent_kills.ltx`, `xrr_patch_killing_friends.script`, `xrr_gamma_ai.ltx` `[xr_danger]` | doc §7 "since been covered" — no test result recorded | §6 questions |
| `xrr_gamma_ai.ltx` `[xr_danger]` relies on `db.storage[death_by_id].object`, written for an avatar only by the 1.5 s heli-target poll (`heli_sync_proxy_targets`) | yes (comment in the ltx) | — | guide: one line under "Read an avatar's state…" (already says the poll fills `db.storage`; add that the corpse rewrite depends on it) |

## 5. Contradictions (prefix PA, continued)

- **PA10 peer `is_enemy`.** Doc §4 risks and §7: "`xrr_patch_client.script` sets
  `xr_combat_ignore.is_enemy = RETURN_FALSE` on the peer". Code: `xrr_patch_client.script` replaces it
  with a relation-only test (`obj:relation(enemy) >= game_object.enemy`) and makes
  `action_process_enemy:enemy_callback` return false. Doc stale; code right.
- **PA11 danger source.** Doc §4.1: the wrap swaps on `dependent_object() or object()`. Code: a grenade
  danger uses `object()` (the thrower) first. Code refinement; doc incomplete.
- **PA12 helper.** Doc §4.2: `XrrIsPlayerId = id == 0 or IsPlayerDummy(id)`. Code adds the session
  flag (`XrrSessionActive`) before the C++ call. Same semantics; doc incomplete.
- **PA13 Lua-side rewriter.** Doc §3e history: `xrr_lua_rewrite.script` first. Not in the tree (rebuilt
  in C++). Drop.
- Internal: status/verdict says silent kills, killing friends, corpse action are deferred; §7 says they
  were covered since. Code agrees with §7.

## 6. In-game test status (verbatim-ish)

- Status: "implemented and verified in GAMMA (PR #60): the §3e rewrite plus the `evaluator_danger`
  identity swap, for Useful Idiots' `is_danger`."
- §6 gates (danger reaction + stand-down clock, safe-zone no reaction, loader log lines) — implied passed
  by the status line; no per-gate record.
- §7: silent kills, killing friends, corpse action "have since been covered" — no test result.
- §7: `is_enemy` realign "unverified in-game" (not applied).
- Questions for the user:
  1. Is a peer's stealth kill judged silent on the host (silent-kill outcome) since `xrr_silent_kills.ltx`?
  2. Does a squad that watches a peer kill one of its members turn hostile to that peer?
  3. Does a peer killing a friendly NPC lose goodwill itself, with nothing charged to the host?
  4. Keep "file the `== AC_ID` fix with the mod author" as a recipe step, or drop it?

## 7. Drop list

- §2 census tables, counts (70/22/19/8/4/3/14), per-site line numbers, the method paragraph, §2e list.
- §3a–3d candidate walk-throughs beyond the decisions in §3; luabind `class_rep.cpp` line references.
- §3e history (Lua-side first, 77dee930d), §4 cost and risk bullets, §6 gate wording, `/design-review`
  note.
- `.claude/memory/*.md` paths cited in the doc (memory lives outside the repo; stale paths).
- All `xrr_patch_common.script:NNN`, `xr_danger.script:NNN`, `script_storage.cpp:NNN` anchors.

## 8. Code findings

(a) Wrong code comments:
- `RW/xrr_useful_idiots.ltx` header: "Upstream one-token fix requested (== AC_ID); when it lands, delete
  this file." — states an action ("requested") nothing in the tree confirms; if not filed, correct text:
  "If the mod changes the compare to == AC_ID, both rewrites stop matching (INSTALL FAILED); then delete
  this file." (Only if the user says no request was filed — §6 Q4.)
- No doc-path citations in `xrr_script_rewrite.cpp`, the `xrr_rewrites` ltx files or the `PC` danger
  wrap.

(b) Suspected defects:
- `fighting_with_actor_npcs` never written for an avatar (§4 row 1): companions and
  `is_enemy_fighting_actor` condlists miss NPCs fighting a peer. Sure (read); moderate impact in GAMMA
  companion play.
- `[xr_danger]` corpse rewrite depends on the heli-target poll as the sole `db.storage` writer for
  avatars, so a kill inside the first 1.5 s window resolves late (ltx comment says so). Design fragility,
  low.

## 9. Stale claims in other docs

- `docs/designs/avatar/xrr_draftsman_identity_swap.md` §4c: the `arti_jamming` `reduce_damage` row is
  dead (its registration is commented out) — the doc itself says §4c is stale on that row (package E).
- The doc cites `docs/vanilla_substitution_audit_2026-09-05.md`; the file is under `docs/audits/`
  (§7 has the right path). Dies with this source.
- `docs/gamma/mods/useful_idiots.md` §3 describes the 2026-09-05 bug; check it names the rewrite as the
  fix, not the earlier Lua-side searcher (package G).
- Any doc repeating "the peer sets `is_enemy = RETURN_FALSE`" (the substitution audit addendum, per this
  doc) — stale (PA10); package owning `docs/audits/vanilla_substitution_audit_2026-09-05.md`.
