# Ledger: memory notes touching package P (avatar)

Package P, cluster 1. Memory root: `C:\Users\riabk\.claude\projects\D--Playground-prison-xray-monolith-xrRazom\memory\`.

## project_proxy_to_avatar_naming_sweep.md

- Note's claim: "The dead `"stalker_xrr_proxy"` section compares are listed in the known gaps of
  `docs/guides/player_sync.md`; removing them is dead-code cleanup, not the rename."
- Tree: **both halves false.** `player_sync.md` has no such line (Known gaps lists `FLAG_*` readers,
  the `finish_player_state` lookup, the 60 ms period, the OMF motions). No `stalker_xrr_proxy` in
  `src/`, `xrRazom/gamedata/` or `gamedata/`; the compares were removed by 817bc7148
  ("refactor(mirror): drop dead proxy-section checks and unused psy-dog effects"). The only remaining
  mention is `docs/archive/perf-legacy/40_broadcast_micro.md` (archive, historical).
- The rest of the note is right and already in the guide: Decisions that stand, first bullet ("The
  'proxy' vocabulary stays", `IsProxySafemode` / `IsProxyWeaponStrapped`, only `resolve_proxy_weapon` →
  `resolve_avatar_weapon` renamed).
- Action for phase 3: drop the "How to apply" sentence about `stalker_xrr_proxy` (or replace it with
  "the dead section compares were removed in 817bc7148"), and point the note at `player_sync.md`
  Decisions. Not edited here (ledger-only pass).
- The note's `modified` stamp (2026-10-29) is the same day as 817bc7148, so the sentence was likely
  written just before the compares were removed.
