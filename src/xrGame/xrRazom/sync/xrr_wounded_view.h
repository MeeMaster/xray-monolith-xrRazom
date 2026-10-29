#pragma once

// First-person layer of a rescue hold on the rescuer's own machine: the hands clip,
// camera zoom and shake, sound and HUD FOV. xrr_wounded owns when a hold runs and
// calls start/stop on its edges; nothing here goes on the wire.

// The hands must be free first: player_hud::allow_script_anim().
bool xrr_wounded_view_can_start();

// pick_range: crosshair distance to the downed teammate when the hold armed.
void xrr_wounded_view_start(pcstr hud_section, float pick_range);

// Undoes start on the same actor; the zoom eases out on its own.
void xrr_wounded_view_stop();

// The local actor was recreated: drop the state without touching the new actor.
void xrr_wounded_view_forget();
