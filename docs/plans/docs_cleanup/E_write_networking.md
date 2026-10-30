# Package E — phase-2 write: docs/engine/networking.md

## Per section

- **Contents:** one bullet for the new section, placed after "The host's NPC stream rates".
- **The inbound queue and the dispatch pumps:** actor-state hold now names the six held types
  (`JOIN_INFO_PORTIONS`, `INFO_PORTION_DISABLE`, `JOIN_ACTOR_PSTOR`, `PEER_PSTOR` every sub-action,
  `JOIN_TASK_BULK`, `JOIN_PRE_COMPLETE`), the non-host hold condition, and that `NPC_INFO_PORTION` is
  not held (E_section6_rows row 7). One pointer sentence after "a message without `jf=1` waits" →
  `alife-objects-ids.md#deferred-and-id-keyed-queues` (deferred_state_timer ledger).
- **Gates around a transition:** `PEER_LIVE` paragraph defines in-flight (connected, character in
  PeerDb, no `PEER_LIVE`; no character never blocks), three refusing gates incl.
  `xrr_level_handle_peer_request` (`PEER_SCREEN_MSG` kind 2), link to
  `session_lifecycle.md#who-starts-a-transition`. "Waiting" notice kept on the first two gates only.
- **New `## The game type stays single`** (between NPC stream rates and Containers): F1 rule, F2 list
  (the `Actor()` row links up instead of repeating the assert chain), F3 four classes, F4 table with
  the corrected anchors (crow row links to `#the-hosts-npc-stream-rates`), F5, F6 three `&&`
  co-guards (MainMenu → `ui-dxml-fonts.md#the-main-menu`), F7, the three decisions as one prose
  paragraph, and the two known gaps (`BlockDamageSet`, `SetIgnoreDynamic`).

## Ledger facts deliberately not written

- Census delta (303 → 305 hits, `map_manager.cpp` +2 upstream sites, commit refs `8c1b95dd7`,
  `91ae14ff9`, `1867cd57f`), the `xrr_is_mirror_or_corpse` rename history, the `WeaponSSRS.cpp`
  re-indent: session chronology / census, excluded by the rules. The two new `CMapManager` sites are
  covered by the class-2 "map-location callbacks" item.
- No † anywhere: the ledger says the two known gaps are unported, not untested, and F4's
  reimplementations are tested in their own guides.
- O11 (all.spawn header fingerprint): `docs/guides/session_lifecycle.md` "Connect: the HELLO checks"
  already names `xrr_local_spawn_fingerprint`; networking.md has no handshake passage. Nothing written.
- deferred_state_timer audit body (A1–A7, stall figures, decisions): owned by
  `alife-objects-ids.md#deferred-and-id-keyed-queues` and `threads-timing.md#frame-time-during-a-join`.
  Only the one pointer line was written here; "long frames" used instead of quoting stall figures.

## Routed elsewhere (not written by me)

- `alife-objects-ids.md` "Create, spawn, register": one-line pointer to
  `networking.md#the-game-type-stays-single` from the "`OnClient()` protects nothing" line.
- `guides/player_sync.md` "Movement and interpolation" (`M_CL_UPDATE` / `OnClient()`) and
  `ui-dxml-fonts.md` "The main menu" (the `MainMenu.cpp` co-guard): at most a pointer each.
- `docs/README.md` audits-table row for `single_game_type_guard_audit_2026-10-12.md`: retarget to the
  new section when the audit file is retired.

## Close-out

- The new anchor `#the-game-type-stays-single` exists for the inbound link another doc will add.
- Not verified against the tree by me (ledger-only, per the rules); the ledger states all F-facts were
  checked at HEAD.
