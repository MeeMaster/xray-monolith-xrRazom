#pragma once
#include "ai/stalker/ai_stalker.h"

struct SHit;
class CInventoryItem;

// CProxyStalker — client entity for peer player-proxy NPCs.
// Inherits all CAI_Stalker plumbing; overrides the hot-path virtual methods to
// implement proxy behaviour directly, removing the need for xrr_is_mirror_npc()
// guards inside CAI_Stalker for player proxies.  NPC mirror guards in CAI_Stalker
// remain and are now NPC-mirror-only.
class CProxyStalker : public CAI_Stalker
{
    typedef CAI_Stalker inherited;
public:
    BOOL net_Spawn(CSE_Abstract* DC) override;
    void Hit(SHit* pHDS) override;
    bool is_proxy_player() const override { return true; }

    void shedule_Update(u32 DT) override;
    void OnItemTake(CInventoryItem* item) override;
    void OnItemDrop(CInventoryItem* item, bool just_before_destroy) override;

    // ── Player-proxy state application (called from RPC handlers) ────────────
    void apply_flags(u8 flags, u8 slot, u8 vtier, u8 shot_delta);
    void apply_equipped(pcstr visual, pcstr weapon, u8 slot, u8 addon_state,
                        u8 fire_mode, u8 gl_mode, pcstr detector,
                        pcstr torch_sec, u8 torch_on);
    void apply_grenade_throw(pcstr section, const Fvector& origin, const Fvector& velocity);
    void apply_death();

    // ── Peer animation state machine ────────────────────────────────────────
    void play_peer_anim(pcstr motion, u8 flags, float duration_sec, pcstr item_section = nullptr);
    void cancel_peer_anim();
    bool is_peer_anim_playing() const { return m_anim_deadline_ms > 0; }

    u8   last_fire_flags() const { return m_last_fire_flags; }

    // Remote actor velocity from PLAYER_STATE.  Used by CAI_Stalker::UpdateCL
    // velocity-feed block to give the proxy's ODE body the peer's actual
    // instantaneous velocity (instead of NET-sample-delta which lags +
    // averages).  Freshness window: 100 ms — outside that, fall back to
    // NET-delta derivation (which is still correct, just lower-fidelity).
    void apply_remote_velocity(const Fvector& v);
    bool get_remote_velocity(Fvector& out) const override;

private:
    void apply_fire(u8 flags, u8 shot_delta);

    u8  m_last_fire_flags  = 0;
    u8  m_rising_credit    = 0;
    u8  m_last_body        = u8(-1);
    u8  m_last_mental      = u8(-1);

    u32  m_anim_deadline_ms = 0;
    u8   m_anim_flags       = 0;
    char m_anim_name[64]    = {};
    bool m_has_item_prop    = false;

    Fvector m_remote_velocity { 0, 0, 0 };
    u32     m_remote_velocity_ts { 0 };
    // "Active" remote velocity — last received with magnitude > 0.5 m/s.
    // Held across the noise frames where peer's intent override fails to
    // fire (peer's actor blocked by kinematic box → actual vel ≈ 0.04 → no
    // override → sent_vel ≈ 0.04).  Using the held vector feeds the proxy's
    // character body a stable walk velocity, so contact with host's box
    // produces smooth ODE momentum transfer instead of yo-yo behavior.
    Fvector m_remote_velocity_active { 0, 0, 0 };
    u32     m_remote_velocity_active_ts { 0 };
};
