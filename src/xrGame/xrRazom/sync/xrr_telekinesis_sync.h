#pragma once
#include <steam/steamnetworkingtypes.h>

struct XrrReader;
class  XrrNetManager;

// ── Host-side tracking ────────────────────────────────────────────────────

struct TeleGrabEntry
{
    u16   monster_id;
    u8    monster_type;   // 0 = burer, 1 = poltergeist
    float target_height;
};

// ── Peer-side tracking ────────────────────────────────────────────────────

struct TelePeerEntry
{
    u16     monster_mirror_id;
    u8      monster_type;
    bool    effects_active;
    Fvector target_pos;
    Fquaternion target_rot;
    bool    has_target;
};

// ── Host API (called from engine bridge hooks) ────────────────────────────

void xrr_tele_on_activate  (u16 monster_id, u16 object_id, u8 monster_type, float height);
void xrr_tele_on_fire_t    (u16 monster_id, u16 object_id,
                             float tx, float ty, float tz, float fire_time);
void xrr_tele_on_deactivate(u16 monster_id);

void xrr_tele_host_tick(XrrNetManager* mgr);
bool xrr_tele_is_grabbed(u16 object_id);
bool xrr_tele_is_peer_grabbed(u16 object_id);
bool xrr_tele_in_throw_grace(u16 object_id);
void xrr_tele_mark_grabbed_interesting(XrrNetManager* mgr);

// ── Peer handlers (called from dispatch) ──────────────────────────────────

void xrr_handle_tele_grab   (XrrReader& rd);
void xrr_handle_tele_release(XrrReader& rd);

// ── Per-frame interpolation (called from XrrNetManager::update) ──────────

void xrr_tele_peer_frame_update(float dt);
void xrr_tele_peer_set_target(u16 local_id, const Fvector& pos, const Fquaternion& rot);

// ── Lifecycle ─────────────────────────────────────────────────────────────

void xrr_tele_reset();
void xrr_tele_cleanup_peer_effects();

// ── Join-time bulk ────────────────────────────────────────────────────────

void xrr_send_join_tele_objects(HSteamNetConnection conn, u64 netid);
