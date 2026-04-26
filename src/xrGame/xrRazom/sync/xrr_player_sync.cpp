#include "stdafx.h"
#include "pch_script.h"
#include "xrr_player_sync.h"
#include "xrr_mirror_helpers.h"
#include "xrr_ai_flags.h"
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_lua_call.h"
#include "Actor.h"
#include "CharacterPhysicsSupport.h"
#include "PHMovementControl.h"
#include "Inventory.h"
#include "Weapon.h"
#include "Level.h"
#include "xr_level_controller.h"
#include "../xrEngine/CameraBase.h"
#include <steam/isteamnetworkingsockets.h>

// ── Constants ─────────────────────────────────────────────────────────────────

// Send-rate cap: 50 Hz (20 ms period, see XRR_PLAYER_SYNC_PERIOD_MS).
// Player sync is cheap (~30 B per peer, small player counts) so we run hot
// enough to fit ~2.5 samples in the engine's NET_Latency = 50 ms render-delay
// window — denser sample spacing makes the linear interpolation between
// adjacent samples visibly smoother.
static const u32  SEND_PERIOD_MS  = XRR_PLAYER_SYNC_PERIOD_MS;
static const u32  HEARTBEAT_TICKS = 100;   // ~2 s at 50 Hz
static const float POS_THRESH     = 0.05f; // 5 cm
static const float YAW_THRESH     = 0.035f; // ~2 deg in radians
static const float HEALTH_THRESH  = 1.0f;
static const float RADIATION_THRESH = 0.05f;

// velocity tier thresholds (m/s) — same as NPC sync
static const float VEL_WALK   = 0.5f;
static const float VEL_RUN    = 2.5f;
static const float VEL_SPRINT = 4.5f;
// Hysteresis deadband around tier boundaries: a player oscillating around
// e.g. 2.5 m/s stays in their current tier instead of flapping between walk
// and run, which would otherwise produce a fresh AI_FLAGS packet (and a
// movement-type re-set on the receiver) every few frames.
static const float VEL_HYSTERESIS = 0.2f;

// State baseline lives on XrrNetManager::m_player_sync so end_session / level reload
// reset it cleanly. See xrr_player_sync.h for the struct definition.

// ── Helper: derive velocity tier from actor movement (with hysteresis) ────────

static u8 derive_player_vtier(CActor* actor, u8 prior)
{
    if (!actor->character_physics_support() || !actor->character_physics_support()->movement())
        return 0;

    float v = actor->character_physics_support()->movement()->GetVelocityActual();

    // Walk up/down from `prior` only when the velocity has actually crossed the
    // boundary by more than the deadband. Loop allows multi-tier jumps when v
    // moves far enough in one tick (e.g. sudden spawn/teleport).
    static const float UP[3]   = { VEL_WALK   + VEL_HYSTERESIS,
                                   VEL_RUN    + VEL_HYSTERESIS,
                                   VEL_SPRINT + VEL_HYSTERESIS };
    static const float DOWN[3] = { VEL_WALK   - VEL_HYSTERESIS,
                                   VEL_RUN    - VEL_HYSTERESIS,
                                   VEL_SPRINT - VEL_HYSTERESIS };

    u8 t = (prior > 3) ? 0 : prior;
    while (t < 3 && v >= UP[t])   ++t;
    while (t > 0 && v <  DOWN[t - 1]) --t;
    return t;
}

// ── Helper: derive body yaw from movement vector when moving, facing otherwise ─
// Using actor->Direction() (where the camera looks) for body_yaw makes a
// strafing actor's mirror face forward while sliding sideways. Take the yaw
// from the horizontal velocity vector when the actor is actually moving so
// the proxy stalker's locomotion animation aligns with travel direction.
static float derive_body_yaw(CActor* actor)
{
    if (actor->character_physics_support() && actor->character_physics_support()->movement())
    {
        const Fvector& vel = actor->character_physics_support()->movement()->GetVelocity();
        const float vh = std::sqrtf(vel.x * vel.x + vel.z * vel.z);
        if (vh > VEL_WALK)
            return atan2f(vel.x, vel.z);
    }
    const Fvector dir = actor->Direction();
    return atan2f(dir.x, dir.z);
}

// ── Helper: derive flags from actor state ──────────────────────────────────────

