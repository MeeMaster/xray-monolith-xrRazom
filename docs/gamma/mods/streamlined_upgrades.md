# Mod notes — Streamlined Upgrades (arti)

`147- Streamlined Upgrades - arti` retires the vanilla upgrade parts. `items_upgrades.ltx` gives every
`upgr_*` section `script_binding = kit_binder.bind`, and `kit_binder:update` releases the object on
its first update, after a 25% roll (MCM `drop`) to create a GAMMA kit (`convert_kit`) in the same
parent. Sections in `do_not_reroll` survive. The vanilla stash fill (`treasure_manager`) still rolls
`upgr_o_*` / `upgr_w_*` parts, so most stashes hold an item that exists for one frame.

## In co-op

The host's binder does the release, and item facts carry it: the peer gets the creation row, then
`ITEM_REMOVE` (`reason=0`), then the replacement kit's creation row. No patch is needed.

The peer can receive that `ITEM_REMOVE` before its copy has spawned: the spawn antifreeze holds new
models, and upgrade parts are rarely prefetched. Its release then rejects an item the box never got,
which crashed in `CInventoryBox::OnEvent` until the engine guard
([alife-objects-ids.md](../../engine/alife-objects-ids.md#create-spawn-register)). This was the
"white stash crash" on opening a low-tier stash, as host or peer; it crashed the peer every time.
