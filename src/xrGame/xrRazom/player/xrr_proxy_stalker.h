#pragma once
#include "ai/stalker/ai_stalker.h"
#include "../physics/xrr_remote_phys_sync.h"

struct SHit;
class CInventoryItem;
class XrrProxyActorAnim;

// CProxyStalker — client entity for peer player-proxy NPCs.
// Inherits all CAI_Stalker plumbing; overrides the hot-path virtual methods to
// implement proxy behaviour directly, removing the need for xrr_is_mirror_npc()
// guards inside CAI_Stalker for player proxies.  NPC mirror guards in CAI_Stalker
// remain and are now NPC-mirror-only.
class CProxyStalker : public CAI_Stalker
{
    typedef CAI_Stalker inherited;
public:
    CProxyStalker();
    ~CProxyStalker() override;

    // Swaps the etStalker CPHAICharacter for the vanilla-MP remote-actor body
    // (CPHActorCharacter) right after CAI_Stalker::_construct allocates it —
    // see xrr_AllocateMpActorCharacter in PHMovementControl.cpp.
    DLL_Pure* _construct() override;

    BOOL net_Spawn(CSE_Abstract* DC) override;
    void Hit(SHit* pHDS) override;
    bool is_proxy_player() const override { return true; }

    void shedule_Update(u32 DT) override;
    void UpdateCL() override;
    void OnItemTake(CInventoryItem* item) override;
    void OnItemDrop(CInventoryItem* item, bool just_before_destroy) override;

    // Proxy is driven entirely by PLAYER_STATE / PLAYER_EQUIPPED / apply_*
    // packets — it has no autonomous behaviour. CAI_Stalker::Think runs
    // brain().update() (the AXR_Beh behaviour planner) and movement().update()
    // (the AI movement state machine), both of which are nonsense on a
    // network-driven avatar and crash the moment AXR_Beh tries to parse a
    // waypoint string the proxy section never defines. shedule_Update's
    // earlier "bypass" was incomplete: it skipped CAI_Stalker::shedule_Update
    // but then CCustomMonster::shedule_Update virtual-dispatched Think back
    // into CAI_Stalker. Override Think() directly to break that chain.
    void Think() override {}

    // Predicted-state physics-sync hooks — engine pipeline in
    // CLevel::make_NetCorrectionPrediction invokes these on registered
    // CGameObjects.  We delegate to the helper.
    void PH_B_CrPr() override { m_phys_sync.ph_b_crpr(); }
    void PH_I_CrPr() override { m_phys_sync.ph_i_crpr(); }
    void PH_A_CrPr() override { m_phys_sync.ph_a_crpr(); }

    CRemotePhysSync&       remote_phys_sync()       { return m_phys_sync; }
    const CRemotePhysSync& remote_phys_sync() const { return m_phys_sync; }

    // ── Player-proxy state application (called from RPC handlers) ────────────
    // apply_flags feeds the body driver (mstate + aim → drive_body_anim) and runs
    // the strapped-mode + fire/reload state machine. Bullet fire is NOT here — it
    // arrives on the reliable ACTOR_SHOTS channel and replays via fire_mirror_shells;
    // apply_fire only handles knife stabs + reload/throw puppeting.
    void apply_flags(u8 flags, u8 slot, u8 vtier, u32 mstate);

    // True when the proxy holds a ready weapon (synced FLAG_MENTAL_LO). Gates the
    // xrr_player_lean spine/shoulder PITCH so it bends to aim only when armed; relaxed
    // states (fists / lowered / slung / PDA) keep the body upright with a head-only
    // look. Replaces the dead mental_state() gate — the set_mental_state sync was
    // removed with the body-driver rewrite, leaving the proxy pinned at Danger. Roll
    // (Q/E lean) is ungated and unaffected.
    bool body_should_aim() const { return m_body_aim; }

    // True when the peer is scoped / ADS / glassing (synced FLAG_AIM = IsZoomed —
    // includes binoculars and x8/x10 optics). Read host-side by the AI broadcast +
    // crow bubble to grant a narrow, long-reach high-rate "scope tier" so magnified
    // distant targets don't visibly teleport between sparse updates.
    bool is_scoped() const { return m_zoom_aim; }

    // Last synced PLAYER_STATE posture bits, queried by the xr_meet patch via
    // XrrPlayers() so host NPCs evaluate the PEER's weapon posture (not the
    // host actor's) when deciding the "lower your weapon" reaction.
    bool xrr_safemode()        const { return m_xrr_safemode; }
    bool xrr_weapon_strapped() const { return m_xrr_strapped; }

