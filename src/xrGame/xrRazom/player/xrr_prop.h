#pragma once

class CGameObject;

// Cosmetic hand prop for a body's use animation (the guitar, the rescue injector):
// a script_attachment, never a real item; one slot per body. It draws only where
// the body itself draws.

// Replaces any prop with the section's `visual` on `attach_bone_name`, offset by
// `xrr_hand_offset_pos/rot` (degrees) or `attach_position/angle_offset` (radians).
// False when the section has no visual.
bool xrr_attach_prop(CGameObject* owner, pcstr section);

void xrr_detach_prop(CGameObject* owner);
