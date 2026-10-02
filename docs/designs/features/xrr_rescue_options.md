# Rescue session options + a Lua seam for item effects

Status: implemented, not yet built or run in-game.

Three changes to the wounded / rescue feature (`sync/xrr_wounded.cpp`,
design in [xrr_wounded_rescue.md](xrr_wounded_rescue.md)):

1. A session rule that switches the wounded state off entirely.
2. A session rule that makes the medkit optional for a rescue.
3. The "apply an eatable section's effects without the item" routine, exposed to Lua.

No new message, no payload change, no protocol bump.

## 1. Two session rules

| Console variable | Flag | Default | Options caption |
| --- | --- | --- | --- |
| `xrr_rescue` | `XRR_SET_RESCUE = 1u << 13` | on | Wounded state and rescue |
| `xrr_rescue_medkit` | `XRR_SET_RESCUE_MEDKIT = 1u << 14` | on | Rescue requires a medkit |

Both are phrased positively and default on, so an existing install behaves as
today and neither checkbox is a double negative. They go on the *Session rules*
page under `friendly_fire`. No `MIGRATE` rows: they have no MCM history.

### Why every machine needs the host's value

Rescue is owner-authoritative. The wounded player's machine decides whether a
lethal hit wounds or kills; the rescuer's machine decides whether the hold may
start. `friendly_fire` gets away with a host-only read; these cannot.

The channel already exists: `xrr_travel_settings_authority.push_session_rules()`
publishes `party_fast_travel` and `gather_radius` under
`options/xrrazom/xrr_session/…` on the MCM authority overlay, and the snapshot
lands on a peer before its game VM exists. Add two `AuthoritySetBool` lines there.

### Reading them

`XrrMcmSync::find` builds an `xr_string` per lookup and `armed()` runs every
condition tick, so `xrr_rescue` is cached in a static refreshed once per
`xrr_wounded_frame` (a peer therefore runs on its own local value for the first
tick of a session). `xrr_rescue_medkit` is resolved in that frame, only while a
rescue target is under the crosshair. The resolver:

- host or no session: the local flag (`xrr_setting(mask)`);
- connected peer: `overlay_bool(path)` when `overlay_tag(path) >= 0`, else the
  local flag (a host that never authored the key).

The pair is bound on `XrrPlayers()` as `RescueEnabled()` / `RescueNeedsMedkit()`
so the options page shows a locked peer the host's value from the same resolver,
the way `curr_party_fast_travel` does today. It is not re-derived in Lua.

### `xrr_rescue` off

One line in `armed()`, after the `s_debug` test so `xrr_wounded_debug` still works.
Everything else follows from code that already exists:

- the last-chance clamp is re-asserted to zero each tick → a lethal hit kills, as in vanilla;
- a player who is down when the host switches it off leaves the state through the
  existing `XRR_WREASON_GATE` exit, at their current HP (about 10 %), with no heal;
- with nobody wounded, `s_wounded_netids` empties and the rescuer prompt never appears.

"Disable rescue" is read as "no wounded state at all". Keeping the crawl but
forbidding the rescue would only delay the death.

### `xrr_rescue_medkit` off

Decision: no medkit is spent or applied, whether or not the rescuer carries one.
The rescued player gets the flat revive only (HP floor 0.30, wounds cleared,
radiation capped).

- `xrr_wounded_frame`: with the rule off `cheapest_medkit()` is not consulted and
  the hold proceeds with `""`. `s_hud.has_medkit` becomes "may proceed",
  so the *Rescue requires a medkit* line stays hidden. The gesture goes out with
  an empty item section.
- `RESCUE_REQUEST` / `RESCUE_RESULT` carry `""` in the existing section field.
- Owner side skips `ApplyItemEffects` for an empty section.
- `rescuer_handle_result` does not call `xrr_wounded.on_rescue_granted` for an
  empty section: that function falls back to `medkit` / `medkit_army` /
  `medkit_scientic` and would consume a medkit the rescuer never committed.
- `xrr_on_actor_revived(0, "")` becomes possible. `xrr_patch_bhs.apply_medkit`
  already ignores an unknown section; `xrr_patch_arszi_psy` takes no arguments.

A rule flipped mid-hold can leave the two machines disagreeing for one request.
Both outcomes are harmless (a free revive, or a spent medkit with its effects), so
the owner does not re-validate the section against its own rule.

## 2. Options page

Two `chk(...)` rows in `modxml_xrr_options.script`, each with a `curr` override
calling the `XrrPlayers()` resolver.

### Grey-out of the medkit row

`ui_options` has no disabled state for a row. Its only dependency idiom is
`precondition`, which **hides** the row and is evaluated in `Reset_opt` — so it
would not react to the rescue checkbox until Apply and a re-open.