    // Per-frame body-animation driver (ported CActor::g_SetAnimation). Invoked
    // from CStalkerAnimationManager::update_impl via xrr_proxy_drive_body_anim,
    // between the PEER_ANIM (script) layer and the stalker global/split path.
    void drive_body_anim();

    // Strap transition with the holster/draw gesture (mirrors the vanilla stalker
    // CObjectActionStrapping: animate first, sling at the end). On the FLAG_STRAPPED
    // edge it drives the weapon's GetState to eHiding/eShowing so the g_SetAnimation
    // torso plays TW->holster / TW->draw while the weapon stays in hand, then flips
    // strapped_mode (weapon to/from the back) once the gesture finishes. Replaces the
    // instant apply_strapped_mode for player proxies. Driven per shedule_Update tick
    // (the gesture window) by update_strap_transition().
    void apply_strap_transition(bool want_strapped);
    // Puppet the reload animation: hold the host's weapon state/reload substate
    // (raw SetState/SetReloadState, no autonomous reload machine) so multi-phase
    // shotgun reloads match the real reload's length. See apply_fire reload edges.
    void apply_weapon_state(u8 weapon_state, u8 substate);
    void apply_equipped(pcstr visual, pcstr weapon, u8 slot, u8 addon_state,
                        u8 fire_mode, u8 gl_mode, pcstr detector,
                        pcstr torch_sec, u8 torch_on);
    void apply_grenade_throw(pcstr section, u32 host_grenade_id,
                             const Fvector& origin, const Fvector& velocity);
    // Drive the proxy's missile state machine through eThrow so the throw
    // animation plays even when the grenade entity itself is host-spawned
    // (the peer→host PLAYER_GRENADE_THROW path).  No-op if the active item
    // isn't the matching missile section.
    void drive_throw_animation(pcstr section);
    void apply_death();

    // ── Peer animation state machine ────────────────────────────────────────
    void play_peer_anim(pcstr motion, u8 flags, float duration_sec, pcstr item_section = nullptr);
    void cancel_peer_anim();
    bool is_peer_anim_playing() const { return m_anim_deadline_ms > 0; }

    // Remote actor velocity from PLAYER_STATE.  Used by CAI_Stalker::UpdateCL
    // velocity-feed block to give the proxy's ODE body the peer's actual
    // instantaneous velocity (instead of NET-sample-delta which lags +
    // averages).  Freshness window: 100 ms — outside that, fall back to
    // NET-delta derivation (which is still correct, just lower-fidelity).
    void apply_remote_velocity(const Fvector& v);
    bool get_remote_velocity(Fvector& out) const override;

private:
    void apply_fire(u8 flags);

    // True while the engine is mid slot-switch (Activate to a different slot): the
    // outgoing weapon is hiding and the incoming one is not yet shown. The strap /
    // reload puppets must NOT raw-SetState the active item during this window — doing
    // so pins the outgoing weapon in eShowing/eHiding so CInventory::Update never sees
    // it hide, stalling the switch (rapid select/deselect + swap → proxy stuck on the
    // old weapon until the gesture deadline). On the proxy a plain holster is
    // strapped_mode (same slot), not a slot change, so this is false for it — it only
    // fires on a real weapon swap. See update_strap_transition.
    bool weapon_switch_in_flight() const;

    // Per-tick advance of the strap holster/draw gesture (called from shedule_Update):
    // re-asserts the gesture state, then on completion slings/draws the weapon.
    void update_strap_transition();

    u8  m_last_fire_flags  = 0;

    // Set from FLAG_MENTAL_LO in apply_flags; read by xrr_player_lean's pitch gate.
    bool m_body_aim = false;

    // Set from FLAG_AIM in apply_flags; read host-side via is_scoped() (scope tier).
    bool m_zoom_aim = false;

    // Set from FLAG_SAFE / FLAG_STRAPPED in apply_flags (see xrr_safemode()).
    bool m_xrr_safemode = false;
    bool m_xrr_strapped = false;

    // Strap gesture state: 0=none, 1=holstering (→ sling on finish), 2=drawing (→ idle).
    u8  m_strap_anim_kind     = 0;
    u32 m_strap_anim_until_ms = 0;

    // Ported actor body-animation driver (legs/torso/head clip selection from
    // the synced mstate). Replaces the stalker movement-manager setters +
    // hysteresis that apply_flags used to drive. Created in net_Spawn.
    XrrProxyActorAnim* m_actor_anim = nullptr;

    u32  m_anim_deadline_ms = 0;
    u8   m_anim_flags       = 0;
    char m_anim_name[64]    = {};
    bool m_has_item_prop    = false;

    Fvector m_remote_velocity { 0, 0, 0 };
    u32     m_remote_velocity_ts { 0 };

    CRemotePhysSync m_phys_sync;
};
