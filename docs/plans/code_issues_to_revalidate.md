# Code issues to revalidate

Suspected code defects the docs cleanup ([docs_cleanup_scope.md](docs_cleanup_scope.md)) turned
up. The cleanup changes no behaviour; each row here is re-checked against the tree and fixed, or
withdrawn, in its own later work. Wrong comments are not listed here: the cleanup fixes them in the
same commit as the docs.

| Issue | Where | Status | Found by |
|---|---|---|---|
| A bones-thread race on an active car gun: `CCarWeapon::UpdateCL` runs `CalculateBones(TRUE)` on the main thread while the bones thread may calculate the same model. Sync activates guns on peers that were inactive before | `CarWeapon.cpp` `CCarWeapon::UpdateCL`, `EngineThreading.cpp` | reported by review, unconfirmed | V |
| `CActor::net_Relcase`'s raw detach branch clears `m_holder` but keeps `m_holderID`. Vanilla bug, also in single-player | `Actor_Network.cpp` `CActor::net_Relcase` | confirmed in code, unfixed | V |
| A joiner probably never receives the host's car-wreck debris: rows exclude break debris, and `WORLD_OBJECT_SPAWN` fires only on the host's online edge | `sync/xrr_world_rows.cpp` `filter_root`, `sync/xrr_world_objects.cpp` | unconfirmed; check with W1 | V |
| Broken-off car parts: a joiner never receives an unsaved split copy (an all.spawn source arrives with the part still attached); a split copy is dropped when its source isn't live yet; a ghost copy remains when the source is gone | physics split path, `PHSkeleton.cpp` | unconfirmed; check with W1 | V |
| A peer that plays on solo after a session keeps level-2-damaged cars with no fuse armed until the next hit | `Car.cpp` `CCar::ApplyDamage` (fuse gated on `!xrr_is_peer_session()`) | confirmed in code, impact unassessed | V |
| Other players' map arrows (`xrr_player_location`) are added through `CMapManager::AddMapLocation`, which raises `_G.COnMapLocationAdded`. A mod that persists spots from that callback (Tactical Compass `tc_markers.script`, Wearable Devices `wd_map_spots.script`) could save an avatar's arrow and restore it as a permanent spot; point spots and pings avoid that path on purpose. Whether either mod filters by spot type is unchecked | `net/xrr_net_manager.cpp` (both `xrr_player_location` add sites) | unverified, low confidence, no in-game report | U |