static u8 derive_player_flags(CActor* actor)
{
    u8 flags = 0;

    // Crouch state - use public MovingState() accessor
    if (actor->MovingState() & mcCrouch)
        flags |= FLAG_CROUCH;

    // Mental state encoding for the proxy stalker's pose selector. Actors don't
    // have a real mental state — Free vs Danger here only switches between relaxed
    // and weapon-ready torso animations on the mirror. Panic is unused.
    PIItem active = actor->inventory().ActiveItem();
    if (CWeapon* w = smart_cast<CWeapon*>(active))
    {
        if (w->IsWorking())
            flags |= FLAG_FIRING;
        if (w->GetState() == CWeapon::eReload)
            flags |= FLAG_RELOAD;
        if (w->strapped_mode())
            flags |= FLAG_STRAPPED;          // weapon on back → Free (relaxed)
        else
            flags |= FLAG_MENTAL_LO;         // weapon in hand → Danger (ready pose)
    }
    else if (active)
    {
        // Non-weapon item in hand (grenade, knife, etc.) — ready pose, no fire/reload.
        flags |= FLAG_MENTAL_LO;
    }
    // else: nothing in hand → Free mental state (default, bits stay 00)

    return flags;
}

// ── Main tick: read actor state and send PLAYER_STATE ──────────────────────────

void xrr_player_sync_tick(XrrNetManager* mgr)
{
    if (!mgr) return;
    if (!mgr->is_session_active()) return;
    if (!mgr->is_host() && !mgr->get_client()->is_connected()) return;

    auto& st = mgr->m_player_sync;

    // 20 Hz send-rate cap. Frame-rate driven calls would otherwise feed the
    // receiver's NET interpolator at variable cadence; even spacing matters
    // more than minimum latency for visible smoothness. First send (baseline
    // not yet valid) bypasses the cap so a fresh-spawned actor pushes its
    // initial snapshot immediately.
    st.send_accum_ms += Device.dwTimeDelta;
    if (st.baseline_valid && st.send_accum_ms < SEND_PERIOD_MS) return;
    if (st.send_accum_ms >= SEND_PERIOD_MS)
        st.send_accum_ms -= SEND_PERIOD_MS;

    // Get local actor
    CActor* actor = smart_cast<CActor*>(Level().CurrentViewEntity());
    if (!actor || !actor->g_Alive()) return;

    // Read current state
    Fvector pos = actor->Position();

    float body_yaw = derive_body_yaw(actor);

    // Get torso orientation from active camera
    CCameraBase* cam = actor->cam_Active();
    float torso_yaw = cam ? cam->yaw : body_yaw;
    float torso_pitch = cam ? cam->pitch : 0.f;

    float health = actor->GetfHealth();
    float radiation = actor->g_Radiation();
    u8 flags = derive_player_flags(actor);
    u8 slot = static_cast<u8>(actor->inventory().GetActiveSlot());
    u8 vtier = derive_player_vtier(actor, st.vtier);

    // Compute delta mask
    st.tick_count++;
    bool is_heartbeat = (st.tick_count % HEARTBEAT_TICKS == 0);

    u16 mask = 0;
    if (is_heartbeat || !st.baseline_valid)
    {
        // First send or heartbeat: force all bits
        mask = AI_POS | AI_YAW | AI_AIM | AI_HEALTH | AI_FLAGS | PLAYER_RADIATION;
    }
    else
    {
        if (pos.distance_to(st.pos) > POS_THRESH)
            mask |= AI_POS;
        // Pair AI_YAW/AI_AIM with AI_POS for interpolation
        if (mask & AI_POS)
            mask |= AI_YAW | AI_AIM;

        if (std::fabsf(body_yaw - st.body_yaw) > YAW_THRESH)
            mask |= AI_YAW;
        if (std::fabsf(torso_yaw - st.torso_yaw) > YAW_THRESH
            || std::fabsf(torso_pitch - st.torso_pitch) > YAW_THRESH)
            mask |= AI_AIM;
        if (std::fabsf(health - st.health) > HEALTH_THRESH)
            mask |= AI_HEALTH;
        if (flags != st.flags || slot != st.slot || vtier != st.vtier)
            mask |= AI_FLAGS;
        if (std::fabsf(radiation - st.radiation) > RADIATION_THRESH)
            mask |= PLAYER_RADIATION;
    }

    if (mask == 0) return; // Nothing changed

    // Serialize.
    XrrWriter w;
    w.w_u64(mgr->get_my_snetid());
    w.w_u16(mask);

    if (mask & AI_POS)
    {
        w.w_f32(pos.x);
        w.w_f32(pos.y);
        w.w_f32(pos.z);
    }
    if (mask & AI_YAW)
        w.w_f32(body_yaw);
    if (mask & AI_AIM)
    {
        w.w_f32(torso_yaw);
        w.w_f32(torso_pitch);
    }
    if (mask & AI_HEALTH)
        w.w_f32(health);
    if (mask & AI_FLAGS)
    {
        w.w_u8(flags);
        w.w_u8(slot);
        w.w_u8(vtier);
    }
    if (mask & PLAYER_RADIATION)
        w.w_f32(radiation);

    // Send
    if (mgr->is_host())
    {
        mgr->send_rpc_all_unreliable(XrrMsgType::PLAYER_STATE, w.buf);
    }
    else
    {
        mgr->send_to_host_unreliable(XrrMsgType::PLAYER_STATE, w.buf);
    }

    // Update baseline
    st.pos = pos;
    st.body_yaw = body_yaw;
    st.torso_yaw = torso_yaw;
    st.torso_pitch = torso_pitch;
    st.health = health;
    st.radiation = radiation;
    st.flags = flags;
    st.slot = slot;
    st.vtier = vtier;
    st.baseline_valid = true;
}

