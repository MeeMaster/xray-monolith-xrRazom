# Task: implement map marks, pings on the map and party focus

Paste everything below the line into a fresh session (a worktree off `develop-mt` is fine).

---

You are orchestrating the implementation of
`docs/designs/features/xrr_coop_map_marks.md` (committed in 244f5059c). Read the whole doc and
`CLAUDE.md` before anything else. The doc's decisions (§7) are settled; do not re-open them.
If the code disagrees with a claim in the doc, stop and say so before working around it.

## Order

Implement the doc's §8 commits **one at a time**, in order:

1. E1 + E2 — point spots and sticky pointers (engine).
2. M — `CMapMarkManager`, lifetime, `m_data` save/load, Lua API, PDA UI (solo).
3. M-net — `MAP_MARK` `UPSERT` / `REMOVE` / `SNAPSHOT`.
4. Colour palette in PeerDb + `xrr_player_location` tint.
5. A + E3 — tag lifetime off the render pass, pings on the map, tag key on the PDA.
6. B — `MAP_MARK` `FOCUS` and focus arrows.
7. P — `xrr_patch_paw` session switch-off (mod patch, its own commit).
8. Docs — `lua_api.md`, `modding_guide.md`, `SUPPORT_STATUS.md`, hosting guide;
   `xrr_paw_shared_pins.md` → superseded and this doc's status in `docs/README.md`.

After each step run `.\check-cpp.ps1` for C++ changes and review the diff (below). Stop for an
in-game test only at the doc's test checkpoints (§8 table), where something is visible:

| Stop after | Checkpoint | User tests |
|---|---|---|
| steps 1 + 2 | T1 | solo marks, their arrow, save/load, level change |
| step 3 | T2 | co-op marks, host + peer |
| step 4 | T3 | player map-arrow colours |
| step 5 | T4 | pings on the map, tag key in the PDA |
| step 6 | T5 | party focus arrows |
| step 7 | T6 | PAW off in sessions, back in solo |

Step 1 has no consumer, so go straight on to step 2; step 8 is docs. At each stop, tell the user
what to build and which §9 gates to run. Commit only on their explicit go-ahead after the
checkpoint passes (steps 1 and 2 as two commits). Never run `build.ps1`, `build_gamma.ps1` or
MSBuild yourself.

## Rules that bite here

- Engine edits stay behaviour-identical for vanilla: new code paths only, the 0xFFFF guards are
  the only change to existing functions, E3 is gated on session-active.
- No cached `CMapLocation*` across frames (§3.1). Arrow set = ids, published by snapshot swap;
  the E2 pass only reads it (§3.2, MT game thread).
- `MAP_MARK` follows CLAUDE.md's four symmetric changes; writers are free functions
  `xrr_map_mark_send_*` in `sync/xrr_map_mark_sync.{h,cpp}`. The host stamps every owner.
- No DLL → Lua → DLL loops: mark selection is C++; Lua gets the right-click menu and the API.
- Point spot XML: no `store=` attribute.
- PAW switch-off: unregister its callbacks plus `on_option_change` / `on_localization_change`,
  set `paw_enabled = false`, re-register nothing, run on every world load (§6).
- Edit files with the file tools only. Comments per the global rule: short, the *why*, no
  session chronology.
- New UI strings go in all three locales; rus/ukr are cp1251 — never the Edit tool on them.

## Subagents

Allowed. Always pass `model:` — `sonnet` for search and mechanical work, `opus` for design-heavy
work and reviews; never Fable. Use `netproto-reviewer` on step 3 and step 6, and an `opus`
review of every step's diff before handing it to the user. Spot-check subagent output before
relying on it.

## Worktree setup (before the user's first build from it)

A fresh worktree has no `build.local.ps1` and no `src/3rd party/optick-git`. Write a
`build.local.ps1` that dot-sources the main checkout's, and init the submodule with
`git submodule update --init --reference "<main>/src/3rd party/optick-git" -- "src/3rd party/optick-git"`.
Never `git submodule deinit` in a worktree. The first compile is from scratch (~10 min per run).
