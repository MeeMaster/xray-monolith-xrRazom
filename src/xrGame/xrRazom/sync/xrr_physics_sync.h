#pragma once
#include <steam/steamnetworkingtypes.h>

struct XrrReader;
class  XrrNetManager;

struct PhysSyncEntry
{
    u32     last_sent_tick;
    u32     last_changed_tick;
    Fvector last_sent_pos;
    Fvector last_scan_pos;
    float   last_sent_qx, last_sent_qy, last_sent_qz, last_sent_qw;
    u32     grace_expire;
};

class XrrPhysBroadcast
{
public:
    XrrPhysBroadcast() = default;

    void on_host_tick(u32 dt_ms, XrrNetManager* mgr);
    void on_peer_tick(u32 dt_ms, XrrNetManager* mgr);
    void mark_interesting(u16 object_id);
    void mark_explosion_area(const Fvector& center, float radius);
    void add_freeze_candidate(u16 object_id);
    void on_object_destroyed(u16 id);
    bool is_item_frozen(u16 id) const { return m_frozen_items.count(id) != 0; }
    void reset();

private:
    void detect_contact_push(XrrNetManager* mgr);
    void freeze_settled_items();

    xr_hash_map<u16, PhysSyncEntry>  m_tracked;
    xr_hash_map<u16, Fvector>        m_settled;   // id → position when settled
    xr_hash_map<u16, u32>            m_push_debounce;  // id → last push timestamp
    xr_set<u16>                      m_frozen_items;    // items made immovable
    xr_set<u16>                      m_freeze_candidates; // items with active physics to check for settle
    u32 m_accum{ 0 };
    u32 m_tick{ 0 };
    u32 m_peer_accum{ 0 };
    u32 m_peer_tick{ 0 };
    u32 m_freeze_accum{ 0 };
    Fvector m_peer_prev_pos{ 0.f, 0.f, 0.f };
    bool    m_peer_prev_valid{ false };
};

// ── Bridge functions (called from engine code) ─────────────────────────────

void xrr_on_phys_impulse(u16 target_id, const Fvector& hit_pos,
                         const Fvector& dir, float impulse, u16 bone_id);
void xrr_mark_phys_explosion(const Fvector& center, float radius);
void xrr_physics_sync_reset();
bool xrr_is_item_frozen(u16 id);

// ── Join-time bulk ─────────────────────────────────────────────────────────

void xrr_send_join_physics_objects(HSteamNetConnection conn, u64 netid);

// ── Runtime handlers (called from dispatch) ────────────────────────────────

void xrr_handle_phys_state_bulk(XrrReader& rd);
void xrr_handle_phys_impulse(XrrReader& rd);
void xrr_handle_join_phys_objects(XrrReader& rd);
