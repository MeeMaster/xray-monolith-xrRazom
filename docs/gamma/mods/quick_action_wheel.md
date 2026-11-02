# Mod notes — Quick Action Wheel (HarukaSai): the wheel layout

`446- Quick Action Wheel - HarukaSai`, enabled, with `G.A.M.M.A. Quick Action Wheel Balance`.
The layout lives in `m_data.haru_qaw`. Without help, a peer's layout reset to empty on every
rejoin.

## Our patch

`xrRazom/gamedata/scripts/mod_patches/xrr_patch_haru_quick_action_wheel.script`:

1. `haru_qaw` is registered in the peer m_data manifest, so the whole layout rides the peer's
   m_data blob in PeerDb.
2. Magazine and equipment entries (`is_obj` classes) name an item by id. On a rejoin an id stays
   valid only if the gear restore re-adopts the item. So at the peer's first update the patch drops
   each entry whose id no longer names an actor-held item of the recorded section.

The check runs at the first update, not at `load_state`. On a level transition, the script
`load_state` fires before the engine has loaded any object (`CALifeStorageManager_load` runs before
`objects().load`, `alife_storage_manager.cpp`), so every id would read as lost.

`alife_object(id)` is a valid test there because `XrrPendingRestore::inject_at_world_create`
spawns the peer's gear as actor-child server entities before the m_data apply. The same check
works for any manifest key that stores item ids inside its value.

User-verified in-game.

A third-party package (Nito's "Quick Action Wheel Sync") kept a parallel, section-only copy of the
first tab's consumables; it was reviewed and not adopted.
