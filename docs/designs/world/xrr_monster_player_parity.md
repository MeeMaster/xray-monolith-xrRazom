# Monster abilities treat every player alike

Status: built, not yet compiled in full or run †. One change from the text below: the vampire keeps
vanilla's precondition that the current enemy is a player, so it never grabs a player while fighting
an NPC, and cleanup unforces only what the start forced (`xrr_vampire_forced`), not a controller's force.

Six monster sites weigh the host and a peer differently: three put the host first, three run the other
way or read only the host's view. Each is listed, with what it does, in
[where an ability chooses or weighs a player itself](../../engine/actor-avatar-npc.md#monster-abilities-on-mirrors).
They share a cause. Vanilla wrote each one against `Actor()`, the only player. xrRazom's support for
peers added "then try the avatars" after the `Actor()` branch, or kept a test like `!= Actor()` that now
excludes only one of the players.

The rule for all six is one sentence, the same one the downed-player change follows
([xrr_downed_player_targeting.md](xrr_downed_player_targeting.md)): a site that means "the player" asks
about every player, prefers the monster's current enemy when that is a player, otherwise the nearest one
that qualifies, and a downed player only when no one else does. No site gains new behaviour. Wire
messages are unchanged: each ability already relays its effect to an avatar's owner.

## Two helpers (`xrr_engine_bridge.h`)

- `bool xrr_any_player_sees(const CGameObject* obj)`: `g_actor`'s or any avatar's
  `memory().visual().visible_now(obj)`. Avatars see from their first-person camera
  ([what the avatar sees](../../engine/actor-avatar-npc.md#what-the-avatar-sees)), so their answer is as
  good as the host's.
- `const CEntityAlive* xrr_pick_player_target(const CEntityAlive* current_enemy, const Fvector& from,
  bool (*qualifies)(const CEntityAlive*, void*), void* ctx)`. The candidates are `g_actor` and the live
  avatars (`xrr_player_dummy_ids`). It returns `current_enemy` when that is a player and qualifies;
  otherwise the nearest qualifying candidate that is not downed (`xrr_is_player_downed`); otherwise a
  downed one; otherwise null. A plain function pointer, so a site's test allocates nothing.

Both are host-side and return the vanilla answer in solo: the candidate list is `g_actor` alone.

## The six changes

**1. Controller psy tube** (`CControllerPsyHit::check_start_conditions`). The host-then-avatars scan
becomes one `xrr_pick_player_target` call, with the vanilla test as the predicate: alive, seen now,
at least `tube_condition_min_distance` away, and for the local actor no `eCEControllerPsyHit` effector
already running. `m_target_is_proxy` stays `target != Actor()`.

**2. Poltergeist flame** (`CPolterFlame::update_schedule`). The two blocks, host and then the nearest
avatar, become one, with a target from `xrr_pick_player_target` whose predicate is the vanilla one:
inside `m_pmt_aura_radius` and `accessible`. The detection and `get_actor_ignore` gates stay in front,
as they are now.

**3. Noticing a player** (`CMonsterEnemyMemory::update`).
- **The feel branch:** an avatar is added under the host's rule: within `feel_enemy_max_distance`,
  `y_dist < 10`, useful, and *the avatar* sees the monster. The xrRazom block's own-sight gate goes,
  with its stale comment. The block was written when an avatar had no vision of its own.
- **The sound branch:** the gate `g_actor->memory().visual().visible_now(monster)` becomes
  `xrr_any_player_sees(monster)`.

**4. Bloodsucker vampire** (`CStateBloodsuckerVampireExecute::check_start_conditions`).
- The early swap from the host to a closer avatar goes. The candidate is
  `xrr_pick_player_target(current enemy, ...)` with the vanilla start tests as the predicate: path in
  direction, `can_start_melee`, facing, and for the local actor no `input_external_handler_installed`.
- `force_enemy` runs only on the way to `return true`, so a failed check never leaves the enemy forced.
  `cleanup` keeps its `unforce_enemy`.

**5. Running away** (`CStateMonsterAttack::check_run_away_state`). `EnemyMan.get_enemy() != Actor()`
becomes "is not a `CActor`", so no player is fled from. That is vanilla's rule for the one player,
applied to every player.

**6. Bloodsucker predator** (`CStateBloodsuckerPredator::check_start_conditions`).
`Actor()->memory().visual().visible_now(object)` becomes `xrr_any_player_sees(object)`: stalking starts
only while no player is watching.

## What players notice

- A controller's tube and a poltergeist's flames go to whoever the monster is fighting, and stop
  preferring a downed host.
- A mutant notices a peer who looks at it within 50 m, as it already noticed the host, and reacts to
  gunfire while any player watches it.
- A bloodsucker no longer locks onto a peer after a vampire attempt that did not start, and no longer
  starts stalking under a peer's eyes.
- Mutants stop fleeing from a peer when the host would have been fought to the end.

## Order

3 first: it decides who every mutant notices, so it changes the most and is the easiest to observe. Then 1
and 2, which share the helper. Then 4, which also removes a lock. Then 5 and 6, a line each. All six are
one structural change, so one commit, but each can be tested on its own.

## Check

Host + peer scripted tests on GAMMA's `test_place` (no NPCs nearby). Each one logs, then checks:
1. Tube: a controller between both players, both in view, the peer its current enemy. The tube's target
   (`m_target`, logged through a debug line) is the peer, and the host once the peer is out of sight.
2. Flame: a poltergeist with both players inside the aura radius. Flames alternate with the enemy, not
   all on the host.
3. Noticing: a dog 30 m away facing away. The peer looks at it and the dog's memory gains the peer, where
   today only the host would be added.
4. Vampire: a bloodsucker whose start checks fail (a wall in the path) does not keep a forced enemy:
   `get_enemy()` still follows the nearest player afterwards.
5. Flee: hard to set up from a script (morale). Covered by reading the one line, and observed in play. †
6. Predator: a bloodsucker the peer watches does not enter the predator state (logged state id). †

The host-as-downed case from the downed-player design is covered by the helper's downed ordering, and
tests 1 and 2 cover it once the host downs instead.
