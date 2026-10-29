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

`xrRazom/gamedata/scripts/xrr_patch_arszi_psy.script` handles `xrr_on_actor_revived` (sent on a
rescue or a self-recovery). If psy health is at or below the mod's lethal threshold, it lifts it
to 0.3, the same fraction as the revive HP. The actor condition's own psy health is left alone:
the latch reads only the mod's `psy_table`.

## Save and reload

`psy_table` is in the peer m_data manifest (`xrr_peer_mdata.script`), so the latch survives a
peer's rejoin as well as a host save. A save written while still downed loads downed; the next
rescue clears it.

## Verification

Verified in-game: psy death, rescued, the player stays up across a save and reload.

The body-part latch is the same shape: [body_health_system.md](body_health_system.md).
