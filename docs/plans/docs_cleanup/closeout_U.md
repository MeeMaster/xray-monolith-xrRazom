# Close-out: package U (`guides/coop_ui.md`)

Sources: `designs/features/xrr_coop_map_marks.md` (FOLD), `designs/features/xrr_paw_shared_pins.md`
(SUPERSEDED), `designs/session/locale_sync_deferred.md` (MOVE). `designs/features/party_hud_player_distinction_options.md`
checked and left in place (STAY: none of options A–C is built). Ledgers and contradictions in this
folder: `xrr_coop_map_marks.md`, `xrr_paw_shared_pins.md`, `locale_sync_deferred.md`,
`party_hud_player_distinction_options.md`, `contradictions_U.md`.

## (a) Files changed and deleted

- Changed: `docs/guides/coop_ui.md`. New sections "Point spots and extra arrows", "Map marks",
  "Party focus", "PAW is off in co-op"; "Players on the map" and "Ping tags" extended; hint-edit sync
  added to "Text in the reader's language"; eight decisions and four known-gap groups added; the link to
  `locale_sync_deferred.md` replaced by the guide's own Known gaps.
- Changed (comment only): `src/xrGame/map_marks.h` — see (g).
- Created: the five ledger files above and this close-out.
- Deleted (`rm`, unstaged): `docs/designs/features/xrr_coop_map_marks.md`,
  `docs/designs/features/xrr_paw_shared_pins.md`, `docs/designs/session/locale_sync_deferred.md`.

## (b) README edits (`docs/README.md`)

Remove these five rows:
- line 35 `| [designs/features/xrr_coop_map_marks.md](designs/features/xrr_coop_map_marks.md) | implemented | … |`
- line 36 `| [designs/features/xrr_paw_shared_pins.md](designs/features/xrr_paw_shared_pins.md) | superseded | … |`
- line 80 `| [xrr_coop_map_marks.md](designs/features/xrr_coop_map_marks.md) | implemented | … |`
- line 84 `| [xrr_paw_shared_pins.md](designs/features/xrr_paw_shared_pins.md) | superseded | … |`
- line 138 `| [locale_sync_deferred.md](designs/session/locale_sync_deferred.md) | reference | … |`

Change the `coop_ui.md` row (line 228) to:

```
| [coop_ui.md](guides/coop_ui.md) | reference | What players see of each other: the party panel, map arrows and palette colours, engine point spots and sticky arrows, map marks, ping tags, party focus, PAW switched off in co-op, squad and stash mark traps, connection health, message boxes, locked option panels, text rebuilt in the reader's language, known gaps |
```

The `party_hud_player_distinction_options.md` rows (33, 78) stay as `proposed`.

## (c) Inbound links to the deleted sources

`git grep` over the whole repo (incl. `.claude/`, `tools/`) and a grep over `memory\`:

| Where | Link | Replacement |
|---|---|---|
| `docs/README.md` 35, 36, 80, 84, 138 | the rows themselves | remove, see (b) |
| `docs/handoffs/xrr_map_marks_implementation_task.md` 8, 24 | names `xrr_coop_map_marks.md`, `xrr_paw_shared_pins.md` | delete the handoff (scope §2 strays: HISTORY; the ledger found no open item in it beyond the test checkpoints, all now confirmed by the user). Not deleted here because U was not handed it as a source |
| `docs/plans/docs_cleanup_scope.md` 96, 100, 157 | inventory rows | none needed (the plan is deleted with the ledger folder) |
| `docs/designs/features/xrr_task_replication_guards.md` 5 | `xrr_coop_map_marks.md` §6 | moot: package Q has deleted that file in the working tree |
| `.claude/`, `tools/`, memory | — | no hits |

## (d) Memory edits

No memory note cites any of the three sources by name. Two notes carry facts this package settled:

1. **`project-anomalous-stash-and-map-spot-seams.md`.** The user confirmed hint-edit sync works
   in-game (2026-10-30), and the mechanism is now in `coop_ui.md` ("Text in the reader's language").
   - Body: delete the line `- Hint sync: \`map_change_spot_hint\` → MAP_SPOT_DELTA sub-action 0x09; proto 126→127.`
     and change `**Not yet verified in-game:** GAMMA Quick Release \`treasure_player\` markers on the
     peer and its pickup cleanup; hint-edit sync.` to `**Not yet verified in-game:** GAMMA Quick
     Release \`treasure_player\` markers on the peer and its pickup cleanup. Hint-edit sync: verified
     2026-10-30, mechanism in \`docs/guides/coop_ui.md\`.`
   - `MEMORY.md` line 26: change `Quick Release markers + hint-edit sync unverified.` to `Quick Release
     markers unverified.`
