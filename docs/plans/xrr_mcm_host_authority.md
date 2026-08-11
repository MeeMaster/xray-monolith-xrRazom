# C — host authority over peer MCM configuration

Status: **skeleton, nothing designed and nothing implemented.** 2026-08-11, rev 0.
Frame, taxonomy and invariants: [xrr_host_authored_settings.md](xrr_host_authored_settings.md).
This is the workstream the DAO doc's MCM deferral
([xrr_dao_coop_support.md](xrr_dao_coop_support.md) §10a) was waiting for.

## 1. Goal

**TO FILL.** In session, a peer's MCM reads return the **host's** values for every setting
the host authors; those values are never written to the peer's own store; and the peer's
MCM UI shows them locked with a reason instead of letting the player edit them. Everything
outside the authored set stays the peer's own, editable and persisted.

## 2. What MCM actually is — storage model

Verified 2026-08-11 against MCM **1.7.1**; the copy in
`D:\GAMMA\mods\109- MCM Mod Configuration Menu - RavenAscendant\gamedata\scripts\ui_mcm.script`
and the one in the test install are byte-identical, so these line anchors serve both.

| Concern | Where | Notes |
| --- | --- | --- |
| Backing store | `axr_main.config` = `appdata\axr_options.ltx`, section `"mcm"` | section literal at `:122`; key = slash path `mod/group/option` |
| Read | `ui_mcm.get(id)` `:704` | asserts if called during load/`on_mcm_load` (`:705`); **writes the default back to disk** when the key is missing (`:742-747`) |
| Write | `ui_mcm.set(id, value)` `:758` | `w_value` + immediate `save()` |
| Apply | `UI_MCM:On_Accept` `:2393` | writes `opt_temp` → store, runs `functor`s, fires `on_option_change` (only when `level.present()`) and `mcm_option_change` (always, with the changed-key set) |
| Callbacks | `:196-199` | `mcm_option_change`, `mcm_option_reset`, `mcm_option_restore_default`, `mcm_option_discard` |
| Tree build | `init_opt_base()` `:202`, `gather_options()` `:340` | scans `$game_scripts$` root for `*mcm.script` exporting `on_mcm_load` |
| Enumerate all keys | `axr_main.config:collect_section("mcm")` | the only listing primitive; used by `dph_mcm_save_storage` |
| Per-option gating already present | `precondition` (hides control), `postcondition` (gates functor), `ui_hook_functor` / `on_selection_functor` (1.7 UI hooks) | candidate lock mechanisms, §6 |

**Consequences to design around** (state which of these the design accepts or defeats):

- `get` is the single read choke point **only for well-behaved mods**. Anything that reads
  `axr_main.config:r_value("mcm", …)` directly bypasses it — xrRazom itself does this in
  four places (umbrella §4.1), so third-party mods will too.
- `get`'s write-back-on-missing means a *read* can dirty the store. An overlay that
  answers before `get` prevents this; an overlay that patches the store does not.
- `On_Accept` writes straight to `axr_main.config`, not through `set`.

### 2.1 Save-embedded MCM state

`dph_mcm_save_storage.script` ships with MCM: `save_state` snapshots registered subtrees
into the savegame, `load_state` writes them back **via `ui_mcm.set`, i.e. into
`axr_options.ltx`**, on every load. No GAMMA mod registers a module today (checked), so it
is inert — but it is a live path that writes the real store during load, which is exactly
when a peer is applying the host's overlay. Decide the interaction, don't discover it.

## 3. The authored set — what the host owns

**TO FILL.** Consumes the umbrella's taxonomy (§3 there). The mechanism question, stated as
alternatives so the next session picks one rather than drifting:

- **Opt-in list** maintained by xrRazom (a table of paths / path prefixes).
- **Opt-out by default**: the host authors the entire `mcm` section, minus an exclusion
  list. Maximum parity, maximum blast radius — a peer loses control of purely cosmetic
  mod settings (HUD scale, icon packs).
- **Declared by the mod**: a hook a mod's own `*mcm.script` can call to mark its subtree
  shared / local. Zero coverage for mods that never call it, so it needs a default.
- **Hybrid**: opt-out-by-default within an xrRazom-curated list of *world-affecting* mods,
  plus the declaration hook for third parties.

The user's ask names *"a lua hook to exclude some configs if required"* — so whatever the
default, an exclusion hook is a requirement, not an option. Design its signature here:
who calls it, when (before the first `get`? at `on_mcm_load` time? at join?), what it
takes (path, prefix, predicate), and what it does when it arrives late.

## 4. Overlay — how received values substitute for stored ones

**TO FILL.** Requirement: reads see host values, the store is untouched. Candidate shapes:

- **Wrap `ui_mcm.get`** — `local orig = ui_mcm.get; ui_mcm.get = function(id) … end`,
  answering from the overlay table when the path is authored and the session is live.
  Cheapest, and it is the pattern xrRazom already uses everywhere
  (`xrr_patch_difficulty` wraps `game_difficulties.set_*` and `Reset_opt`).
  Does **not** cover direct `r_value` readers (§2).
