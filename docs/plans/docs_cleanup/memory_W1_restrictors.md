# Ledger: memory note project-host-authoritative-restrictors-pr83.md

Package W1 (group G3). Source: `C:\Users\riabk\.claude\projects\D--Playground-prison-xray-monolith-xrRazom\memory\project-host-authoritative-restrictors-pr83.md`.
Paths: `RL` = `xrRazom/gamedata/scripts/xrr_patch_restrictor_logic.script`.

## 1. Verdict

**Shrink to a pointer + one user question.** The note says PR 83 merged 2026-09-28 (`1721682116`) with three review
follow-ups "never built or run". All three are in `develop-mt` and in this branch (`git branch --contains`), so every
build since 2026-09-28 has carried them; "never built" is stale. Whether the four checks it lists were ever exercised
is not recorded anywhere: ask.

## 2. The three commits against the code

| Commit | What it did | In the tree? |
|---|---|---|
| `3f52ee5fb` relay `stop_cam_effector` only with New Storylines installed | `xrr_patch_new_storylines.script`: `register_effect("stop_cam_effector", R.ALWAYS)` inside `if getFS():exist("$game_scripts$", "utils_slht.script")` | yes |
| `42dff447d` keep a peer's `create_squad` self-latch info off the wire again | `xrr_patch_quest_story_effects.script` sets `_G.xrr_suppress_condlist_info_sync` in the `xr_effects.create_squad` wrap on a peer in condlist context; `xrr_rpc_join.cpp` reads it | yes |
| `f71fcd546` restrictor audiences survive waiting arrivals, one player-distance source | RL `team_try_switch` records `st.xrr_arrival` and restarts the audience only when the arrival switches; `audience()` restarts lazily from `st.xrr_arrival`; `xrr_patch_common.nearest_player_dist_sqr` → `XrrPlayers():NearestPlayerDistSqr` (C++ `xrr_players_nearest_dist_sq`) | yes, and later revised (`17fa5c1f9`, `70fb22fc1`) |

The four checks the note lists, against code:
- Arena all-players gate: `all_players_in_zone` (`xrr_patch_common.script`) → `XrrPlayers():AllPlayersInside` →
  `xrr_players_all_inside` (`player/xrr_player_manager.cpp`), which counts alive players only and needs at least one,
  so a dead host is not inside. Present.
- `nearest_player_dist_sqr` is C++ on every side. Present.
- X-16/X-10 audiences, lazy restart through `st.xrr_arrival`. Present.
- Megaphone replay for a joiner: `replay_sounds` (RL) → `SendRestrictorEffectTo`, called from `OnClientReady`
  (`xrr_net_server.script`). Present.

## 3. Proposed note text

> PR 83 (host-authoritative restrictors) merged 2026-09-28 as `1721682116`; its three review follow-ups
> (`3f52ee5fb`, `42dff447d`, `f71fcd546`) are on develop-mt. Mechanism: `docs/guides/world_sync_objects.md`
> (restrictors). Open: the design's never-run gates (x10 kill at zero, solo regression; Warlab is untestable) and,
> unless the user confirms otherwise, whether the arena all-players gate, the X-16/X-10 audiences and the joiner
> megaphone replay were exercised after those follow-ups.

(If the user confirms they were exercised, the last clause goes and only the never-run gates stay.)

## 4. Open items

| Item | Home |
|---|---|
| Were the arena gate, X-16/X-10 audiences and joiner megaphone replay seen working since 2026-09-28? | ask user |
| x10 kill at zero, solo regression | stays in memory (or the guide's untested marker) |

## 5. Contradictions

- **SI22 build status.** Memory: "went in unbuilt and untested". Code/git: the commits are on develop-mt, so every
  later build includes them. Settled: "unbuilt" is stale; "untested" → ask user.