2. **`project-memory-consolidation-2026-10.md`.** Its "Still open: the locale plan could move from
   memory into its doc" is done: no locale-plan memory note exists any more (grep for locale / i18n /
   journal finds none), and the deferred locale gaps now live in `coop_ui.md` Known gaps. Change that
   bullet's first clause to: `Still open: project-host-dead-load-zombie-menu's "verified" …` (drop
   "the locale plan could move from memory into its doc;"), and drop ", open: locale plan into its doc"
   from its `description`.

## (e) Suspected code defects (rows for `code_issues_to_revalidate.md`)

| Issue | Where | Status | Found by |
|---|---|---|---|
| Other players' map arrows (`xrr_player_location`) are added with `CMapManager::AddMapLocation`, which raises `eMapLocationAdded` / `_G.COnMapLocationAdded`. Mods that persist spots from that callback (the design named Tactical Compass `tc_markers.script`, Wearable Devices `wd_map_spots.script`) could save an avatar's arrow and restore it as a permanent spot; point spots and pings avoid this on purpose. Not checked whether either mod filters by spot type; no in-game report. Low confidence | `src/xrGame/xrRazom/net/xrr_net_manager.cpp` (both `xrr_player_location` add sites) | unverified | U |

## (f) Stale claims in docs other packages own

- `docs/gamma/SUPPORT_STATUS.md` has no PAW entry, though the marks design said it would document
  "PAW is off in co-op" (only `guides/hosting_guide.md` says it). Package G.
- The off-level gap the PAW-pins design's G1 targeted is assumed covered by creation rows
  (`xrr_on_alife_object_added` → `xrr_creation_rows_host_tick`) with no level filter; that was read from
  `guides/world_sync_objects.md`, not from the drain code. Package W1 should confirm.
- Ledger note corrected here: the map-marks ledger's open-items row says `modding_guide.md` has no
  map-marks pointer. It has one (the "map marks instead" example and the `xrr_patch_wearable_devices`
  row), so nothing is owed to package M.

## (g) Code comments fixed

- `src/xrGame/map_marks.h`, the comment above `CMapMarkManager::add`: the refusal list now includes
  "invalid position", matching the `!_valid(pos)` check in `CMapMarkManager::add` (`map_marks.cpp`).

## (h) The user's answers about in-game status (2026-10-30)

- Map marks checkpoints T1–T6 all passed, on vanilla and GAMMA.
- Seen working: party focus under both `mt_task_manager 0` and `1`; the PDA ping with every input (side
  button, middle button, 3D PDA, another level's map); the tint coming back after an options or
  language change; the level-changer arrow to a selected mark on another level.
- Map-spot hint-edit sync (`MAP_SPOT_HINT`): seen working.

So no `†` marks in the guide.

## Phase 4 review

A fresh Opus reviewer read the guide against the code and the ledgers. It found no behavioural errors.
It reported two losses and five nits. All seven were confirmed against the code and applied:
- The PAW decision was missing three points: "lost on rejoin", "competing arrow" and the
  dependent-mod guard. They are now added, the last one marked as a design claim.
- `rebase_active_task` runs from `CMapMarkManager::clear` (a-life unload), not "after a world load".
- FOCUS owner 0: every sender writes 0 for its own focus, the host included. Only the host's relays carry the netid.
- "Squad and stash marks" are ordinary map spots, not map marks (term clash).
- Ping step 3 now links to the new "Each tag's map spot" subsection instead of repeating it.
- `CUIMapWnd::PingAtCursor` acts only with the cursor over a level map.

Dropped on purpose: "convert existing PAW pins into marks" (the design's "possible later"). It is not
built and nobody asked for it, so it goes neither to the guide nor to memory.

## (i) Unresolved

- The handoff `docs/handoffs/xrr_map_marks_implementation_task.md` still exists; see (c).
