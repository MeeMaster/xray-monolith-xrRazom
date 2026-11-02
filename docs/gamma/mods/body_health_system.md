# Mod notes — Body Health System (Grokitach) and rescue

`184- Body Health System - Grokitach`, enabled. The live `zzz_player_injuries.script` is the copy
shipped by `479- Voiced Actor Refined - SaloEater`, which outranks both `184-` and
`G.A.M.M.A. Medications Balance` in `modlist.txt` (the list is highest-priority-first).

## The lethal latch

BHS keeps hit points per body part. While the head or the torso is at 0,
`zzz_player_injuries.script`'s `actor_on_update` writes `db.actor.health = -1` every tick. Only the
mod's `actor_on_before_death` handler resets the parts.

Single player never sees a problem: the actor dies, and death clears the state. Co-op rescue
keeps a downed player alive instead. A revived player is therefore re-downed inside one frame, and
rescue does not work.

## Our patch

`xrRazom/gamedata/scripts/mod_patches/xrr_patch_bhs.script` handles `xrr_on_actor_revived`. `xrr_wounded.script`'s
`on_wounded_exit` sends that callback on a rescue (reason 0) or a self-recovery (reason 1), with the
medkit section that was used. The handler:

1. Floors the head and the torso at 1 HP, permanently. A timed heal would decay back to a 0 base
   and re-arm the lethal write.
2. Applies the medkit's own part profile as a timed heal on top (`timedhp`).

`xrr_patch_bhs` checks the mod's tables before writing anything. `axr_main` dispatch has no
`pcall`, so a failure halfway through would also stop the handlers after it.

## Save and reload

The part HP survives a save: it is actor pstor (the host's save, and the peer's `PEER_PSTOR`
record). A save written while a player is still downed carries the lock. It loads downed, and the
next rescue clears it. A solo load of such a save dies, as vanilla would.

## Verification

Verified in-game: head destroyed, rescued, the player stays up across a save and reload.

## Not latches

- `grok_progressive_rad_damages` is a decaying drain. Being re-downed at radiation ~1.0 is correct.
- One-shot `set_health_ex(0)` sites (the gunslinger controller suicide, `af_lucifer`, the Living
  Fire task) do not re-assert, so rescue survives them.

The psy health latch is the same shape, in another mod: [psy_rework.md](psy_rework.md).
