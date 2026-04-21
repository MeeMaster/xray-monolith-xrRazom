#pragma once

// Thin bridge between vanilla engine code and xrRazom networking.
// Engine files include only this header — they see no xrRazom internals.

// Called from CInventoryOwner::OnReceiveInfo when the actor acquires a new
// info portion (via dialog, task completion, or direct Lua give_info_portion).
// No-op when no host session is active.
void xrr_on_actor_info_portion(const char* info_id);
