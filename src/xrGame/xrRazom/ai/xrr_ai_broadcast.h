#pragma once
#include "../core/xrr_buf.h"
#include <unordered_set>

// Maximum payload size for unreliable bulk messages.
// GNS silently drops unreliable packets over ~1200 bytes on relay connections.
// We use 1100 to leave headroom for headers and future field expansion.
constexpr u32 XRR_BULK_CHUNK_BYTES = 1100;

// Distance-based broadcast bands (squared, in meters²).
constexpr float XRR_BAND_NEAR_SQ  =   50.f *  50.f;   //   0 –  50 m
constexpr float XRR_BAND_MID_SQ   =  100.f * 100.f;   //  50 – 100 m
constexpr float XRR_BAND_FAR_SQ   =  200.f * 200.f;   // 100 – 200 m

// Tick-skip intervals per band: how many ticks between sends.
// Base tick rate = 60 Hz (period 16 ms under normal load; coarser under heavy load).
constexpr u32   XRR_SKIP_NEAR     =  1;   // every tick (~60 Hz)
constexpr u32   XRR_SKIP_MID      =  3;   // every 3rd tick (~20 Hz)
constexpr u32   XRR_SKIP_FAR      =  8;   // every 8th tick (~7.5 Hz)
constexpr u32   XRR_SKIP_VERY_FAR = 20;   // every 20th tick (~3 Hz)

// Per-tick amortization cap: max write_entity calls per tick.
constexpr u32   XRR_AMORT_CAP     = 20;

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
    u16     aim_target_host_id { 0xFFFF }; // last transmitted CSightAction target host_id
                                           // (0xFFFF = sight is non-object-typed / cleared).
                                           // Drives AI_AIM_TARGET edge dedup.
    u8      last_xrr_action { 0 };     // last seen CBaseMonster::xrr_action — drives rotation-jump rising-edge detection (eControlRotationJump value=7)
    u8      prev_ammo_elapsed { 0xFF };// ammo-elapsed at last sent update; 0xFF = no weapon / uninitialised (shot-delta baseline)
    u16     prev_weapon_id   { u16(-1) }; // active weapon id at last sent update (shot-delta weapon-swap guard)
    xr_string last_weapon_section;     // last transmitted weapon section for delta detection
};

// Host-side broadcast loop: capped at ~60 Hz (16 ms period under normal load;
// 33 / 66 ms under heavy / extreme NPC×peer load). Distance-band skip intervals
// throttle per-NPC rate on top of that. Iterates all online stalkers and monsters,
// computes per-entity delta masks, and sends a batched ALIFE_NPC_STATE_BULK packet.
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

    // Remove cached state for a single entity (death / offline).
    // Also erases the entity from m_alive_npcs — the scan loop's registry —
    // so the existing xrr_on_entity_die call site doesn't need a second hook.
    void prune_entity(u32 host_id);

    // Add a host-local NPC (CAI_Stalker / CBaseMonster) to the scan registry.
    // Called from xrr_on_object_net_spawn for the "regular NPC" branch.
    // Player dummies are filtered out at the call site so they never enter.
    void add_alive_npc(u32 host_id);

private:
    u32 target_period_ms(u32 npc_count, u32 peer_count) const;

    u16 write_entity(XrrWriter& w, u32 host_id, class CCustomMonster* mon,
                     bool is_stalker);

    void collect_player_positions(class XrrNetManager* mgr);
    float dist_sq_to_nearest_player(const Fvector& pos) const;
    static u32 skip_interval_for_dist_sq(float dist_sq);

    // One-shot backfill: scan Level().Objects to seed m_alive_npcs with NPCs
    // that came online before session-start (and therefore missed the
    // xrr_on_object_net_spawn add path, which gates on is_session_active).
    // Runs lazily on the first on_host_tick after reset.
    void backfill_alive_npcs(class XrrNetManager* mgr);

    xr_hash_map<u32, AiSentState>  m_sent;
    std::unordered_set<u32>        m_alive_npcs;
    bool                           m_alive_npcs_seeded { false };
    u32                            m_tick  { 0 };
    u32                            m_accum { 0 };
    u32                            m_npc_count { 0 };
    xr_vector<Fvector>             m_player_positions;
    u32                            m_cursor { 0 };
};
