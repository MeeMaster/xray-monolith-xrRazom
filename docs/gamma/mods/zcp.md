# Mod notes — Zone Customization Project (`smr_*`): container loot

The live `smr_loot.script` comes from `G.A.M.M.A. ZCP 1.4 Balanced Spawns` (enabled). The
standalone `257- Zone Customization Project` and `ZCP 1.5d` are disabled in the `G.A.M.M.A` profile.

## The crash

`smr_loot` adds bonus loot when a box is opened. Both of its loot callbacks call a bare
`try_spawn(box)`, which resolves through the module table, so replacing `smr_loot.try_spawn`
reaches them. On a peer the spawn is refused by the client create gate,
`alife_create_item` returns nil, and the mod indexes it: the peer crashed on opening a box.

## Our patch

`xrRazom/gamedata/scripts/mod_patches/xrr_patch_zcp.script`:

- **Peer:** `smr_loot.try_spawn` is a no-op while `XrrIsConnected()`. Loot is the host's to
  generate.
- **Host, for a peer's box:** when a peer opens a box (`CONTAINER_OPEN`), the host fires
  `physic_object_on_use_callback` with the box and the peer's avatar as `who`
  (`xrr_net_server.script`). `smr_loot` then generates the loot on the host, and container sync
  delivers it. While that host-side open runs, `xrr_host_box_open_for_peer()` is true; the patch
  uses it to skip the magazine roll (it reads `db.actor`'s weapons, the host's) and the mod's PDA
  news. The host also mutes the open sound and polls the box for the result.
- **MCM:** the SMR pages are host-authored (`xrr_mcm_authority.declare("SMR", "host")`), except
  log verbosity and the news preference.

Verified in-game.

## How box-open listeners are contained

Firing the open callback on the host for a peer is safe only because of several guards together.
Listeners do not filter on `who`; only `ui_inventory` checks `who:id() == AC_ID`. The guards
are `IsInvbox`, the sound mute, the `xrr_host_box_open_for_peer()` flag, and per-mod shims like
this one. If such shims pile up, a scoped `db.actor` swap is the general mechanism
([the identity swap](../../engine/actor-and-avatar.md#the-identity-swap)).

## Open

- **Soulslike Gamemode** listens on the same callback and would leak news and a map spot to the
  host; transfer-populated boxes also miss the creation seam. It needs its own
  `xrr_patch_soulslike`. The mod is inert unless a new game picks its mode, and a co-op world must
  not start in that mode ([SUPPORT_STATUS.md](../SUPPORT_STATUS.md)).
- **Peer-side done-marks.** `smr_loot`'s `boxes` / `npcs` tables on the peer persist through the
  transition autosave. There is no seam to intercept them: they are file-locals reached through
  captured callbacks.
- **Empty box delay.** If the host's loot creation is dropped, an empty box waits the full 1 s
  poll deadline before it is reported. This is a delay only.
