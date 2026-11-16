# Mod notes — Useful Idiots (bellyillish)

GAMMA mod `450- Useful Idiots - bellyillish`, enabled in the `G.A.M.M.A` profile: a companion AI and
combat overhaul. It replaces several base-script functions with its own (section 1); one of them,
the danger evaluation, kept NPCs from reacting to a peer's gunfire (section 3).

## 1. It replaces base-script functions from a Lua package tree

With this mod on, several base-script functions run a body from the mod's own Lua package tree, not
the one in the base `.script`.

1. `configs/unlocalizers/unlocalizer_idiots.ltx` promotes file-scope locals to module fields, so the
   patch files can reach them (the unlocalizer is in
   [lua-script-env.md](../../engine/lua-script-env.md#rewriting-a-script-at-load)).
2. `scripts/z_idiots_patches.script` `require`s `illish.patches.*`. Those files live in
   `scripts/illish/patches/*.lua` and use the promoted names in four ways:
   - **replace:** `xr_danger.is_danger`, `npc_on_hear_callback`, `npc_on_hit_callback`. The base bodies
     of these three never run;
   - **wrap:** `axr_beh.init_custom_data` (the base body still runs inside the wrap);
   - **call or read:** `xr_danger.danger_in_radius`, `utils_obj.validate`,
     `xr_combat_ignore.ignored_zone`, `xr_weapon_jam.SETTINGS` / `GUN_TRACKING`, `tasks_guide.curr_guid`;
   - **change data:** the tables `xr_danger.bd_types` and `xr_help_wounded.AlwaysHelpDistance`.

   The same files also replace functions that were never local, in `axr_companions`, `state_mgr`,
   `xr_combat` and others.

The patch files are `.lua`, not `.script`, so a grep over `*.script` in any layer never finds them.
Grep the mod's `illish/` tree too.

## 2. Diagnostic: ask Lua where a function is defined

When a trace's call order contradicts the source you are reading, find out which body is live before
reading further:

```lua
local i = debug.getinfo(xr_danger.is_danger, "S")
log(tostring(i.short_src) .. ":" .. tostring(i.linedefined))
```

`debug.getinfo` is available in Anomaly's Lua. Put the line in any script's `on_game_start`: a plain solo
load runs it, so no co-op session is needed.

## 3. NPC danger from a peer

### The symptom and the mechanism

NPCs ignored a peer's gunfire. The replacement `is_danger` decides whether a danger source counts
by comparing its id with the literal `0`:

```lua
if dangerObject:id() == 0 and npc:relation(dangerObject) < 1
or dangerObject:id() ~= 0 and npc:relation(dangerObject) < 2 then
```

The host's actor (id 0) is a danger at relation 1 (neutral). A peer's avatar is any other id, so
it needs relation 2 (enemy). Neutral NPCs therefore reacted to the host's shots and not to a
peer's.

The C++ danger chain is not involved: a peer's shots reach the host, the sound propagates, and
more danger objects arrive for the peer than for the host.

### Our patch

Two parts, each riding a general mechanism (a per-mod rewrite row, not a per-mod script):

1. **Load-time source rewrite.** `xrRazom/gamedata/configs/xrr_rewrites/xrr_useful_idiots.ltx`
   (section `[illish.patches.xr_danger]`) rewrites the literal test as the module loads. The
   mechanism (`core/xrr_script_rewrite.cpp`, both loaders) is described in
   [lua-script-env.md](../../engine/lua-script-env.md#rewriting-a-script-at-load).
2. **Identity swap at `evaluator_danger:evaluate`** (`xrr_patch_common.script`). The swap sits on
   the evaluator, not on `is_danger`: `eval_danger` picks the actor's inertia table by identity
   (a 3 s attack sound against 45 s), so the swap must cover that choice. Dangers that are not an
   avatar keep the `IsStalker` class swap, because `is_danger`'s corpse branch runs
   `IsStalker(killer)`.

Verified in GAMMA: a peer shoots, NPCs react, and they stand down on the actor's ~3 s clock.

### Facts found on the way

- Useful Idiots' `is_danger` skips `is_enemy` for danger types 0 and 1.
- `xr_danger`'s `npc_on_hear_callback` gunfire branch is dead for every player: it needs
  `WPN_hit`, and nothing emits `SOUND_TYPE_BULLET_HIT`.

## 4. Its `is_enemy` and a peer

`illish/patches/xr_combat_ignore.lua` replaces `xr_combat_ignore.is_enemy` outright, so in GAMMA it is
the body `patch_combat_ignore_proxy_bypass` runs under a peer's identity
([the Lua enemy filter](../../engine/npcs-against-players.md#the-lua-enemy-filter)). It names the player
with literal `enemy:id() == 0` in four live tests: the bribe, the stale-enemy timeout, keep_when_attacked,
and the NPC-only safe-zone branch (`~= 0`). The fifth is `DEV_DEBUG`-only and is left alone.

**Symptom, before the fix.** With freshly spawned hostile stalkers 20–30 m from both players, none of which
had perceived either, 8 of 13 counted the peer as an enemy and none the host
(`is_enemy_peer_identity.lua`, `-Gamma -Save test_place`). A trace with `debug.sethook` showed the host
leaving at the stale-enemy test (`time_global() > npc:memory_time(enemy) + cfg.memoryTime`), which the
avatar's non-zero id skipped.

**Fix.** Section `[illish.patches.xr_combat_ignore]` of `xrr_useful_idiots.ltx` rewrites the four tests
to `XrrIsPlayerId`. After it, 0 of 11 differ (`is_enemy_peer_identity.lua`, in the `gamma_pass` suite), and all four sites logged as rewritten on both machines. Not run in live combat †.

### Open

The remaining literal-`0` site (the `fighting_with_actor_npcs` write in
`action_process_enemy:enemy_callback`) is listed in the class guide:
[player_sync.md](../../guides/player_sync.md#literal-player-ids).
