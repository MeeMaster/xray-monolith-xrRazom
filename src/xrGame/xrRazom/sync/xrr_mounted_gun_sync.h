#pragma once

struct XrrReader;
class  XrrNetManager;

// Car weapons as host-driven replays: the host streams each active gun's firing
// flag and desired direction; the peer's own CCarWeapon turns the barrel and
// fires visual-only bullets.

void xrr_mounted_gun_host_tick(u32 dt_ms, XrrNetManager* mgr);
void xrr_mounted_gun_peer_tick();

void xrr_handle_mounted_gun_state(XrrReader& rd);

void xrr_mounted_gun_sync_reset();
