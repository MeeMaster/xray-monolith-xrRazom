# Ledger: docs/designs/features/xrr_rescue_options.md

Package P, cluster 3. Target `docs/guides/player_sync.md`, "Wounded and rescue" (the two session
rules). `W` = `src/xrGame/xrRazom/sync/xrr_wounded.cpp`; bare `*.script` = `xrRazom/gamedata/scripts/`.

## 1. Verdict

**ABSORBED → `guides/player_sync.md` (Wounded and rescue)**, with a few facts to add. Everything is
built (bdd6afd3e "feat(wounded): session rules to switch off rescue or its medkit"): flags, console
variables, overlay publish, resolver, `XrrPlayers()` bindings, options rows, grey-out,
`ApplyItemEffects`. The guide already has the two rules, their defaults, the overlay channel, the
medkit-off behaviour and a link to `coop_ui.md` for the locked panel. The grey-out mechanism is
**[in coop_ui.md: locked option panels]** (`_Check` capture by shadowing `self.Register`, the medkit row
under `xrr_rescue`). `ApplyItemEffects` and `xrr_on_actor_revived(0, "")` are **[in lua_api.md /
modding_guide.md]**. Header says "implemented and verified in-game".

## 2. Facts to fold

- **Flags and console variables:** `XRR_SET_RESCUE = 1u << 13` (`xrr_rescue`), `XRR_SET_RESCUE_MEDKIT =
  1u << 14` (`xrr_rescue_medkit`) (`core/xrr_settings.h`), both in the default mask
  (`core/xrr_settings.cpp`), registered as `CMD3(CCC_XrrMask, …)` (`console_commands.cpp`). **[in-guide]**
  (names, default on); bits **[missing]** (one clause).
- **Publish:** the host's `xrr_travel_settings_authority.script` `push_session_rules()` sets
  `options/xrrazom/xrr_session/rescue` and `…/rescue_medkit` with `mcm:AuthoritySetBool`. **[in-guide]**
  ("ride the MCM authority overlay"); the publishing script is **[missing]** (one clause).
- **Resolver** (`W` `session_rule`, used by `xrr_wounded_rule_rescue` / `xrr_wounded_rule_medkit`): on a
  connected peer, `XrrMcmSync::overlay_bool(key)` when `overlay_tag(key) >= 0`; otherwise (host, no
  session, or a host that never authored the key) the local flag. **[missing]**.
- **Why every machine needs the host's value:** rescue is owner-authoritative — the downed player's
  machine decides wound-or-kill, the rescuer's machine whether a hold may start — so a host-only read
  (as `friendly_fire` has) does not work. **[missing]** (one sentence; goes in Decisions).
- **Cache:** `xrr_rescue` is cached in `s_rule_rescue`, refreshed once per `xrr_wounded_frame`, because
  an overlay read builds a string and `armed()` runs every condition tick. A peer runs on its local value
  for the first tick of a session. `xrr_rescue_medkit` is read in the frame only while a rescue target is
  under the crosshair. **[missing]**.
- **`xrr_rescue` off** = no wounded state at all: `armed()` false → the last-chance clamp is zero → a
  lethal hit kills; a player already down exits through `XRR_WREASON_GATE` at current HP; with nobody
  wounded the rescuer prompt never appears. `xrr_wounded_debug` still overrides (the `s_debug` test comes
  first). **[in-guide]** for "switches the feature"; the consequences **[missing]** (two lines).
- **`xrr_rescue_medkit` off:** the hold proceeds with `""` (no `cheapest_medkit()` call), so the
  need-medkit prompt stays hidden; REQUEST/RESULT carry `""`; the owner skips `ApplyItemEffects`; the
  rescuer skips `xrr_wounded.on_rescue_granted` (its fallback would consume a medkit nobody committed);
  `xrr_on_actor_revived(0, "")` can fire. **[in-guide]** ("never spends or applies a medkit"); the
  `on_rescue_granted` skip is **[missing]** (one clause).
- **Bindings:** `XrrPlayers():RescueEnabled()` / `RescueNeedsMedkit()` (`net/xrr_net_script.cpp`) feed
  the options page's `curr_rescue` / `curr_rescue_medkit` (`modxml_xrr_options.script`), so a locked
  peer panel shows the host's value from the same resolver. **[missing]** in player_sync (the locked-panel
  link is there).
