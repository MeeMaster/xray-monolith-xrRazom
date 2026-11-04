# NPCs leave a downed player for another enemy

Status: built; `tools/xrr_test/tests/downed_player_targeting.lua` passes in GAMMA's `test_place` (the
Bar's guards would join the fight) †. Not yet run: vanilla, and the host as the downed player.

A mutant that downs a player keeps biting them while other players shoot it, and a stalker can keep
firing at a downed player while another is in view. Neither AI knows a player is downed: the state
drives the player's own movement and controls only. The mechanism, with code references, is in
[holding and switching targets](../../engine/actor-avatar-npc.md#holding-and-switching-targets).

Vanilla already has the rule this needs, for stalkers fighting stalkers: `CEnemyManager` drops wounded
stalkers from the pick while any other enemy remains, and switches away from a wounded one without the
usual hold. A downed player is a `CActor`, so that rule never applies to them, and mutants have no such
rule at all. This design applies vanilla's rule to downed players in both AIs. It does not add
hit-based re-aggro: that would change how mutants fight NPCs in solo and for the host too.

## The predicate

`bool xrr_is_player_downed(const CEntityAlive*)` in `xrr_engine_bridge.h`, implemented in
`sync/xrr_wounded.cpp`:
- `g_actor`: `CActor::m_xrr_wounded`;
- a `CXrrPeerAvatar`: `xrr_wire_mstate() & XRR_MSTATE_WOUNDED`, the bit `PLAYER_STATE` carries on every
  packet and the heartbeat re-states;
- anything else: false.

Both sources are false outside a session unless `xrr_wounded_debug` forces them, so solo play takes the
vanilla path. It is called once per enemy candidate per pick: one `smart_cast` and a field read.

## 1. Stalkers (`enemy_manager.cpp`)

Each site that tests `CAI_Stalker::wounded()` on a target also accepts `xrr_is_player_downed`:
- `process_wounded` and `remove_wounded`: a downed player is dropped from `m_objects` while any
  other enemy remains, and stays when it is the only one;
- `need_update`: a downed selected target forces a re-pick, as a wounded stalker does;
- `change_from_wounded`: leaving a downed player for a standing enemy resets the change time
  instead of being reverted by the 6 s hold from a player (`ai_enemy_inertia_time_from_actor`).

**Left as is: `evaluate`'s wounded branch.** For a wounded stalker it scores by distance and lets
`agent_manager().enemy().assigned_wounded` hand the kill to one squad member, which drives the stalker
planner's kill-wounded action. A downed player who is the only enemy keeps the ordinary player score.
Routing them into that branch would have NPCs walk up and execute them, which is a gameplay decision of
its own (below).

## 2. Monsters (`monster_enemy_memory.cpp`)

`CMonsterEnemyMemory::find_best_enemy` makes both of its passes (at home, then anywhere) skip a downed
player whenever any other enemy is remembered, and falls back to the downed player when none is. The
danger formula is untouched, so among standing enemies the pick is still the nearest. `EnemyMan.update`
re-reads `get_enemy()` every think, so the switch takes effect on the next one.

## What a player sees

- A mutant over a downed player turns to the nearest standing player it remembers. That is usually the
  one who shot it: a hit within 1 s and 350 m (`feel_enemy_who_just_hit_max_distance`) adds the
  shooter to its memory.
- A stalker re-targets the next time it picks, without the 6 s hold.
- Alone, a downed player is still attacked, so being downed with no one near stays dangerous.
- The downed player crawling out of sight is forgotten after the usual 20 s (mutants) or
  90 s (stalkers, GAMMA).

## Decided: a lone downed player is still a target

With no other enemy known, a downed player is attacked at the normal pace, as today. Rejected:
- ignoring them while downed, which would leave bleed-out as the only threat;
- finishing them off through the stalker kill-wounded action, by routing a lone downed player into
  `evaluate`'s wounded branch.

## Check

`downed_player_targeting.lua`, host + peer:
1. The peer holds its health under `XRR_WND_ENTER_T` and is downed (`xrr_rescue` on).
2. The host spawns a dog 3 m from the downed peer and hits it: its target leaves the nearer downed peer.
3. The same for a bandit hostile to both players, through `best_enemy()`.
4. The peer stands, moves off (43 m from the host), shoots a fresh dog so the relayed hit introduces it,
   and goes down again: the dog keeps the lone downed peer as its target.

Passed in GAMMA. Two things a test has to avoid:
- A fresh dog does not notice a still, downed peer on its own; with GAMMA's stealth it never saw it in
  20 s at 3 m. So step 4 introduces the dog with a hit, as a fight would.
- `level.vertex_in_direction` clips at geometry, so a scripted teleport moves 30–60 m, not the distance
  asked.

Still to run: vanilla, and the roles swapped (the host downed, the peer shooting), since the predicate's
two sources differ.
