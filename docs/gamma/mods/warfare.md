# Mod notes — Warfare A-Life overhaul (Vintar0) on a peer

`222- Warfare A Life overhaul - Vintar0` (1.4.2) is **disabled** in the `G.A.M.M.A` profile, so it
has no row in [SUPPORT_STATUS.md](../SUPPORT_STATUS.md). This note is the only record of its
co-op state.

The mod overrides 16 base scripts (plus its own `warfare_monkeypatches.script`) and seeds ~404
squads on a new game.

## What was wrong

Run on a peer, warfare was a second simulation that diverged from the host's:

- With the purge-on-emission option on (`purge_zone_on_emission`, off by default),
  `warfare.snap()` deleted a share of the host's registered squads on every emission
  (`purge_zone_percentage`, default 50).
- `apply_all_out_war` rewrote the relation matrix that xrRazom already syncs.
- The peer ran new-game world generation (`fill_start_position`).

## Our patch (`xrRazom/gamedata/scripts/xrr_patch_client.script`)

- `sim_board.simulation_board:fill_start_position` is stubbed on a peer. This also disables
  every other mod's hook on that callback there.
- Warfare's five world-mutating callbacks are unregistered with `unregister_cb`:
  `smart_terrain_on_update`, `squad_on_update`, `squad_on_npc_death`, `actor_on_update` and
  `server_entity_on_unregister`. Why `unregister_cb` and not a NOP of the field:
  [lua-script-env.md](../../engine/lua-script-env.md#callbacks-and-registries).
- Warfare's `save_state` / `load_state` stay, for the peer's local persistence.
- `warfare.actor_faction` and `warfare_factions.faction_information` are left unset on a peer.

User-verified in-game: the join no longer crashes, and the peer no longer runs its own war.

## Open: warfare state is not replicated

Only the set of registered squads crosses to the peer (`xrr_collect_warfare_squads` in
`xrr_patch_warfare.script`, rendered in C++ by `xrr_squad_sync`). Not synced: each smart
terrain's `owning_faction`, faction resources, squad targets and the PDA warfare tab. The peer's
warfare display is therefore inert rather than independently simulated: correct, but not fed by
the host.

When this is picked up:

- Feed the peer's display from the host. Do not restore a local recompute: re-registering
  `actor_on_update` would bring `snap()` back with it.
- Every peer-live warfare reader sits behind the `registered_with_warfare` flag, and nothing on a
  peer sets it. A new display path must not set it as a shortcut.
