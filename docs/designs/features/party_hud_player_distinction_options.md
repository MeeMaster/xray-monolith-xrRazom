# Party HUD — player vs NPC slot distinction (potential improvement)

**Status:** proposed, not implemented. Design options captured for later.
**Area:** `xrRazom/gamedata/scripts/xrr_peer_hud.script` + `xrRazom/gamedata/configs/ui/ui_xrrazom_hud.xml`.

## Problem

The party HUD slots (connected players) sit directly above the vanilla
`axr_companions` companion column and are built from the same
`companion_list:slot` template, so at a glance a player slot and an NPC
companion slot look nearly identical. Today the only distinction is the
nameplate caption (players show a name; NPC companions show a distance
readout). We want a **more obvious** player-vs-NPC cue.

Useful lever: we only build the *party* slots — the companion column is
`axr_companions`, which we never touch — so anything we add to our slots
automatically reads as "not an NPC." Free rein on styling.

## Options considered

| Opt | Treatment | Obviousness | Cost |
|---|---|---|---|
| **A** | Bright accent **border** around player slots | High — frames the whole slot, scannable in peripheral vision | Low–moderate: 4 thin `ui_xrr_solid` edge strips (~2px) as slot children, tinted once at init. No new assets. |
| **B** | **Tinted slot background** | Low — the portrait covers most of the slot, so it only shows as a thin margin + hue shift | Trivial: one `s.background:SetTextureColor(...)` |
| **C** | Solid **colored nameplate bar** (replace the transparent-black caption backing with an accent fill) | Medium — reinforces the existing nameplate cue | Low: change `nameplate_bg` colour |

## Recommendation

**Option A (uniform accent border)**, optionally combined with **C** for the
strongest read (border + solid nameplate bar).

- **Colour = a single uniform "player" accent** (cyan / blue), **not**
  faction-tinted — faction is already carried by the corner dot, so the border
  should mean "player," full stop. Cyan/blue also stays clear of the green
  health bar and the yellow team-role dots.
- **Feasibility:** self-contained, no C++, no new assets, `-SkipBuild`. Build
  the frame from the existing `ui_xrr_solid` texture (4 tinted edge strips,
  children of the slot base, drawn on top), tinted once in `InitControls`.
  Colour tuned in-game.

## Mockup (reproducible)

Baseline NPC slot vs. the three player treatments (A accent border / B tinted
bg / C colored nameplate bar). Self-contained HTML — open in a browser.

```html
<div style="background:#2b2b2b; border-radius:12px; padding:1.25rem; display:flex; gap:18px; flex-wrap:wrap; justify-content:center; font-family:sans-serif;">
  <div style="display:flex; flex-direction:column; align-items:center; gap:8px;">
    <div style="position:relative; width:96px; height:74px; background:#1c1f1c; border:1px solid #3a3f3a; border-radius:4px; padding:5px 5px 0;">
      <div style="width:86px; height:46px; background:#33383a; display:flex; align-items:center; justify-content:center; color:#6b7278; font-size:26px;">&#128100;</div>
      <div style="position:absolute; top:4px; right:4px; width:9px; height:9px; border-radius:50%; background:#e8c020;"></div>
      <div style="position:absolute; left:8px; top:34px; color:#c8c8c8; font-size:11px; font-family:monospace;">2.7 m</div>
      <div style="display:flex; gap:1px; margin-top:3px;"><span style="flex:1;height:5px;background:#6fd23c"></span><span style="flex:1;height:5px;background:#6fd23c"></span><span style="flex:1;height:5px;background:#6fd23c"></span><span style="flex:1;height:5px;background:#2a2f2a"></span></div>
    </div>
    <span style="font-size:12px; color:#bbb;">NPC (baseline)</span>
  </div>
  <div style="display:flex; flex-direction:column; align-items:center; gap:8px;">
    <div style="position:relative; width:96px; height:74px; background:#1c1f1c; border:2px solid #3fa7ff; border-radius:4px; padding:4px 4px 0;">
      <div style="width:86px; height:46px; background:#33383a; display:flex; align-items:center; justify-content:center; color:#6b7278; font-size:26px;">&#128100;</div>
      <div style="position:absolute; top:3px; right:3px; width:9px; height:9px; border-radius:50%; background:#e8c020;"></div>
      <div style="position:absolute; left:7px; top:34px; color:#eaeaea; font-size:11px; font-weight:500;">HIBISCUS</div>
      <div style="display:flex; gap:1px; margin-top:3px;"><span style="flex:1;height:5px;background:#6fd23c"></span><span style="flex:1;height:5px;background:#6fd23c"></span><span style="flex:1;height:5px;background:#6fd23c"></span><span style="flex:1;height:5px;background:#2a2f2a"></span></div>
    </div>
    <span style="font-size:12px; color:#3fa7ff;">A · accent border</span>
  </div>
  <div style="display:flex; flex-direction:column; align-items:center; gap:8px;">
    <div style="position:relative; width:96px; height:74px; background:#16232e; border:1px solid #2f5f7a; border-radius:4px; padding:5px 5px 0;">
      <div style="width:86px; height:46px; background:#2c3d47; display:flex; align-items:center; justify-content:center; color:#6b8290; font-size:26px;">&#128100;</div>
      <div style="position:absolute; top:4px; right:4px; width:9px; height:9px; border-radius:50%; background:#e8c020;"></div>
      <div style="position:absolute; left:8px; top:34px; color:#eaeaea; font-size:11px; font-weight:500;">HIBISCUS</div>
      <div style="display:flex; gap:1px; margin-top:3px;"><span style="flex:1;height:5px;background:#6fd23c"></span><span style="flex:1;height:5px;background:#6fd23c"></span><span style="flex:1;height:5px;background:#6fd23c"></span><span style="flex:1;height:5px;background:#2a2f2a"></span></div>
    </div>
    <span style="font-size:12px; color:#bbb;">B · tinted slot bg</span>
  </div>
  <div style="display:flex; flex-direction:column; align-items:center; gap:8px;">
    <div style="position:relative; width:96px; height:74px; background:#1c1f1c; border:1px solid #3a3f3a; border-radius:4px; padding:5px 5px 0;">
      <div style="width:86px; height:46px; background:#33383a; display:flex; align-items:center; justify-content:center; color:#6b7278; font-size:26px;">&#128100;</div>
      <div style="position:absolute; top:4px; right:4px; width:9px; height:9px; border-radius:50%; background:#e8c020;"></div>
      <div style="position:absolute; left:5px; right:5px; top:30px; background:#1f6fb0; color:#eaf3ff; font-size:11px; font-weight:500; padding:1px 3px;">HIBISCUS</div>
      <div style="display:flex; gap:1px; margin-top:3px;"><span style="flex:1;height:5px;background:#6fd23c"></span><span style="flex:1;height:5px;background:#6fd23c"></span><span style="flex:1;height:5px;background:#6fd23c"></span><span style="flex:1;height:5px;background:#2a2f2a"></span></div>
    </div>
    <span style="font-size:12px; color:#bbb;">C · colored nameplate bar</span>
  </div>
</div>
```
