#pragma once
#include <steam/steamnetworkingtypes.h>

struct XrrReader;
class  XrrNetManager;
class  CPHMovementControl;

struct PhysSyncEntry
{
    u32     last_sent_frame;   // host frame counter — drives distance-band skip
    u32     last_changed_ms;   // Device.dwTimeGlobal — drives SETTLE_MS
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

// Install the proxy-vs-physics-prop collision filter on a CProxyStalker's
// character movement control.  DEPRECATED in favor of xrr_make_proxy_heavy,
// kept declared in case we need to fall back.
void xrr_install_proxy_prop_filter(CPHMovementControl* mc);

// Install a contact filter that rejects ALL collisions between this
// character and any physics prop while in an xrr session.  Called from
// both CActor::reinit (local player) and CProxyStalker::net_Spawn (host's
// proxy of peer) so character↔prop momentum transfer is removed on every
// side — only debounced kicks from detect_contact_push move physics
// props.  Outside an xrr session the callback is inert.
void xrr_install_actor_prop_filter(CPHMovementControl* mc);

// Apply effectively-infinite mass to a proxy stalker's character body.
// Replaces the do_colide=false filter — the proxy now collides physically
// (so barrels can't roll through where peer's avatar stands) but is
// immovable from any impulse (so barrel collisions don't push the proxy
// and barrel motion stays driven by replicated kicks).  Goes through
// CPHCharacter::SetMas which calls dBodySetMass internally — no engine
// modification needed for this path (unlike CPHElement::setMass which we
// also fix for prop-side use).
void xrr_make_proxy_heavy(CPHMovementControl* mc);

// ── Join-time bulk ─────────────────────────────────────────────────────────

void xrr_send_join_physics_objects(HSteamNetConnection conn, u64 netid);

// ── Runtime handlers (called from dispatch) ────────────────────────────────

void xrr_handle_phys_state_bulk(XrrReader& rd);
void xrr_handle_phys_impulse(XrrReader& rd, HSteamNetConnection sender);
void xrr_handle_join_phys_objects(XrrReader& rd);