Live grey-out needs the medkit checkbox's control handle, and
`UIOptions:Register_Check` does not keep one: only `Register_Track` fills its
registry (`self._Track`). `self._Check` is created and emptied but never written,
in the base game; no `ui_options.script` under the GAMMA `mods\` tree writes it either.

`xrr_ui_option_lock.install` wraps `Register_Check` so the control lands in
`self._Check["<path>/<option id>"]`: it shadows `self.Register` on the instance
for the duration of the call and records the control that call registers. GAMMA
UI's `Register_Check` has the same shape. Then, in `modxml_xrr_options.script`:

- after `Reset_opt` on an unlocked `xrrazom/xrr_session`, the medkit check is
  enabled only while the rescue check is ticked;
- a `Callback_Check` wrap re-applies that when the rescue checkbox is clicked.

**Unverified in-game:** that an instance field shadows the C++
`CUIScriptWnd::Register` on a luabind Lua-derived object. A refused assignment
falls back to the unwrapped render; a shadow that is silently ignored leaves
`_Check` empty. Either way the page works and only the grey-out is missing —
`precondition` (hidden, refreshed on re-open) is the fallback then.

**Side effect on locked panels.** `xrr_ui_option_lock` disables controls by walking
`_Check` / `_List` / `_Input` / `_Radio` / `_Track`. `_Check` was never filled, so
checkboxes on a locked panel (a peer's *Session rules*, travel, difficulty, MCM)
stayed clickable. With the capture they are disabled like the track bars.

## 3. Lua seam: apply an eatable section's effects

`apply_medkit_profile` in `xrr_wounded.cpp` is `CEatableItem::UseBy` without the
item and has nothing rescue-specific in it. What Lua can reach today:

- `db.actor:eat(obj)` — needs a real item in the actor's inventory;
- `CActorCondition:ApplyBooster(SBooster, sect)` — one hand-built booster at a time;
- `ChangeHealth` / `ChangeRadiation` / … — instant deltas only.

Missing from Lua: `ApplyInfluence` (the timed `apply_time_sec` heal,
`eat_max_power`, `eat_alcohol`) and loading the boosters from a section.

Move the body to the engine class it operates on and bind it beside `ApplyBooster`:

```cpp
// ActorCondition.h — xrRazom: CEatableItem::UseBy without the item.
bool ApplyItemEffects(pcstr sect);
```

```lua
local ok = db.actor:cast_Actor():conditions():ApplyItemEffects("medkit_army")
```

- Additive: `UseBy` is left alone, so the vanilla path is unchanged.
- `xrr_wounded.cpp` calls the method; its local copy is deleted.
- Returns `ApplyInfluence`'s result — `false` while a timed influence is still
  running (the engine drops the new one; boosters are applied regardless).
- `SMedicineInfluenceValues::Load` and `SBooster::Load` use `r_float`, which is
  fatal on a missing key. Lua callers pass arbitrary strings, so the method checks
  the section, the five mandatory `eat_*` / `wounds_heal_perc` keys, and
  `boost_time` when any booster line is present; otherwise it logs and returns
  `false`. A custom effect section must therefore be a complete eatable section
  (inheriting from an existing item is the easy way).
- Not a co-op feature: it works solo and acts on the local actor's own condition,
  which is already owner-authoritative, so nothing replicates and nothing needs to.

Limits to document for modders:

- It plays the section's `use_sound`.
- It does not raise `actor_on_item_use` — no item exists. Mods that implement an
  item's effect in Lua (GAMMA's BHS, most GAMMA medicine) see nothing; that is why
  `xrr_on_actor_revived` hands them the section.
- It exists only on xrRazom executables: guard with `if cond.ApplyItemEffects then`.

## Files

| File | Change |
| --- | --- |
| `core/xrr_settings.h`, `.cpp` | two flags, both in the default mask |
| `console_commands.cpp` | two `CMD3(CCC_XrrMask, …)` |
| `sync/xrr_wounded.cpp` | rule statics + refresh, `armed()` gate, medkit-optional hold, empty-section guard, call `ApplyItemEffects` |
| `sync/xrr_wounded.h`, `net/xrr_net_script.cpp` | `RescueEnabled` / `RescueNeedsMedkit` on `XrrPlayers()` |
| `ActorCondition.h`, `.cpp`, `ActorCondition_script.cpp` | `ApplyItemEffects` + binding |
| `xrr_travel_settings_authority.script` | two `AuthoritySetBool` lines |
| `modxml_xrr_options.script`, `xrr_ui_option_lock.script` | two rows, grey-out |
| `ui_xrrazom.xml` × eng / rus / ukr | two captions + two `_desc` (rus/ukr are cp1251) |
| `docs/guides/lua_api.md`, `modding_guide.md` | new accessors, `ApplyItemEffects`, `xrr_on_actor_revived(0, "")` |
| `CLAUDE.md` | "19 settings" → 21 |

Commits: (a) `ApplyItemEffects` + the wounded call site, (b) the two rules and
their UI. The seam is independent and can ship first.

## Test (host + 1 peer)

1. Defaults: rescue with and without a medkit behaves as today.
2. `xrr_rescue` off on the host: a lethal hit kills both host and peer; switching
   it off while the peer is down stands the peer up at low HP.
3. `xrr_rescue_medkit` off: a rescuer revives with or without a medkit, no medkit
   vanishes from anyone, no effects.
4. Peer's Session rules page shows the host's values, locked; the medkit row greys
   as soon as rescue is unticked on the host.
5. Solo: `ApplyItemEffects("medkit")` from the Lua console heals over time; a
   bogus section logs and returns `false` without a crash.