- **`CActorCondition::ApplyItemEffects(sect)`** (`ActorCondition.cpp`, bound in
  `ActorCondition_script.cpp`): `CEatableItem::UseBy` without the item — refuses (logs, returns false) a
  section lacking `eat_health`, `eat_power`, `eat_satiety`, `eat_radiation`, `wounds_heal_perc`, or
  `boost_time` when any booster line is present; then `ApplyInfluence` (plays `use_sound`) and every
  booster; returns `ApplyInfluence`'s result. **[in-guide]** (named in step 4) + **[in lua_api.md]** (full
  contract). Nothing to add beyond the existing mention.

## 3. Decisions worth keeping

**[missing]** from the guide:
- **"Disable rescue" means no wounded state at all.** Keeping the crawl but forbidding the rescue would
  only delay the death.
- **Medkit off: nothing spent or applied even if the rescuer carries one**; the revive is the flat one
  (HP 0.30, wounds cleared, radiation capped).
- **A rule flipped mid-hold is not re-validated by the owner.** Both outcomes (a free revive, or a spent
  medkit with its effects) are harmless.
- **Both rules phrased positively, default on**, so an old install behaves as before and no checkbox is a
  double negative.

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| §2 "Unverified in-game: that an instance field shadows the C++ `CUIScriptWnd::Register`" (the grey-out capture) | code built (`xrr_ui_option_lock.script` writes `self._Check[path .. "/" .. opt]`) | header "implemented and verified in-game"; whether the grey-out itself was seen is not stated | §6 question; `coop_ui.md` (package U) owns the text |
| First tick of a session runs on the peer's local `xrr_rescue` | yes, by design | — | guide fact (§2), not a gap |

## 5. Contradictions (prefix PW)

- **PW18 local function name.** Doc §3: "`apply_medkit_profile` in `xrr_wounded.cpp` … its local copy is
  deleted" — consistent with the tree (no `apply_medkit_profile` remains; `owner_handle_rescue_request`
  calls `ApplyItemEffects`). Not a contradiction; recorded so the writer doesn't name the old function.
- **PW19 `CLAUDE.md` count.** Doc Files table: "`CLAUDE.md` '19 settings' → 21". Current `CLAUDE.md`
  carries no settings count. Stale doc instruction, nothing to do.

No code contradiction found.

## 6. In-game test status (verbatim-ish)

- Header: "Status: implemented and verified in-game."
- Test list (host + 1 peer): defaults; `xrr_rescue` off kills both; switching it off while the peer is
  down stands the peer up at low HP; `xrr_rescue_medkit` off revives with or without a medkit, no medkit
  vanishes; peer's Session rules page shows the host's values, locked, medkit row greys as soon as rescue
  is unticked on the host; solo `ApplyItemEffects` heals, a bogus section logs and returns false.
- Questions for the user:
  1. Was the live grey-out of the medkit row seen working (the `Register` shadow on a luabind object was
     the one unverified mechanism), on the host and on a peer's locked panel?
  2. Was "switch `xrr_rescue` off while a peer is down → peer stands up at low HP" part of the verified
     run?

## 7. Drop list

- §1 "Reading them" prose beyond the resolver/cache facts; §2 grey-out narrative (owned by `coop_ui.md`);
  §3 "What Lua can reach today" list and the API sketch (lua_api owns the contract); Files table;
  commit plan; test list (→ §6).

## 8. Code findings

(a) Wrong code comments: none found (`W` `session_rule`, `s_rule_rescue` comment, `WH` rule comment,
`modxml_xrr_options.script` `curr_rescue*` comment "Locked on a peer: show the host's value" all match).

(b) Suspected defects: none.

## 9. Stale claims in other docs

- `docs/guides/coop_ui.md` links `player_sync.md#wounded-and-rescue` twice — the anchor must survive the
  fold (writer: keep the heading text). `lua_api.md` has its own "Wounded / rescue" section and no link
  to player_sync; player_sync could link it for the Lua surface.
- `docs/guides/player_sync.md` links `../designs/features/xrr_rescue_options.md` — repoint at phase 3.
