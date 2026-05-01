# World-Spot Sync — fast_travel, treasure family, sleep_location

Shipped 2026-05-01 on `player_sync_improvements` (commits `de3dab7e`, `e81a1718`, `66b2dc5a`).

Extends `xrr_pda_sync`'s existing role-marker / faction-spot / sterrain-circle pipelines to cover three new world-state spot families. Companion piece to `impl_task_target_sync.md` — same shadow-spawn machinery underneath.

## Coverage

| Family | Anchor type | Direction | Resolution chain | Notes |
|--------|-------------|-----------|------------------|-------|
| `fast_travel` | static smart-terrain (level config) | host → peer | direct-id (deterministic slot) | Member of `sterrain_spots` |
| `treasure*` (5 spot strings) | dynamic alife inventory_box | host → peer + peer → host | mirror → direct → shadow | New `treasure_spots` family |
| `ui_pda2_actor_sleep_location` | dynamic alife `ph_tent` / `ph_sleepbag` | host → peer + peer → host (tent only) | mirror → direct → shadow | Member of `treasure_spots` |

## Wire format additions

### `MAP_SPOT_DELTA` actions (extends 0x2C, the existing role/faction delta)

| Action | Code | Payload |
|--------|------|---------|
| `STASH_ADD` | `0x07` | `u32 host_id, str spot_type, str section, f32 x/y/z, u32 lvid, u16 gvid, str hint` |
| `STASH_REMOVE` | `0x08` | `u32 host_id, str spot_type` |

### `JOIN_STASH_SPOTS` (`0x2F`, host → joining peer, Phase B)

Bulk of stash-family entries, same per-entry payload as `STASH_ADD`. Sent in the post-gate phase since markers don't block the peer's first update.

### `PEER_STASH_DEPLOY` (`0x30`, peer → host)

Despite the name, generic deploy request — used for backpack stashes and tents (and any future placeable). Payload: `str section, f32 x/y/z, u32 lvid, u16 gvid, str hint, str spot_type`. Host's `OnPeerStashDeploy` calls `alife():create(section, pos, ...)` then `level.map_add_object_spot_ser(id, spot_type, hint)`, which goes through the host wrapper and broadcasts `STASH_ADD` to all peers (including the original requester).

`spot_type` dispatches host-side bookkeeping:
- `"treasure"` → `alife_storage_manager.player_created_stashes[id] = section`
- `"ui_pda2_actor_sleep_location"` + `section == "ph_tent"` → `item_tent.spawned_tents[id] = true`
- `"ui_pda2_actor_sleep_location"` + `section == "ph_sleepbag"` → `item_tent.spawned_sleepbags[id] = true`

## Shadow-spawn anchoring

Reuses [`xrr_create_shadow_npc`](../xrRazom/gamedata/scripts/xrr_net_client.script) and [`xrr_resolve_task_anchor`](../xrRazom/gamedata/scripts/xrr_net_client.script) from the task target sync work. Helper names are stash-of-history (originally written for tasks); both are generic and operate on any section + position pair.

