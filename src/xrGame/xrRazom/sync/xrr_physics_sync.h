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

// Record a proxy's INTENT velocity (the peer's actor input, before contact
// pinning).  The proxy contact callback reads this to push physics props in
// the player's intended direction — using dBodyGetLinearVel(proxy_body) on
// its own returns a jittery low value when the proxy is pinned against the
// prop, producing random push directions.  body is the proxy's character
// dBodyID; passed as void* so the engine bridge stays ODE-free.
void xrr_set_proxy_intent_velocity(void* body, const Fvector& vel);

// Milliseconds since the proxy's character body last touched a physics prop
// (returns u32(-1) if never).  ai_stalker.cpp UpdateCL reads this to decide
// whether to skip the per-frame SetPosition teleport: while the mirror is
// pressing on a prop, the teleport would slam it back to peer's stuck
// position each frame, preventing it from advancing on host to actually
// push the prop via ODE contact constraint.  Letting the mirror "drift
// forward" briefly during a push is what allows host's box to receive
// sustained contact force.
u32 xrr_proxy_ms_since_prop_contact(void* body);

// Install the proxy-vs-physics-prop collision filter on a CProxyStalker's
// character movement control.  DEPRECATED in favor of xrr_make_proxy_heavy,
// kept declared in case we need to fall back.
void xrr_install_proxy_prop_filter(CPHMovementControl* mc);

// PHASE-1 DIAGNOSTIC: install a contact callback on the proxy that just
// logs whenever it touches a physics prop.  Doesn't modify do_colide.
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

// Mirror push cushion.  Returns true when a contact-damage event should be
// dropped because no real momentum exists on either side of the contact.
// Asymmetric by design: only player-dummy damagers activate the cushion;
// host actor, NPCs, prop-vs-prop chains, poltergeist-thrown props hitting
// the mirror all bypass it.
//
// Gate: max(peer_intent_xz, prop_speed_total) < CUSHION_M_PER_S.  Reads
// peer's intent from g_proxy_intent_vel (the PLAYER_VEL stream — peer's
// real input, never spiked by host-side substep math) and the prop's
// stored ODE velocity (real momentum on the prop).  We do NOT read the
// mirror's own dBodyGetLinearVel — TryPosition's catch-up substep writes
// phantom velocities (up to ~15 m/s) into it that would defeat the gate
// (verified xray_riabk.log:5065, 2026-05-24).  Peer's intent and the
// prop's true velocity together cover walking push, post-stop coast,
// TryPosition phantom, wedged push (all suppress), as well as sprint
// impact and thrown-prop hits (both allow).
bool xrr_mirror_cushion_suppress(u16 damager_id, u16 our_id, u16 our_bone_id);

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
