# In-game attachment / prop / weapon-offset tuner

A dev-only console tool for live-tuning item placement instead of blind
config-edit → rebuild → look cycles. **Not kept in the tree** — it touches six
engine files (`console_commands.cpp`, `attachable_item.*`, `UIGameSP.*`,
`ActorInput.cpp`) and would complicate the develop-gamma merge, so it lives as
a paste-ready patch next to this doc.

## Apply / remove

```powershell
git apply docs/attachment_tuner_patch.diff      # enable (then build)
git apply -R docs/attachment_tuner_patch.diff   # remove
```

Verified to apply cleanly on develop @ the commit that added it. If it ever
stops applying, the patch is small enough to re-seat by hand — the anchor
points are `CCC_TuneAttachableItem` (console_commands.cpp), the
`attach_adjust_mode_*` functions (attachable_item.cpp), and the three
`hud_adj_mode` early-return gates (ActorInput.cpp).

## What it does

Un-gates the vanilla DEBUG-only `dbg_adjust_attachable_item` command for
release builds and extends it with three target kinds:

1. **`CAttachableItem`** on your own actor, by section arg — vanilla behavior.
2. **`script_attachment` props** on the object under the crosshair — the
   xrRazom pure-visual bone props: `xrr_detector` (avatar PDA/detector),
   `xrr_item_prop` (avatar use-anim item), `xrr_mirror_prop` (mirror campfire
   props). Uses `HUD().GetRQ()`, so any distance works (`ObjectWeLookingAt`
   is 2m-gated — deliberately not used). No arg → auto-picks a single
   attachment; several → lists their names in console.
3. **`CWeapon` world offset** (`m_Offset` / `m_StrapOffset`) — for items armed
   as real weapons on the avatar (binoculars: `is_binoc` skips the
   script_attachment path). Falls back to the looked-at NPC's armed weapon, or
   pass the weapon section as arg.

Targets are stored as object-id + name and re-resolved on every use, so a
detach/re-attach mid-tuning can't dangle. Toggle: run the command again.

## Controls (while adjust mode is on)

- Hold **LShift** = move, **LAlt** = rotate (actor/camera input is suppressed
  while either is held — the arrow keys won't turn the camera)
- Hold **Z / X / C** = X / Y / Z axis
- **← / →** = apply move/rotate on that axis; **PgUp / PgDn** = step size

The overlay prints live values **in config-key format** — copy them into
`xrRazom/gamedata/configs/mod_system_xrr_attachments.ltx`:

| Target kind | Overlay keys | Units |
| --- | --- | --- |
| script_attachment | `xrr_hand_offset_pos` / `xrr_hand_offset_rot` (+ rad equivalent) | meters / degrees |
| weapon | `position` / `orientation` (`strap_*` when strapped, tagged `(STRAPPED)`) | meters / degrees |
| CAttachableItem | `attach_position_offset` / `attach_angle_offset` | meters / radians |

## Caveats

- Weapon `position`/`orientation` keys are **global to every NPC** holding
  that weapon section — after tuning against the avatar's XRMPE pose, check a
  vanilla NPC holding the same item.
- Config edits change the HELLO config fingerprint — deploy to both installs.
- The patch also fixes a latent vanilla OOB in the tuner (arrows with no
  Z/X/C held indexed `Fvector[-1]`) and gives the ambiguous-attachment case a
  clean listing + stop instead of fallthrough.
- The separate HUD-position tuner (`hud_adjust_*`, player_hud_tune.cpp) stays
  DEBUG-only; the patch does not touch its behavior.

## Already-tuned values (shipped in mod_system_xrr_attachments.ltx)

2026-07-12, tuned live with this tool: `device_pda_1/2/3`, all seven
`detector_*` sections (one shared offset), `wpn_binoc` (covers
`wpn_binoc_inv` via inheritance).