// ── Force-send full state to specific peer (join-time) ─────────────────────────

void xrr_player_sync_send_full(XrrNetManager* mgr, u64 to_netid)
{
    if (!mgr) return;
    if (!mgr->is_session_active()) return;

    CActor* actor = smart_cast<CActor*>(Level().CurrentViewEntity());
    if (!actor) return;

    Fvector pos = actor->Position();

    float body_yaw = derive_body_yaw(actor);

    // Get torso orientation from active camera
    CCameraBase* cam = actor->cam_Active();
    float torso_yaw = cam ? cam->yaw : body_yaw;
    float torso_pitch = cam ? cam->pitch : 0.f;

    float health = actor->GetfHealth();
    float radiation = actor->g_Radiation();
    u8 flags = derive_player_flags(actor);
    u8 slot = static_cast<u8>(actor->inventory().GetActiveSlot());
    u8 vtier = derive_player_vtier(actor, mgr->m_player_sync.vtier);

    u16 mask = AI_POS | AI_YAW | AI_AIM | AI_HEALTH | AI_FLAGS | PLAYER_RADIATION;

    XrrWriter w;
    w.w_u64(mgr->get_my_snetid());
    w.w_u16(mask);

    w.w_f32(pos.x);
    w.w_f32(pos.y);
    w.w_f32(pos.z);
    w.w_f32(body_yaw);
    w.w_f32(torso_yaw);
    w.w_f32(torso_pitch);
    w.w_f32(health);
    w.w_u8(flags);
    w.w_u8(slot);
    w.w_u8(vtier);
    w.w_f32(radiation);

    // Find peer connection
    HSteamNetConnection conn = k_HSteamNetConnection_Invalid;
    for (const auto& peer : mgr->get_player_manager()->peers())
    {
        if (peer.netid == to_netid)
        {
            conn = peer.conn;
            break;
        }
    }

    if (conn != k_HSteamNetConnection_Invalid)
    {
        xr_vector<u8> pkt;
        pkt.push_back(static_cast<u8>(XrrMsgType::PLAYER_STATE));
        pkt.insert(pkt.end(), w.buf.begin(), w.buf.end());

        SteamNetworkingSockets()->SendMessageToConnection(
            conn,
            pkt.data(), pkt.size(),
            k_nSteamNetworkingSend_Reliable,
            nullptr);

        Msg("[xrRazom][player-sync] send_full to peer=%llu", to_netid);
    }
}

// ── Reset baseline ─────────────────────────────────────────────────────────────

void xrr_player_sync_reset()
{
    if (auto* mgr = XrrNetManager::get())
        mgr->m_player_sync = XrrPlayerSyncState{};
    Msg("[xrRazom][player-sync] reset");
}

// ── PLAYER_EQUIPPED send (visual/armor/weapon/slot + addon state) ──────────────

