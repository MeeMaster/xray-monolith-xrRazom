#pragma once
#include "../core/xrr_buf.h"

// Maximum payload size for unreliable bulk messages.
// GNS silently drops unreliable packets over ~1200 bytes on relay connections.
// We use 1100 to leave headroom for headers and future field expansion.
constexpr u32 XRR_BULK_CHUNK_BYTES = 1100;

// Per-entity snapshot of the last state we transmitted to peers.
// Used to compute the delta mask; only changed fields are put on the wire.
struct AiSentState
{
    Fvector pos;
    float   body_yaw    { 0.f };
    float   torso_yaw   { 0.f };
    float   torso_pitch { 0.f };
    float   health      { 0.f };
    u8      flags       { 0 };   // body_state_flags byte
    u8      slot        { 0xFF };
    u8      velocity_tier{ 0 };
    u32     last_sent_tick { 0 };
    u8      planner_state { u8(-1) };  // eWorldOperator* low-byte; u8(-1) = initial/unknown
    u8      weapon_state  { 0 };       // CWeapon::EWeaponStates (eIdle, eReload, eFire, etc.)
    u8      weapon_substate { 0 };     // CWeapon::EWeaponSubStates (reload begin/process/end)
    u8      invulnerable  { 0 };       // last transmitted invulnerable() state
    xr_string last_weapon_section;     // last transmitted weapon section for delta detection
};

// Host-side broadcast loop: once per tick (30 Hz default), iterates all online
// stalkers and monsters, computes per-entity delta masks, and sends a batched
// ALIFE_NPC_STATE_BULK packet to all connected peers via XrrNetManager.
//
// Called from XrrNetManager::update() — host side only.
class XrrAiBroadcast
{
public:
    XrrAiBroadcast() = default;

    // Advance by dt_ms milliseconds.  Emits a bulk packet when the period elapses.
    void on_host_tick(u32 dt_ms, class XrrNetManager* mgr);

    // Forget all cached state (e.g. on level transition).
    void reset();

private:
    // Returns the current tick period in ms (30/20/15 Hz based on load).
    u32 target_period_ms(u32 npc_count, u32 peer_count) const;

    // Serialize one entity entry into w, update m_sent.
    // Returns the mask that was written (0 if skipped / heartbeat ok).
    u16 write_entity(XrrWriter& w, u32 host_id, class CCustomMonster* mon,
                     bool is_stalker);

    xr_hash_map<u32, AiSentState>  m_sent;         // host_id → last-sent
    u32                            m_tick  { 0 };  // monotonic tick counter
    u32                            m_accum { 0 };  // accumulated ms since last emit
    u32                            m_npc_count { 0 }; // previous tick's NPC count for period selection
};
