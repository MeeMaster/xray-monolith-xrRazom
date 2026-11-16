# Mod notes — Fair Fast Travel 2.7+ (Catspaw)

`329- Fair Fast Travel 2.7+ - Catspaw` is **enabled** in the `G.A.M.M.A` profile. Group travel (the
gathered-party veto, the initiator's move dragging the party, the host's single time jump) is
`xrr_patch_fasttravel.script`; [coop_ui.md](../../guides/coop_ui.md#map-marks) has the shared move.

## Travel to map marks

FFT travels to PAW's quick pins where a travel type sets `allow_pin_travel` (`travel_settings.ltx`:
on for `[ftcfg]` and `[gtcfg]`, off for `[bpcfg]`). PAW is off in co-op, and map marks replace its
pins. `mod_patches/xrr_patch_fair_fast_travel.script` gives a mark's menu the same items, in a
session only; solo, PAW's pins keep doing it.

- **FFT never sees a mark.** Its `map_spot_menu_add_property` and `map_spot_menu_property_clicked`
  return on a missing se-object, and a mark's menu runs through `on_map_mark_right_click` /
  `on_map_mark_menu_clicked` instead. So the patch builds the trip from FFT's public functions, in
  the order `map_spot_menu_property_clicked` runs them: `on_try_fast_travel` (where the gathered-party
  veto runs), the zone / combat / weight / damage / storm / guide checks, distance, fare,
  `on_before_fast_travel`, the charge, `advance_trip_time` through the module table (so the host's
  time jump is armed), the cooldown, gear damage. `trip.dest` stays nil and `trip.dpos` is set; only
  FFT and xrRazom listen to those callbacks in GAMMA.
- **The menu mirrors FFT's.** One item per enabled travel type with `allow_pin_travel`, FFT's own
  text (`parse_trip_tokens`), or FFT's zone-blocked or cooldown text; the north/south Scorcher gate
  replaces them all, as in FFT.
- **Landing.** FFT accepts only *quick* pins because a quick pin is dropped where the player stood, so
  it is in the playable area. A mark can be placed anywhere from the map, and there is no quick mark.
  The trip lands at `map_marks.travel_point` instead: the mark's AI node on the current level, else
  the nearest game vertex. That keeps the arrival on the AI graph. It does not keep FFT's other
  property, that pins mark only places the player has been.
- **Every mark is a target**, a teammate's or one placed from the map. That is decided, not a gap:
  limiting travel to one's own marks would still allow anywhere marked from the map, and the
  places-you-stood rule needs the quick mark ([map navigation design](../../designs/features/xrr_map_navigation.md), piece 1, on hold).
- FFT 2.7+ reads two undefined globals, `st_rubles` and `err_toopoor`. The patch uses the
  `st_fftd_toopoor` key directly; FFT's own token parser still reads `st_rubles`, as in FFT's own menu.

## Known gaps

- On a peer, FFT's `spawned_travel_zones` stays empty: its first-run zone spawn is a peer no-op
  (`xrr_patch_peer_world_init.script`), and `xrr_patch_fasttravel` carries only the per-player
  sub-keys of `fast_travel_system`, not the host's zone table
  (`tools/xrr_test/tests/gamma_patch_fixes.lua`). With the host's `zone_mode ~= 0` (GAMMA default 0)
  a travel type may show as zone-blocked on a peer, for marks as for FFT's own targets
  ([code_issues_to_revalidate.md](../../plans/code_issues_to_revalidate.md)).
- **†** The map-mark travel has not run in-game.
