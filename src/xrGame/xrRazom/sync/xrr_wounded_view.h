#pragma once

// First-person layer of a rescue hold on the rescuer's own machine: the hands clip,
// camera zoom onto the target and shake, sound and HUD FOV. xrr_wounded owns when a
// hold runs and calls start/stop on its edges; nothing here goes on the wire.

// The hands must be free first: player_hud::allow_script_anim().
bool xrr_wounded_view_can_start();

// The zoom tracks anchor, a point in the target's own frame (the crosshair hit that
// armed the hold), so it follows a crawling body. Tunables come from hud_section.
void xrr_wounded_view_start(pcstr hud_section, u16 target_id, const Fvector& anchor);

// Undoes start on the same actor; the zoom eases out on its own.
void xrr_wounded_view_stop();

// The local actor was recreated: drop the state without touching the new actor.
void xrr_wounded_view_forget();

void xrr_wounded_view_release_sound();
