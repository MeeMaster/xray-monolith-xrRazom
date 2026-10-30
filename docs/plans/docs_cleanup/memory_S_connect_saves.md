# Ledger: memory notes for package S (connect + saves)

Sources (in `C:\Users\riabk\.claude\projects\D--Playground-prison-xray-monolith-xrRazom\memory\`):
`project-peers-have-no-loadable-saves.md` (type feedback, modified 2026-10-28) and
`feedback-no-main-menu-wait.md` (feedback, 2026-10-17). Treated as claims; each checked against the
tree and against `docs/guides/session_lifecycle.md`.

## 1. Verdict

Both are working rules (user positions), not mechanism notes, and both already point at the guide or
need only a small repoint. **Keep both**, with the bodies below. Nothing moves into the guide that is
not there already, except one optional line (§2, note 2).

## 2. Facts checked

### `project-peers-have-no-loadable-saves.md`
- "Peers produce only autosaves in co-op": true. Every peer `save` is delegated in `CCC_ALifeSave`
  (`src/xrGame/console_commands.cpp`, `xrr_is_peer_session()` → `xrr_send_peer_quicksave_request`);
  the menu save button is disabled and its handler returns on a peer (`xrr_menu.script`); a peer's
  `load <name>` is refused (`CCC_ALifeLoadFrom`). What remains is the engine's autosave at a cross-level
  ChangeLevel, which the next reload reads. **[in-guide: Saves]** ("A peer's autosave is a transport
  artifact … no reason to change code").
- Extra fact found while checking (supports the rule; not in the note): at that autosave
  `xrr_on_alife_save` (`mirror/xrr_mirror_registry.cpp`) runs on the peer too, but its PeerDb is empty,
  so `XrrPeerDb::save` writes no `.xrr_peers` and deletes a same-name stale one. Recorded in the save-gate
  ledger; no change to the note.
- "Mechanics: `docs/guides/session_lifecycle.md#saves`": the anchor exists. Correct.
- No contradiction.

### `feedback-no-main-menu-wait.md`
- "`pApp->LoadBegin()` runs in `CLevel::net_Start`": true (`src/xrGame/Level_start.cpp`,
  `CLevel::net_Start`).
- "When host data must arrive before `Server->Connect` (net_start2), use a read-only wait step early in
  the boot (before net_start1)": this exists as `CLevel::xrr_net_start_await_cut` (queued before
  `net_start1`; returns "not yet" while `xrr_await_world_cut()` waits; abort fails the load). The
  second wait, for `WORLD_CREATE` and the snapshot, is `CLevel::xrr_net_start_hold`, after
  `net_start2`. **[in-guide: Join]** ("The boot pulls the cut itself before `net_start1`, then holds in
  `CLevel::xrr_net_start_hold`"). The note does not name the two steps; the new body does.
- The note's example ("during a host save-load DETACH") holds: a DETACH routes to a fresh rejoin, whose
  boot waits on the loading screen (`handle_load_level`, `net/xrr_rpc_join.cpp`; guide "LOAD_LEVEL and
  its three branches").
- The note's origin reference, `docs/designs/ids/xrr_static_id_table.md`, is a SUPERSEDED design that
  package W1 deletes. Drop the reference.
- **Reason differs between the note and the guide** (see CS18).

## 3. Decisions worth keeping

- Both notes are the decisions; both are user positions and stay in memory as feedback rules.
- The guide already states the first ("no reason to change code") and the mechanism of the second; the
  second's *why* in the guide is a crash, the note's *why* is that it looks bad on a slow GAMMA load.
  Optional: add the user's reason to the guide's Join paragraph ("and on GAMMA a host save load can take
  long enough to look broken").

## 4. Open items

None in either note.

## 5. Contradictions (prefix CS)

- **CS18 why no menu wait (memory vs guide, unclear).** Memory: the user rejected a main-menu wait
  because "it looks really bad". Guide (Join): "A wait in the menu would crash: `CMainMenu::OnFrame`
  ticks `update()` before its `g_pGameLevel` guard." In `CMainMenu::OnFrame` (`src/xrGame/MainMenu.cpp`)
  the xrRazom pump is `xrr_menu_tick()` → `XrrNetManager::tick()` (not `update()`), and it is itself
  guarded (`IsActive() && (!g_pGameLevel || !g_pGameLevel->bReady)`); `XrrNetManager::update(L)` is
  reached from `xrr_tick` (`mirror/xrr_mirror_registry.cpp`), a different entry point. The unguarded
  call before the pump is `CDialogHolder::OnFrame()`. I could not
  confirm from this read which `update()` the guide means or that the crash still exists. Not a memory
  error: the two reasons can both hold. The guide's crash sentence needs its anchor re-checked by the
  writer (or the governing session); I cannot tell whether the guide or the current code is right.

## 6. In-game test status

None claimed by either note.

## 7. Proposed new bodies

### `project-peers-have-no-loadable-saves.md` (frontmatter unchanged except `modified`)

```
A peer save loaded standalone is outside supported use. An argument of the shape "peer-side state X
goes stale, and a peer save later loaded in single player would misbehave" is not a reason to change
code. Mechanics (a peer's only save is the engine's ChangeLevel autosave): `docs/guides/session_lifecycle.md#saves`.

**Why:** the user's position. It was once raised as a real caveat in a mod-patch review (squads_filler's
`save_state` staying registered while its update is NOPed) — mechanically true, practically void.
**How to apply:** before treating peer-side save staleness as a bug, check whether any supported flow
actually loads that save.
```

(Only change: the parenthesis naming what the peer's save is. The body is otherwise current.)

### `feedback-no-main-menu-wait.md`

```
Never design a peer flow where the peer sits at the main menu (even with a message box) while it
waits for the host, for example during a host save-load DETACH. Any wait for host data during a world
entry happens on the loading screen, as a loading event that returns "not yet" while the loading pump
keeps drawing.

**Why:** it looks really bad, and on GAMMA a slow host's save load can take a long time. The user
rejected the main-menu option on 2026-10-17.

**How to apply:** the boot already has the two waits: `CLevel::xrr_net_start_await_cut` (before
`net_start1`, for data needed before the server connect) and `CLevel::xrr_net_start_hold` (after
`net_start2`, for `WORLD_CREATE` and the snapshot), both in `src/xrGame/Level_start.cpp`; the loading
screen is up from `pApp->LoadBegin()` in `CLevel::net_Start`. Add a new wait as a step there, never at
the menu. Mechanics: `docs/guides/session_lifecycle.md#join`. Related:
[[feedback-ask-about-ingame-behavior]].
```

(Changes: drops the reference to the superseded `xrr_static_id_table.md`, names the two existing wait
steps instead of describing a hypothetical one, and points at the guide.)

## 8. Drop list

- `feedback-no-main-menu-wait.md`: "while reviewing the static id table design
  (docs/designs/ids/xrr_static_id_table.md)" — the design is superseded and will be deleted.