`apply_stash_add` resolution chain:
1. **Mirror lookup** (`SteamGameManager():MirrorClientId(host_id)`) — for online entities the host has mirrored to peer (same-level case).
2. **Direct lookup** (`alife_object(host_id)`) — for deterministic-slot static entities (rarely hits for stashes since they're dynamic).
3. **Shadow spawn** — `_orig_alife_create(alife(), section, pos, lvid, gvid)` via `xrr_alife_create_orig` saved before the peer's `alife():create` block. Creates an offline placeholder at host's snapshot position; map spot anchors to it.

The shadow `_dedup` key is `section@floor(x),floor(y),floor(z)` so reconnects don't accumulate duplicates.

## Brute-scan recovery (host-side)

`level.map_add_object_spot_ser` placements persist in save files via the engine's serialization path — when a save is loaded, the engine restores them **without firing Lua**, so the host wrapper never sees them and `host_stash_known` stays empty for save-loaded stashes.

`collect_stash_spots` first-call brute-scans `alife():object(id)` for `id in 0..65534`, checking each against the `treasure_spots` keys via `level.map_has_object_spot`. Recovered entries are cached, subsequent calls walk the cache. Hint is unrecoverable (engine doesn't expose existing spot labels via Lua) — peer falls back to `section_name` for these.

## Peer-side deploy redirects

### Backpacks (UI dialog)

Vanilla `item_backpack` opens `UICreateStash` via right-click → "Create stash" → name dialog → OK. `UICreateStash:OnAccept` calls `alife_create("inv_backpack", ...)` which is blocked on peer (returns nil). Result: dialog silently closes.

[`xrr_patch_client.apply`](../xrRazom/gamedata/scripts/xrr_patch_client.script) overrides `item_backpack.UICreateStash.OnAccept` to:
1. `SendPeerStashDeploy("inv_backpack", pos, lvids, hint, "treasure")`
2. Show "stash created" message locally
3. `alife_release_id(self.id)` to consume the backpack

### Tents (item-use callback)

Vanilla `item_tent.start_timer` schedules `itm_tent_func` via `level.add_call(..., itm_tent_func)`. The function ref is resolved at use time, not at script load — so replacing `item_tent.itm_tent_func` from `xrr_patch_client.apply` is safe even though item_tent's `on_game_start` runs before xrr_callbacks's.

The override:
1. Computes `pos = actor:position():add(actor:direction():mul(3))` (matches vanilla offset)
2. `SendPeerStashDeploy(placeable, pos, lvids, hint, "ui_pda2_actor_sleep_location")`

## Known limitations

- **Peer-side tent pack-up.** Vanilla flow calls `alife_create_item("itm_tent_bag", actor)` after the deploy so the player can pack the tent up later. On peer that goes through `alife():create` (blocked), so the bag isn't delivered. Peer must use a compression bag obtained elsewhere — or the tent stays deployed.

- **Sleepbag deploy on peer.** `item_tent.actor_on_item_use` is a script-local function (no module export) — we can't replace it without script-load-order risk. Peer using a sleepbag-placeable runs vanilla → `alife_create("ph_sleepbag", ...)` returns nil → `level.map_add_object_spot_ser(nil_id, ...)` likely crashes. Sleepbags shipped in inventory should be used via the dialog path (sleep without deploying) instead.

- **Save-loaded stash labels.** Brute-scan can't recover hints for save-loaded `_ser` placements. Peer falls back to `section_name` ("inv_backpack") for those. Real fix would need an engine-side Lua API for spot-label introspection.

- **Mirror-to-shadow transition on level entry.** When peer enters a level where it had shadow-anchored stash markers, `OnLoadLevel` releases the shadows (engine then auto-removes the spots). Markers don't re-anchor against the now-online mirror until the next host-side rebroadcast — tied to existing `XRR-TODO(level-transition-sync)` in `xrr_net_client.script`.

- **`fast_travel` clobber on MCM change.** `game_fast_travel.update_settings` sweeps and re-adds the spot family on settings refresh. Wrappers aren't installed on peer, so a settings change blanks host-synced spots until next rejoin. Bounded impact.

## Test status (2026-05-01)

- Backpack deploy on peer: dialog flow forwards correctly, marker appears with user-typed name (after the hint-shipping fix)
- Tent deploy on peer: forwards correctly, marker appears with translated section name
- Host-only stash discoveries (item_backpack, item_radio): broadcast via real-time delta
- Cross-level peer marker visibility: shadow-spawned, marker rendered at host's coordinates
- Same-level mirror anchoring: physical entity reachable, marker tracks mirror

Untested:
- Peer rejoin with active shadows (dedup correctness)
- Save-load on host between sessions (brute-scan recovery, hint fallback)
- Peer transitioning to a level with active stash shadows (mirror collision and marker re-anchor)