- **Wrap the ini accessor** (`axr_main.config`'s `r_value`) — covers both read paths, much
  wider blast radius (that object serves every subsystem, not just MCM).
- **Swap the store** — point MCM at a scratch ini for the session. Cleanest isolation,
  most invasive, and interacts badly with `save()` calls.

Each needs an answer for: cache invalidation (`RestoreSettings`-style consumers cache MCM
values in locals at module load — the host's values must land **before** the first read, or
a re-read must be forced), teardown on disconnect, and what a mod's `functor` does when the
host's value differs from what the functor last applied.

## 5. Wire

**TO FILL.** Umbrella §8 owns the class decision; the detail lands here. Open:

- Bulk at join (Phase A, next to the other `JOIN_*` snapshots) + delta on host change —
  matching the shape `JOIN_DIFFICULTY` + `ResyncDifficulty` already uses.
- Key encoding: full string paths are self-describing and survive mod-set differences, but
  cost bytes; measure a realistic GAMMA authored set before choosing.
- Value typing: MCM values are bool / number / string. One tagged encoding for all three.
- Unknown keys in either direction (umbrella Q4).
- **Read the next free `XrrMsgType` slot in `xrr_net_rpc.h` and `XRR_PROTOCOL_VERSION` in
  `xrr_net_handshake.cpp` at the source when you get here** — both move constantly.
  `PEER_VAR` (0xAF) is peer→host and host-persisted, i.e. the wrong direction; say why it
  was rejected rather than leaving the reader to wonder.

## 6. Peer-side UI lock

**TO FILL.** The user's reference point: *"similar to how Gameplay settings are blocked"* —
vanilla `ui_options` puts `precondition = {level_present}` + `output = "ui_mm_warning_…"`
on the `gameplay_diff` / `economy_diff` trees, and `Reset_opt` renders the reason string in
place of the controls (`ui_options.script:1301-1305`, `:323`, `:346`).

xrRazom's existing in-house variant is stricter and better:
[xrr_patch_difficulty.script:71-127](../../xrRazom/gamedata/scripts/xrr_patch_difficulty.script:71)
keeps the panel visible, injects a `desc` note (`ui_xrr_diff_host_owned`), strips presets
(a preset click fills `opt_temp` for the whole panel), and `Enable(false)`s every control
in `_Track` / `_Check` / `_List` / `_Input` / `_Radio` — disabled controls never populate
`opt_temp`, so Apply and Default are no-ops. Its own comment marks the gap this doc closes:
*"ui_options only — ui_mcm lacks these groups."*

Decisions:

- Port that wrap to `ui_mcm.UI_MCM.Reset_opt`, or use MCM's own `precondition` (which
  **hides** rather than greys, and would have to be injected into every third-party option
  table)? Note MCM's registries are `self._Check` / `_Track` / … too — check the names
  against `UI_MCM:InitControls`.
- One implementation shared with A's migrated page (umbrella invariant 5), not two.
- What the player sees: the **host's value**, greyed, plus a reason string — not their own
  stale value, and not a blank.
- Presets, `BtnAll` ("apply to all"), search, and the MCM key-bind editor are all extra
  paths into `opt_temp` — enumerate them and confirm each is covered.

## 7. Invariants this workstream must prove, not assume

**TO FILL** — turn each into a gate in §9.

1. The peer's `axr_options.ltx` is unchanged by a session (diff before/after), including
   after a save+load inside the session, and including the `get`-writes-defaults path.
2. Disconnect restores the peer's own values everywhere, with no relaunch.
3. MCM absent on either side degrades cleanly.
4. A mod that reads its MCM value once at module load still sees the host's value (§4
   ordering), or is documented as out of scope with the reason.

## 8. Known hazards

**TO FILL.** Starting list:

- Mods that cache MCM values into locals at load time (very common) — the overlay must be
  in place before those reads, which happen *before* a session exists on a peer that
  launches into the menu and then joins. This is the hardest constraint in the doc; solve
  it explicitly.
- Mods whose MCM `functor` performs a one-shot side effect on Apply (spawning, rebuilding
  a table). Host-authored values arriving mid-session may need those functors run — or
  must not run them. Decide per class, not per mod.
- `on_option_change` fires only when `level.present()`; `mcm_option_change` always.
- Keybinds live in MCM too (`key_bind` type) and are per-machine by nature — almost
  certainly excluded; say so.

## 9. Gates

**TO FILL.** Two-machine GAMMA runs. Each gate: setup, action, expected host, expected
peer, proving log line. Use DAO as the first real exemplar (its settings are the recorded
divergence case) and one cosmetic mod as the negative control (must stay peer-local).

## 10. Status log

- **2026-08-11** — skeleton created; §2 storage model and §6 lock precedent verified
  against MCM 1.7.1 and the shipped difficulty patch.