void xrr_player_sync_send_equipped(XrrNetManager* mgr,
                                   pcstr visual, pcstr armor_section,
                                   pcstr weapon_section, u8 slot)
{
    if (!mgr || !mgr->is_session_active()) return;

    // Read addon state (scope/silencer/GL bitfield) from the local actor's active
    // weapon. Done here in C++ to avoid plumbing a new Lua binding for GetAddonsState.
    u8 addon_state = 0;
    if (g_pGameLevel)
    {
        if (CActor* actor = smart_cast<CActor*>(Level().CurrentViewEntity()))
        {
            if (CWeapon* wpn = smart_cast<CWeapon*>(actor->inventory().ActiveItem()))
                addon_state = wpn->GetAddonsState();
        }
    }

    XrrWriter w;
    w.w_u64(mgr->get_my_snetid());
    w.w_str(visual ? visual : "");
    w.w_str(armor_section ? armor_section : "");
    w.w_str(weapon_section ? weapon_section : "");
    w.w_u8(slot);
    w.w_u8(addon_state);

    if (mgr->is_host())
        mgr->send_rpc_all(XrrMsgType::PLAYER_EQUIPPED, w.buf);
    else
        mgr->send_to_host_reliable(XrrMsgType::PLAYER_EQUIPPED, w.buf);
}

// ── Per-tick equipment poll ───────────────────────────────────────────────────
// Single C++ poller for everything PLAYER_EQUIPPED carries: visual, outfit
// section, weapon section, active slot, and addon-state bitfield. Replaces the
// former Lua actor_on_item_take/drop/to_slot/update hooks.

void xrr_player_sync_poll_equipped(XrrNetManager* mgr)
{
    if (!mgr || !mgr->is_session_active()) return;
    if (!g_pGameLevel) return;  // session may be active before/after a level

    CActor* actor = smart_cast<CActor*>(Level().CurrentViewEntity());
    if (!actor) return;

    auto& st = mgr->m_player_sync;

    // Read current state.
    pcstr visual_pc = actor->cNameVisual().c_str();
    xr_string visual = visual_pc ? visual_pc : "";

    xr_string outfit_sec;
    if (PIItem outfit = actor->inventory().ItemFromSlot(OUTFIT_SLOT))
        outfit_sec = outfit->object().cNameSect().c_str();

    // ActiveItem() is a CInventoryItem — covers weapons (CWeapon), grenades (CMissile),
    // detectors, etc. CWeapon-specific data (addon state) is read separately below.
    PIItem active = actor->inventory().ActiveItem();
    u8     slot   = static_cast<u8>(actor->inventory().GetActiveSlot());

    xr_string weapon_sec;
    u8        addon_state = 0;
    if (active)
    {
        weapon_sec = active->object().cNameSect().c_str();

        // Slot/active-item race guard: holster/equip is async, so GetActiveSlot()
        // can update before ActiveItem() catches up (or vice versa). Sending now
        // produces (weapon, slot) pairs the peer can't satisfy. Wait for the next
        // tick when they're consistent.
        if (slot > 0)
        {
            PIItem slot_item = actor->inventory().ItemFromSlot(slot);
            if (!slot_item || slot_item->object_id() != active->object_id())
                return;
        }

        // Addon state only applies to weapons; grenades and other items have none.
        if (CWeapon* wpn = smart_cast<CWeapon*>(active))
            addon_state = wpn->GetAddonsState();
    }

    // First valid poll seeds the baseline without sending — actor spawn already
    // pushes initial state through xrr_player_sync_send_full.
    if (!st.equipped_baseline_valid)
    {
        st.last_visual           = visual;
        st.last_outfit_sec       = outfit_sec;
        st.last_weapon_sec       = weapon_sec;
        st.last_slot             = slot;
        st.last_addon_state      = addon_state;
        st.equipped_baseline_valid = true;
        return;
    }

    bool visual_changed  = (st.last_visual      != visual);
    bool outfit_changed  = (st.last_outfit_sec  != outfit_sec);
    bool weapon_changed  = (st.last_weapon_sec  != weapon_sec);
    bool slot_changed    = (st.last_slot        != slot);
    bool addon_changed   = (st.last_addon_state != addon_state);

    if (!visual_changed && !outfit_changed && !weapon_changed && !slot_changed && !addon_changed)
        return;

    // Addon-only change while the same weapon stays active: send empty
    // visual/armor so the peer's apply path doesn't redundantly re-skin the
    // proxy (xrr_rpc_player_sync skips visual swap when string is empty).
    if (!visual_changed && !outfit_changed && !weapon_changed && !slot_changed && addon_changed)
    {
        xrr_player_sync_send_equipped(mgr, "", "", weapon_sec.c_str(), slot);
    }
    else
    {
        xrr_player_sync_send_equipped(mgr,
                                      visual.c_str(),
                                      outfit_sec.c_str(),
                                      weapon_sec.c_str(),
                                      slot);
    }

    st.last_visual      = visual;
    st.last_outfit_sec  = outfit_sec;
    st.last_weapon_sec  = weapon_sec;
    st.last_slot        = slot;
    st.last_addon_state = addon_state;
}
