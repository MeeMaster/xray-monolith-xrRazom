# Mod notes — Experience Framework (Orleon)

`Experience Framework v2.1 Update 2 - Orleon` is **disabled** in the `G.A.M.M.A` profile; testers
run it on their own. Patch: `xrRazom/gamedata/scripts/mod_patches/xrr_patch_experience_framework.script`.

## The player's progression persists

The mod keeps its state in one m_data key, `experience_framework_savedata`. The patch registers it
with a sub-key list (`xrr_peer_mdata.register`): `XP`, `skills_savedata`, `traits_savedata`,
`tasks_manager` (the mod's own XP tasks, not quest tasks) and `potion_xp_buff`. Those subs ride
the peer m_data channel and merge into the live table at world create
([the peer's m_data](../../guides/session_lifecycle.md#the-peers-m_data)). `traits_savedata` and
`tasks_manager.last_ctime` are copy class: fresh only at session boundaries.

## NPC levels differ per machine

`nls_storage` (the per-NPC level table, `experience_npcs.script`) is left out on purpose. Each
machine registers an NPC at `npc_on_net_spawn` / `monster_on_net_spawn` and rolls its level with
`GetBaseNPCLevel()` (`math.random` between the level's MCM bounds) plus a random XP. A peer does
this for every mirror, so its levels disagree with the host's; carrying the host's table would only
persist the disagreement. On a peer this touches:

- the target HUD's level and fake health;
- `GetDifferenceEXPMultiplier` and NPC-vs-NPC level-ups in `process_killing_npcs`;
- with the damage system on (`NLS/ENABLE_DMG_SYS`), `Actor_OnBeforeHit` / `Stalker_OnBeforeHit`
  scale hit power by the level difference, from the table of whichever machine runs the callback.

## Open

- Not checked: whether the damage-system scaling of a peer's hit on a mirror lands anywhere. The
  peer's copy of the hit is discarded; on the host the attacker is an avatar, which has no `NPCs[]`
  entry, so `Stalker_OnBeforeHit` returns unscaled. Not in the
  [before-hit consumer table](../../guides/npc_mirror_sync.md#gamma-before-hit-consumers).
- Not checked: whether a peer's own kill XP reads the victim's level from its own table.
- Not run in-game †.
