# Mod notes — G.A.M.M.A. Psy rework (`arszi_psy`) and rescue

`G.A.M.M.A. Psy rework`, enabled. Its `arszi_psy.script` outranks the copy in
`15- Voiced Actor - DesmanMetzger`. Perk-Based Artefacts reads and writes the same psy pool; see
[perk_based_artefacts.md](perk_based_artefacts.md).

## The lethal latch

`arszi_psy.actor_on_update` calls `db.actor:set_health_ex(0)` every couple of in-game seconds while
`psy_table.actor_psy_health <= 0.001`. Psy health has no lower clamp and no reset on death.

In single player the actor dies and the next load starts over. In co-op a downed player is kept
alive for rescue, so a revived player is killed again within seconds.

## Our patch

`xrRazom/gamedata/scripts/mod_patches/xrr_patch_arszi_psy.script` handles `xrr_on_actor_revived` (sent on a
rescue or a self-recovery). If psy health is at or below the mod's lethal threshold, it lifts it
to 0.3, the same fraction as the revive HP. The actor condition's own psy health is left alone:
the latch reads only the mod's `psy_table`.

The same handler also ends the mod's psy death scene. In the Psy rework copy that scene is dead
code: `manage_zombification()` is commented out, so `psy_table.psy_death_scene` is never set. In
the Voiced Actor copy, which wins only when Psy rework is disabled or ordered below it, the scene
sets the flag and calls `level.disable_input()`, and it clears both only at its own end, after
`db.actor:kill()`. Once a revive lifts psy above 0, that end never comes: the flag stays, and with
it `on_enemy_eval` keeps hostile NPCs from targeting the player. The flag is also saved with
`psy_table`. So on revive the patch fetches the live table through `arszi_psy.save_state` and, if
the flag is set, clears it and re-enables input. **†** Not run: no profile we test loads the Voiced
Actor copy.

## Save and reload

`psy_table` is in the peer m_data manifest (`xrr_peer_mdata.script`), so the latch survives a
peer's rejoin as well as a host save. A save written while still downed loads downed; the next
rescue clears it.

## Verification

Verified in-game: psy death, rescued, the player stays up across a save and reload.

The body-part latch is the same shape: [body_health_system.md](body_health_system.md).
