#pragma once
#include <steam/steamnetworkingtypes.h>

struct XrrReader;
class  XrrNetManager;
class  CPHMovementControl;

struct PhysSyncEntry
{
    u32     last_sent_frame;        // host frame counter — drives distance-band skip
    u32     last_changed_ms;        // Device.dwTimeGlobal — drives SETTLE_MS
    u32     last_settled_emit_ms;   // Device.dwTimeGlobal — throttles settled keep-alive
    Fvector last_sent_pos;
    Fvector last_scan_pos;
    float   last_sent_qx, last_sent_qy, last_sent_qz, last_sent_qw;
    u32     grace_expire;
};

// Peer-side per-object snapshot state for kinematic interpolation.  We hold
// the two most recent broadcasts (prev/curr) plus their arrival timestamps,
// and lerp between them at render time = now - INTERP_DELAY_MS so peer renders
// ~100 ms behind real-time but smoothly.  Mirrors the snapshot-interpolation
// pattern from Quake/Source.
struct KinObjectState
{
    u32         prev_ms;     // arrival time of the older snapshot
    Fvector     prev_pos;
    Fquaternion prev_quat;
    u32         curr_ms;     // arrival time of the newer snapshot
    Fvector     curr_pos;
    Fquaternion curr_quat;
    bool        has_prev;    // true once two broadcasts have arrived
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
    bool is_body_disabled(u16 id) const { return m_body_disabled.count(id) != 0; }

    // Most-recent local-kick timestamp for an object, or 0 if we've never
    // kicked it locally.  The bulk handler reads this to skip drift
    // corrections during the kick→host round-trip window — otherwise the
    // 75 Hz bulk stream fights the freshly-kicked local state and the
    // box "tumbles" instead of cleanly translating.
    u32 last_local_kick_ms(u16 id) const
    {
        auto it = m_push_debounce.find(id);
        return it != m_push_debounce.end() ? it->second : 0;
    }

    // Peer-side snapshot buffering for kinematic interpolation.  The bulk
    // handler pushes incoming broadcasts here; apply_kinematic_interp
    // (called from on_peer_tick every frame) reads two snapshots and lerps
    // between them at render time.  Also disables the shell once per object
    // so the local ODE doesn't drive prop motion.
    void push_kinematic_snapshot(u16 id, const Fvector& pos, const Fquaternion& quat,
                                 class CPhysicsShell* shell);

    void reset();

private:
    void detect_contact_push(XrrNetManager* mgr, u32 dt_ms);
    void freeze_settled_items();
    void apply_kinematic_interp();   // peer-side per-frame interpolation

    xr_hash_map<u16, PhysSyncEntry>  m_tracked;
    xr_hash_map<u16, Fvector>        m_settled;   // id → position when settled
    xr_hash_map<u16, u32>            m_push_debounce;  // id → last push timestamp
    xr_set<u16>                      m_frozen_items;    // items made immovable
    xr_set<u16>                      m_freeze_candidates; // items with active physics to check for settle
    xr_hash_map<u16, KinObjectState> m_kin_snapshots;   // peer-side: last 2 broadcasts per object
    xr_set<u16>                      m_body_disabled;   // peer-side: shells we've Disabled (one-shot)
    u32 m_tick{ 0 };               // host frame counter (drives distance-band skip)
    u32 m_housekeep_accum{ 0 };    // drives 10 Hz settle/change detection
    u32 m_scan_accum{ 0 };         // drives 1 Hz proximity scan
    u32 m_freeze_accum{ 0 };
    u32 m_cursor{ 0 };             // round-robin index for amortized emit
    Fvector m_local_prev_pos{ 0.f, 0.f, 0.f };  // local actor's position last tick (contact-push detect)
    bool    m_local_prev_valid{ false };
};

// ── Bridge functions (called from engine code) ─────────────────────────────

void xrr_on_phys_impulse(u16 target_id, const Fvector& hit_pos,
                         const Fvector& dir, float impulse, u16 bone_id);
void xrr_mark_phys_explosion(const Fvector& center, float radius);
void xrr_physics_sync_reset();
bool xrr_is_item_frozen(u16 id);

// Install a contact callback on the proxy that logs whenever it touches a
// physics prop.  Diagnostic only — doesn't modify do_colide or apply force.
void xrr_install_proxy_contact_logger(CPHMovementControl* mc);

// DIAGNOSTIC: install a READ-ONLY contact logger on the local actor (host)
// — no force application, no wake calls, no body modification.  Just
// dBodyGetPosition/Velocity/Force + the same en/has_obj/obj_act/isl_act
// fields as the proxy logger, so host's push and peer's push can be
// compared frame-for-frame in the same log to see what's different about
// the engine's state in each case.
void xrr_install_actor_contact_diag(CPHMovementControl* mc);

// Predicate: is this prop's body managed as a peer-side kinematic mirror
// (i.e. host-authoritative, replicated via PHYS_STATE_BULK and recorded
// in m_body_disabled)?  Used by CPHCollisionDamageReceiver to suppress
// local collision damage on mirror boxes — host is the only authority
// for fracture / destruction on these props, so any local collision
// damage would just desync (peer's box destroyed while host's intact).
bool xrr_is_peer_kinematic_prop(u16 id);

// ── Join-time bulk ─────────────────────────────────────────────────────────

void xrr_send_join_physics_objects(HSteamNetConnection conn, u64 netid);

// ── Runtime handlers (called from dispatch) ────────────────────────────────

void xrr_handle_phys_state_bulk(XrrReader& rd);
void xrr_handle_phys_impulse(XrrReader& rd, HSteamNetConnection sender);
void xrr_handle_join_phys_objects(XrrReader& rd);
