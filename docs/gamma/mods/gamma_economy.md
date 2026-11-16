# Mod notes — G.A.M.M.A. Economy: rank gains from Lua are quartered

GAMMA mod `G.A.M.M.A. Economy (don't disable, turn on Black Market to buy gear)`, enabled in the
`G.A.M.M.A` profile. Its `game_statistics.script` is the copy that wins: it sits above
`161- Improved player and NPCs ranks`, which ships its own copy.

## 1. What the winning copy changes

- `game_statistics.increment_rank(value)` opens with `value = value / 4`. Every rank gain that comes
  from Lua is quartered: statistics, achievements, PDA spot discovery.
- `increment_statistic` divides its rank amount by 4 before it calls `increment_rank`, which divides
  again. It also writes the quartered value back into `actor_statistics[key].rank`, so each further
  increment of the same statistic pays a quarter of the one before. Both are the mod's own
  behaviour, the same in solo and in co-op.
- `increment_reputation` has no divisor.

The engine's kill credit does not pass through Lua. `relation_registry_actions.cpp` looks up
`rank_kill_points` for the victim's rank and calls `CInventoryOwner::ChangeRank` directly. So in solo a
kill pays the full table value (novice 10, trainee 25, …), and only Lua-sourced gains are quartered.

## 2. Rule for co-op credit

Apply each amount where it was computed: credit the engine computed goes through the engine setters,
credit Lua computed goes through Lua.
- **Engine-born credit** that reaches the peer over the wire is applied with the engine setters. The
  host's kill cascade credits the peer's avatar, and `PEER_PROGRESS_DELTA` carries that change to the
  peer, where `xrr_handle_peer_progress_delta` (`src/xrGame/xrRazom/sync/xrr_peer_report.cpp`) calls
  `ChangeRank` / `ChangeReputation`.
- **Lua-born amounts** go through Lua, so the mod's scaling applies as it does in solo:
  `STAT_INCREMENT` ends in `game_statistics.increment_statistic` (`OnStatIncrement`,
  `xrRazom/gamedata/scripts/xrr_net_client.script`), and achievement sync runs
  the installed `game_achievements.<name>_rewards()` (`apply_earn`,
  `xrRazom/gamedata/scripts/xrr_achievement_sync.script`), whose `actor_on_achievement_earned`
  listener in `game_statistics` calls `increment_rank`.

Routing engine credit through `increment_rank` on the peer gives a quarter of the host's number. The
binding `change_character_rank(int)` truncates the quotient, so a trainee kill pays the peer 6 and a
novice kill 2, where the host gets 25 and 10.

When a peer's rank disagrees with the host's, first check whether the engine or Lua computed the amount,
then suspect the wire. The `[xrRazom][progress]` log lines on both machines show the amounts.
