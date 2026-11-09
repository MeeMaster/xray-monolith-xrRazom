# In-game attachment / prop / weapon-offset tuner

A console tool for live-tuning item placement instead of blind config-edit →
rebuild → look cycles. It is built into every configuration and does nothing
until the console command is run: every entry point returns at once while no
target is picked.

The code: `CCC_TuneAttachableItem` in `console_commands.cpp`, the
`attach_adjust_mode_keyb` / `attach_draw_adjust_mode` pair in
`attachable_item.cpp`, and the release-build dispatch in `UIGameSP.cpp`.

## Use

1. Open the console, look at the object whose item you want to place, and run
   `dbg_adjust_attachable_item` (see the target kinds below for arguments).
2. Tune with the keys below; the overlay shows the live values.
3. Copy the values into `xrRazom/gamedata/configs/mod_system_xrr_attachments.ltx`.
4. Run the command again to leave adjust mode.

For another player's in-hand item, tune on the machine that **sees** that
player: the offsets place the item on remote avatars.

## Target kinds

The command un-gates vanilla's DEBUG-only `dbg_adjust_attachable_item` for
release builds and extends it to three kinds of target:

1. **`CAttachableItem`** by section argument: on your own actor (vanilla
   behaviour), else on the object under the crosshair. An avatar's held
   detector, PDA, glowstick or hand flashlight is its real item attached this
   way, so look at the avatar and pass the item's section. The overlay's
   position and `xrr_hand_offset_rot (deg)` lines are the
   `xrr_hand_offset_pos` / `xrr_hand_offset_rot` row to copy.
2. **`script_attachment` props** on the object under the crosshair — the
   xrRazom pure-visual bone props: `xrr_item_prop` (an avatar's use-animation
   item), `xrr_mirror_prop` (mirror campfire props). Uses `HUD().GetRQ()`, so
   any distance works (`ObjectWeLookingAt` is gated to 2 m — deliberately not
   used). No argument → picks the only attachment; several → lists their names
   in the console, run it again with one.
3. **`CWeapon` world offset** (`m_Offset` / `m_StrapOffset`) — for items armed
   as real weapons on the avatar (binoculars, which the held-device attach
   skips). Falls back to the looked-at NPC's armed weapon, or pass the weapon
   section as the argument.

Kinds 2 and 3 are stored as object id + name and re-resolved on every use, so a
detach/re-attach mid-tuning cannot dangle. Kind 1 is vanilla's raw item pointer:
leave adjust mode before the item is destroyed.

## Controls (while adjust mode is on)

Single presses, sticky — no held chords:

- **Numpad 7 / 8 / 9** = pick the X / Y / Z axis
- **Numpad 6** = toggle move ↔ rotate
- **Insert / Delete** = nudge − / + on that axis
- **PgUp / End** = step size up / down (never below one step)

The overlay shows the current mode, axis and steps. These are keys GAMMA
leaves free in both `user.ltx` and its MCM hotkeys. Vanilla's held chords
(LShift/LAlt + Z/X/C + arrows) all collided there — drop-item, Autolooter, the
quick action wheel, sprint toggle, movement. The tuner does not swallow its
keys, so on another modpack check the same two places: a key bound there
fires its own action as well while you tune.

The overlay prints live values **in config-key format**:

| Target kind | Overlay keys | Units |
| --- | --- | --- |
| script_attachment | `xrr_hand_offset_pos` / `xrr_hand_offset_rot` (+ rad equivalent) | meters / degrees |
| weapon | `position` / `orientation` (`strap_*` when strapped, tagged `(STRAPPED)`) | meters / degrees |
| CAttachableItem | `attach_position_offset` / `attach_angle_offset`, plus `xrr_hand_offset_rot` | meters / radians, degrees |

## Caveats

- Weapon `position`/`orientation` keys are **global to every NPC** holding
  that weapon section — after tuning against the avatar's XRMPE pose, check a
  vanilla NPC holding the same item.
- Config edits change the HELLO config fingerprint — deploy to both installs.
- The separate HUD-position tuner (`hud_adjust_*`, player_hud_tune.cpp) stays
  DEBUG-only.

## Already-tuned values (shipped in mod_system_xrr_attachments.ltx)

- 2026-07-12: `device_pda_1/2/3`, all seven `detector_*` sections (one shared
  offset), `wpn_binoc` (covers `wpn_binoc_inv` via inheritance).
- 2026-09-24: `device_flashlight`.
- 2026-11-09: `device_glowstick` (covers the orange/red/blue variants via
  inheritance), re-tuned on the real attached item. The earlier row compensated
  for the old pure-visual prop, which drew this skinned, motionless model with
  uncalculated bones.
